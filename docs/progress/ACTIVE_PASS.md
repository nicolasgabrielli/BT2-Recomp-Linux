# Resume handoff

Updated: 2026-12-17. Finished work: [December history](2026-12.md).

## State

Open (2026-12-17, evening, the user: "Debe ser con menos input lag aun"): run-ahead built ([its plan](../plans/ee/RUN_AHEAD_PLAN.md)).
The game starts a follower (`probe/run_ahead.*`, `host/linux/follower_feed.h`), a second copy of the runtime program fed
each field's input, read-backs and card time on a socket; the follower forks at each fight frame's list a child that runs
two fields ahead and writes the list after the next into memory shared with the game (`probe/run_ahead_children.*`); the
game's second renderer draws it as a frame one further, its own picture too. The setting "Run-ahead" (Video, Linux, with
Low input lag; `BT2_RUN_AHEAD=1`). Measured at 8x and 120: first picture -27.5 to -33.5 ms from the list's sending (-11
with Lowest input lag), own -5.5 to -10.8 (1.4 to 6.4), 88 to 92 pictures a second; about 42% of a core. In step over the
gate's path and a played fight; every list handed over equaled the game's unless the input changed; own pictures equal the
main renderer's. The package built on `72177c5` (42 of 42 tests, battle run `aeff76be1011da3b`, the signature valid) and
installed (not published); not yet seen by the user in play. Left: the second renderer's pictures
share the GPU with the main renderer's frame (in-between pictures vary 64 to 92 a second run to run).

Open (2026-12-17, the user: "work until it has a very low latency"): responsiveness step 7 built. Fight frames' display
lists read at the end of the field that sent the list before (`ee/display_list_prediction.h`, `ee/vif1_list.*`), drawn by
the second renderer (`InBetweenFrames::predict`), every picture handed over for its time (`host/early_list_timing.h`,
`GpuWindowPresenter::showPictureAt`), checked at the kick; the own picture the main renderer's (scanned with the flip's
registers) or, with the new setting "Lowest input lag", the second renderer's. Measured at 8x and 120 (list sent to its
first picture, to its own; `tools/perf/list_latency.py`): 40.3 / 65.2 ms before, -5.7 to 5.7 / 18.8 to 30.4 by default
(107 to 113 a second), -13.6 / 4.7 with Lowest input lag (87.5 a second). The own pictures equal the main renderer's of
their flip and the check mode's, byte for byte, in both ways. Tried and left: the main renderer taking the second
renderer's GS memory instead of drawing (GPU page faults after its passes were left out). The package built on `70fcb9c`
(41 of 41 tests, battle run `aeff76be1011da3b`, the signature valid) and installed (not published); not yet seen by the
user in play. Next for lower latency: step 8 (run-ahead, a plan of its own); the default's
own picture could come sooner if the main renderer's work at the list's field end did not share the GPU with the next
predicted frame.

Open (2026-12-16, late night, the user: "Adelante" on the further cuts): `parallel_gs_less_memory.patch` (the host's copy
of GS memory at 4 MB, scratch buffers of 8 MiB, `GSRenderer::grow_vram`), the main renderer's GS memory for the starting
resolution (grows when raised; 8x chosen while playing applies at once), the window's scalers sampling the picture where it
is (`toSampled`). Granite's heap at 240: 8x lighter 2.63 to 2.2 GB, full 8x 3.13 to 2.82, 4x 2.13 to 1.88, 1x 1.08 to 0.69;
the host's memory about 560 MB less at 8x; speed unchanged. What remains at 8x: the super-samples (GS memory, kept
states, 33-layer textures) and 250 to 400 MB free inside Granite's 64 MiB arenas, left by scratch buffers of 8 to 64 MB
made about a thousand times a second and by textures (smooth motion plan, "less video memory, part two": what was tried).
The package built on `f29993f` (39 of 39 tests, battle run `aeff76be1011da3b`, the signature valid) and installed (the
installed programs equal the package's; not published).

Open (2026-12-16, night, the user: "it should not use so much video memory"): kept states as the second renderer holds
GS memory (`keepState(slot, taker_samples)`), its GS memory for its own samples, Granite's kept freed blocks bounded to
128 MiB (`granite_recycled_memory.patch`), in-between pictures held only for delayed fights, `BT2_MEMORY_REPORT`. Granite's
memory at 240: 8x lighter 3.07 to 2.62 GB, 4x 2.6 to 2.11, 1x 1.44 to 1.04, speed unchanged. What remains is mostly the
super-samples (GS memory, 33-layer textures, large scanouts). Further cuts would need paraLLEl-GS to reuse its per-vsync
scanout images and scratch buffers, or the main renderer's GS memory made for the starting resolution only (144 MB at 1x,
made for 16 samples so 4x can be chosen while playing). The package built on `6c5f766` and installed (not published).

Open (2026-12-16, evening, the user: "fix all the issues, keep optimizing"): the headless memory growth fixed
(`parallel_gs_texture_recycling.patch`: a pass taken by the native hook returns its recycled texture images to the slab,
`recycle_pending_images`); 8x with lighter in-between pictures at 240: 151 to 153 a second (127 to 139 before), 150 through
the fight; 4x on the compute queue: 159 (137); a lighter second renderer's GS memory sized for its samples; the GS
threads' pauses counted. Not changed, with evidence (smooth motion plan, "the issues fixed"): the 4x pictures' steps,
several cores, the post-restart slowdown. The package built on `de5a9b4` and installed (not published); not yet seen by
the user in play.

