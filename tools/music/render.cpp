/* Offline music renderer: runs the game's own sound library (recompiled code) and the N64
 * audio microcode on the PC, starting from a copy of the game's RDRAM taken at the title
 * screen, and writes each song as 22050 Hz stereo PCM.  See README.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "funcs.h"
#define ARRLEN(a) (sizeof(a) / sizeof((a)[0]))
#include "recomp_overlays.inl"
#include "librecomp/rsp.hpp"

RspExitReason aspMain(uint8_t* rdram, uint32_t ucode_addr);
uint8_t dmem[0x1000];
uint32_t g_dc_cop1_rounding_mode = 0;
static std::vector<uint8_t> rom;
static uint8_t* rdram;
static recomp_context base_ctx;
static std::vector<long> g_loops;
static long g_sample;
constexpr uint32_t STACK = 0x807FF000u;   /* unused by the game */

extern "C" recomp_func_t* get_function(int32_t vram) {
    for (const SectionTableEntry& s : section_table)
        for (size_t i = 0; i < s.num_funcs; i++) if ((uint32_t)s.ram_addr + s.funcs[i].offset == (uint32_t)vram) return s.funcs[i].func;
    printf("no function %x\n", vram); exit(3);
}

extern "C" {
void pc_loop(void) { g_loops.push_back(g_sample); }
void dc_syn_start_voice(uint8_t*, uint32_t, uint32_t) {}
void dc_syn_start_voice_params(uint8_t*, uint32_t, uint32_t, uint32_t, int32_t, uint32_t, uint32_t, uint32_t) {}
void dc_syn_stop_voice(uint8_t*, uint32_t) {}
void dc_syn_free_voice(uint8_t*, uint32_t) {}
void dc_syn_set_pitch(uint8_t*, uint32_t, uint32_t) {}
void dc_syn_set_vol(uint8_t*, uint32_t, int32_t, uint32_t) {}
void dc_syn_set_pan(uint8_t*, uint32_t, uint32_t) {}
void dc_syn_set_fxmix(uint8_t*, uint32_t, uint32_t) {}
static void rom_copy(uint32_t off, uint32_t dst, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) MEM_BU(i, dst) = off + i < rom.size() ? rom[off + i] : 0;
}
void osPiStartDma_recomp(uint8_t*, recomp_context* c) {
    uint32_t off = (uint32_t)c->r7 & 0x0FFFFFFFu, dst = MEM_W(0x10, c->r29), n = MEM_W(0x14, c->r29);
    rom_copy(off, dst, n); c->r2 = 0;
}
void osPiReadIo_recomp(uint8_t*, recomp_context* c) { c->r2 = 0; }
void osSetEventMesg_recomp(uint8_t*, recomp_context* c) { c->r2 = 0; }
void func_80079720(uint8_t* rdram, recomp_context* c) { c->r2 = MEM_W(0x2C, c->r4); }   /* alSeqpGetState */
void osRecvMesg_recomp(uint8_t*, recomp_context* c) { c->r2 = 0; }
void osSendMesg_recomp(uint8_t*, recomp_context* c) { c->r2 = 0; }
void osSetIntMask_recomp(uint8_t*, recomp_context* c) { c->r2 = 0; }
void osInvalDCache_recomp(uint8_t*, recomp_context* c) {}
void osWritebackDCache_recomp(uint8_t*, recomp_context* c) {}
void osWritebackDCacheAll_recomp(uint8_t*, recomp_context* c) {}
void osVirtualToPhysical_recomp(uint8_t*, recomp_context* c) { c->r2 = c->r4 & 0x1FFFFFFFu; }
void switch_error(const char* f, uint32_t v, uint32_t j) { printf("switch_error %s %x %x\n", f, v, j); exit(3); }
void do_break(uint32_t v) { printf("break %x\n", v); exit(3); }
}

static uint32_t call(recomp_func_t* f, uint32_t a0 = 0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0) {
    recomp_context c = base_ctx;
    c.f_odd = &c.f0.u32h;
    c.r4 = a0; c.r5 = a1; c.r6 = a2; c.r7 = a3; c.r29 = STACK;
    f(rdram, &c);
    return c.r2;
}

/* Game addresses (runtime). The library functions are called by address. */
constexpr uint32_t SONGS = 0x80088E20, SEQP = 0x8008C1B0, SEQ = 0x8008C1B4, SEQBUF = 0x8010E254, BANK = 0x8010E258;
constexpr uint32_t CMDLIST = 0x8010E348, OUTINFO = 0x8010E350, FRAMES = 0x8008C1C0, SYNTH = 0x8010E580;
constexpr uint32_t UCODE_DATA = 0x8008FA10, UCODE = 0x80087F90;
constexpr int FRAME = 368;   /* one retrace at 22050 Hz, as the game asks for */

