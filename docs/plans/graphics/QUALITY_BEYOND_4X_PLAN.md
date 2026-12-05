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

1. **More horizontal resolution for wide shapes: jittered replays.** The second renderer already replays a fight frame
   from the main renderer's state (`InBetweenFrames::drawAt`). Replaying the frame at t = 1 with XYOFFSET moved by half a
   4x sample (2 units of 1/16 pixel) and putting the two scanouts' columns side by side gives 4096 columns: 8x
   horizontally, matched to 43:18. Steps: the jittered replay and its scanout; the combined image in the presenter;
   the full-frame passes (blur, depth of field) checked for the half-sample shift; cost measured (one more replay a
   frame: about 4.5 ms of processor and its GPU time on the developer's PC); with 120/240 only the flip's own pictures.
   Check: 60 fps check mode's comparison generalised (the jittered replay against a reference made of the main
   renderer's samples where they coincide).
2. **paraLLEl-GS beyond 16 samples** (32 as 8 x 4 for wide shapes, 64 as 8 x 8): GS memory slices (2 + samples), the
   sample layout in the shaders, the phase tables, the scanout's shift; its shaders are embedded SPIR-V
   (`slangmosh.hpp`), so their compiler must run on Linux first. Larger than 1, and in the renderer's core.
3. **The outline's dashed pieces:** find which edges the game's ink pass draws that `ink-edges` leaves at 1x (a
   `BT2_GIF_DUMP` of flip 480, the pass's draws against the frame), then extend the pass.
4. **2D textures upscaled on upload:** for sprite textures (fonts, the HUD, menus; not the cel ramps or anything read
   by 3D draws), an edge-directed 2x or 4x scale written for the port, through the texture replacement hook that HD packs
   use. Atlases need their edges kept.
5. **The HUD in proportion, done soundly:** find the game's HUD drawing functions (the gauges, portraits, timer,
   radar) and narrow only what they write (their packets' address ranges, or their screen X computation), instead of
   guessing from the draws (2c's rule moved story text and map labels).
6. **A hardware-rasterised GS renderer with any resolution and a scale per axis** (as PCSX2's): the largest path, only if
   1 and 2 fall short. The native fight passes are a start.
