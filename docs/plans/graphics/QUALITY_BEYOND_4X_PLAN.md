# Picture quality beyond 4x, outlines, 2D and the HUD

The user's requests of 2026-12-05, after playing the Linux build at 3440 x 1440 (175 Hz): rendering "like the
Tenkaichi 3 port", more resolution, outlines without faults, less pixelation, the HUD in proportion, less input lag,
"the highest quality possible, a great experience". This plan says what was done, what was measured and tried, and the
order of the larger work left. Related: [image quality](IMAGE_QUALITY_PLAN.md), [hybrid rendering](HYBRID_RENDERING_PLAN.md),
[native fight rendering](NATIVE_FIGHT_RENDERING_PLAN.md), [Linux release](../launcher/LINUX_RELEASE_PLAN.md) (2b, 2c).

## Why not Tenkaichi3Decomp's renderer

Tenkaichi3Decomp draws its game from decompiled source with a renderer of its own (Vulkan, OpenGL 3.3), so it can choose
any resolution (1x to 8x) and redraw effects itself. This port runs BT2's recompiled code and draws the GS commands the
game sends, with paraLLEl-GS (super-sampling, exact to the console). Decompiling BT2 or taking Tenkaichi3Decomp's code
is outside this project's rules (AGENTS.md). What can be taken is the result for the player: the paths below.

## Done on 2026-12-05

- Fights at 120 and 240, live picture settings, the aspect ratio "Screen", menus at 4:3, saves in one place on Linux,
  the settings as tabs (Video, Effects, Audio, Controls, UI, Misc): the release plan's 2b to 2d.
- "HUD in proportion" made a beta, off by default: the draws alone cannot tell the HUD from story text and map labels.

## Measured and tried

- **Resolution.** paraLLEl-GS's limit is 16 samples per pixel (`get_max_supported_super_sampling`); 4x (2560 x 1792)
  is the 16-sample scanout. On a 1440-line screen 4x already has more lines than the screen. At Screen 43:18 the 512-wide
  frame is shown 3440 wide: 2048 columns of samples stretched 1.68 times, while the lines are reduced (1792 to 1440).
  The wide shapes lack horizontal resolution, not vertical.