Open (2026-12-16, later, the user: "yes, try it", then "yes, add it"): the setting "Lighter in-between pictures"
(Video, off by default): in-between pictures with 16 samples beside 8x's 32 (`GpuGsBackend::takeState` across sample
counts, `sample_planes.h`, GPU unit test; `Settings::lighter_in_between`, `BT2_IN_BETWEEN_SAMPLES=16`). Fullscreen at 240:
139 a second (150 to the heavy stretch, 120 there; 105 with them at 32); at 120: 120 through the whole fight. Their
near-vertical outline edges show steps (the 4x scanout enlarged across by the window). Frames in `work/frames/fewer/`.
The package built on `d7f742b` and installed (not published). Not yet seen by the user in play. Possible improvement if
the steps bother: a scanout of the 16 samples that smooths
across before the window enlarges it.

Open (2026-12-16, later, the user: "continue"): 240 is not reached; on this card the GPU's work per in-between picture
is the bound at every resolution (8x about 7 ms with the state and the window; at 1x and 4x each picture waits 2 to 5 ms
for the GPU), not the processor ([smooth motion plan](../plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-16, "Then").
Done: a sampling profiler on Linux (`BT2_SAMPLE_GS_THREADS`, `profile_report.py --inclusive`), the native passes that
run taken once a frame (10.9% of the second renderer's GS thread), the governor lowering by the pictures missing,
`BT2_IN_BETWEEN_TIMES`. Tried and dropped: the two threads of the in-between pictures overlapping (8x equal, 1x worse).
Measured after the PC's restart: the committed code and this pass alike (4x 126, 8x 105 at 240; 152 and 117 before the
restart for the committed code: the machine's state changed, cause not found). Open: headless runs at 32 samples and
240 fill the device's memory (51 GB tracked; the committed code too): measure with a memory guard. Next, the user's
choice: in-between pictures at fewer samples than the main ones (picture quality), or the fixed GPU costs per picture
(the state taken only where the last picture wrote, the window's picture in fewer passes, palette updates batched:
about 1 ms of 6.8 at 8x), the glow's coverage. Gate: battle run `aeff76be1011da3b`; the audio suite (scipy) and the 24
PCSX2 comparisons (captures not on this PC) fail as before.

Open (2026-12-16, the user: "keep going with that until it reaches 240 at least"): 8x at 120 now holds 120 from a fight's
start to its heavy stretch and 90 there (109 a second on average, was 80 to 95): textures recycled at any size (memory in
use about 30% instead of up to 75%), the governor counting the pictures that reach the window, `ink-darken` and
`far-ids-off`, cheaper `ink-band` and `ink-edges` ([smooth motion plan](../plans/graphics/SMOOTH_EVERYWHERE_PLAN.md),
2026-12-16). At the setting 240: 8x 120 to 150 (117 on average), 4x 150 to 180 (152). 240 not reached: at 8x the GPU
(about 6.8 ms a picture with the state copy and the window), at 4x the second renderer's GS thread (3.8 ms of processor
time a picture) and the GPU's many small dispatches. The user's display refreshes at 175 Hz (150 a second at most with
VSync on). Not yet seen by the user; their settings file still says `super_sampling = 64` ("8x, smoother edges": one
in-between picture at most). Next, ranked: the second renderer's work over two GS threads (two second renderers taking
turns), the glow pass's coverage and blending (heavy stretches), dead render passes left out on the second renderer only
(about 0.4 ms a picture), the state taken only where the picture before wrote, small dispatches batched.

Open (2026-12-15, night, the user: "keep optimizing until it reaches 120 fps"): at 8x (32 samples) the battle frame rate
now follows the setting: 120 in a fight's calm stretches, 90 or 60 in heavy ones, 80 a second on average over the
scripted fight on the user's display, never 30 (`distance-blur-off`, the scanout four times down, the compute queue at
8x, the governor's memory without Granite's kept blocks; [smooth motion plan](../plans/graphics/SMOOTH_EVERYWHERE_PLAN.md),
2026-12-15, night). At 120 the flip's own picture is shown +40.8 ms after the flip (+13.6 at 60). Not yet seen by the
user. Next, ranked: the textures made again for every in-between picture (up to 8 GB in use in heavy stretches; the
texture cache kept across `takeState` for unchanged pages, textures of any size recycled), the glare's reduction chain
with "Glare: Off" (about 0.6 ms a picture), the glow pass's registers, the window's copy before Lanczos-2.

Open (2026-12-15, evening, the user: "keep optimizing until 8x reaches 60 fps with exceptional latency"): "8x" is now 32
samples in a checkerboard on the 8 x 8 grid (`parallel_gs_32_samples.patch`, the native passes through
`shaders/sample_grid.h`): 7.3 against 18.3 ms a fight frame, pictures at 3,440 x 1,440 within a level of 64 samples on
average; the whole fight at 60 fullscreen on the user's display, flip to present +13.6 ms (the in-between picture -3.1).
The 64-sample mode is "8x, smoother edges". The governor watches the largest device-local heap. Not yet seen by the user;
their settings file still says `super_sampling = 64` (the menu's "8x, smoother edges"). Next, ranked: the in-between
picture's own pipeline (about 7 ms from the frame's commands to the picture; VU1 run again only for changed batches) for
latency; per-sample reads of the blur passes' upsampling; menus with 3D scenes and the character select at 32.

