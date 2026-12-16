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

## 2026-12-06: the frame rate the GPU gets, and cheaper pictures

The user dropped the native renderer the same day and asked to "optimize what we have" within about two days, and to
let the game "run at the frame rate it gets" (no fixed steps). Measured first with GPU timestamps (`BT2_GPU_TIMESTAMPS`,
now also for the second renderer, the state copies and the window's pictures), the CPU fight fullscreen at 21:9 on the
3,440 x 1,440, 175 Hz display, the setting 240:
- **8x:** the main picture 19.9 ms of GPU a frame (shading 10.9, native passes 7.0) and 2.0 ms keeping the state; an
  in-between picture costs as much as a main one (it draws the whole frame again), so not one fit: the governor went to
  30 at flip 154 and stayed there.
- **4x:** main 4.7 ms; an in-between picture 4.5 ms of the second renderer, 0.55 ms taking the state, 0.28 ms the window;
  114 pictures a second shown (median of 2 s windows, 85 to 168), gaps of 13 ms (p90) and 22 ms (p99).

Done:
1. **State copies of half the GS buffer** (`copyBuffers`): the upper half is paraLLEl-GS's shadow, filled right before
   each read, so a kept slot is half the buffer and freed when the pictures stop (`dropKeptStates`). 0.55 to 0.29 ms
   per copy at 4x, 1.9 to about 1 ms at 8x. 60 fps check mode exact at flips 500, 900 and 1,100 at 4x.
2. **In-between pictures where the GPU can show them** (`InBetweenFrames::drawOthers`): after a frame's first, each
   picture is drawn when the GPU has finished the last, placed at the t when it can be shown (after the window's main
   picture, `GpuWindowPresenter::lastMainPresent`), never closer than a step (1/(count+1)) to the one before, instead of
   fixed places of which the missed ones left gaps.
3. **The governor both ways:** it steps down one count at a time (from above 4 to 4), and back up after 256 fight
   flips with the GPU on time (it stayed lowered for the session before).
4. **No more pictures than the display shows:** with VSync on or auto, the count is capped at refresh / 30 - 1 (175 Hz:
   4 a frame, 150 a second; `ViewerWindow::screenRefresh`).
5. **ink-edges computed once where every sample reads one id** (steps 0a and 0b, `ink_edges_texels.comp`,
   `ink_edges_pixels.comp`): 3.95 to 0.33 ms a frame at 8x. **ink-band** skips the edge weights of a pixel with no edge
   in it or beside it: 0.96 to 0.29 ms. At 8x the native passes went from 5.3 to 1.4 ms and the frame from 15.1 to
   11.2 ms (headless, 1,000 flips); GS memory hashes equal to every-sample computing after all 1,000 flips, pictures equal.

Results, fullscreen at 21:9: **4x and 240** (capped to 150 by the 175 Hz display): 135 pictures a second (106 to 148),
gaps 9.8 ms (p90) and 15 ms (p99); the window dropped 153 pictures late (was 1,299). **8x** (with all of the above): about
60 pictures a second from flip 156 to 750, then the video memory
reached 15.7 of the card's 16 GB (5.8 GB without in-between pictures: each picture makes its 65-layer textures again),
the GPU fell behind and the pictures were turned off for the session.

Then, the same day:
6. **Video memory at 8x.** The log showed paraLLEl-GS allocating 65 MiB textures (512 x 512, 65 layers) without end and
   Granite's tracked use at 44 GB: every in-between picture makes its super-sampled textures again, and memory freed
   while a frame context's work may still run comes back only when that context comes round. Done: the second renderer's
   pool of recycled images at budget / 12 (`parallel_gs_image_slab_limit.patch`, `set_image_slab_limit`; paraLLEl-GS
   makes it budget / 3 for each renderer) and 4 frame contexts instead of 8 at 64 samples (`BT2_FRAME_CONTEXTS`).
   Fullscreen 8x: 16.3 GB with only the pool limit, 13.8 with 4 contexts, then 9.6 GB.
7. **The governor watches video memory** (`GpuGsBackend::videoMemoryUse`, VK_EXT_memory_budget): a flip over 90% of the
   budget counts as behind, and it steps up only under 80%. Below one picture a frame it turns the pictures off (the
   second renderer and its memory freed) for 256 flips, then 512, up to 4,096 (2 minutes), and starts them again at 60;
   after 2,048 good flips the next rest is short again.
8. **At 8x, one picture a frame at most**, from the start (two would need about 25 ms of GPU each frame beside the main
   picture's 12).

Final measurements, fullscreen at 21:9 on the 3,440 x 1,440, 175 Hz display, the setting 240:
- **4x:** 143 pictures a second (median of 2 s windows from 6 s; 120 to 150, the display's cap), gaps 8.6 ms (p90) and
  13.3 ms (p99), 4.7 GB of video memory. Before this day: 114 (85 to 168), 13.2 and 22 ms.
- **8x:** 60 a second for the fight's first 24 s, then 30 where the fight gets heavier (the GPU behind with one picture a
  frame, 9.6 GB at most); retries at flips 993 and 1,536 lasted a second each. Before: 30 from flip 154.
- 60 fps check mode exact at 4x (flips 500, 900, 1,100) and 8x (500, 900); GS memory hashes equal with ink-edges computed
  per sample; gate on this PC as before, battle run `aeff76be1011da3b`.

Left: 8x cannot hold 60 in the fight's heavier stretches on this card (shading alone is 8.5 ms a picture); the glow
(1 ms a run at 8x), the window's resampling of the 8x picture (0.7 ms) and the state copies (1 ms each) are the next
costs.

Then (the user, after playing 8x: "it locks at 30 ... the effects and backgrounds are pixelated"):
- The stage was 1x at every resolution: a pass of the game dropped its samples ([image quality plan](IMAGE_QUALITY_PLAN.md),
  item 8, the native pass `depth-shuffle`). With its samples kept, 8x costs 14.5 ms a picture (11.2 when they were
  dropped, after the cheaper `alpha-fill` and `dof-weight`): 8x stays at 30 in fights. 4x is unchanged: 143 pictures a
  second (115 to 150), gaps 8.8 ms (p90) and 13.5 ms (p99), with the sharp stage.
- Rests: after a third failed try the pictures stay off until a picture setting changes (each restart of the second
  renderer at 8x was a hitch: 13 pictures a second for a moment).
- 2026-12-15: frames only replayed (no picture) are followed by the second renderer without being drawn
  (`NativePasses::skipDrawing`: every render pass taken as drawn; the next picture takes the main renderer's GS memory
  anyway); at one picture a frame a late GPU skips the next frame's picture (`skipNextPicture`), and a flip counts as
  behind only when the frame before had none. 60 fps check mode exact at 4x and 8x. At 8x with the stage and its depth
  super-sampled even that did not fit: every try filled the 16 GB (16.2 GB, "exhausted memory" warnings) and the fight
  fell to 12-15 pictures a second, so at 8x the pictures stay off after the first failed try (one hitch at a fight's
  start, then an even 30). 4x: 3.79 ms a frame (3.70 on 2026-12-06). Note: that day this PC's only display was
  Hyprland's 60 Hz fallback, so window runs with VSync on cap at 60; measured with VSync off instead (4x, 7 a frame:
  123 a second, 92 to 239).
- **Alternatives to paraLLEl-GS, researched the same day** (four readers and a judge; the user: "explore alternatives that
  do not need rewriting everything and do not take weeks"): PCSX2's hardware renderer as a library (GPL-3.0+, compatible)
  needs 8 to 13 days to a first picture at 30 a second and 25 to 45 to parity, cannot make in-between pictures in a second
  instance (process-wide singletons), and computes BT2's post effects at the game's resolution by design (its GameDB entry);
  Play!'s Vulkan GS draws at 1x only; the others are OpenGL-only or less exact. Ranked first: keep paraLLEl-GS and stop it
  dropping samples (done), then per-sample reads of the blur passes' upsampling, then 32 samples as a checkerboard
  (x 4, y 8 on the 8 x 8 grid: about 4,096 columns, estimated 90 to 120 pictures a second, not measured), with FSR 1 in the
  window (Granite ships it, MIT) as the fallback. Not reachable on this card with this renderer: 175 a second at 8x.

## 2026-12-15: 8x at 60 pictures a second

The user, after FSR 1 and the effects: "keep optimizing until 8x reaches 60 fps with exceptional latency". Measured first
(headless, the CPU fight at 21:9 with the user's effects: no distance blur, glare or depth tint; 2,000 flips; `BT2_GPU_TIMESTAMPS`):
64 samples cost 18.3 to 18.7 ms of GPU a fight frame (shading 11.8, native passes 4.7: glow 2.0, ink-band 1.2). Sixty needs
two pictures in each 33 ms frame, so a picture had to cost under about 14 ms with the state copy beside it.

Done:
1. **32 samples, a checkerboard on the 8 x 8 grid** (`tools/graphics/gpu/parallel_gs_32_samples.patch`, step 5's idea in
   the form paraLLEl-GS already gives its other checkerboards: sampling rates x 2, y 3; sample i at y = bits 0, 2, 4 and
   x = 2 x (bits 1, 3) + bit 0). Every row and column of the grid holds samples, so the 5,120 x 3,584 scanout keeps 8x's
   detail: a position without a sample shows the two above and below it. 7.3 ms a frame (shading 4.6, native passes
   1.7) against 18.3. The renderer lacked the checkerboard's average sample offset (`utils.h`), which first drew the 2D
   art half a game pixel up and left. Pictures at flips 700 and 1,400 brought to 3,440 x 1,440 as the window does
   (Lanczos-2): mean difference from 64 samples 0.77 and 0.56 of 255 levels, 99th percentile 6 and 8, 0.04% and 0.2% of
   the pixels more than 16 apart (the finest foliage a little softer); `work/frames/x32/`.
2. **The native passes that place samples follow the grid** (`runtime/gs/gpu/native/shaders/sample_grid.h`, `gridSamples`
   in `native_pass.h`): glow, ink-band, ink-edges and its resolve, underwater; dof-weight and the others did not place
   samples. In the checkerboard a grid position without a sample reads the one above or below it. GPU unit test: the
   glow (flat and deep) and underwater passes at 32 samples against the renderer's own drawing.
3. **Settings:** "8x" is 32 samples, "8x, smoother edges" 64 (`super_sampling = 32 | 64`; the in-game menu's order 1, 2,
   4, 8, 16, 32, 64). At 8x one in-between picture a frame at most, as at 64.
4. **The governor watched the wrong heap:** it took the most used device-local heap, and at 8x the small heap the
   processor writes through (256 MB, about 142 MB in its budget; Granite then falls back to video memory, "Exhausted
   LinkedDeviceHostPreferDevice memory") turned the in-between pictures off three times with 6.6 of 16 GB in use. It
   now watches the largest device-local heap (`deviceLocalUse`).

Results, fullscreen at 21:9 on the user's 3,440 x 1,440, 175 Hz display (the settings: battles 120, so one in-between
picture a frame at 8x; frame limit 120; VSync off; Low input lag on): the whole scripted fight at 60, 2,353 in-between
pictures drawn and shown, none skipped or late, the game at 59.94 fields a second, presents every 16.7 ms (99th
percentile 23.7), at most 6.8 GB of video memory, the GPU 74% busy. Latency, the game's flip to the present (Linux has no
DXGI statistics, so the display's own delay is not in it): the flip's own picture +13.6 ms (90th percentile 16.2, 99th
18.3), the in-between picture before it -3.1 ms; at 30 with Low input lag the flip's own picture goes out at -9.5 ms. The
in-between picture is shown as soon as it is drawn: it needs the newer frame's commands, complete about 10 ms before that
frame's flip, and about 7 ms to draw. The flip's own picture follows a field later. Showing it sooner would need
extrapolation, as the Tenkaichi 3 port's interpolation also costs half a frame (+17 ms at 60).
Checked: 60 fps check mode exact at 32, 16 and 64 samples (flips 699/700 and 1,899/1,900, scanout at eight times); the
renderer's patch series applies cleanly (`fetch_parallel_gs.py --check`) and its shader headers match their sources.

## 2026-12-15 (night): toward 120 pictures a second at 8x

The user: "keep optimizing until it reaches 120 fps" (8x, the settings: battles 120, frame limit 120, VSync off; the
effects Distance blur, Glare and Depth tint off). 120 at 30 game frames a second is four pictures a frame: the main one and
three in-between, each about 7 ms of GPU at 32 samples, plus the window's 0.87 ms a picture, the scanout and the state
copies: about 35 ms of GPU work for each 33.4 ms frame. With the cap of one in-between picture lifted, the first run
reached 120 only for a few seconds and fell to 30 for 8 seconds at a time with "the video memory is nearly full".

Found and done:
1. **A frame's passes, one by one** (`BT2_PASS_LOG`, beside `BT2_GPU_PASS_TIMES`: each render pass with its buffer,
   blends, textures and the native pass that took it). With the user's effects, about 7.1 ms of GPU a picture at 32
   samples; among them the depth of field's two blends back (0.39 and 0.40 ms), drawn though their weights are 0.
2. **The native pass `distance-blur-off`** (`runtime/gs/gpu/native/blends_left_out.cpp`): with "Distance blur: Off" the
   blends back ((Cs - Cd) x A + Cd writing colour only) are left out where A, the frame's alpha or that of a copy made
   from it, is known to be 0: set by `dof-weight` at strength 0, followed through the frame's render passes
   (`followAlpha`), dropped by any other write of a buffer's alpha. GS memory equal with and without it after each of
   1,500 flips of the CPU fight at 1x and at 32 samples; a GPU unit test (the blend left out after the weights, drawn
   without them). 6.85 to 6.49 ms a frame on average at 32 samples. Tried and dropped: leaving out the byte of depth the
   game writes for the weights and the tint (0.48 ms): it changed the frame at 1x in 2 of those flips.
3. **The scanout four times down** (`tools/graphics/gpu/parallel_gs_wide_scanout.patch`): with 32 samples at eight times
   on a screen at most four times the game's height, the scanout is eight times across and four down, each pixel the one
   sample of its column in a pair of grid rows (5,120 x 1,792): half the scanout and of the window's Lanczos-2 reads.
   At 3,440 x 1,440 the pictures differ from eight times both ways by 0.4 to 0.6 of 255 levels on average; a GPU unit
   test checks each pixel against the eight-times picture's sample. `BT2_SCANOUT_SCALE=8x4` for runs without a window.
4. **The governor's video memory** (`tools/graphics/gpu/granite_recycled_memory.patch`, `deviceLocalUse`): Granite keeps
   freed memory blocks for a later allocation of the same size, and the governor counted them as in use: 14 GB sat unused
   while the fight stayed at 30. It now counts the memory in use (the heap's usage less those blocks).
5. **At 8x the second renderer stays on the compute queue** with several pictures a frame (`graphics_queue_for` in
   `probe/entry_probe.cpp`; below 8x it stays on the graphics queue, as tuned at 4x and 240): over the fight's first
   25 seconds 112 pictures a second against 96, the window's copies waiting 2.9 ms (median) behind other GPU work
   against 8.2.
6. **32 samples ("8x") take as many in-between pictures as the setting asks**; 64 ("8x, smoother edges") one at most.

Results, fullscreen on the user's display with their settings, the scripted CPU fight (2,400 flips, 80 seconds): the
game at 59.94 fields a second throughout; 120 pictures a second in the calmer stretches, 90 or 60 in the heavier ones
(the governor steps down and back up; never to 30), 80 a second on average over the whole fight and 96 to 107 over its
first 38 seconds in other runs. In the heavier stretches the memory in use rises by up to 8 GB within seconds: at four
pictures a frame the textures the renderer makes from the frame's own buffers for every picture (33 layers each, up to
725 images alive), which the governor then counts as "nearly full". Latency: at 120 the flip's own picture is shown
later than at 60 (median +40.8 ms after the flip, 90th percentile 56, against +13.6 at 60): three in-between pictures go
before it, and with the GPU at its limit the window's queue holds two or three pictures. At 60 (battles 60) nothing
changes from the evening's +13.6 ms.

Not reachable with this renderer on this card: an even 120 through a whole fight at 8x. What is left, ranked: the
textures made again for every in-between picture (keep the renderer's texture cache across `takeState` for pages that
did not change, and recycle textures of any size), the glare's reduction chain still drawn with "Glare: Off" (about 0.6
ms a picture: dead once its sum is left out, but its buffers are shared with the depth of field's and its last one is
read by the next frame's), the glow pass's registers (32 colours, 32 depths and 32 sums a pixel), the window's copy of
each picture before Lanczos-2.

Checked: 60 fps check mode exact at 32 samples with the scanout four times down and at 16 (flips 699/700 and
1,899/1,900); GPU unit tests; GS memory hashes as above; the patch series applies cleanly and its shader headers match.

## 2026-12-16: toward 240 pictures a second

The user: "keep going with that until it reaches 240 at least" (after 8x reached 120 in calm stretches). The user's
display refreshes at 175 Hz, so with VSync on it shows at most 150 a second in fights (four in-between pictures a
frame); 240 needs VSync off. At 30 game frames a second 240 is eight pictures a frame, about 4.2 ms each for everything.

Found and done:
1. **Texture images recycled at any size** (`tools/graphics/gpu/parallel_gs_texture_recycling.patch`): paraLLEl-GS put
   only power-of-two textures back in its image slab and dropped super-sampled textures of a long-term kind to Granite.
   Logged over 1,000 flips of the fight at 8x: about 400 textures a frame, of which the frame buffers sampled as
   textures (512 x 448 x 33 layers, 30 MB each, about 2 a picture) and the small effect textures (64 x 64 and
   128 x 128 x 33) were made again every time, about 77 GB of new images in all. With them recycled the video memory in
   use stays at 26 to 31% of the budget through the fight (it rose to 75% in the heavy stretch).
2. **The governor counts the pictures that reach the screen** (`sixty_fps::missed` in `probe/entry_probe.cpp`,
   `InBetweenFrames::due`): a GPU without room leaves in-between pictures out instead of falling behind, so the frame
   rate sat at 60 with the setting at 120 while the governor saw the GPU on time. Over the last 32 flips, 8 pictures
   that did not reach the window (due less shown, less those the window left out or replaced) lower the rate a step;
   two or fewer allow a step up. Before, the memory rule had stepped down by chance in those stretches.
3. **The native pass `ink-darken`** (`runtime/gs/gpu/native/ink_darken.cpp`): the outline's darkening (32 flat sprites,
   Cd - Cs x Ad), blended per sample as the renderer blends it, resolved in the renderer's order from a stack (an array
   of a pixel's 32 sums costs registers). 0.415 to 0.06 ms a picture at 8x; GS memory equal after each of 1,500 flips at
   1x and 32 samples; a GPU unit test at 1x, 16 and 32 samples.
4. **The native pass `far-ids-off`** (`blends_left_out.cpp`): the ids the game writes into the depth buffer's top byte at
   the far plane (0.68 ms a picture at 8x) are read only by the distance blur's weights and the tint by depth before the
   outline's ids overwrite that byte; with both off the pass is left out. GS memory equal at 32 samples (1,500 flips)
   and at 1x but flips 451 and 452, where the renderer, drawing it, split the tint's render pass so that `depth-tint-off`
   missed it and the tint was drawn although off. A native pass drawing it per sample was tried first: equal while
   nothing read the byte, not with the tint drawn (the cause not found), so it was dropped.
5. **`ink-band` and `ink-edges` without arrays of every sample**: a pixel without an edge nearby only clears its alpha
   (most of the frame); the others resolve from the stack. `ink-band` 0.475 to 0.234 ms, `ink-edges` 0.29 to 0.256;
   GS memory unchanged (1,500 flips at 32). The same stack in `glow` changed nothing measurable (0.62 ms): its cost is
   its per-sample coverage and blending over many layers.

GPU time of a fight frame at 32 samples (headless, 1,500 flips, the user's effects): 6.48 ms to 5.93.

Results, fullscreen on the user's display, the scripted CPU fight (1,150 flips), VSync off:
- 8x at 120: 109 pictures a second on average (84 and 95 in the runs before these changes), 120 held from the fight's
  start to its heavy stretch near flip 920, 90 there.
- 8x at 240 (frame limit 240): 117 a second on average; the governor settles at 120, 150 in light stretches.
- 4x at 240: 152 a second on average, 150 held, 180 in light stretches.

Why 240 is not reached: at 8x an in-between picture costs about 5.9 ms of the renderer's GPU time plus 0.48 ms for the
state it takes (`takeState`, 136 MB) and 0.43 ms for the window: eight a frame are about 54 ms of GPU work for a 33.4 ms
frame. At 4x (3.3 + 0.26 + 0.15 ms) eight would fit on paper (about 30 ms), but the GPU shows about 80% busy at 150 a
second: much of its time is many small dispatches and barriers (about 30 palette updates, 60 texture uploads and 25
copies a picture). And the second renderer's GS thread spends about 3.8 ms of processor time a picture (16 ms a frame
at 150): at 240 it would need about 27 ms of every 33.4. What 240 needs, beyond this pass: the second renderer's work
split over two GS threads (two second renderers taking turns, or the GS thread's work per picture cut), the small
dispatches batched, and with 8x a renderer that shades a sample for much less. Next, ranked: the glow pass's coverage and
blending (the heavy stretches), dead render passes left out on the second renderer only (the glare's reduction chain
and the depth of field's copies are drawn for every picture though nothing on screen reads them: about 0.4 ms a picture),
the state taken for the pictures after the first only where the picture before wrote.

Then (the user: "continue"), the same day, the processor's share and the GPU's:
1. **A sampling profiler on Linux** (`host/sample_profiler.h`: a timer on the thread's processor time signals it and it
   notes its own stack; `BT2_SAMPLE_GS_THREADS`, `BT2_SAMPLE_PROFILE`; `profile_report.py` reads the program's symbols and
   with `--inclusive` the stacks). Headless at 1x and 240: the second renderer's GS thread spends about half its time in
   paraLLEl-GS's per-primitive front end (`packed_STQRGBAXYZ`, `drawing_kick_append`), a quarter in its flushes, and
   10.9% asking each draw's native kind, which read the effect settings for every pass at every draw. The passes that run
   are now taken once a frame (`NativePasses::newFrame`). The in-between thread: VU1 (the hand-written microprograms)
   and the lists' blend; the GS data is appended to the GS thread's chunks without zero-filling first.
2. **Tried and dropped: the in-between thread and the second renderer's GS thread overlapping.** The state taken, the
   scanout, the GPU point and the handing over were queued on the GS thread, so the in-between thread ran the next
   picture's VIF1/VU1 meanwhile (one ahead at most). A/B with the same build, fullscreen at 240 (`BT2_IN_BETWEEN_SERIAL`
   during the test): 8x 104 against 105 pictures a second (the GPU the bound), 1x 138 against 152 and 160 (twice each):
   the GS thread fell two pictures behind, both threads given way to the game's.
3. **Where the time goes per picture** (`BT2_IN_BETWEEN_TIMES`, a line per picture after the first): at 8x and 120 both
   of a frame's pictures are drawn by 10 ms after its flip and the frame then has no room for another before the next
   frame's own (t = 1); at 1x and 4x each picture waits 2 to 5 ms for the GPU to pass the picture before the last. GPU
   time per in-between picture: at 1x (headless) 1.94 ms (shading 0.84, palettes 0.49 in about 37 small updates, VRAM
   copies 0.27, uploads 0.14); at 8x (fullscreen, timestamps on) 7.8 ms: shading 3.9, native passes 1.4 (the glow 0.85 a
   run), palettes 1.3 (their timestamps take in the passes before them draining), uploads 0.54, copies 0.38, plus 0.52
   for the state taken and 0.75 for the window's picture (Lanczos on the axis made smaller, FSR on the other).
4. **The governor lowers by what is missing**: above 4 pictures a frame, missing pictures lower the count by as many a
   frame as were missing (a step at least, to 4 at most); at 4 or fewer a step at a time (a GPU with more queued than it
   holds shows fewer than it has room for once caught up: 8x went from 210 to 90 where 120 held). Before, any lowering
   from above 4 went to 4 (150). At 1x the fight held 210 for 7 s (172 a second on average against 164).

Measured after a reboot of the PC, the same day (the CPU fight, fullscreen, 240, VSync off): the committed code and this
pass's alike, 4x 126 pictures a second (both), 8x 105; before the reboot the committed code gave 152 at 4x and 117 at
8x, so the machine's state changed (not found: the GPU's settings in LACT are the same). Headless runs at 32 samples and
240 (no window, the game not paced) filled the device's memory (51 GB tracked) until the run was killed, the committed
code as well; measuring runs now go with a guard that stops the probe above 13.5 GB, and fullscreen peaks at 7.3 GB.
**Open:** why the headless run's memory grows.

So 240 is not reached on this card: at 8x a picture would have to cost about 3.4 ms of GPU (now 6.8 to 7.8 with the
state and the window), at 4x and 1x the GPU's fixed work per picture (small palette, copy and upload dispatches, the
window's picture, the state taken) and its waits are the bound, not the processor. What is left: those fixed costs (the
state taken only where the last picture wrote, the window's picture in fewer passes, the palette updates batched: about
1 ms of 6.8 at 8x together), the glow's coverage, or in-between pictures drawn at fewer samples than the main ones (a
change of picture quality, the user's to decide).

