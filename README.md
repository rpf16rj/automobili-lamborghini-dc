# Automobili Lamborghini for Sega Dreamcast

> [!NOTE]
> This project was built with heavy help from an AI coding assistant (Claude): most of the code
> and this documentation were written by it, directed and play-tested by a human on Flycast and
> on a real Dreamcast. Expect rough edges.

An unofficial port of **Automobili Lamborghini** (Nintendo 64, Titus, 1997) to the **Sega
Dreamcast**. The original game code is statically recompiled from the N64 ROM into C with
[N64Recomp](https://github.com/N64Recomp/N64Recomp), then linked against a Dreamcast runtime
written for [KallistiOS](https://github.com/KallistiOS/KallistiOS). It is the third port built on
the runtime of the [California Speed Dreamcast port](https://github.com/rpf16rj/california-speed-dc)
(after [Road Rash 64](https://github.com/rpf16rj/road-rash-64-dc)):

- a **PowerVR2 renderer** that interprets the game's display lists (F3DEX, translated to F3DEX2
  commands) directly on the PVR, with the VI gamma the game turns on;
- an **AICA synthesizer** that plays the game's music and sound effects on the Dreamcast's
  hardware voices, and pre-rendered songs as ADPCM;
- an **N64 OS layer** (threads, message queues, VI retrace, PI/SI/AI, scheduler), controller,
  **Controller Pak** saves on the VMU and **Rumble** on the Jump Pack;
- the **Expansion Pak** (8 MiB) always present;
- a **VMU screen** and save icon, plus a colour image for the DreamColor Plus controller.

**This repository contains no game data and no game code.** You need your own copy of the ROM; the
build turns it into C locally. Do not share the generated code, the ROM or the built disc image.

## Status

| Area | State |
| --- | --- |
| Boot, menus, races | Playable in Flycast and on a real Dreamcast |
| Frame rate | The game's own 30 fps cap, without dropped frames; on a real console ~25-28 fps in races |
| Graphics | Correct in the tested races and menus, including the title screen's waving flag |
| Start menu | Before the game: start normally or with everything unlocked, plus cheats (turbo, slow rivals, fuel, no time limit). Nothing is written to the save. The menu text is in Portuguese |
| Music / SFX | Songs pre-rendered as AICA ADPCM (optional, see below); effects on AICA hardware voices, announcer in 16-bit |
| Saves | Controller Pak emulated on the VMU (`/vmu/a1/LAMBOPAK`, compact: only the used pages) |
| Rumble | Jump Pack |
| VMU screen | Pixel image on every VMU; colour image for DreamColor Plus |

## What you need

- **The ROM**: *Automobili Lamborghini (USA)*, `.z64` (big-endian) byte order,
  SHA-1 `78b36b48040426478011caef5e11884af2e80375`. A `.v64` (byte-swapped) dump has to be
  converted to `.z64` first.
- **N64Recomp** built from source: <https://github.com/N64Recomp/N64Recomp>.
- **KallistiOS** with the `sh-elf` toolchain (KOS 2.x). Default environment script:
  `/opt/toolchains/dc/kos/environ.sh` (override with `KOS_ENV=`).
- `mkisofs`/`genisoimage`, `git`, `cmake` and a C++ compiler (the build script fetches and builds
  [img4dc](https://github.com/Kazade/img4dc)'s `cdi4dc` once).
- Python 3 (and Pillow only to regenerate the VMU images).

On Windows, a WSL2 distribution with KallistiOS works fine (that is how this port was developed).

## Building

```bash
# 1. Put your ROM in the repo root
cp "/path/to/Automobili Lamborghini (USA).z64" lamborghini.z64

# 2. Translate the game code to C (writes RecompiledFuncs/, git-ignored)
N64RECOMP=/path/to/N64Recomp tools/generate.sh

# 3. Build the ELF and a self-booting CDI
BUILD_FLAGS=-DDC_NO_PERF tools/build.sh      # release build
tools/build.sh                               # development build with statistics on serial
```

The result is `lamborghini.cdi` (runs in Flycast/Redream, or burn it / load it with an ODE such
as GDEMU) and `lamborghini.elf` / `lamborghini_stripped.elf` (for dc-load). The CDI **contains
the ROM** (the port streams it from the disc), so it is for your own use only.

`tools/generate.sh` checks the ROM's SHA-1, writes `symbols/lamborghini_dc.syms.toml` from the PC
port's symbol file (`tools/make_dc_toml.py`) and checks that every hook from `lamborghini_dc.toml`
landed in the generated code.

### Build flags (`BUILD_FLAGS=`)

| Flag | Effect |
| --- | --- |
| `-DDC_NO_PERF` | Release build: only prints `[LAMBO] N fps` every 5 s. Without it the serial port gets per-second statistics and a sampling profiler. |
| `-DLAMBO_AUTOPLAY` | Test build: scripted input from the title screen into a race, accelerating. With `-DLAMBO_TITLE_ONLY` it stops on the title screen. |
| `-DDC_LITE` | Lighter scenery (level-of-detail and draw-distance bias). |
| `-DDC_NO_BACKCULL`, `-DDC_NO_TEXFAST`, `-DDC_GFX_DEBUG_EVERY=N` | Renderer diagnostics, as in the California Speed port. |

### Music (optional but recommended)

The game plays its 7 songs as sequences. `tools/music` renders them on the PC into `music.bin`
(stereo AICA ADPCM), which the sound chip plays by itself; put it in the repo root before
`tools/build.sh`. Without it the game's own sequencer plays. See
[tools/music/README.md](tools/music/README.md). `music.bin` is made from your ROM: do not share it.

### Full-size disc and cover

`CD_MB=700 tools/build.sh` puts a dummy file in front of the game, so its files sit on the outer edge
of a CD-R, where the drive reads faster (`tools/fill_cd.sh`). Without it the CDI is small.

`disc/iplogo.png` ("not for sale", shown on the SEGA licence screen) and the community-port notice
over the first screens come from `tools/make_notice.py`. If you put your own 256x256 cover in
`disc/0GDTEX.PVR` it goes on the disc for GDMenu. openMenu does not read it: it looks up the product
number (`DCLAMBO`) in its own `BOX.DAT` and `ICON.DAT`, which GDMENU Card Manager can fill from the
disc (Art > Assign > Import From Disc).

### Testing on a real Dreamcast over the network

With a Broadband Adapter or a W5500 network adapter, `tools/dcload_run.sh <dreamcast-ip>` sends
`lamborghini_stripped.elf` to a console running
[kos-tool](https://github.com/andressbarajas/kos-tool)'s `dc-load-ip`, serves the ROM over the
network as `/pc/lamborghini.z64` and shows the game's console output (also saved to
`dcload_console.log`). `tools/vmu_extract.py` reads a file back out of a Flycast VMU image.

### VMU screen and DreamColor Plus

`src/dc_vmu_art.h` (48x32 frame) and `src/dc_vmu_icon.h` (save icon) are generated by
`tools/make_vmu_art.py` from your own images under `art/` (not included). It also writes the
**DreamColor Plus** colour image under `dreamcolor_vmu/`: a 240x210 RGB565 `.raw` named after
the frame's hash and the `game_signatures.csv` line to add on the controller's SD card. Rebuild
the game after regenerating.

## Controls

| Dreamcast | Nintendo 64 |
| --- | --- |
| A | A (accelerate / confirm) |
| B or L trigger | B (brake / back) |
| R trigger | Z |
| X | C-Left |
| Y | C-Up |
| Start | Start |
| Analog stick / D-pad | Stick / D-pad |
| Start + A + B + X + Y | Restart the console |

## Documentation

- [docs/PORT_NOTES.md](docs/PORT_NOTES.md): what is specific to Automobili Lamborghini and what
  the real console taught (frame pacing, audio, renderer).
- The California Speed port's [docs](https://github.com/rpf16rj/california-speed-dc/tree/main/docs)
  describe the shared runtime: architecture, renderer, audio, performance and debugging.

## Repository layout

```
lamborghini_dc.toml   N64Recomp configuration: ROM, symbols, stubs, Dreamcast hooks
symbols/              Function symbols for the US ROM (from alondero/automobililamborghini-recomp)
src/dc_runtime.cpp    N64 OS layer, ROM cache, threads/scheduler, input, VMU, rumble
src/dc_lambo.cpp      Game-specific hooks (main loop, VI retrace, game state)
src/dc_gfx_pvr.c      Display list interpreter for the PowerVR2
src/dc_aica_synth.cpp libultra audio synthesizer on AICA hardware voices, streaming
src/dc_rsp_audio.cpp  Native audio HLE and AI pacing
src/dc_pfs.cpp        Controller Pak file API (osPfs*) on a pak image kept on the VMU
src/dc_crash.cpp      FPU denormal fix for real hardware, on-screen crash and hang report
src/dc_vmu_*.h        VMU screen and save icon (generated by tools/make_vmu_art.py)
include/              recomp.h for 32-bit SH-4, ultra64 types, N64Recomp runtime headers
src/dc_music.cpp      pre-rendered songs (music.bin) on two AICA ADPCM channels
tools/music/          renders the songs to music.bin
src/dc_menu.cpp       start menu; src/dc_cheats.cpp has what each option does
src/dc_notice.h       community-port notice over the first screens
tools/fill_cd.sh      700 MB disc with a dummy file
tools/generate.sh     ROM → RecompiledFuncs/
tools/build.sh        RecompiledFuncs + src → lamborghini.elf → lamborghini.cdi
tools/dcload_run.sh   Send the ELF to a Dreamcast running dc-load-ip and show its console
```

## Credits

- [alondero/automobililamborghini-recomp](https://github.com/alondero/automobililamborghini-recomp):
  the N64Recomp PC port. Its symbol file and research are the foundation of this port.
- [N64Recomp](https://github.com/N64Recomp/N64Recomp) and
  [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) by Wiseguy and contributors
  (headers under `include/librecomp` and parts of `include/recomp.h` derive from them, MIT).
- [KallistiOS](https://github.com/KallistiOS/KallistiOS), [img4dc](https://github.com/Kazade/img4dc)
  and [kos-tool](https://github.com/andressbarajas/kos-tool).

## License

GPL-3.0 (see [LICENSE](LICENSE)), the same as the upstream PC port this work builds on.
Automobili Lamborghini is © its respective owners; this project is not affiliated with or
endorsed by them or by Automobili Lamborghini S.p.A.