Open (2026-12-15, the user: "keep working on optimization ... the visuals perfect in performance and clarity"): the
stage's depth kept super-sampled (image quality plan, item 9; 8x 14.5 to 17.2 ms a frame); replays not drawn and a
per-frame skip at one picture a frame; 8x keeps an even 30 after one try (it does not fit). The PC's display was the
60 Hz fallback that day: window runs need VSync off to measure. Then FSR 1 in the window (image quality plan, item 10;
the setting "Upscaling", FSR 1 by default since the user chose it that day; SMAA not built, item 7). Next, ranked: per-sample
reads of the blur passes' upsampling; 8x's cost (glow 2.3 ms, ink-band 1.2 ms a frame); 32 samples as a checkerboard.
Then the effects shaded per sample (item 11: the glow pass at four points a pixel, and
`parallel_gs_depth_tested_per_sample.patch` for the ki blast's flat quads the renderer snapped as UI). Not yet seen by the
user; menus with 3D scenes and the character select not checked with it.

Open (2026-12-06, the user: "optimize what we have", about two days; the native renderer stopped): smooth motion from
cheaper paraLLEl-GS pictures ([smooth motion plan](../plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-06). Done and
measured: half-size state copies, in-between pictures placed where the GPU can show them, the governor stepping both
ways and watching video memory, rests with retries instead of turning off, the count capped at the display's refresh
(one at 8x), ink-edges and ink-band cheaper (GS memory equal at 8x), the second renderer's image pool and 4 frame
contexts at 8x. 4x: 143 pictures a second; 8x: 60 in lighter stretches, 30 in heavy ones. Waiting for the user's play
of it. Then (afternoon): the stage kept super-sampled (`depth-shuffle`; it was 1x at every resolution), `alpha-fill` on
and `dof-weight`'s Off shortcut; at most three tries back to 60. 4x: 143 a second with the sharp stage; 8x: 30. The
alternatives to paraLLEl-GS researched: none in days (the smooth motion plan, 2026-12-06). Next, ranked: per-sample reads
of the blur passes' upsampling; 32 samples as a checkerboard (go/no-go by measurement); FSR 1 as the fallback. A reviewer's notes on depth-shuffle to check first: a Z24
depth word's reference is sampled when (ref & 0xFFFFFF) == 0xFFFFFF (the shader tests ~0, so it reads the resolved depth;
consider writing the same byte from the resolved depth to every sample), the sampled counter should count Z24 that way
and report both frame buffers (0x0 and 0xE00), and the depth buffer itself loses its samples after the shuffle (effects
then depth-test once per game pixel). Designed but not built (2026-12-06 workflow): no replays on the second renderer
(a paraLLEl-GS patch carrying registers, GIF paths, vertex queue and CLUT index with each kept state, then a picture
decided per frame: 8x estimated 46-57 a second instead of 30), FSR 1 + SMAA in the window (Granite ships them, MIT). How to measure: `work/perf/fight.sh <name> <samples> <battle fps> <frames> <env...>` (fullscreen,
the user's settings; it opens the game's window for 2 to 3 minutes). Gate on this PC: everything but the 24 PCSX2
comparisons (their captures are not here) and the audio suite (needs `scipy`), as before; battle run `aeff76be1011da3b`.

No pass is open. Last done (2026-12-05, late night, the user's requests after their play): fights at 120 and 240, the
aspect ratio "Screen", menus at 4:3, saves in one place on Linux (`~/.local/share/bt2-recomp/saves`, other copies'
cards brought in once), "HUD in proportion" made an opt-in beta (it tore story text apart), the settings as tabs like
Tenkaichi3Decomp's (Video, Effects, Audio, Controls, UI, Misc; L1/R1), input lag measured (smooth motion adds about 27 ms,
inherent), smooth textures tried and removed (it broke cel shading). History: [December](2026-12.md). Gate: 36/36 tests
in Debug and Release, the battle run `aeff76be1011da3b` (the 31 PCSX2 comparisons need the original developer's
captures: not run on Linux).

Then (2026-12-05, day, "continue"): 64 samples ("8x") tried in paraLLEl-GS and reverted (the stage drew dark: its
phase table holds 16 layers, more is deeper; [plan](../plans/graphics/QUALITY_BEYOND_4X_PLAN.md), item 2); **the HD
outline continuous** (edges up and down too above 1x; the dashes gone; "As the game" keeps the old look): pictures, 60 fps
check mode exact, 36/36 tests in Debug and Release, battle run `aeff76be1011da3b`.

Then (2026-12-05, evening, the user: "fix the renderer so all this is possible"): **8x built**, 64 samples per pixel on
AMD cards (`parallel_gs_64_samples.patch`: the ubershader's reductions past 16 lanes, the phase table, the eight times
scanout, GS memory for 64 only from a start at 8x; the native passes on the 8 x 8 grid; the window's filter for a picture
made smaller; `build_parallel_gs_shaders.py`). Checked: 16 samples unchanged byte for byte, 60 fps check mode exact at
64, pictures of a fight, Namek under water and the story; 8x costs about five times 4x (fights at 30). Gate: 36/36 in
Debug and Release, battle run `aeff76be1011da3b`. Not yet seen by the user.

Then (the same evening): **smooth 2D art**, the game's 2D textures upscaled on the GPU as they are cached
(`parallel_gs_texture_upscale.patch`, `runtime/gs/gpu/texture_upscale.*`; "Smooth 2D art", on): the HUD and menu
portraits without steps, 60 fps check mode exact, no measurable GPU time. Not yet seen by the user.

Then: **the HUD in proportion from the game's code** (`runtime/ee/hud_packets.*`: the four HUD functions' packets go
on `Route::hud`, the only ones narrowed): story text and the map untouched, 60 fps check mode exact; on by default.
Then the attacks' names (drawn by 0x109A20) in proportion too, after the user's picture of the beam struggle.

