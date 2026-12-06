# Smooth motion everywhere, toward 240 pictures a second

Asked by the user on 2026-12-05, after playing v0.3.2-linux at 8x and 21:9 on their 3440 x 1440, 175 Hz display:
"the game drops to 30 fps, fix the rendering ... it is not only story mode, it is always: it must be as smooth as the
Tenkaichi 3 recomp. Optimise it until it runs at 240 fps or more". The user also suspected a bug in the game's speed.

## What is known (measured 2026-12-05, Release, the developer's PC: Ryzen 7 5700X3D, RX 9070 XT)

- **The game's own rate is not a bug.** Its logic steps 30 times a second in every 3D scene, as on the PS2: a fight
  frame waits in 0x28C790 until Timer 1 has counted 400 lines (two fields). Menus step once a field (60). The frame rate
  display counts every picture shown, in-between ones included (`PlayerSession::shown`).
- **Pictures between frames exist only in fights.** A frame counts as a fight's when it waited in 0x28C790
  (`sixty_fps::fight_waits`, `probe/entry_probe.cpp`); every other frame (story scenes, the story map, cut-scenes) is
  only replayed by the second renderer for its state, with no picture: 30 a second there whatever the setting.
- **The main renderer's GPU time per fight frame** (`BT2_GPU_PASS_TIMES`, the CPU fight, flips 900 to 1,400, distance blur
  and depth tint off): 4x (16 samples) 3.64 ms (shading 2.65, the port's native passes 0.98); 8x (64 samples) 17.46 ms
  (shading 10.14, native passes 7.32). At 8x one frame takes half of the 33 ms a game frame lasts.
- **An in-between picture** costs the worker about 5.7 ms at 4x (VIF1/VU1 run again about 2 ms, the second renderer's GS
  thread about 3 ms of processor time): one worker reaches about 130 pictures a second at 4x and 21:9 fullscreen (the
  extra ones left out as the GPU or the worker is busy); 120 shows every picture. At 8x the user's session had 32 to 48 ms
  per picture, so fights lowered themselves to 30 ([release plan](../launcher/LINUX_RELEASE_PLAN.md), 2b).

## How the Tenkaichi 3 port does it (read 2026-12-06)

Read from the user's checkout of Tenkaichi3Decomp (HEAD `48d66c1`; only `port/` and its documents, never `src/`), each
claim checked against the source by a second reader. Its port code is AGPL-3.0-only since `06e4671` (its README.md,
172-176): ideas only, no code.

- **The same idea, another renderer.** BT3's logic also steps 30 times a second in a fight; the port redraws each tick's
  finished draw list 1, 3 or 7 more times at t = k/steps between the last two ticks (`port/src/gs/gs_draw.c`, 4976-5033),
  never extrapolating. Its vertex programs are GPU shaders and the GS output is rasterized by the GPU, so an in-between
  picture is the recorded list drawn again with blended uniforms (bones, pivots, screen matrix): no game code, no VU1 on
  the processor, no texture decoding (`gs_gpu.c`, 1223-1271). Bound by one processor core at about 243 pictures a second
  at any resolution on a fast card (its docs/port/README.md, 2117-2118); measured 60.0, 120.0 and 239.8 a second.
- **What is blended:** the vertex programs' uniforms (fighters, stage, shadows); x, y and z of what the game transforms
  itself (effects, HUD, 2D, sky), pieces of up to 16 triangles paired by signature and range, still or large pieces
  re-projected by the camera's change; the camera through matrix square roots, so turns do not shrink the picture
  (`gs_draw.c`, 2903-2908, 3196-3268); not colours, texture coordinates, buffer-to-buffer passes, 2D jumping over 5 pixels
  or pieces without a pair.
- **Pacing:** pictures evenly spaced within the tick; a cost cap keeps in-between pictures under 70% of a tick, stepping
  8, 4, 2, 1 a tick and back up when there is room (`gs_draw.c`, 4939-4972); at a camera cut the real picture is shown
  again instead of leaving a gap. Latency +17, +25 and +29 ms at 60, 120 and 240; Low input lag works with it.
- **What BT2-Recomp can take:** cheaper fixed work per picture (step 2b: the presenter's resampling, the scanout); a
  governor that steps back up, as that cap; the real picture repeated at camera cuts; a second worker (step 3); VU1 not
  run again for batches that did not change; camera blending by rotation; Low input lag with pictures between frames.
  Their renderer itself (VU1 as shaders, hardware rasterization) is the [plan beyond 4x](QUALITY_BEYOND_4X_PLAN.md)'s
  item 6 and would reopen the user's decision of 2026-10-21 (paraLLEl-GS the only renderer): the user's call. **The user
  chose it on 2026-12-06:** [native renderer plan](NATIVE_RENDERER_PLAN.md).

## Steps, in order

1. **Pictures between frames in every 3D scene.** Find the frame wait of the story map and cut-scenes (a call trace of
   the timer waits in story episode 0, `BT2_START_EPISODE=0,0,marker:14`), count it as the fight's is counted, and check
   the blend there (camera cuts, scene changes, pairing; `vu/vif1_blend.h`) with 60 fps check mode and pictures.
   **Done 2026-12-05:** rather than each scene's wait, a frame whose flip comes two fields after the last with VU1's 3D
   scene drawn counts as a fight frame does (`sixty_fps::scene_frame`, `paced()`; `BT2_SMOOTH_FIGHTS_ONLY=1` keeps the
   old rule). Story episode 0 from its map: 804 in-between pictures drawn where there were none outside its fight;
   60 fps check mode exact at flips 300, 500, 900 and 1,100 (700 has none: not a 3D frame at 30); blended pictures of
   the pre-fight scene and the fight lie between their frames. Gate: 38/38, battle run `aeff76be1011da3b`.
2. **A cheaper in-between picture.** The second renderer drops its whole texture cache at each state it takes
   (`GpuGsBackend::takeState`, `invalidate_vram`), so every picture re-reads and re-makes every texture (64 layers each
   at 8x). Invalidate only the pages drawn since that state was taken; measure the worker's time per picture.
   **Tried 2026-12-05, reverted:** paraLLEl-GS kept the pages written since a take (rendering, copies, uploads) and the
   second renderer, taking the same kept state again (a frame's pictures after its first), invalidated only those. The
   CPU fight at 4x and 240, fullscreen at 3,440 x 1,440: 6.12 ms per in-between picture against 6.03 with the full
   invalidation, 2,941 and 2,741 shown, and **the GPU 93 to 95% busy in both**: at 4x the GPU is the bound, not the
   processor. About 3.5 pictures a 33 ms frame at 93% busy is some 9 ms of GPU per picture, against 3.6 ms for a frame's
   render passes. **Next:** where the rest goes, per picture: the 4x scanout, the window's Lanczos resampling of each
   2,560 x 1,792 picture to 3,440 x 1,440 (`present_scale`), the second renderer's re-made textures and their 2D
   upscaling, the state copies (`BT2_GPU_PASS_TIMES` covers only the main renderer's passes: extend it to the second
   renderer and the presenter).
   **Then measured at 1x and 240** (same fight, fullscreen): 4,168 in-between pictures shown in the fight (about 3.6 a
   frame, some 140 pictures a second with the flips'), 5.68 ms of the worker per picture, the GPU 72% busy, 4,650 left
   out with the GPU busy. So most of a picture's cost does not depend on the samples: the worker's processor time
   (VIF1/VU1 again, the second renderer's GS thread about 3 ms) and fixed GPU work per picture (scanout, the window's
   resampling to 3,440 x 1,440, state copies, re-made textures). And drawOthers waits until the GPU has finished the
   last picture before preparing the next (`gpuPassedPoint`), so processor and GPU take turns instead of overlapping.
   **Next, in order:** (a) one picture in flight: wait for the picture before the last, not the last; (b) GPU timestamps
   for the second renderer and the presenter, then the costliest fixed part; (c) step 3's second worker for the
   processor's share. (`BT2_SCANOUT_SCALE` takes only 4 or 8.)
   **(a) done 2026-12-05:** drawOthers waits for the GPU to pass the picture before its last (`gpuPassedPointBefore`):
   at 1x and 240, 5,769 in-between pictures shown in the fight (was 4,168; about 180 pictures a second in all); at 4x,
   3,669 (was 2,941; about 125 a second); the game at 59.94 fields a second in both. Video memory at 4x up to 7.6 GB
   (3.1 before: more in flight).
3. **More than one worker.** Two second renderers drawing alternate pictures of a frame halve the processor bound; check
   the GPU stays below its frame (the governor of 2b still steps the rate down where it does not).
4. **The native passes at 8x** (7.32 ms): their time per pass (`BT2_GPU_PASS_TIMES` kinds), then the costly ones made per
   pixel where their result is per pixel, or with fewer passes over GS memory.
5. **8 x 4 samples for ultrawide screens** (32: `sampling_rate_x_log2` 3, `y_log2` 2; scanned out eight times wide and
   four times tall, 5,120 x 1,792): the horizontal sharpness of 8x at about half its cost, as a 21:9 picture is 5.4 game
   pixels wide per screen column and only 3.2 tall.
6. **Check:** fights, story scenes and the story map at 4x, 21:9 fullscreen at 3,440 x 1,440: 240 pictures a second with
   the game at 59.94 fields a second (`BT2_PRESENT_TIMES`, `BT2_VIEWER_STATS`); 8x and 8 x 4 at 60 or more; 60 fps check
   mode exact; the battle run unchanged.

Each step is measured before and after; the record goes under each step as it is done.
