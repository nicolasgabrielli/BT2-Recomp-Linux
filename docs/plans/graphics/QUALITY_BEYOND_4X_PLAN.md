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
   **2026-12-15:** "8x" became 32 samples, a checkerboard on the same 8 x 8 grid (`parallel_gs_32_samples.patch`; every
   row and column keeps samples): 7.3 against 18.3 ms a fight frame and fights at 60; 64 samples are "8x, smoother edges"
   ([smooth motion plan](SMOOTH_EVERYWHERE_PLAN.md), 2026-12-15).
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
   **The combo counter and the damage (the user, 2026-12-05: "the hits and hit counters and damage look stretched too"):**
   drawn before 0x111138, by 0x111D00 and 0x111FE8 (their DIRECT blocks went on the plain route: a route log of the frame
   showed them; a call trace of the quad packet builder 0x113430 named its callers 0x111FAC and 0x1122A0 ahead of the
   HUD's four parts), now wrapped as HUD drawers too. Checked: "8 HITS!", the fist and "1990" at 21:9 with the 4:3
   picture's proportions and place against the left edge; story episode 0's map identical with and without, its fight's
   counter narrowed.
6. **A hardware-rasterised GS renderer with any resolution and a scale per axis** (as PCSX2's): the largest path, only if
   1 and 2 fall short. The native fight passes are a start. **Decided by the user on 2026-12-06:** built beside
   paraLLEl-GS as the [native renderer plan](NATIVE_RENDERER_PLAN.md).
7. **The effects as settings, a fine outline, the menu over the running game — built 2026-12-05** (the user, with a
   picture of the beam struggle: "fix the characters' outline, and the effects too; I would like to turn some
   post-processing effects off as the Tenkaichi 3 port does; a menu like Tenkaichi 3's, inside the game, with the game
   seen behind it"; the outline's fault, asked: "stepped").
   - **Why the outline stepped.** After its edge buffer the game clears the frame's alpha and copies the edge buffer into
     it three times, 2, 0 and 1 game pixels down (alpha 0x30, 0x30, 0x80 where an edge is, by an alpha test), then darkens
     the frame by that alpha (0x50 x alpha / 128 from each colour): a soft band three game pixels tall. The HD outline
     (`ink-edges`) extended each edge sample down to its game pixel's edge so those whole-pixel copies would join: the
     band's lower side followed the game's pixels, a step every game pixel on slanted edges (decoded from a fight's GS
     dump, flip 1,799).
   - **Outline "Fine" (the default):** `ink-edges` compares the ids half a game pixel apart (a sample at least) and does
     not extend them; the native pass `ink-band` takes the clear and the copies' render pass and writes the alpha per
     sample from that thin edge buffer, 0xFF (twice the game's strongest darkening) where the edges are, weighted 1 2 1 /
     2 4 2 / 1 2 1 over the samples around, so the line's sides are smoothed (`runtime/gs/gpu/native/ink_band.cpp`,
     `shaders/ink_band.comp`). The setting "Outline": Fine, Thick (the band of item 3), As the game, Original (the game's
     own, in game pixels), Off (`ink-band` does only the clear). Pictures at 4x, flip 1,500 of the CPU fight, beside the
     others: `work/frames/outline-fine/` (0x80 read as too faint, 0xFF as a clean dark line).
   - **The effects (the Tenkaichi 3 port's Effects tab):** "Distance blur" Original / Light / Off (the `dof-weight` pass
     at 100, 25, 0%; older files' "Light depth of field" read as Light); "Glare" (the glare is a reduced copy of the
     frame, blurred through 64 x 64 and 128 x 128 buffers, added over the whole frame by sprites enlarging it,
     (Cs - 0) x FIX + Cd, FIX 0x80: the pass `glare-off` takes that render pass and records nothing, so the renderer
     skips it); "Depth tint" (a haze added by distance from the depth buffer's top byte through a palette, (Cs - 0) x As
     + Cd, about 6 levels on average: `depth-tint-off` skips it). All four apply at once: the renderers read them
     (`gs/gpu/native/effect_settings.h`) at each render pass, and each pass runs while its setting wants it.
   - **The menu over the running game** (`host/live_overlay.h`): the in-game menu opens as before (Escape, the PS
     button, Start + Select) but the game goes on behind it without the player's input; the menu is drawn twice by the
     processor, over black and over white, which gives its alpha (its translucent card, antialiased type), and the
     window's presenter lays it over every picture (`gs/gpu/present_panel.*`, `shaders/present_panel.comp`), the game
     darkened by 45% under it. So a change of an effect, the resolution or the shape shows behind it at once. A fight
     goes on too: the game's own pause (Start) stops it first, as the menu's first line says. Without the GPU presenter
     and online the menu still stops the game. Checked: the pause test with keys (`BT2_PAUSE_TEST`, TOOLS.md) over the
     running opening, the Effects tab (`work/frames/live-menu/`).
   - **Checked:** GPU tests (`glare-off`: the frame without the sum; `ink-band`: Off only clears, Fine full inside an edge,
     none away, between at its sides at 16 samples), menu tests, the CPU fight with every choice (native pass counts in
     the log), 60 fps check mode pixel-exact at flips 1,500 and 1,800 with every new pass on in both renderers.
   - **The light blocks along the outline — fixed 2026-12-05 (the user: "continue").** With every effect and native pass
     off, the fighters' outline against the ground still showed light blocks a game pixel wide. Found with `BT2_GS_PEEK`
     on flip 1,500 of the CPU fight: the dust drawn after the fighters (large textured quads, depth test greater or equal)
     met the fighter in game-pixel steps, and the depth buffer had lost its samples between transfers 7,783 and 7,786.
     There the game copies the frame's alpha (the material ids) into the depth buffer's top byte, drawing into the depth
     buffer's memory as a PSMCT32 frame that writes only alpha. paraLLEl-GS drew it per sample but took the target's words
     as a colour: a 24-bit depth buffer's words are marked as having samples for their low 24 bits only
     (reference 0x00FFFFFF), so each came in as its one resolved value: the ids kept their samples, the depth lost them.
     The native pass `alpha-to-depth` copies each sample's alpha and keeps each sample's depth
     (`runtime/gs/gpu/native/alpha_to_depth.cpp`, `shaders/alpha_to_depth.comp`), always on. Two tries on the way, both
     with ids per pixel (written only to the resolved word, then to every sample): the outline then came out doubled and
     stepped, as the edge passes find the outline from the ids per sample. Checked: the silhouette against the dust clean
     at 4x (`work/frames/outline-fine/bloques-antes-despues.png`), the outlines as before, 60 fps check mode exact at
     flips 1,500 and 1,800, the GPU test (`alpha-to-depth` at 1x: the same GS memory as the renderer's drawing).