Then (2026-12-05, night, the user: fix the outline ("stepped") and the effects, effects to turn off as in the Tenkaichi
3 port, a menu like it inside the game with the game behind): **the outline "Fine"** (`ink-band` writes a thin band per
sample with smoothed sides in place of the game's whole-pixel copies, which made the steps), **the Effects tab**
(Outline Fine/Thick/As the game/Original/Off, Distance blur Original/Light/Off, Glare, Depth tint; passes `glare-off`,
`depth-tint-off`; all applied at once through `gs/gpu/native/effect_settings.h`), **the in-game menu over the running
game** (`host/live_overlay.h`, the presenter lays it over every picture with alpha). Checked: GPU and menu tests, the CPU
fight with every choice, 60 fps check mode exact at flips 1,500 and 1,800 with every new pass, the pause test with keys
showing the Effects tab over the running opening. Gate: 37/37 in Debug and Release, battle run `aeff76be1011da3b`
(the Python suites but `audio`; the 24 comparisons without captures). Pictures: `work/frames/outline-fine/`,
`work/frames/live-menu/`. [Plan beyond 4x](../plans/graphics/QUALITY_BEYOND_4X_PLAN.md), item 7.

Then (the same night, "continue"): **the light blocks along the fighters' outline fixed**: the game's copy of the ids into
the depth buffer's top byte made paraLLEl-GS drop the depth's samples, so the dust drawn behind the fighters met them
in game-pixel steps; the native pass `alpha-to-depth` copies each sample's alpha and keeps each sample's depth. Found by
peeking the frame and the depth buffer along flip 1,500. 60 fps check mode exact; GPU test.

Then (the same night, the user: "Instalalo"): **v0.3.2-linux built again with all of it** (the tag on `5397960`; 37/37
tests in the container, battle run `aeff76be1011da3b`, signature valid) and **installed on the user's PC** over v0.3-linux
(`~/.local/share/bt2-recomp`, saves and settings kept). Not published.

Then (the same night, the user at 8x, 21:9 and 240: "terrible performance; ultrawide menus very stretched"): **fights at
120 and 240 no longer slow the game** (Granite frees finished frame contexts at once, the extra pictures only into the
GPU's idle time, the flip's picture shown by the presenter past the deadline, the frame rate lowered a step when the
GPU falls behind): 4x and 240 at 59.94 fields a second and 3.4 GB (was 34 to 55 and 14.4 GB); 8x lowers to 30. Gate:
37/37, battle run `aeff76be1011da3b`. Then **menus in proportion** (`gs/cpu/menu_layout.*`, the setting "Menus": In
proportion, 4:3, Stretched): each element of a menu frame anchored to its side by its texture's visible part, bars
carrying their icons and names, backgrounds stretched, films at 4:3; checked on six screens at 21:9
(`work/frames/menu-ultrawide/menus-en-proporcion-21-9.png`); about 1.4 ms of the game's thread a menu frame. Gate: 38/38,
battle run `aeff76be1011da3b`.

Then (the same night, the user: all the options, hits and damage still stretched, a blurry stage): **the combo counter
and damage in proportion** (0x111D00 and 0x111FE8 wrapped as HUD drawers), **"Menus: 4:3, blurred sides"**
(`gs/gpu/present_sides.*`), and the stage looked at: with Distance blur Off it is sharp at 4x and 8x (pictures
compared), the coarse edges are the game's low-resolution foliage (an HD pack, or upscaling 3D textures:
[plan](../plans/graphics/TEXTURE_UPSCALING_PLAN.md), would help).

Then (the user, at 8x and 21:9: "it drops to 30 fps ... always ... as smooth as the Tenkaichi 3 recomp, optimise it to
240 fps or more"): measured and planned, [smooth motion everywhere](../plans/graphics/SMOOTH_EVERYWHERE_PLAN.md) (the
game steps 30 a second in 3D scenes as on the PS2; pictures between frames only in fights; a frame's GPU time 3.6 ms at
4x, 17.5 at 8x). **Next: that plan's step 1** (pictures between frames in story scenes and the map).

Then (2026-12-06, the user: "native renderer", after the Tenkaichi 3 port's approach was read from their checkout):
**the [native renderer plan](../plans/graphics/NATIVE_RENDERER_PLAN.md)** (designed by a panel of three proposals and
three judges): a GS-level hardware renderer beside paraLLEl-GS, which stays the default and the reference. Stage 1's
documents done (the decision in AGENTS.md, the implementation plan, the runtime layout; Tenkaichi3Decomp's port is
AGPL). Open questions 1 to 4 (the exactness bar for GPU triangles, readbacks, player sessions, the queue rule) wait for
the user; stage 2 (front end, frame record, census) does not depend on them.

**Next:** the user's look in play, with the installed v0.3.2-linux, at the fine outline, the effects and the menu over the
game, and at 8x, smooth 2D art and the HUD; publishing v0.3.2-linux waits for the user's word. Open:
super attacks' cut-ins and split-screen fights with the HUD rule; the plan
beyond 4x's items 1 and 6.

Before it (2026-12-04, night): **picture settings applied while the game runs**, after the user's report on v0.3-linux (21:9, a higher resolution and 60 fps changed in the in-game menu did nothing): resolution (dynamic super-sampling), aspect ratio, 60 fps battles (the second renderer made mid-game: a hang fixed), frame rate limit, VSync and variable refresh change at once ([release plan](../plans/launcher/LINUX_RELEASE_PLAN.md), "Applied while the game runs"). Checked in two scripted fights (`BT2_SETTINGS_CHANGE`), 35/35 tests in Debug and Release, battle run `aeff76be1011da3b`. Built as **v0.3.1-linux** (2026-12-05; tag local, `dist/BT2-Recomp-v0.3.1-linux-x64.tar.gz` and its signature; container tests 35/35, battle run `aeff76be1011da3b`, installed and run from a clean folder; [notes](../guides/release/RELEASE_NOTES_v0.3.1-linux.md)); publishing and pushing wait for the user's word. Next, at the user's request (2026-12-05): real ultrawide (the HUD and menus not stretched), more than 60 fps in fights (the plan's 2b), higher resolutions.