## 2026-12-16: in-between pictures with fewer samples than the main ones (a trial)

The user, asked whether to try it: "yes, try it". The in-between pictures drawn with 16 samples beside the main ones'
32 ("8x"), so each costs about half the GPU time:
- **The state taken across sample counts** (`GpuGsBackend::takeState`, `runtime/gs/gpu/sample_planes.h`): the 4 x 4
  grid's places are the 8 x 8 grid's even places, all on the 32 samples' checkerboard; the second renderer takes the
  single-rate and reference slices as they are and, for each of its samples, the main state's at the same place (18 of
  34 slices, about half the copy). GPU unit test: slanted triangles drawn with 32 samples and taken equal the same
  triangles drawn with 16 on the state from before them, sample for sample (the scanout four times both ways).
- **`BT2_IN_BETWEEN_SAMPLES=16`** turns it on for the trial (checks and replays keep the main ones' samples).

Measured fullscreen on the user's display (the CPU fight, VSync off, after the PC's restart; same conditions as the 105
and 126 above):
- Setting 240: 139 pictures a second on average (105 with the in-between pictures at 32): 150 from the fight's start to
  its heavy stretch near flip 730, 120 there.
- Setting 120: 120 held through the whole fight, the governor never lowering it (115 a second on average over the run's
  seconds, its first and last partial).

