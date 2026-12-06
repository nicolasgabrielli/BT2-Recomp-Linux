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
