/* dc_lambo.cpp: what Automobili Lamborghini needs from the runtime on top of the shared N64 layer.
 *
 * The game does not use libultra's controller API: it stages raw Joybus frames and hands them to
 * its own SI routine (0x8007EB80, func_8007F780), and its scheduler reads libultra's private VI
 * contexts (__osViCurr/__osViNext). These are the same bridges the PC port has in
 * src/libultra_stubs.c and src/lambo_vi.cpp, and its Miyoo Mini build in miyoo/hh/hh_lambo.c
 * (alondero/automobililamborghini-recomp, GPL-3.0), on this runtime's memory layout. */
#include <kos.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "recomp.h"

extern "C" {
int dc_read_n64_pad(int ch, uint16_t* btn, int8_t* x, int8_t* y);
void yield_self(uint8_t* rdram);
void dc_gfx_set_vi_width(int width);
void dc_gfx_set_vi_gamma(int on);
extern "C" void dc_aica_dump_voices(void);
void dc_lambo_pak_block_written(void);
uint8_t* dc_lambo_pak_image(void);
void osSetEventMesg_recomp(uint8_t* rdram, recomp_context* ctx);
void func_8007AF60(uint8_t* rdram, recomp_context* ctx); /* the ROM's osMotorInit, recompiled */
void func_8006A7A0(uint8_t* rdram, recomp_context* ctx);
void func_8006A82C(uint8_t* rdram, recomp_context* ctx);
void dc_lambo_post_si_event(void);
void dc_lambo_set_rumble(int ch, int on);
}

#define A0 ((uint32_t)ctx->r4)
#define A1 ((uint32_t)ctx->r5)
#define RET(v) (ctx->r2 = (gpr)(int64_t)(int32_t)(v))

static inline uint32_t rd32(uint8_t* rdram, uint32_t a) { return (uint32_t)MEM_W(0, (gpr)(int32_t)a); }
static inline void wr32(uint8_t* rdram, uint32_t a, uint32_t v) { MEM_W(0, (gpr)(int32_t)a) = (int32_t)v; }
static inline uint16_t rd16(uint8_t* rdram, uint32_t a) { return (uint16_t)MEM_HU(0, (gpr)(int32_t)a); }
static inline uint8_t rd8(uint8_t* rdram, uint32_t a) { return (uint8_t)MEM_BU(0, (gpr)(int32_t)a); }
static inline void wr8(uint8_t* rdram, uint32_t a, uint8_t v) { MEM_BU(0, (gpr)(int32_t)a) = v; }

/* ---- libultra init ---------------------------------------------------------------------------- */
extern "C" void __osInitialize_common_recomp(uint8_t* rdram, recomp_context*) {
    wr32(rdram, 0x80000300u, 1);                      /* osTvType = NTSC (the game halts otherwise) */
    wr32(rdram, 0x80000308u, 0xB0000000u);            /* osRomBase */
    wr32(rdram, 0x8000030Cu, 0);                      /* osResetType */
    wr32(rdram, 0x80000318u, DC_RDRAM_SIZE);          /* osMemSize: 8 MiB (Expansion Pak) */
}
extern "C" void __osSetSR_recomp(uint8_t*, recomp_context*) {}

/* __osViInit (0x8007D520) without the VI register writes: the two OSViContexts at 0x8008D140,
 * __osViCurr/__osViNext at 0x8008D1A0/A4, the NTSC mode, black until the first frame. */