The picture: the 4 x scanout of 16 samples is one sample per pixel (2,560 x 1,792), which the window enlarges across to
3,440 (FSR 1, or Lanczos-2) and so does not smooth: the ink outline's near-vertical edges show steps of a quarter of a
game pixel; 8x's scanout (5,120 x 1,792) is made smaller both ways. Stage textures look alike. Frames for the user in
`work/frames/fewer/` (the in-between picture of the frames started at flips 500, 700 and 900 at 32 and at 16, fitted to
3,440 x 1,440 as the window does, and crops side by side).

**The setting** (the user, after the frames and the numbers: "yes, add it"): "Lighter in-between pictures" in Video, off by
default, offered above 4x with a battle frame rate above 30 (`Settings::lighter_in_between`, the game's
`BT2_IN_BETWEEN_SAMPLES=16`); switched in the in-game menu the second renderer is made again with its samples. Checked
fullscreen: on at the start, off at flip 700 and on at 900, the log saying 16, 32 and 16 samples, the rate 150 and 120,
then 90, then 120 to 150. Menu and settings tests.

## 2026-12-16: the issues fixed, resources used better

The user: "fix all the issues, keep optimizing, use the resources better, less memory, several cores".
1. **The headless memory growth, found and fixed** (`tools/graphics/gpu/parallel_gs_texture_recycling.patch`): paraLLEl-GS
   sends the images of a render pass's textures back to its slab only at the end of `flush_rendering`; a render pass the
   project's hook takes (`native_render_pass`: drawn natively, or left out while the second renderer follows a frame
   without drawing it, `skipDrawing`) never got there, so its recycled images waited in a list for the next drawn pass,
   and a renderer that drew nothing for a while (the governor skipping pictures, frames only followed) kept them all and
   made every texture again: per flip about 400 MB of new textures on the second renderer, 12 GB in 31 flips of a
   headless fight at 8x (found by counting paraLLEl-GS's image creations per kind and renderer). Such a pass now sends
   them back too (`GSRenderer::recycle_pending_images`). Headless at 8x the runs end at 4.8 to 6 GB (were killed above
   14). In play it also took allocation churn off the GPU: 8x with lighter in-between pictures at 240 went from 127 to
   139 pictures a second to 151 to 153 (three runs), 150 held through the whole fight with 180 in light stretches.
2. **The second renderer on the compute queue at 4x as well** (`graphics_queue_for`): at 4x and 240, 159 a second against
   137 on the graphics queue, the gaps between pictures 6.7 ms at the 90th percentile against 8.4; at 1x the graphics
   queue still does better (173 against 165), so it stays there below 4x.
3. **Less memory for lighter in-between pictures**: the second renderer's GS memory is made for its own samples when they
   are fewer than the primary's (takeState moves only those slices): 128 MB less beside a primary made for 32, 384 MB
   beside 64. Peak use at 8x with lighter in-between pictures: 5.65 GB of 16 (5.9 before).
4. **The GS threads' pauses measured** (`GsRenderThread::Totals::paused`, in the end-of-run line): the second renderer's
   GS thread stands still about 1.2 ms a frame for the device's frame changes at 8x and 240, not a bound.
5. **The 4x in-between pictures' steps: not fixable with 16 samples.** Tried on the saved frames: bilinear across, pairs of
   sample columns or 2 x 2 averaged before FSR: steps remain or the picture blurs. 16 samples are 2,560 across for a
   3,440-wide screen (a sample 1.34 pixels wide); 8 across and 2 down would smooth near-vertical edges and step the
   near-horizontal ones. Left as it is: the setting says its edges are less smooth.
6. **The slowdown after the PC's restart:** the GPU runs at 2.4 to 3.2 GHz through a fight at 8x (151 W on average under
   LACT's 275 W cap, 71 to 76% busy): not throttled. The same code measured after the fixes is above the pre-restart
   numbers at 4x (159 against 152); full 8x at 240 gives 107 (117 then).
7. **Several cores:** the measurements show the GPU and the pictures' order on it as the bound, not the processor (the
   overlap of the in-between thread and its GS thread was tried and dropped the same day); no change.

