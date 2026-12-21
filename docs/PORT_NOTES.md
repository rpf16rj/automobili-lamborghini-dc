# Port notes: Automobili Lamborghini

What is specific to this game, and what testing on a real Dreamcast taught. The shared runtime is
described in the California Speed port's docs.

## Memory and boot

- 8 MiB RDRAM (Expansion Pak) is always present. More would not help: the game only addresses
  what an N64 has, and the rest of the Dreamcast's RAM already caches the whole ROM (zero disc
  reads during a race).
- `tools/make_dc_toml.py` names two libultra functions the PC symbol file leaves unnamed or
  misnamed (`osCreatePiManager` at 0x800734E0, `osCreateViManager` at 0x8007E110), so the calls go
  to the runtime instead of starting N64 manager threads.
- PI DMA completion messages are posted without blocking.

## Frame pacing

The game is natively 30 fps (one frame every 2 retraces). A real console is about half as fast as
Flycast at its default clock; setting `Sh4Clock = 120` in Flycast's `emu.cfg` reproduces it
closely enough to test.

- **No frameskip.** An adaptive frameskip was tried: on hardware it dropped ~15 frames per second
  while the CPU was ~70 % idle (it reacted to synchronization delays, not CPU load), which looked
  worse. Logic and drawing now advance together; a frame that takes longer than 33 ms slows the
  game slightly instead of skipping.
- **No spinning threads.** Waits drain extra semaphore counts, and a yield blocks when only
  lower-priority N64 threads are ready. Spinning took CPU time from the renderer.
- **Early SP signal.** The SP-done event is posted when the display list is handed to the GFX
  worker; DP-done only when drawing ends. Audio tasks then keep pace with the retrace.
- The GFX worker runs one priority above the default.

## Renderer

- **VI gamma.** The game turns on the VI gamma bit (0x8 of the VI control word). It is applied as
  a lookup table (`round(sqrt(i * 255))`) to texels and to vertex, primitive, fill and fog colours,
  and latched once seen. Without it the image was much too dark on a TV.
- **Texture memory.** When PVR memory runs out, the least recently used textures not drawn this
  frame are evicted; more than 16 evictions in one frame trigger a single full clear to defragment.
- **Backdrop depth.** Geometry drawn before the 3D scene with Z compare and Z update off (the
  waving flag of the title screen) gets the far "background" depth. The 2D sky rectangle drawn
  before it goes to the translucent list, which the PVR draws after the opaque one, and only its
  depth test keeps the N64 draw order — so opaque backdrop geometry writes that far depth even
  though the game leaves Z update off (`bg_depth_write` in `dc_gfx_pvr.c`).

## Audio

- Long samples stay 16-bit. They used to be converted to 8-bit above 48 KiB to save sound RAM;
  the "Finish" announcer voice (31472 samples) was then inaudible on hardware. 8-bit is now only a
  fallback when sound RAM is short.
- The music tracks are single long samples, streamed through a small ring in sound RAM.

## Saves

The Controller Pak image is stored as `/vmu/a1/LAMBOPAK` in a compact form ("DCP2": a page bitmap
plus only the pages in use), with a save icon, so it takes a few blocks instead of 65.

## Debugging tips

- Keep a copy of the exact ELF sent to the console: the sampling profiler prints addresses that
  only that build can resolve.
- `-DDC_GFX_DEBUG_EVERY=N` logs display list number N over serial (matrices, batches, triangles).
