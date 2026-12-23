/* Songs pre-rendered to AICA ADPCM (music.bin, made by tools/music).
 *
 * The game plays its music as sequences: dozens of notes per second on up to 16 voices, each
 * with its own sample. On the Dreamcast that depended on the game threads, on ROM reads and on
 * decoding, and any delay was heard. Here the whole song comes as stereo ADPCM, which the sound
 * chip decodes by itself. The songs are up to 3.4 MB and the 8 MiB of RDRAM leave no room for
 * that, so one thread keeps the next 17 s of the song in RAM, reading the disc in long bursts,
 * and another copies it to a small ring in sound RAM: the game cannot make it skip.
 *
 * The game's sequence player still runs, muted: it says which song plays, when, and how loud. */
#include <kos.h>
#include <dc/sound/sound.h>
#include <dc/sound/aica_comm.h>
#include <dc/sound/sfxmgr.h>
#include <dc/spu.h>
#include <dc/g2bus.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include "recomp.h"

extern "C" int dc_rom_busy(void);   /* the game is reading the ROM: let it go first */

namespace {

constexpr uint32_t MAGIC = 0x314D5343u;          /* "CSM1" */
constexpr uint32_t MAX_SONGS = 32;
constexpr uint32_t RING  = 32768;                /* samples per channel: 1.5 s, 16 KiB */
constexpr uint32_t CHUNK = 32768;                /* bytes per disc read */
constexpr uint32_t CAP   = 384 * 1024;           /* bytes of song kept in RAM */
constexpr uint32_t BURST = 192 * 1024;           /* free space that starts the next burst of reads */
constexpr uint32_t AHEAD = 22050 * 4;            /* bytes ahead of the player before yielding to the ROM */
constexpr uint32_t SECTOR = 2048;

/* Addresses in the game */
constexpr uint32_t A_SEQP = 0x8008C1B0, A_SEQ = 0x8008C1B4, A_SONG = 0x800A2BE4;
constexpr uint32_t SEQP_STATE = 0x2C, SEQP_VOL = 0x32, SEQ_TICKS = 0x0C;

struct Song { uint32_t off, samples, loop, rate; };   /* 1 byte per stereo sample */
Song     s_songs[MAX_SONGS];
uint32_t s_nsongs = 0;
float    s_file_gain = 1.0f;
file_t   s_fd = FILEHND_INVALID;
size_t   s_read_max = CHUNK;
uint8_t* s_buf = nullptr;
uint32_t s_ring[2];
int      s_ch[2] = {-1, -1};

/* what the game wants (written by its audio thread) */
volatile int s_song = -1, s_play = 0, s_from_start = 0;
volatile float s_gain = 0.0f;
/* player -> loader: stream song s_using from its start whenever s_gen changes. Positions count
 * samples since that start, through the loops; the byte at position p is at s_buf[p % CAP]. */
volatile int s_using = -1;
volatile uint32_t s_gen = 0;
volatile uint32_t s_pos = 0;                     /* next sample to queue */
/* loader -> player */
volatile uint32_t s_gen_done = 0;
volatile uint32_t s_have = 0;                    /* samples in RAM up to here */
uint8_t* s_bounce = nullptr;

uint32_t s_tmp[2][512] __attribute__((aligned(32)));

void chan_cmd(int i, uint32_t cmd, uint32_t vol) {
    AICA_CMDSTR_CHANNEL(tmp, c, ch);
    memset(tmp, 0, sizeof(tmp));
    c->cmd = AICA_CMD_CHAN;
    c->size = AICA_CMDSTR_CHANNEL_SIZE;
    c->cmd_id = (uint32_t)s_ch[i];
    ch->cmd = cmd;
    ch->base = s_ring[i];
    ch->type = AICA_SM_ADPCM_LS;
    ch->length = RING;
    ch->loop = 1;
    ch->loopstart = 0;
    ch->loopend = RING;
    ch->freq = 22050;
    ch->vol = vol;
    ch->pan = i ? 255 : 0;
    snd_sh4_to_aica(tmp, c->size);
}

void start(uint32_t vol) {
    snd_sh4_to_aica_stop();
    chan_cmd(0, AICA_CH_CMD_START | AICA_CH_START_DELAY, vol);
    chan_cmd(1, AICA_CH_CMD_START | AICA_CH_START_DELAY, vol);
    {
        AICA_CMDSTR_CHANNEL(tmp, c, ch);
        memset(tmp, 0, sizeof(tmp));
        c->cmd = AICA_CMD_CHAN;
        c->size = AICA_CMDSTR_CHANNEL_SIZE;
        c->cmd_id = (1ull << s_ch[0]) | (1ull << s_ch[1]);
        ch->cmd = AICA_CH_CMD_START | AICA_CH_START_SYNC;
        snd_sh4_to_aica(tmp, c->size);
    }
    snd_sh4_to_aica_start();
}

/* Copy up to n samples (multiple of 64) of the song into the ring; returns how many. */
uint32_t fill(uint32_t wpos, uint32_t n) {
    uint32_t done = 0;
    while (done < n) {
        const uint32_t pos = s_pos, left = s_have - pos;
        uint32_t k = n - done;                   /* samples; 8 per word and channel */
        if (k > 512 * 8) k = 512 * 8;
        if (k > RING - wpos) k = RING - wpos;
        if (k > left) k = left & ~63u;
        if (k == 0) break;
        for (uint32_t w = 0; w < k / 8; w++) {
            const uint32_t* p = reinterpret_cast<const uint32_t*>(s_buf + (pos + w * 8) % CAP);
            s_tmp[0][w] = p[0];
            s_tmp[1][w] = p[1];
        }
        spu_memload(s_ring[0] + wpos / 2, s_tmp[0], k / 2);
        spu_memload(s_ring[1] + wpos / 2, s_tmp[1], k / 2);
        s_pos = pos + k;
        wpos = (wpos + k) % RING;
        done += k;
    }
    return done;
}

void* player(void*) {
    int playing = 0, late = 0;
    uint32_t wpos = 0, sent = ~0u;
    float level = 0.0f;
    for (;;) {
        thd_sleep(20);
        const int song = s_song, want = s_play && song >= 0;
        if (playing && (!want || s_using != song || s_from_start)) {   /* stop, without a click */
            level = (!want && level > 4.0f) ? level * 0.5f : 0.0f;
            const uint32_t v = (uint32_t)level;
            for (int i = 0; i < 2; i++) chan_cmd(i, v ? AICA_CH_CMD_UPDATE | AICA_CH_UPDATE_SET_VOL : AICA_CH_CMD_STOP, v);
            sent = v;
            if (v) continue;
            playing = 0;
            printf("[MUSIC] stop at %lu ms, late %d\n", (unsigned long)timer_ms_gettime64(), late);
            continue;
        }
        float g = s_gain * 255.0f;
        if (g > 255.0f) g = 255.0f;
        if (!playing) {
            if (!want) continue;
            if (s_using != song || s_from_start) { s_from_start = 0; s_using = song; s_pos = 0; s_gen = s_gen + 1; }
            if (s_gen_done != s_gen || s_have < s_pos + RING) continue;   /* still arriving */
            fill(0, RING - 256);
            wpos = RING - 256;
            level = g;
            sent = (uint32_t)g;
            late = 0;
            start(sent);
            playing = 1;
            printf("[MUSIC] song %d starts at %lu ms, vol %lu\n", song, (unsigned long)timer_ms_gettime64(), (unsigned long)sent);
            continue;
        }
        const uint32_t play = g2_read_32(SPU_RAM_UNCACHED_BASE + 0x020000u + (uint32_t)s_ch[0] * sizeof(aica_channel_t) +
                                         offsetof(aica_channel_t, pos)) & 0xFFFFu;
        if (play < RING) {
            const uint32_t room = ((play & ~63u) + RING - wpos) % RING;
            if (room > RING - 2048u) late++;     /* less than 0.1 s queued */
            if (room > 64 + 1024) wpos = (wpos + fill(wpos, room - 64)) % RING;
        }
        level = g;
        if ((uint32_t)g != sent) {
            sent = (uint32_t)g;
            for (int i = 0; i < 2; i++) chan_cmd(i, AICA_CH_CMD_UPDATE | AICA_CH_UPDATE_SET_VOL, sent);
        }
    }
    return nullptr;
}

void* loader(void*) {
    uint32_t fpos = 0;                           /* position in the song of the next byte to read */
    int burst = 0;
    for (;;) {
        thd_sleep(10);
        if (s_gen_done != s_gen) {
            const uint32_t g = s_gen;
            s_have = 0;
            fpos = 0;
            burst = 1;
            s_gen_done = g;
        }
        if (s_using < 0) continue;
        const Song& sg = s_songs[s_using];
        const uint32_t queued = s_have - s_pos, room = CAP - queued;
        if (room >= BURST) burst = 1;
        if (room < CHUNK) burst = 0;
        /* Well ahead of the player: the game's own reads go first. */
        if (!burst || (queued > AHEAD && dc_rom_busy())) continue;
        /* Whole sectors into an aligned buffer: KOS then reads them by DMA in one command. */
        const uint32_t at = sg.off + fpos, skip = at % SECTOR;
        uint32_t want = (skip + (sg.samples - fpos) + SECTOR - 1) & ~(SECTOR - 1), got = 0;
        if (want > CHUNK) want = CHUNK;
        fs_seek(s_fd, (off_t)(at - skip), SEEK_SET);
        while (got < want) {
            ssize_t r = fs_read(s_fd, s_bounce + got, want - got < s_read_max ? want - got : s_read_max);
            if (r <= 0) break;
            got += (uint32_t)r;
            if (s_read_max < CHUNK) thd_sleep(8);                     /* network loader: see dc_runtime.cpp */
        }
        uint32_t n = got > skip ? got - skip : 0;
        if (n > sg.samples - fpos) n = sg.samples - fpos;             /* the last sector may be short */
        n &= ~7u;
        if (n == 0) { printf("[MUSIC] read error, song %d\n", (int)s_using); thd_sleep(1000); continue; }
        if (s_gen_done != s_gen) continue;                            /* another song was asked for meanwhile */
        const uint32_t to = s_have % CAP, first = n < CAP - to ? n : CAP - to;
        memcpy(s_buf + to, s_bounce + skip, first);
        memcpy(s_buf, s_bounce + skip + first, n - first);
        s_have = s_have + n;
        fpos += n;
        if (fpos >= sg.samples) fpos = sg.loop;
    }
    return nullptr;
}

} // namespace