Measured fullscreen at 3,440 x 1,440, VSync off (the scripted CPU fight), after the fixes: 8x with lighter in-between
pictures at 240: 151 to 153; at 120: 120 through the fight; 4x at 240: 159; full 8x at 240: 107; 1x at 240: 173.

## 2026-12-16: less video memory

The user: "it should not use so much video memory, it is a very old game". Measured with `BT2_MEMORY_REPORT=<flips>` (the
largest device-local heap: the device's use, Granite's, its kept freed blocks; each renderer's GS memory, kept states and
recycled images) and, during the pass only, Granite's live allocations counted by size: at 8x with lighter in-between
pictures Granite held 3.07 GB, of which GS memory 272 + 144 MB, kept states 411, the two pools of recycled images 278 + 164,
freed blocks kept 192 to 576, and 27 of Granite's 64 MiB arenas (sub-allocated textures, scanouts, scratch buffers, the
window's images). Done:
1. **Kept states as the second renderer holds GS memory** (`GpuGsBackend::keepState(slot, taker_samples)`): with lighter
   in-between pictures the main renderer keeps the single-rate and reference slices and, for each of the second
   renderer's samples, its own at the same place, so a slot is 72 MB instead of 136 (and takeState is a plain copy);
   every slot is sized for what is taken (at 1x 4 MB, where it was half of GS memory made for 16 samples, 72).