extern "C" void __osViInit_recomp(uint8_t* rdram, recomp_context*) {
    const uint32_t vi = 0x8008D140u;
    for (uint32_t i = 0; i < 0x60; i += 4) wr32(rdram, vi + i, 0);
    wr32(rdram, 0x8008D1A0u, 0x8008D140u);
    wr32(rdram, 0x8008D1A4u, 0x8008D170u);
    MEM_H(0x32, (gpr)(int32_t)vi) = 1;
    MEM_H(0x02, (gpr)(int32_t)vi) = 1;
    wr32(rdram, vi + 0x34, 0x80000000u);
    wr32(rdram, vi + 0x04, 0x80000000u);
    const uint32_t tv = rd32(rdram, 0x80000300u);
    const uint32_t modep = tv == 0 ? 0x8008D4E0u : tv == 2 ? 0x8008D530u : 0x8008D580u;
    wr32(rdram, vi + 0x38, modep);
    MEM_H(0x30, (gpr)(int32_t)vi) = 0x20;
    wr32(rdram, vi + 0x3C, rd32(rdram, modep + 4));
}

/* Called by the runtime's osCreateViManager (0x8007E110 renamed): the VI manager thread is not
 * created, but its __osViInit still has to set up the contexts the game reads. */
extern "C" void dc_lambo_vi_init(uint8_t* rdram) {
    recomp_context ctx{};
    __osViInit_recomp(rdram, &ctx);
}

static inline bool in_ram(uint32_t a, uint32_t size) {
    return a >= 0x80000000u && a <= 0x80000000u + DC_RDRAM_SIZE - size && (a & 3u) == 0;
}

/* Each retrace (on the game side, while delivering the VI message): __osViNext becomes
 * __osViCurr, as __osViSwapContext does. The game's scheduler holds the next frame until both
 * name the same frame buffer. */
extern "C" void dc_lambo_vi_retrace(uint8_t* rdram) {
#ifndef DC_NO_PERF
    { /* game state machine (0x800CE6AC): 6 attract/menus, 7 race load, 8 race */
        static int last_state = -1, last_race = 0;
        const int st = (int)(int16_t)MEM_H(0, (gpr)(int32_t)0x800CE6ACu);
        if (st != last_state) {
            last_state = st;
            printf("[LAMBO] game state %d at %lu ms\n", st, (unsigned long)timer_ms_gettime64());
            if (last_race && st != 8) dc_aica_dump_voices(); last_race = (st == 8);
        }
    }
#endif
    const uint32_t curr = rd32(rdram, 0x8008D1A0u), next = rd32(rdram, 0x8008D1A4u);
    if (!in_ram(curr, 0x30) || !in_ram(next, 0x30)) return;
    for (uint32_t off = 0; off < 0x30; off += 4) wr32(rdram, curr + off, rd32(rdram, next + off));
    static uint32_t last_modep = 0;
    const uint32_t modep = rd32(rdram, next + 8);
    if (modep != last_modep && in_ram(modep, 0x50)) {
        last_modep = modep;
        dc_gfx_set_vi_width((int)rd32(rdram, modep + 8)); /* OSViMode.comRegs.width */
    }
    dc_gfx_set_vi_gamma((rd32(rdram, next + 0x0C) & 0x8u) != 0); /* OSViContext.control: VI_CTRL_GAMMA_ON */
}

/* __scTaskReady (0x80073780), native: may the scheduler start this graphics task? The game waits
 * until the last frame buffer is on screen, because the RDP must not draw over it. Here the PVR
 * has its own buffers, and that wait left the CPU idle until the next retrace (~6-9 ms a frame)
 * with the next frame already queued. So also start it as soon as two retraces have passed since
 * the last one started. In a race that is also the ceiling: each frame moves the game 1/30 s, so
 * faster frames would speed it up. */
extern "C" uint32_t dc_vbl_now(void);
extern "C" volatile uint32_t g_lambo_gfx_start_vbl;
extern "C" void func_80074380(uint8_t* rdram, recomp_context* ctx) {
    const gpr task = ctx->r4;
    ctx->r2 = 0;
    if (!task) return;
    const uint32_t curr = rd32(rdram, 0x8008D1A0u), next = rd32(rdram, 0x8008D1A4u);
    const bool race = (int16_t)MEM_H(0, (gpr)(int32_t)0x800CE6ACu) == 8;
    if (dc_vbl_now() - g_lambo_gfx_start_vbl >= 2u || (!race && rd32(rdram, curr + 4) == rd32(rdram, next + 4)))
        ctx->r2 = task;
}