/* Before the ROM cache takes the rest of the memory. Without music.bin the game's own
 * sequences play as before. */
extern "C" void dc_music_init(void) {
    const char* paths[] = {"/cd/music.bin", "/cd/MUSIC.BIN", "/sd/music.bin", "/pc/music.bin"};
    static uint32_t hdr[512] __attribute__((aligned(32)));
    for (const char* p : paths) {
        s_fd = fs_open(p, O_RDONLY);
        if (s_fd == FILEHND_INVALID) continue;
        if (fs_read(s_fd, hdr, sizeof hdr) == (ssize_t)sizeof hdr && hdr[0] == MAGIC && hdr[1] <= MAX_SONGS) {
            if (!strncmp(p, "/pc", 3)) s_read_max = 4096;
            break;
        }
        fs_close(s_fd);
        s_fd = FILEHND_INVALID;
    }
    if (s_fd == FILEHND_INVALID) { printf("[MUSIC] no music.bin, using the sequencer\n"); return; }
    memcpy(s_songs, &hdr[2], hdr[1] * sizeof(Song));
    s_file_gain = (float)hdr[511] / 1000.0f;
    s_buf = (uint8_t*)memalign(32, CAP);
    s_bounce = (uint8_t*)memalign(32, CHUNK);
    for (int i = 0; i < 2; i++) { s_ring[i] = snd_mem_malloc(RING / 2); s_ch[i] = snd_sfx_chn_alloc(); }
    if (!s_buf || !s_bounce || !s_ring[0] || !s_ring[1] || s_ch[0] < 0 || s_ch[1] < 0) { printf("[MUSIC] no memory\n"); return; }
    s_nsongs = hdr[1];
    kthread_attr_t attr{};
    attr.create_detached = 1;
    attr.stack_size = 8192;
    attr.prio = PRIO_DEFAULT - 1;
    attr.label = "MUSIC";
    thd_create_ex(&attr, player, nullptr);
    attr.label = "MUSIC_LOAD";
    thd_create_ex(&attr, loader, nullptr);
    printf("[MUSIC] %lu songs, buffer %lu KiB, channels %d %d\n", (unsigned long)s_nsongs, (unsigned long)(CAP >> 10), s_ch[0], s_ch[1]);
}