static uint32_t callv(uint32_t vram, uint32_t a0 = 0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0) {
    return call(get_function((int32_t)vram), a0, a1, a2, a3);
}

static void frame(std::vector<int16_t>* out) {
    callv(0x8006768C);                                      /* release unused sample buffers */
    const uint32_t cl = MEM_W(0, CMDLIST), ob = MEM_W(0, MEM_W(0, OUTINFO)), lenp = STACK + 0x80;
    uint32_t end = callv(0x80078FD8, cl, lenp, ob & 0x1FFFFFFFu, FRAME);   /* alAudioFrame */
    memset(dmem, 0, sizeof dmem);
    for (int i = 0; i < 0x800; i++) RSP_MEM_B(i, 0) = MEM_B(i, UCODE_DATA);
    RSP_MEM_W_STORE(0x30, 0xFC0, cl & 0x1FFFFFFFu);
    RSP_MEM_W_STORE(0x34, 0xFC0, end - cl);
    if (aspMain(rdram, UCODE) != RspExitReason::Broke) { printf("aspMain failed\n"); exit(4); }
    for (int i = 0; out && i < FRAME * 2; i++) out->push_back(MEM_H(i * 2, ob));
    g_sample += FRAME;
}
static double rms(const std::vector<int16_t>& v) { double e = 0; for (int16_t s : v) e += (double)s * s; return sqrt(e / (v.size() + 1)); }

int main(int argc, char** argv) {   /* rom rdram.bin song volume seconds out.raw */
    FILE* f = fopen(argv[1], "rb"); rom.resize(4u << 20); if (!f || fread(rom.data(), 1, rom.size(), f) != rom.size()) return 2; fclose(f);
    rdram = (uint8_t*)calloc(1, DC_RDRAM_SIZE + 64);
    f = fopen(argv[2], "rb"); if (!f || fread(rdram, 1, DC_RDRAM_SIZE, f) != DC_RDRAM_SIZE) return 2; fclose(f);
    const int song = atoi(argv[3]), vol = atoi(argv[4]); const double secs = atof(argv[5]);
    const uint32_t sp = MEM_W(0, SEQP), sq = MEM_W(0, SEQ), buf = MEM_W(0, SEQBUF), bank = MEM_W(0, BANK);
    MEM_W(0, SYNTH) = sp; MEM_W(0, sp) = 0;                 /* only the music player, no sound effects */
    callv(0x80078AF0, sp);                                  /* alSeqpStop */
    int n = 0; while (MEM_W(0x2C, sp) != 0 && n++ < 600) frame(nullptr);
    for (int i = 0; i < 300; i++) frame(nullptr);           /* let the reverb die out */
    std::vector<int16_t> quiet; for (int i = 0; i < 60; i++) frame(&quiet);
    uint32_t len = callv(0x80067790, MEM_W(4 * song, SONGS), buf, 0);   /* load and unpack */
    callv(0x800788E8, sq, buf, len);                        /* alSeqNew */
    callv(0x800785B8, sq, 0x8010E320u, 0);                  /* alSeqNewMarker */
    callv(0x800785B8, sq, 0x8010E330u, 0xFFFFFFFFu);
    callv(0x800789C0, sp, 0x8010E320u, 0x8010E330u, 0xFFFFFFFFu);       /* alSeqpLoop */
    callv(0x80078A00, sp, sq);                              /* alSeqpSetSeq */
    callv(0x80078A40, sp, MEM_W(4, bank));                  /* alSeqpSetBank */
    callv(0x80078A80, sp, vol);                             /* alSeqpSetVol */
    callv(0x80078AC0, sp);                                  /* alSeqpPlay */
    g_sample = 0;
    std::vector<int16_t> out; uint32_t last = 0;
    while (g_sample < secs * 22050) {
        frame(&out);
        const uint32_t t = MEM_W(0x0C, sq); if (t < last) g_loops.push_back(g_sample); last = t;
    }
    int pk = 0; for (int16_t s : out) if (abs(s) > pk) pk = abs(s);
    printf("song %d stopped %d quiet %.1f seq %u bytes state %d rms %.0f peak %d loops:", song, n, rms(quiet), len, MEM_W(0x2C, sp), rms(out), pk);
    for (long l : g_loops) printf(" %.4f", l / 22050.0);
    printf("\n");
    f = fopen(argv[6], "wb"); fwrite(out.data(), 2, out.size(), f); fclose(f);
}