- **Outlines.** At 4x the fighters' ink outline is drawn per sample by the native pass `ink-edges`; without it the game's
  own outline is in 1x steps (dotted along every slant). With it most edges are smooth, but some stay dashed (Goku's
  shoulder at flip 480 of the scripted fight; `work/frames/outlines/zoom-cmp.png` on the developer's PC). The same at 4:3
  and 21:9: not the aspect ratio.
- **Pixelation.** Forcing bilinear magnification on textures the game uploaded (a paraLLEl-GS patch, tried and removed):
  the menus' font did not change (the game filters it already: it is low resolution), and the fighters' cel shading broke
  (the light ramp is read with point sampling on purpose: dark bands over hair and face). The 2D looks blocky because its
  textures are small; an HD pack (Sal9im's, supported) or an upscaler for 2D textures is the remedy.
- **Input lag.** Flip to present of the flip's own picture: 30 with Low input lag -24.5 ms (shown before its flip), 60
  and 120 +2.4 ms. Pictures between frames need the next frame, so they add about 27 ms (Tenkaichi3Decomp's README: 17
  to 29 ms). The setting's note says so; 30 with Low input lag is the quickest.

## The work left, in order

1. **More horizontal resolution for wide shapes: jittered replays** (8x, item 2, gives it on AMD cards; this stays the
   path for cards without subgroups of 64 lanes). The second renderer already replays a fight frame
   from the main renderer's state (`InBetweenFrames::drawAt`). Replaying the frame at t = 1 with XYOFFSET moved by half a
   4x sample (2 units of 1/16 pixel) and putting the two scanouts' columns side by side gives 4096 columns: 8x
   horizontally, matched to 43:18. Steps: the jittered replay and its scanout; the combined image in the presenter;
   the full-frame passes (blur, depth of field) checked for the half-sample shift; cost measured (one more replay a
   frame: about 4.5 ms of processor and its GPU time on the developer's PC); with 120/240 only the flip's own pictures.
   Check: 60 fps check mode's comparison generalised (the jittered replay against a reference made of the main
   renderer's samples where they coincide).
2. **paraLLEl-GS beyond 16 samples — 8x built 2026-12-05** (the user: "fix the renderer so all this is possible").
   8 x 4 does not fit (the sample grid is taken from the vertical count, `SAMPLING_RATE_DIM_LOG2 = NUM_SAMPLES_Y_LOG2`);
   8 x 8 (64 samples, "8x", 5120 x 3584) does: the ubershader lays 64 lanes out as one pixel's 8 x 8 samples and the
   raster's 1/8 pixel steps hold the grid. The first try (the C++ side only) drew the stage dark: the ubershader's
   reductions over a pixel's samples stopped at 16 lanes (the ballot of samples that differ, the colour average divided
   by 64 over 16 samples, the depth minimum). `tools/graphics/gpu/parallel_gs_64_samples.patch` widens them and the
   phase table (8-bit sample IDs in four words), adds the scanout at eight times (one sample per pixel) and four (2 x 2
   samples averaged), and makes GS memory for 64 only when the game starts at 8x (about 530 MB against 144; chosen while
   playing, 8x waits for the next start). The ubershader's variant without feedback is rebuilt from the patched source
   (`tools/graphics/gpu/build_parallel_gs_shaders.py`, which also reproduces the earlier replacement headers exactly);
   the native passes (outline, glow, depth of field, under water) take the 8 x 8 grid; "fighters" (off by default) leaves
   64 samples to the renderer. Needs subgroups of 64 lanes (AMD; other cards draw 16, said in the log). The window picks
   eight times when the picture is shown wider than 2,560 or taller than 1,792 (an ultrawide or 4K screen), and the
   presenter's Lanczos filter is stretched over each screen pixel's share when the picture is made smaller (the 8x
   picture on a 1440-line screen; a bilinear blit skipped lines).
   Checked (2026-12-05, RX 9070 XT): at 16 samples the rebuilt ubershader and the changed passes give the same pictures
   byte for byte; the scripted fight at 64 within 43.9 dB of 16 (the edges' extra samples); 60 fps check mode at 64
   exact at flips 700 and 800; Namek under water and the story's opening alike at 4x and 8x; the GPU tests run the glow
   and underwater passes at 64 and change between 8x and 4x. Cost: the main renderer's shading 3.4 ms a frame at 16,
   15.9 at 64 (mean of flips 400 to 900, the 95th percentile 18.4); an in-between picture 8.7 ms at 16, 39.3 at 64: 8x is
   for fights at 30 (at 60 and more most pictures between frames are left out). Waiting for the user's look in play.
3. **The outline's dashed pieces — done 2026-12-05:** the game finds edges only between neighbours across (its "half a
   pixel up" draw reads the same texel); the pass now also compares up and down above 1x ("HD outline: Continuous",
   the default; [hybrid rendering plan](HYBRID_RENDERING_PLAN.md), step 2). Goku's shoulder and hair at flip 480:
   unbroken lines where there were dashes.
4. **2D textures upscaled — built 2026-12-05, on the GPU** (setting "Smooth 2D art", on by default). The design read
   first (the texture replacement hook, texels on the processor, a BC7 or BC3 encoder, the loader thread) was set aside
   for a simpler one inside the renderer: `tools/graphics/gpu/parallel_gs_texture_upscale.patch` asks the port, when a
   draw caches a texture from VRAM with super-sampling (no replacement, not read from what is being rendered, cached
   long-term), for a scale; an upscaled texture is decoded whole, made larger right after the uploads into an image of
   its own, cached apart from the same texture not upscaled, and drawn as a replacement is (the whole texture at its own
   size; a 2D primitive's samples take their own coordinates, so the detail shows). Nothing waits for the processor,
   nothing pops in, and both renderers upscale alike. The port's rule (`runtime/gs/gpu/texture_upscale.cpp`): palette
   textures (PSMT8, PSMT4: the game's uploaded art; never T8H ids or rendered buffers) drawn by sprites or UV triangles
   without a depth test (the HUD is UV triangle strips with T8 textures and no depth test; the story's text sprites of a
   512 x 128 T4 font; 3D draws are STQ with a depth test), not drawn to since their upload: four times up to 256 x 256,
   twice up to 512 x 512. The scale (`shaders/texture_upscale.comp`, twice in two steps for four times): a texel's corner
   takes half the nearer side colour where xBR's rule finds a diagonal edge past it, premultiplied by alpha; straight
   edges and flat areas stay. Checked: the fight's HUD (gauge frames, the stock number, the portrait without steps), the
   Dueling menu's portrait and title, the story's dragon balls; the text changes little (its font is nearly all straight
   strokes); 60 fps check mode exact at flips 1700 and 1800 with the HUD; GPU time per frame 5.00 against 4.99 ms over
   1,900 flips of the scripted fight; the GPU test draws a stepped diagonal as 2D (grey along it, flat areas exact) and
   with a depth test (the original). Atlas pieces are clamped to their own texels by the replacement path, but the scale
   reads across their edges: a fringe a quarter texel wide could show where pieces touch (none seen). Waiting for the
   user's look in play.
5. **The HUD in proportion, done soundly — built 2026-12-05.** The fight HUD's packets are found by the code that
   writes them instead of guessed from the draws (`runtime/ee/hud_packets.*`): the game builds a frame's DIRECT packets
   one after another from a pointer at gp - 0x3F44 (0x28B1A8 opens a packet, 0x28B1C0 closes it), and the whole HUD is
   drawn by 0x111138 in four parts (0x110D20: combo counter, damage, attack names, "Lock on!"; 0x111008: gauges,
   portraits, ki, stock, timer; 0x11A5F8: the beam struggle's button prompts; 0x117488: radars). Found with a word watch on a gauge's packet (its writer
   0x113430), call traces of its callers, and the new `BT2_DIRECT_SOURCES` with `gif_dump_draws.py --sources` (each DIRECT
   draw's EE address and DMA tag: the combo counter's packets are built once at loading and referred to by tags the HUD
   writes). The four parts are wrapped (their code checked by hash); the packets and tags written while one runs are the
   HUD's, and `frameVif1Start` sends those DIRECT blocks on `Route::hud`, which alone the HUD's layout narrows; the 60 fps
   renderer's replays carry the marks by word index. Checked at 43:18 and 21:9: the scripted fight's gauges, timer and
   radar round at the edges; story episode 0 (`0,0,marker:14`: the map, the pre-battle screen, loading, the fight with
   "Lock on!", "FIGHT!", "First Attack!", combo counters and "Kaikosen", "CLEAR!!") with every 2D element whole, the
   map and other screens identical with and without; the scripted beam struggle (TOOLS.md) at 43:18: the button prompt's
   burst round at its player's edge, the attacks' names, "First Attack!" and the damage at their sides; 60 fps check mode
   exact at flips 1700 and 1800; unit tests (`hud-packets`). "HUD in proportion" is a setting again, on by default (its
   earlier keys are ignored). Not yet looked at: super attacks' cut-ins, split-screen fights.
   **The attacks' names (the user, 2026-12-05, a picture of the beam struggle: "still stretched"):** drawn apart by
   0x109A20 (called from 0x111690 with the name's x) through the game's text drawer 0x2A0818, which story text goes
   through from other callers; found with `BT2_DIRECT_SOURCES` (its draws' sources were one transfer off: fixed, a draw
   is now named by its vertices' transfer) and a word watch. 0x109A20 is wrapped too; the HUD's draws need no depth-write
   mask any more (the names come with TEST 0); a GIF tag narrower than three quarters of the frame is anchored whole by
   its middle (a long name crossing the middle stays in one piece). Checked: the beam struggle's names in proportion at
   43:18, story episode 0's scenes before the fight identical with and without, unit tests.
6. **A hardware-rasterised GS renderer with any resolution and a scale per axis** (as PCSX2's): the largest path, only if
   1 and 2 fall short. The native fight passes are a start.