/* 1 when this ALVoice belongs to the game's sequence player and must stay silent: it lives in an
 * ALVoiceState (after the 4-byte link), and its clientPrivate points back to it. */
extern "C" int dc_music_owns(uint8_t* rdram, uint32_t voice) {
    return s_nsongs && (uint32_t)MEM_W(0x10, voice) == voice - 4u;
}

/* Every audio frame, from the game's audio thread. */
extern "C" void dc_music_frame(uint8_t* rdram) {
    if (!s_nsongs) return;
    const uint32_t sp = (uint32_t)MEM_W(0, A_SEQP);
    if (!sp) return;
    const uint32_t song = MEM_HU(0, A_SONG);
    const int state = MEM_W(SEQP_STATE, sp);
    const int on = song < s_nsongs && state == 1;      /* AL_PLAYING */
    if (song < s_nsongs) s_song = (int)song;
    if (on && !s_play) {
        /* A freshly loaded sequence starts at tick 0; a stopped one carries on where it was. */
        const uint32_t sq = (uint32_t)MEM_W(0, A_SEQ);
        const uint32_t ticks = sq ? (uint32_t)MEM_W(SEQ_TICKS, sq) : 0;
        s_from_start = ticks < 480u;
        printf("[MUSIC] game plays song %lu at tick %lu\n", (unsigned long)song, (unsigned long)ticks);
    }
    const int vol = MEM_H(SEQP_VOL, sp);
    const float v = (vol > 0 ? (float)vol : 0.0f) * (1.0f / 16384.0f);
    /* The N64 squares the volume. The songs were rendered at 16384 and amplified by the file
     * gain; 0.55 is the level of the effects, sqrt(2) the N64's loss for a centred voice, 1.78 (+5 dB)
     * brings the music forward: on the console it was too quiet. */
    s_gain = v * v * (0.55f * 1.41421f * 1.78f) / s_file_gain;
    s_play = on;
}