2. **The second renderer's GS memory for its own samples** (`initShared`): its samples never change, so at 1x 24 MB instead
   of 144, at 16 beside a primary made for 32 144 instead of 272.
3. **Granite keeps at most 128 MiB of freed blocks per heap** (`granite_recycled_memory.patch`): it kept them until an
   allocation would exceed the budget, up to 600 MB in a fight at 8x.
4. **In-between pictures held only for delayed fights** (`InBetweenFrames::hold_pictures`): four scanouts (up to 35 MB
   each at 8x) were kept for a way of showing them that is off by default.
Tried and left: fewer frame contexts (3 at 8x, 4 below; the same memory, 8x slower with 2) and smaller pools of recycled
images (more memory, as textures were made again, and slower at 64 MB).

Granite's video memory, fullscreen fights at 3,440 x 1,440 and the setting 240 (before, after; pictures a second unchanged):
8x with lighter in-between pictures 3.07 to 2.62 GB (151 a second), 4x about 2.6 to 2.11 GB (159), 1x with in-between
pictures 1.44 to 1.04 GB (184), full 8x 3.14 GB (108), 1x without in-between pictures 720 MB. What remains at 8x is mostly
the super-samples themselves: GS memory with 32 samples per pixel is 34 copies of the PS2's 4 MB (and a shadow of it),
textures read from the frame are 33 layers (30 MB each), and the scanout and the window's pictures are 5,120 x 1,792 and
3,440 x 1,440.