Before it (2026-12-04, late night): **the first Linux release built**, `v0.3-linux` (local tag), `dist/BT2-Recomp-v0.3-linux-x64.tar.gz` and its signature ([release plan](../plans/launcher/LINUX_RELEASE_PLAN.md), [notes](../guides/release/RELEASE_NOTES_v0.3-linux.md)): the container build's tests 35/35 and its battle run equal the baseline; checked from a clean folder and in Ubuntu 22.04. Before it the same night: the installer, the disc dialog, aspect ratios, the frame rate limit, VSync and the updater. Published at the user's word: the GitHub release [v0.3-linux](https://github.com/nicolasgabrielli/BT2-Recomp-Linux/releases/tag/v0.3-linux) (the archive and its signature; the download equals the built archive, its signature valid, GitHub's latest-release answer names it). Waiting for the user: their play with the release. The release key's private half is in `~/.config/bt2-recomp/release-signing-key.pem` (the user's to keep safe).

Before it (2026-12-04, evening): **the game runs on Linux** ([Linux port plan](../plans/linux/LINUX_PORT_PLAN.md), [December history](2026-12.md)): generated and built by GCC from a fresh checkout; the gate's battle run equals the Windows baseline (`aeff76be1011da3b`); quick start check passes; 33 of 33 tests in Debug and Release; a window run with sound at 59.94 fields a second. Earlier the same day: the runtime, renderer, launcher and tests ported (GCC 16, Clang 23). Not run: the gate's 31 comparisons (they need the original developer's PCSX2 captures), the Windows build of the shared changes (no Windows PC).

**On this Linux PC:** the disc in `rom/BT2-USA.iso` (hard-linked into `build/probe/Release/data`); Ghidra, JDK 25 and Gradle in `work/dependencies/` (`--ghidra-home work/dependencies/ghidra_12.1.4_PUBLIC --java-home work/dependencies/jdk-25`); the build configured with the generated code, both kernel payloads and the GPU renderer.

**Next for Linux:** the user's play (the launcher, controllers, enhancements); a gate that runs without the PCSX2 captures; then the plan's "Next".

Before it (2026-11-28): **the game starts without a sound device** ([issue 5](https://github.com/oric212/BT2-Recomp/issues/5): with no playback device the run goes on in silence and logs "Sound off"; the HD textures named in the report were not the cause) ([November history](2026-11.md)). Gate: passed (31/31, battle hash `aeff76be1011da3b`).

Before it (2026-11-17): **the guides rewritten for readers** (the player's guide, online, building) and a new **saves guide** (`docs/guides/release/SAVES.md`, packaged as `SAVES.txt` from the next release) ([November history](2026-11.md)). Gate: passed (31/31, battle hash `aeff76be1011da3b`).

Before it (2026-11-16, night): **voices at the original's level** (the CRI streams mixed as the original's driver does: each player's volume and pans; speech had been about 5 dB too quiet) with a **Voices** volume of their own ([sound plan](../plans/sound/SOUND_OUTPUT_PLAN.md), "Stream mixing"); the **PCSX2 comparison closed** at the user's decision ([plan](../plans/validation/PCSX2_COMPARISON_PLAN.md)); **grades by evidence** in PROG.md, the README and the status map; **release v0.2** ([notes](../guides/release/RELEASE_NOTES_v0.2.md)). Gate: passed (31/31, battle hash `aeff76be1011da3b`).

Before it (2026-11-16, late night): **the Dueling screen and character selection equal PCSX2's** (sessions `menus8`, `menus9`: 21 calls; routes in `config/pcsx2_pad_character_select.txt`). Before it: **overlay sites for PCSX2 sessions** (an installer stub writes them after the overlay's load) and **the main menu's two steps equal PCSX2's** (session `menus7`, six calls). Before it: **PCSX2 sessions play a pad script** (`session.py --pad-script`, presses in the raw controller block) and reach the main menu with the card's save (`config/pcsx2_pad_main_menu.txt`); step 4 continues with sites in overlay code ([plan](../plans/validation/PCSX2_COMPARISON_PLAN.md), "Step 4, input for other screens"). Before it: **the film decoder takes PCSX2's arithmetic** (the user's decision): the integer IDCT and PCSX2's inverse quantisation rounding in `runtime/ee/ipu_block.cpp`; the opening film's decoded data now equals PCSX2's byte for byte, the last unexplained difference at a fight's first frame gone ([plan](../plans/validation/PCSX2_COMPARISON_PLAN.md), "The film decoder's rounding"). Before it the same evening: the **PCSX2 comparison's globals**: the port now runs PCSX2's own route to the fight (`BT2_EE_CALL_SET`, the session's `--set`; the session's card), and every remaining difference at the fight's first frame has a writer and a cause but one: picture data one step apart, most likely the IPU's inverse DCT rounding ([plan](../plans/validation/PCSX2_COMPARISON_PLAN.md), "Step 5, the route run"). Before it the same day: **controller support** at the user's request: the DualShock 4 (USB, Bluetooth, Sony's adapter) and generic HID gamepads (8BitDo in D-input or Switch mode, plain USB pads; buttons by a layout per maker), several HID pads at once (`runtime/host/hid_gamepads.h`, `playstation_report.h`, `generic_gamepad.h`); XInput and the DualSense's reading unchanged, nothing counted twice (XInput's HID interfaces, Microsoft's Bluetooth pads, keyboards declaring a gamepad left out). Then the **PCSX2 comparison's controller ports explained**: the per-field motor update's counted bytes equal in every poll; the other words stack leftovers; the reply never read; PCSX2 drops 6.5% of the motor commands while DBCMAN is busy, without an EE difference ([November history](2026-11.md)). Gate: passed (31/31, battle hash `aeff76be1011da3b`).

Before it (2026-11-13, night): the [PCSX2 comparison](../plans/validation/PCSX2_COMPARISON_PLAN.md)'s step 8: the service log's records carry their buffers' first 24 words (both sides); three faults in the port's native replies fixed (LOADFILE's module IDs from 0x19, CRI's handles at the original's work-area base 0xB7F30, FILEIO's descriptors the lowest free from 2; SOUNDS's status words 8 and 13 follow the IOP's layout, which differs with the cards' state: taking PCSX2's values failed the gate's comparison without cards, so they stay the port's); from boot to the title demo every service equals PCSX2's but for the disc reads' chunks (timing), registers and IOP bytes the game does not read (explained in the plan), and the controller ports' asynchronous replies (open). Session `rpc4` and the port's log `work/rpc/port-rpc6.txt` are the current pair. Then **release v0.1 published** at the user's word (GitHub release `v0.1`, tag on the release commit): the player's guide `docs/guides/release/README.md` with known issues (the user's wording: story mode "partly tested"; Frieza over the ocean left out), release notes `docs/guides/release/RELEASE_NOTES_v0.1.md`, the package `dist/BT2-Recomp-v0.1.zip`; smoke-tested from a folder outside the repository (the disc hard-linked into its `data`, 30 s without an error). The test folder `D:/bt2-pkgtest` is left for the user to delete (a safety check stopped its removal; deleting it removes only the disc image's hard link). Gate: passed (31/31, battle hash `aeff76be1011da3b`); one earlier gate run had a unit test fail inside CTest at 20 parallel jobs (which test is not known: the gate keeps only the summary), not reproduced in 11 runs at 6 and 20 jobs nor in the next gate.

Before it (2026-11-13, evening): step 8 started (`session.py --rpc-log`, `BT2_RPC_LOG`, `rpc_compare.py`); the port's bilinear rounding measured. Before it: step 7 at fight frames with the fighters and effects (900 to 3000, sessions `gs4` and `gs5b`): textures, uploads and depth equal, pictures within the renderers' rounding, the port slightly brighter where additive layers stack; PCSX2's software renderer now on one thread in sessions (its threads drew the radar half done). Before it (2026-11-13): the setting Quick start ([launcher plan](../plans/launcher/LAUNCHER_PLAN.md), "Quick start"; in the gate). Before it (2026-11-12, late): the user's reports after an online match ([November history](2026-11.md)): the game no longer sticks when the other player leaves (exit code 4, the reason on the launcher's online page); the HD lit-variant limit 48 to 64 (fighters' faces popping); the native pass `underwater` (Namek's under-water picture from the frame's samples). The recovery prompt online: no port fault found, waiting for the user's details.

Before that, the same day: Last done (2026-11-12): the [PCSX2 comparison](../plans/validation/PCSX2_COMPARISON_PLAN.md), steps 1 to 3: sessions with resumable checkpoints (`tools/pcsx2_compare/`); three code faults fixed (SQRT.S's register and rounding, MOVN/MOVZ's width); the fight frame's logic and draw steps, a full versus battle and 300 consecutive frames (session `trajectory`, every replayable call of the fight loop) equal to PCSX2; checkpoints stored as changed pages; the replay loads VU0's R register where the runtime keeps it.

**Release package:** `dist/BT2-Recomp-v0.2.zip` (2026-11-17, published as GitHub release `v0.2` at the user's word, tag on `d0d7c8e`; smoke-tested from `D:/bt2-pkgtest/v0.2` with v0.1's settings, 40 s without an error). `v0.1` from 2026-11-13. The folder `D:/bt2-pkgtest` is left for the user to delete (it holds only hard links to the disc image).

Also done (the same day): step 9's first part, the game's own input delay: logging sites that do not wait (`session.py --log`, `--set`), `BT2_EE_CALL_SUMS` for the port, `input_delay.py`; a press at fight frame 480 changes the lists in its frame and VU1 a frame later in both programs (sessions `delay-base`, `delay-x480`, `delay-u480`; port runs in `work/latency/`).

Then step 9's second part: `press_to_screen.py` (unpauses timed from `SendInput` to the first changed picture, windowed): port 104 ms median with Low input lag, 111 ms at 60 fps, 133 ms without; PCSX2 108 ms (`work/latency/*.json`).

Then step 5, loaded data, at a fight's first frame: `BT2_EE_CALL_RAM` (the port's RAM before a call) and `loaded_data.py` (ranges against `config/pcsx2_compare_regions.json`); sessions `loaded` (the versus battle, the comparison that counts) and `loaded-demo` (the plain title demo: another draw, not comparable). The loaded fighters and stage equal; 23 KB of globals differ by route, not yet explained one by one; sticks at rest `0x80` in the port against PCSX2's `0x7F`, the fight the same with either (lists and VU1 in 1,427 frames).

Then step 6, VU1: the kick `0x28B090` replayed through the port's VIF1 and VU1 with VIF1's registers (`hardware.bin`, read by the stub) and VU1's (`vu1-regs.bin`, found in PCSX2's `VURegs` by `vu_registers.py`); sessions `vif1d` (microVU) and `vif1f` (`--vu1-interpreter`), compared at `@102EE0` (the chain finished). The I-bit fault fixed (interpreter, translator, hand-written clipper; `vu1_native.cpp` regenerated from `work/perf/vu1-census`); VU1's data memory equal after all five chains; battle baseline rerecorded. Sessions `vif1`, `vif1b`, `vif1c`, `vif1e` were steps on the way (no hardware or VU1 registers, or snapshots before the chain ended).

Then step 7 started: save states through PINE at checkpoints (`--save-state`), `gs_memory.py` (GS.bin version 9, GS memory at 425), the replay's GIF setup and GS memory out, `gs_compare.py`; session `gs3` (fight frame 300: kick `@102ED8`, settled at the frame's end `@102F08`). Textures exact, Z 1 word, the frame within ±1 to 2 levels but 1,047 pixels.

The pass was ended by the user while a session for fight frames 900 and 1500 (`gs4`) was running; it was stopped and its partial output deleted. [VALIDATION.md](VALIDATION.md) was rewritten by topic, the PCSX2 comparison first (the user found it unreadable).

**Next:** the [implementation plan](../project/IMPLEMENTATION_PLAN.md)'s order: the user's open reports, then picture and responsiveness. The PCSX2 comparison is closed (optional: the story map's and a town's logic, the fight comparisons in the gate).

## Waiting for the user

- **Controllers (2026-11-16):** a DualShock 4 (USB and Bluetooth) and an 8BitDo in D-input mode tried in play: the buttons where expected (face buttons by position: bottom is Cross), the sticks and d-pad; the DualSense and Xbox pads as before; two pads for 1P vs 2P.
- **Release v0.2 (2026-11-16):** players' reports; whether the fights' shouts (not checked: effects or streams) sit right against the voices.
- **Quick start (2026-11-13):** their try of the setting (Settings, Game files): the black screen while the logos and film pass, the time to the main menu, their save loaded; on a new card the save created.
- **From the pass after the online match (2026-11-12):** their look at the under-water picture on Namek (`work/frames/underwater/cmp-fix.png`, before and after) and whether characters under water now look HD; fighters' sharpness online; leaving an online battle (the other side's game should end within seconds, the launcher saying why); for "press O to recover": which fighters, attack and side when it was missing.
- **Open reports, documented only:** the destroyed Namek still flickers at 60 fps after the lava fix: what, when, with 60 fps only? ([60 fps plan](../plans/graphics/HIGH_FRAME_RATE_PLAN.md), "Still present for the user"); Frieza over the ocean with HD: a doubled outline, broken lines, blocky water, the user suspects the HD streaming ([HD textures plan](../plans/graphics/HD_TEXTURES_PLAN.md), picture in `work/frames/hd-textures/`); characters under water not in HD (same plan); a texture glitch in the first HD fight.
- **In play, with the release package:** online on two PCs (lock-on from "FIGHT!", the connect screen, pausing; guide `docs/guides/release/ONLINE_SETUP.md`); Low input lag (60 fps fights or quicker 30 fps ones); on the RX 9070 XT the HD faces and the fade; Variable refresh rate, beam struggles by buttons, the second controller; distant fighters' sharpness (a PCSX2 picture of the expected look).
- **Their decisions:** responsiveness step 8 (run-ahead); a matchmaking server, rollback, publishing.
- **Lists read early (2026-12-17):** how fights at 120 feel with it; whether to try "Lowest input lag" (Video) and whether its
  88 pictures a second at 8x are worth its 5 ms.

## How the user runs things

- **Game folders** next to `bt2-game.exe` (`build\probe\Release`): `data` (disc image; the HD pack in its own subfolder of `data\textures`), `saves` (one folder per card), `user\settings`, `user\last-run.log` (names the card in slot 1; the user's own runs on this PC write `D:\Cs\Cpp\BT2-Recomp\user\last-run.log`, which says why 60 fps or a session stopped).
- **Their settings:** fullscreen at window scale 4, 16x, HD, widescreen, 60 fps, light depth of field.

## How to run (automated)

- **Gate:** `python tools/gate/run_gate.py --disc <iso>`.
- **The CPU fight headless:** `BT2_START_BATTLE=0,1,0` with `run_startup_probe.py --config Release --frames 2000 --pad-script ""`; with HD `BT2_HD_TEXTURES=<absolute path of the pack subfolder>`; a story fight `BT2_START_EPISODE=0,0,marker:14`.
- **Saving:** `BT2_CARD_FOLDER=<card folder>`; the title's New Game with Yes to "create a save file" (pad script: the gate's starts, then `2500:cross,2650:left,2700:cross`). Original saves: `tools/saves/card_image.py` reads PCSX2 card images, `import_save.py` `.cbs` files.
- **Online over loopback:** `BT2_NET=host:7411` and `BT2_NET=join:127.0.0.1:7411`, each its own `--report` and `--pad-script` (two runs at once are allowed here).
- **Input delay:** `session.py ... --set %101A60:1:a0=0,a2=0,a3=1 --set %101AB0:1:a2=0 --set %101AF8:1:a3=0 --log "@102EE0:700,word=3B0C2C[,press=480/2/3B0C2C/4000]" --log @102F08:700,word=3B0A84,word=3B0A80,sum=430000-457000,sum=1100C000-11010000,sum=530000-557000 --until @102F08` (about 4 minutes); the port: `BT2_START_BATTLE=8,120,9,23 BT2_START_BATTLE_PLAYER=1 BT2_EE_CALL_SUMS="<file>:102ee8,102ec8:3b0c2c:430000-457000:1100c000-11010000:530000-557000"`, frame 480's read at field 1489; then `input_delay.py`. Presses during the intro (before frame 471) do nothing.
- **PCSX2 comparison sessions:** `tools/pcsx2_compare/session.py` with the PCSX2 copy, BIOS and card copy under `work/pcsx2-capture/ai-think-before-200/` (`package/pcsx2-qt.exe`, `profile/PCSX2/bios/scph39001.bin`, `profile/PCSX2/memcards/Mcd001.ps2`); about 200 s to the demo battle, which `--site %101A60:1:1:1 --edit %101A60:a0=0,a2=0,a3=1` makes a full versus battle; end with `--until <site>`; each checkpoint 32 MB under `work/pcsx2-compare/`; then `compare_calls.py --session <name>` ([TOOLS.md](../guides/TOOLS.md#comparing-with-pcsx2)).
- **VU1 against PCSX2:** `session.py ... --site "@102ED8:300:3:300:after" --site "@102EE0:300:3:300" --until "@102EE0"` (add `--vu1-interpreter` for PCSX2's VU1 interpreter); `compare_calls.py --session <name>` replays each kick and lists VU1's data memory; compare against the `@102EE0` checkpoint when PCSX2's chain may not have ended at "after" (D1_CHCR in `hardware.bin` word 25).
- **The service log:** `session.py ... --site %101A60:1:1:1 --rpc-log 1000000 --until %101A60` (about 200 s); the port: `BT2_CARD_FOLDER=<absolute copy of work/pcsx2-compare/card-pcsx2> BT2_RPC_LOG=<absolute file>` with `run_startup_probe.py --config Release --frames 3000 --pad-script ""`; then `rpc_compare.py --session <name> --port <file>`.
- **A replay's draws:** `BT2_GIF_DUMP=0:2:<absolute file>` in the environment of `gs_compare.py` (or the replay), then `gif_dump_draws.py <file> --registers`.
- **GS memory against PCSX2:** `session.py ... --site "@102ED8:300:1:1" --site "@102F08:300:1:1" --save-state "@102ED8" --save-state "@102F08" --until "@102F08"`, then `gs_compare.py --session <name> --call "@102ED8-300-before" --settled "@102F08-300-before"` (about 1 minute; pictures in `work/frames/pcsx2-compare/`). Compare at the frame's end: PCSX2's GS may still be drawing just after the kick.
- **The port along PCSX2's route:** `BT2_CARD_FOLDER=<absolute copy of work/pcsx2-compare/card-pcsx2>`, `BT2_EE_CALL_SET="%101A60:1:a0=0,a1=23,a2=0,a3=1;%101AB0:1:a2=0;%101AF8:1:a1=72,a2=0,a3=0,t0=0,t1=0,t2=1,t3=1;%101AF8:2:a1=1080,a2=0,t0=0,t1=0,t2=1,t3=1;%24AF50:1:a0=9"`, `BT2_EE_CALL_RAM=<absolute file>:102ef8:1`, `run_startup_probe.py --config Release --frames 14000 "--pad-script="` (the call comes at field 11,199); then `loaded_data.py --pcsx2 work/pcsx2-compare/loaded/step-b-1-before --port <file>`.
- **Loaded data:** the port's RAM with `BT2_EE_CALL_RAM=<absolute file>:102ef8:1` and the starter's battle (`BT2_START_BATTLE=8,120,9,23 BT2_START_BATTLE_PLAYER=1`, field 531); `loaded_data.py --pcsx2 work/pcsx2-compare/loaded/step-b-1-before --port <file>`. In PowerShell an empty pad script is `"--pad-script="`.
- **Pictures:** `BT2_GPU_GS_SNAPSHOT="<flip>:<absolute path>.ppm;…"`; 60 fps: `BT2_SIXTY_FPS_SNAPSHOT`, `BT2_SIXTY_FPS=check`. Other tools: [TOOLS.md](../guides/TOOLS.md).

## Rules learned the hard way

- **Rebuild Release (all) before handing a build over;** a build fails to link while a game window is open.
- **Measure at the user's settings and content;** headless for processor work, the window for what the player sees.
- **60 fps pictures are judged by looking;** the difference score only picks pictures.
- **Every VU1 or VIF1 change keeps the gate's baseline** (`tools/gate/battle_run.py`).
- **The graphics device's lock couples every thread:** change the frame only at the flip, a readback or a picture shown.
- **Paths given to the probe are absolute** (the HD pack, snapshots, cards); the HD pack's path is its subfolder.
- **The Release probe links incrementally:** after editing a `bt2-ee-runtime` source, delete `build/probe/Release/bt2-entry-probe.ilk` before building (a target-only build once kept the old code), and check a new string is in the executable.
- **Shell heredocs corrupt backslashes;** write such files with the file tools.
- **PCSX2 sessions:** the software renderer on one thread (the null one stops at an assertion dialog in a versus battle; with threads it drew a draw's source half done); a stub's data on a page apart from its code (PCSX2 write-protects compiled code); ask only for checkpoints that will come, or end with `--until`.


## Native renderer, stage 2 (2026-12-06, stopped)

Stopped by the user the same day ([plan](../plans/graphics/NATIVE_RENDERER_PLAN.md), the note at its top). What was done
stays behind `BT2_GS_DRAW_LIST=census|check` (`runtime/gs/drawlist/`, `bt2-drawlist-tests`, `bt2-drawlist-bench`); ask
the user before removing it.