/* ---- the boot thread's main loop -------------------------------------------------------------- */
#define LAMBO_RETRACE_Q    0x80098788u
#define LAMBO_CONTROLLER_Q 0x80098240u
extern "C" void lambo_main_loop_idle(uint8_t* rdram) {
    if ((int32_t)rd32(rdram, LAMBO_RETRACE_Q + 8) > 0 || (int32_t)rd32(rdram, LAMBO_CONTROLLER_Q + 8) > 0)
        return;
    yield_self(rdram);
}

/* State 7 (race load) waits for queued menu frames to be drawn. */
extern "C" void lambo_state7_wait(uint8_t* rdram) { yield_self(rdram); }

/* ---- Joybus: the game's SI routine ------------------------------------------------------------ */
#define JOYBUS_FRAME 0x40
#define JOYBUS_PAK_SIZE 0x8000
#define JOYBUS_PAK_BLOCK 32

static uint8_t joybus_data_crc(const uint8_t* data) {
    uint8_t crc = 0;
    for (int i = 0; i <= 32; i++)
        for (int b = 7; b >= 0; b--) {
            const uint8_t x = (crc & 0x80) ? 0x85 : 0;
            crc = (uint8_t)(crc << 1);
            if (i < 32 && (data[i] & (1u << b))) crc |= 1;
            crc ^= x;
        }
    return crc;
}

struct JoyPad { uint16_t buttons; int8_t x, y; bool present; };

/* The PIF's answer to a 64-byte command buffer (miyoo/hh/hh_joybus.h): 0x00 skips a channel, 0xFF
 * pads, 0xFE ends, 0xFD resets a channel, anything else is [tx][rx][command][response]. Port 1
 * holds a controller with a Controller Pak (saves, on the VMU); ports 2-4 hold the other
 * Dreamcast controllers. Returns 1 when a pak block was written. */
static int joybus_answer(uint8_t frame[JOYBUS_FRAME], uint8_t* pak, const JoyPad pads[4]) {
    int pos = 0, channel = 0, wrote = 0;
    while (pos < JOYBUS_FRAME) {
        const unsigned t = frame[pos];
        if (t == 0xFE) break;
        if (t == 0xFF) { pos++; continue; }
        if (t == 0x00 || t == 0xFD) { pos++; channel++; continue; }
        if (pos + 2 > JOYBUS_FRAME) break;
        const int tx = (int)(t & 0x3F), rx = (int)(frame[pos + 1] & 0x3F);
        if (pos + 2 + tx + rx > JOYBUS_FRAME) break;
        if (tx == 0) {
            frame[pos + 1] = (uint8_t)(rx | 0x80);
            pos += 2 + rx;
            channel++;
            continue;
        }
        const unsigned cmd = frame[pos + 2];
        frame[pos + 1] = (uint8_t)rx;
        uint8_t* resp = frame + pos + 2 + tx;
        const bool here = channel < 4 && pads[channel].present;
        if (!here) {
            frame[pos + 1] = (uint8_t)(rx | 0x80);
        } else switch (cmd) {
        case 0x00: case 0xFF:
            if (rx > 0) resp[0] = 0x05;
            if (rx > 1) resp[1] = 0x00;
            if (rx > 2) resp[2] = channel == 0 ? 0x01 : 0x00;
            break;
        case 0x01:
            if (rx > 0) resp[0] = (uint8_t)(pads[channel].buttons >> 8);
            if (rx > 1) resp[1] = (uint8_t)pads[channel].buttons;
            if (rx > 2) resp[2] = (uint8_t)pads[channel].x;
            if (rx > 3) resp[3] = (uint8_t)pads[channel].y;
            break;
        case 0x02:
            if (channel == 0 && pak && tx >= 3 && rx == 33) {
                const unsigned addr = (unsigned)(frame[pos + 3] << 8 | frame[pos + 4]) & 0xFFE0u;
                for (int k = 0; k < JOYBUS_PAK_BLOCK; k++)
                    resp[k] = addr >= 0x8000u ? 0 : pak[(addr + k) & 0x7FFFu];
                if (addr >= 0x8000u) resp[31] = 0x80;
                resp[32] = joybus_data_crc(resp);
            } else {
                for (int k = 0; k + 1 < rx; k++) resp[k] = 0;
                if (rx > 0) resp[rx - 1] = 0xFF;
            }
            break;
        case 0x03: {
            const uint8_t* data = frame + pos + 5;
            if (tx < 3 + JOYBUS_PAK_BLOCK) { frame[pos + 1] = (uint8_t)(rx | 0x80); break; }
            const uint8_t crc = joybus_data_crc(data);
            if (channel == 0 && pak) {
                const unsigned addr = (unsigned)(frame[pos + 3] << 8 | frame[pos + 4]) & 0xFFE0u;
                if (addr < 0x8000u) {
                    memcpy(pak + addr, data, JOYBUS_PAK_BLOCK);
                    wrote = 1;
                }
                if (rx > 0) resp[0] = crc;
            } else if (rx > 0) {
                resp[0] = (uint8_t)(crc ^ 0xFF);
            }
            break;
        }
        default:
            frame[pos + 1] = (uint8_t)(rx | 0x80);
            break;
        }
        pos += 2 + tx + rx;
        channel++;
    }
    return wrote;
}