## 2026-12-16 (evening): less video memory, part two

At the user's word ("Adelante") on the two further cuts offered above. Measured as before with `BT2_MEMORY_REPORT`, and
during the pass only with a diagnostic (removed) that counted Granite's live images and buffers by where they were made,
the memory waiting for its frame context to end, and how full Granite's 64 MiB arenas were. At 8x with lighter in-between
pictures Granite held 2.56 GB, of which 1.92 GB in live objects, 100 to 240 MB waiting to be freed and 400 MB free inside
arenas kept by the objects left in them; besides, 1.7 GB of buffers in the host's memory. Done
(`tools/graphics/gpu/parallel_gs_less_memory.patch` and the presenter):
1. **The host's copy of GS memory at its 4 MB**: paraLLEl-GS made it after the size of the GPU's, with its super-samples
   and shadow (272 + 144 MB of the host's memory at 8x), though every copy and host access lies in the first 4 MB.
2. **Scratch buffers of 8 MiB, not 32**: each renderer holds one of each kind (five, three also with a host copy) however
   little a frame uses: about 240 MB of the card's memory and 144 of the host's at 8x. A larger request still gets a
   buffer of its size.
3. **The window's scalers sample the picture where it is** (`present_scale.h`, `toSampled`): the picture and FSR's
   reduced one went into copies first (35, 17 and 15 MB at 8x with lighter in-between pictures, and a copy pass per
   picture).
4. **The main renderer's GS memory for the starting resolution** (`GpuGsBackend::init`), made larger when the resolution
   is raised while playing (`GSRenderer::grow_vram`, from `set_super_sampling_rate`: the single-rate pixels copied, the
   samples start again from them as after any change of samples): at 1x 24 MB instead of 144, at 2x 48. 8x chosen while
   playing now applies at once (it waited for the next start).
Tried and left: scratch buffers reused once the GPU passed them (a pool per kind, sizes in powers of two): more memory
(the spares and the rounding) and no faster; every allocation above 8 MiB in memory of its own: 250 MB less but 13% fewer
pictures, as Granite frees such memory instead of keeping it for the next (each was a new allocation); the scanout's images
in memory of their own, kept by size for the next: as fast, but the arenas stayed as empty (the scanouts were not what
left them part-used: the scratch buffers of 8 to 64 MB made about a thousand times a second and the textures are) and the
kept blocks cost more than they saved.

Granite's heap in use, fullscreen fights at 3,440 x 1,440 and the setting 240, the same flips (before, after; pictures a
second unchanged, a 1x run of the previous build under the same conditions gave the same): 8x with lighter in-between
pictures 2.63 to 2.2 GB, full 8x 3.13 to 2.82 GB, 4x 2.13 to 1.88 GB, 1x with in-between pictures 1.08 to 0.69 GB, 1x
without them 791 to 519 MB; about 560 MB less of the host's memory at 8x. Checked: the GPU tests (a new one: GS memory
made at 1x grows to 16 samples with its pixels kept and draws the picture of a renderer started with them), the 60 fps
check mode exact at 32 samples and 1x, and a fight started at 1x and raised to 8x at flip 300 shows at flip 600 the picture
of one started at 8x, byte for byte. What remains at 8x: the super-samples themselves (GS memory, kept states, textures of
33 layers), and 250 to 400 MB free inside Granite's arenas.
