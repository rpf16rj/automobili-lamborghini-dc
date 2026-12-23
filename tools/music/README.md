# Pre-rendered music (music.bin)

Renders the game's 7 songs to stereo AICA ADPCM at 22050 Hz, played by `src/dc_music.cpp`.
Everything produced here (`rd.bin`, `*.raw`, `music.bin`) comes from the ROM: **do not publish it**.

1. `gdbdump.py 3263 <address of s_rdram> 800000 rd.bin` copies the game's RDRAM with a song already playing, with
   `Debug.GDBEnabled = yes` in Flycast's `emu.cfg`. The address comes from `sh-elf-nm` on the ELF.
2. `build.sh <dir> <aspMain.cpp>` builds the game's sound code (recompiled code + `aspMain` microcode) for the PC.
   `aspMain.cpp` is the audio microcode through RSPRecomp (the same bytes as California Speed's, whose
   repository has the configuration file).
3. `render lamborghini.z64 rd.bin <song 0-6> 16384 420 sN.raw` renders a song and prints when it repeats.
4. `pack music.bin 3.6 s0.raw <1st repeat> <2nd repeat> s1.raw ...` converts them (repeat times in
   seconds): exact loop, treble correction for the AICA, peak limiter, ADPCM.
5. Put `music.bin` in the repo root and run `tools/build.sh`.

The AICA interpolates linearly from 22050 to 44100 Hz, which costs 1.5 dB at 5 kHz, 3.4 dB at 7.5 kHz
and 6.3 dB at 10 kHz; `pack` applies the inverse filter plus a gentle 1.5 dB above 3 kHz.