/* The game's SI routine (a1 = the PIF buffer). The SI event completes at once. The controller
 * probe routine that sets the mode, the count and the read frames is not recompiled (it touches
 * SI registers), so they are staged here on every call, as on PC. */
extern "C" void func_8007F780(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t buf = A1;
    JoyPad pads[4];
    for (int c = 0; c < 4; c++) {
        pads[c].present = dc_read_n64_pad(c, &pads[c].buttons, &pads[c].x, &pads[c].y) != 0;
        if (!pads[c].present) { pads[c].buttons = 0; pads[c].x = pads[c].y = 0; }
    }
    pads[0].present = true; /* port 1 always answers, so the game always has a player one */
    wr32(rdram, 0x80110F08u, 0);    /* the accessory in port 1 is a Controller Pak, not a Rumble Pak */
    wr8(rdram, 0x8011C680u, 0x01);  /* mode */
    wr8(rdram, 0x8011C681u, 0x04);  /* controllers */
    for (int c = 0; c < 4; c++) {
        const uint32_t s = 0x8011C640u + (uint32_t)c * 8;
        wr32(rdram, s, 0xFF010401u);
        wr32(rdram, s + 4, 0);
    }
    if (in_ram(buf, JOYBUS_FRAME)) {
        uint8_t frame[JOYBUS_FRAME];
        for (int i = 0; i < JOYBUS_FRAME; i++) frame[i] = rd8(rdram, buf + i);
        if (joybus_answer(frame, dc_lambo_pak_image(), pads)) dc_lambo_pak_block_written();
        for (int i = 0; i < JOYBUS_FRAME; i++) wr8(rdram, buf + i, frame[i]);
    }
    dc_lambo_post_si_event();
    RET(0);
}

/* ---- rumble: the request wrappers keep the game's own flags as the ROM bodies do, and drive
 * the Puru Puru Pack directly. --------------------------------------------------------------- */
extern "C" void func_8006A7A0(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t ch = A0;
    if (ch < 4) { wr32(rdram, 0x80110F18u + ch * 4, 1); dc_lambo_set_rumble((int)ch, 1); }
    RET(0);
}
extern "C" void func_8006A82C(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t ch = A0;
    if (ch < 4) { wr32(rdram, 0x80110F18u + ch * 4, 0); dc_lambo_set_rumble((int)ch, 0); }
    RET(0);
}
extern "C" void func_8006A8B4(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t ch = A0;
    uint32_t intensity = A1;
    if (intensity >= 0x51u) intensity = 0x50u;
    ctx->r5 = intensity;
    if (ch < 4) wr32(rdram, 0x80110F28u + ch * 4, intensity);
}

/* The per-frame motor engine (0x80069D10), as the ROM runs it but without its Rumble Pak gate. It
 * points the SI event at its own queue while it works and back at the controller queue after. */
extern "C" void func_8006A910(uint8_t* rdram, recomp_context* ctx) {
    ctx->r4 = 5;
    ctx->r5 = (gpr)(int32_t)0x80112658u;
    ctx->r6 = (gpr)(int32_t)rd32(rdram, 0x80112670u);
    osSetEventMesg_recomp(rdram, ctx);
    for (uint32_t ch = 0; ch < 4; ch++) {
        const uint32_t request = 0x80110F28u + ch * 4, active = 0x80110F18u + ch * 4, accum = 0x80110F38u + ch * 4;
        const uint32_t req = rd32(rdram, request), motor = rd32(rdram, active);
        if (req == 0) continue;
        if (req >= 0x47u) {
            if (!motor) { ctx->r4 = ch; func_8006A7A0(rdram, ctx); }
        } else if (req < 6u) {
            ctx->r4 = (gpr)(int32_t)rd32(rdram, 0x80110D60u);
            ctx->r5 = (gpr)(int32_t)(0x80110D68u + ch * 104u);
            ctx->r6 = ch;
            func_8007AF60(rdram, ctx);
            ctx->r4 = ch;
            func_8006A82C(rdram, ctx);
            wr32(rdram, request, 0);
        } else {
            const uint32_t acc = rd32(rdram, accum);
            if (acc >= 0x100u) {
                wr32(rdram, accum, acc - 0x100u);
                if (!motor) { ctx->r4 = ch; func_8006A7A0(rdram, ctx); }
            } else {
                wr32(rdram, accum, acc + ((req * req * req) >> 9) + 4u);
                if (motor) { ctx->r4 = ch; func_8006A82C(rdram, ctx); }
            }
        }
    }
    ctx->r4 = 5;
    ctx->r5 = (gpr)(int32_t)0x80098278u;
    ctx->r6 = 0x10E1;
    osSetEventMesg_recomp(rdram, ctx);
}
extern "C" void func_8007AC78(uint8_t*, recomp_context* ctx) { RET(0); } /* osMotorStart */
extern "C" void func_8007AB10(uint8_t*, recomp_context* ctx) { RET(0); } /* osMotorStop */

/* ---- audio ------------------------------------------------------------------------------------ */
/* alSynAddPlayer (0x8007F3F0): the ROM body, except that the new client's first dispatch waits
 * 64 ms of audio. The SFX player's constructor links its handler before it primes its first
 * event; with host threads the handler could otherwise run in between (PC port finding). */
extern "C" void func_8007FFF0(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t synth = A0, client = A1;
    const int32_t cur = (int32_t)rd32(rdram, synth + 0x20), rate = (int32_t)rd32(rdram, synth + 0x44);
    int32_t defer = (int32_t)(((int64_t)rate * 64000) / 1000000);
    if (defer <= 0) defer = 4096;
    wr32(rdram, client + 0x10, (uint32_t)(cur + defer));
    wr32(rdram, client, rd32(rdram, synth));
    wr32(rdram, synth, client);
}

/* The sound player's state (0x80078B20), polled in a busy loop at boot: let the audio thread run
 * before each read. */
extern "C" void func_80079720(uint8_t* rdram, recomp_context* ctx) {
    yield_self(rdram);
    RET(rd32(rdram, A0 + 0x2C));
}
