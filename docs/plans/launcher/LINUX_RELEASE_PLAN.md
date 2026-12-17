# Linux release and the Tenkaichi 3 port's features

Asked by the user on 2026-12-04: executables to publish, an installer, options for the resolution and an FPS limiter,
and the features of the Tenkaichi 3 port ([z3xox/Tenkaichi3Decomp](https://github.com/z3xox/Tenkaichi3Decomp), "T3"
below), with the README's instructions. Their choices the same day: the FPS option is both a frame rate limit with
VSync and T3's smooth motion; all of T3's larger features (the updater, mods, lobbies with rollback, an OpenGL
renderer); releases built in a container for glibc 2.35, as T3's are.

T3 is a decompilation port: its game code is C written by people, its renderer its own. This port runs the game's
recompiled code on paraLLEl-GS. Features are taken over by what they do for the player, never by T3's code (its
`src/` is decompiled game code: not to be copied; its `port/` is AGPL-3.0, this project GPL-3.0).

## Where each feature stands

| T3 | This port | Phase |
| --- | --- | --- |
| Releases for Linux and Windows, built in a container (glibc 2.35+) | Linux: `tools/build/release_linux.py` (Ubuntu 22.04 container, SDL3 shipped). Windows: `tools/build/package.py` | 1 |
| A setup window: choose the disc image, it is checked, Play | The launcher's Play asks for the disc image the first time (the desktop's file dialog), checks it is SLUS-21441 and links it into `data`; `install.sh` puts the game in the applications menu | 1 |
| Internal resolution 1x to 8x | "Resolution": 1x (640 x 448), 2x (1280 x 896), 4x (2560 x 1792), each also with smoother edges; changed while the game runs | 2, done |
| 4:3, 16:9, 21:9 and wider, the fight not stretched | 4:3, 16:9, 16:10, 21:9, 32:9 and "Screen" (the display's own shape, 3440 x 1440 say): the fight and the story map wider, menus and the HUD stretched | 2, done |
| Menus at their true shape (Widescreen, beta) or 4:3 with side bars | The fight's HUD in proportion at the screen's edges ("HUD in proportion", on); "Menus": In proportion (each element at its shape, spread across the screen), 4:3 with side bars, or Stretched | 2c, done |
| Frame rate meter | The setting "Frame rate display" | done before |
| (FPS limit) | "Frame rate limit": 30, 60, 120, 144 or 240 pictures a second at most, or none; "VSync": auto, on, off | 2, done |
| Smooth motion: 60, 120 or 240 pictures a second in fights | "Battle frame rate": 30, 60, 120 or 240 (1, 3 or 7 pictures between two frames), changed while the game runs | 2b, done |
| Rebindable keyboard and controllers, two players | The same | done before |
| Clashes counted by Square | "Beam struggles by buttons" | done before |
| PCSX2 texture packs | "HD textures" | done before |
| The settings over the game (F1, START + SELECT), applied at once | The in-game menu (Escape, the PS button, both sticks or Start + Select) over the running game, the game seen behind it; the picture settings and the effects apply at once | 2, done |
| The Effects tab: outline, glow, depth tint, distance blur | Outline (Fine, Thick, As the game, Original, Off), Smooth 2D art, Distance blur (Original, Light, Off), Glare, Depth tint | 2, done |
| The settings window's tabs (Video, Effects, Audio, Controls, UI, Online, Mods, Tech, Misc, Cheats), L1/R1 | Settings as tabs Video, Effects, Audio, Controls, UI, Misc, L1/R1 (Q/E, Page Up/Down), in the launcher and over the game | 2d, done |
| An updater: checks GitHub, downloads, checks the signature, restarts into the new version | The same (Linux releases): `host/updater.h`, "Update" on the launcher's first screen | 3, done |
| Stages and songs from outside the disc | To do | 4 |
| Lua script mods drawing over the picture | To do | 4 |
| Online: lobbies by a six-letter code through a matchmaking service, spectators, rollback, chat; Linux and Windows together | Online by a connection code, lockstep, no server; Linux and Windows apart (each refuses the other's program) | 5 |
| An OpenGL renderer for machines without Vulkan | To do (paraLLEl-GS is Vulkan only) | 6 |
| Cheats: "Unlock everything" | Not planned yet | - |

## Phase 1: the release (2026-12-04)

- **The build:** `python3 tools/build/release_linux.py --disc <iso>` builds in the container `tools/build/linux-release/Containerfile`
  (Ubuntu 22.04, GCC 12, SDL3 3.4.22 from its pinned release) into `build/release-linux` with `-DBT2_PORTABLE_LINUX=ON`
  (libstdc++ and libgcc linked in, `lib/` next to the programs searched first), runs the unit tests there, then the
  gate's battle run with the result on this PC (its hash must equal the recorded one), then packages it.
- **The package:** `dist/BT2-Recomp-<version>-linux-x64.tar.gz`: the three programs, `lib/libSDL3.so.0`, the assets,
  `install.sh`, the guides, the license and notices. `package.py` refuses a program that needs a glibc newer than 2.35.
  The system gives the Vulkan driver and loader, FreeType and fontconfig, which every desktop Linux has.
- **Installing:** unpack, then `./install.sh` (to `~/.local/share/bt2-recomp`, a menu entry with the icon, a `bt2-recomp`
  command; again over an older copy updates it, `--uninstall` removes it, saves and settings stay), or start
  `./bt2-launcher` where it was unpacked.
- **The first start:** Play asks for the disc image (`host/disc_chooser.h`): the desktop's file dialog, the executable on
  the image checked by size and hash (`ee/guest_image.h`), the image hard-linked into `data` (a symbolic link when it is
  on another drive). A wrong image is refused, saying why.
- **Publishing** (a GitHub release of this fork) is the user's word, as upstream's were.
- **Built (2026-12-04):** `v0.3-linux` (tag, local), `dist/BT2-Recomp-v0.3-linux-x64.tar.gz` (24 MB, 27 files) and its
  signature, by the user's key (`release_key.py --create`; the public half committed). In the container: GCC 12 built
  everything in about 4 minutes, 35 of 35 tests passed (the GPU test skipped: no GPU there). On this PC with the
  container's programs: the battle run's hash `aeff76be1011da3b`, the baseline. The package from a clean folder:
  `install.sh` into a throwaway home (menu entry, icon, command; SDL3 from `lib/`, no system C++ library needed), the
  runtime to its 600-flip budget and the launcher from the installed folder; in Ubuntu 22.04 (glibc 2.35) the libraries
  resolve, the launcher runs and makes its folders, and without a Vulkan driver the runtime stops with the reason.
  Found and fixed on the way: a renderer that never started crashed the runtime at exit (`GpuGsBackend::ready`).
  Release notes: [RELEASE_NOTES_v0.3-linux.md](../../guides/release/RELEASE_NOTES_v0.3-linux.md).

## Phase 2: picture options (2026-12-04)

- **Aspect ratio** (`ee/game_patches.cpp`): the 16:9 patch's nine words (PCSX2's database, and the story map's projection
  the port added) scaled for each shape: widths and horizontal scales times k, the two loaded factors divided by k, with
  k the shape over 4:3. The factors are loaded by LUI, so they are the nearest floats with a 16-bit upper half (within
  0.3%). Checked: a fight at 21:9 shows more of the scene at the sides, the fighters in proportion.
- **Frame rate limit** (`ViewerWindow::setPictureLimit`, `BT2_PICTURE_LIMIT`): a picture of the game sooner than its
  share of a second after the last one shown is not shown; the game keeps its pace.
- **VSync** (`BT2_VSYNC`, `gs/gpu/gpu_window_presenter.cpp`): on (FIFO), off (IMMEDIATE), or the port's choice (MAILBOX on
  Linux, the DXGI flip model on Windows).

### 2b: smooth motion at 120 and 240 (2026-12-05)

The in-between picture of a 60 fps battle is the fight's next frame drawn from VIF1 data blended halfway between two
frames (`gs/gpu/in_between_frames.*`, `vu/vif1_blend.*`). The plan's worry, that one thread cannot draw seven a frame,
did not hold on the developer's PC (a 1x fight): a picture takes 4.5 ms of the worker's time, so one worker draws them.

- **How:** the setting "Battle frame rate" (`battle_fps = 30|60|120|240`; older files' `sixty_fps = 1` read as 60) gives
  1, 3 or 7 pictures a frame (`InBetweenFrames::pictures`). The first is drawn as the frame comes, at t = 1/(n+1); after
  the flip the same recorded frame is drawn again at k/(n+1) from the main renderer's state at its start, reusing the
  pairings the first one found (`drawOthers`, `drawAt`). Each goes to the window at once and is shown k/(n+1) of a frame
  after the flip's own picture (the presenter times in-between pictures from the last picture of the game's own). One
  that could not be ready by its time is left out: by the worker (from its recent drawing time), or by the window when it
  would go out more than half an interval late. The frame rate limit caps the count (a 144 limit: 3).
- **Found and fixed:** on the compute queue the window's copy of each picture waited about 7 ms behind the next picture's
  scanout (which waits for its work there): at 120 the window fell behind and caught up in bursts, the flip's own
  pictures 30 to 43 ms apart (seen by the user as a sped-up fight in a test window). With 3 or 7 pictures the second
  renderer works on the graphics queue: copies under 2 ms, every picture on time. 60 keeps the compute queue. A state
  copy now moves only GS memory's slices in use (dynamic super-sampling made the buffer 144 MB at every resolution);
  60 fps check mode stays pixel-exact at 1x and 16x. Turning the pictures off while the worker was handing one over
  crashed (its handler read the cleared global); the handler holds its own object.
- **Measured** (Release, a scripted CPU fight at 1x, 900 flips, in a window on a 175 Hz display, `BT2_PRESENT_TIMES`):
  120: 870 frames all with 3 pictures, 120 presents a second, none late, the flip's pictures 33.37 ms apart. 240: 736 of
  870 frames with all 7 (117 with 6), up to 240 presents a second, 2.5% of pictures left out, the flip's pictures 30.00 a
  second. Switching 60, 120, 240, 30 during a fight works. The battle run unchanged (`aeff76be1011da3b`). Not measured
  yet: higher resolutions with 120 and 240, HD textures, other PCs. Not yet seen by the user in play.
- **The user's play at 8x, 21:9, 240 (2026-12-05: "the performance is terrible"):** watched live, the game used 11.8 GB of
  the card's 16 and 1.7 GB more in system memory, thousands of "will exceed memory budget" warnings, in-between pictures
  of 20 ms (the longest 805 ms). Reproduced with the CPU fight fullscreen at 3440 x 1440 (`BT2_SETTINGS_CHANGE` with the
  user's settings): 8x and 240 ran the game at 27 to 42 fields a second; even 4x and 240 at 34 to 55 for the fight's first
  half, 14.4 GB of video memory. Found, by logging every large image the device made and by sampling the game thread's
  stacks (`eu-stack`, the probe preloaded with a library that allows it): (1) each in-between picture makes about 62 MB
  of new images at 4x (two scanout images, two super-sampled textures of the frame), 240 MB at 8x, freed only when the
  device's frame context comes round again (8 of them, at the game's flips): gigabytes waited to be freed; (2) the worker
  judged lateness by its own clock, so pictures queued up on the GPU behind each other and the game's frames behind them;
  (3) at 120 and 240 the flip's own picture waited on the game's thread for its first in-between partner, about 17 ms
  after the flip, past the field's deadline: the game lost that time each frame (56% of the game thread's samples).
  **Fixed:** Granite frees a past frame context's images, buffers and memory as soon as its work is done
  (`tools/graphics/gpu/granite_reclaim_completed_frames.patch`); the pictures after a frame's first are drawn only into the
  GPU's idle time (`GpuGsBackend::markGpuPoint`, `gpuPassedPoint`: a fence after the last picture and after the main
  renderer's last frame) and stop in time for the next frame's first picture; past the deadline the flip's own picture is
  shown by the presenter at its time (`presentRendererAt`) while the game goes on; and a fight whose frames the GPU does
  not finish in time (8 of the last 32 flips) lowers its frame rate a step for the session, 240, 120, 60, then 30, said in
  the log. **Measured** (the same fight, fullscreen 3440 x 1440, 21:9): 4x and 240: 59.94 fields a second throughout,
  3.4 GB of video memory, about 130 pictures a second (those the GPU has time for); 4x and 120: 59.94, 7,024 of 7,025
  pictures shown, 3.1 GB; 8x and 240: lowered to 30 within the first 150 flips (this card cannot draw 8x and in-between
  pictures at 21:9), 59.94 fields a second, no memory warning. Gate: 37/37 tests in Debug and Release, battle run
  `aeff76be1011da3b`.

### Applied while the game runs (2026-12-04)

The user's report on v0.3-linux: 21:9, a higher resolution and 60 fps changed in the in-game menu did nothing (they
were taken at the start only). Now the menu's every change goes to the runtime (`PlayerSession::on_picture_settings`,
`apply_picture_settings` in `probe/entry_probe.cpp`), outside online battles:

- **Aspect ratio:** every shape's patch taken off the game's memory (`revertGamePatch`: original words back where its
  words are), the new one put on, the window's shape changed. The factors are loaded by instructions the generated code
  reads from memory, so the next frame uses them.
- **Resolution:** paraLLEl-GS made with dynamic super-sampling (its GS memory for the starting resolution's samples, made
  larger when it is raised: `parallel_gs_less_memory.patch`, 2026-12-16; before, for 16 samples from the start, about
  144 MB a renderer), and `GpuGsBackend::setSuperSampling` changes the samples; their detail starts again from the
  game's pixels and fills in as it draws. 4x needs 16 samples and a picture shown taller than 896 pixels.
- **Frame rate limit, VSync, variable refresh:** the presenter changes its present mode at the next picture.
- **60 fps battles:** the second renderer made or ended while the game runs. Made mid-game it hung: its setup moves the
  shared device to a new frame, which waits for the main renderer's open command buffer, which closes only when the
  game's thread goes on. It is now set up while the main renderer and the presenter stand still
  (`GpuGsMirror::attachShared`), and leaves the main renderer's list the same way. Fight frames are counted in every
  player's session (they mark which frames get an in-between picture).
- **Checked** (Release, a scripted fight, `BT2_SETTINGS_CHANGE=<flip>:<setting = value>;...|<flip>:...`, the same
  function the menu calls): at flip 500 21:9 with 60 fps, a 144 limit and VSync on; at 900 back to 4:3 with 60 fps and
  VSync off. 389 in-between pictures drawn and all shown, none late; the 21:9 picture shows the scene in proportion.
  A second fight: at flip 500 16 samples with 60 fps, at 900 4 samples; the pictures 640 x 448, then 2560 x 1792 (the
  4x scanout, clean), then 1280 x 896, the in-between renderer made again at each resolution (all its pictures shown).
  The gate's battle run unchanged (`aeff76be1011da3b`), 35 of 35 tests in Debug and Release.
- Still from the next start: HD textures, low input lag, HD outline, light depth of field, button art, fast loading,
  quick start (each says so).
- **Built (2026-12-05):** `v0.3.1-linux` (tag on `8c13b12`, local), `dist/BT2-Recomp-v0.3.1-linux-x64.tar.gz` (24 MB,
  the same 27 files as v0.3) and its signature (valid): in the container 35 of 35 tests, on this PC the battle run's
  hash `aeff76be1011da3b`; installed into a throwaway home from the archive, the runtime ran to its 600-flip budget.
  The updater offers it to v0.3-linux (a different tag). Release notes:
  [RELEASE_NOTES_v0.3.1-linux.md](../../guides/release/RELEASE_NOTES_v0.3.1-linux.md). Publishing: the user's word.

### The screen's own shape (2026-12-05)

The user's display is 3440 x 1440 (43:18, wider than 21:9). "Screen" in "Aspect ratio" takes the shape of the display the
window is on (`ViewerWindow::screenSize`); `aspectPatch` makes the patch for any shape from 1:1 to 4:1 when first asked
for (the table's shapes matched by ratio, others named `aspect-<w>:<h>` and kept), and the runtime resolves
`aspect-screen` from the display. Checked: a fight in fullscreen switched to Screen at 4x: the patch for 43:18, the
scene in proportion; unit tests for 3440 x 1440, 1920 x 1080 (16:9's patch), 1024 x 768 (none) and refused shapes.

### 2c: the HUD and menus not stretched (2026-12-05)

At a wider shape the game's 2D (the fight's gauges and radar, the menus) is stretched with the picture.

- **Read from a fight's GS data** (flip 700 of the scripted fight, `BT2_GIF_DUMP` with each transfer's route logged by a
  temporary diagnostic): 4,886 transfers, 4,190 from VU1 (the scene, depth tested GEQUAL and written), 695 VIF1 DIRECT
  blocks, 1 PATH3. The 131 DIRECT draws into the scene's frame with the depth test ALWAYS and no depth writes are the
  HUD (gauges, portraits, timer, ki, radar: small quads at fixed places) and full-frame passes (blur, depth of field,
  fades: 32 sprites 16 pixels wide, full height). The other DIRECT draws test depth (placed in the scene) or go to other
  buffers (the radar's scratch).
- **The change** (`gs/cpu/hud_layout.*`, in `GsCommandSink`): a DIRECT transfer's draws of that kind are narrowed by the
  stretch (the shape's width over 4:3's) in a copy checked and handed on in its place, each primitive anchored to the
  left edge, the right edge or the middle by where its centre lies (within 1/40 of the width of the middle: the timer);
  primitives taller than half the frame and GIF tags whose 2D covers 90% of the width and half the height are left as
  they are. The scene's frame is learned from VU1's depth-written draws; the sinks learn the route from the VIF1 runs
  (`Route`). It acts after fight frames only (frames that waited for the fight's step), so menus are drawn as the game
  draws them. The 60/120/240 renderer's sink does the same with the same stretch.
- **Checked:** a fight at the Screen shape (43:18) at 4x: the gauges, portraits and radar round and at the screen's
  edges, the timer in the middle, the scene and the full-frame passes whole (the first try narrowed the passes' strips:
  stripes over the picture; now left as they are). 60 fps check mode pixel-exact with the HUD narrowed (flips 700 and
  800); the Dueling menu identical with and without the setting; unit tests (`bt2-hud-layout-tests`); the battle run
  unchanged. The setting "HUD in proportion" (More) applies at once.
- **The user's play (2026-12-05): a beta, off by default.** In story mode the rule tore the dialogue's text and the
  "EXIT?" panels into three columns (each glyph and panel anchored on its own), and on the story map it moved the place
  names, which are 2D drawn at points projected from the map (checked: story episode 0 at 21:9, with and without). The
  draws alone cannot tell such 2D from the HUD. The setting is now "HUD in proportion (beta)", off (`BT2_HUD_IN_PROPORTION=1`
  on; the first key `hud_in_proportion` is ignored, so files that had it on start with it off). A sound version needs the
  game's own HUD drawing found (its functions or their packets), not guessed from the draws.
- **The sound version (2026-12-05, evening):** the HUD's packets found by the code that writes them
  ([plan beyond 4x](../graphics/QUALITY_BEYOND_4X_PLAN.md), item 5): only they are narrowed, so story text and the map
  stay as the game draws them. "HUD in proportion" (UI) is on by default again, under a new key (`hud_proportional`).
- **Menus at 4:3** (2026-12-05): a frame without VU1's 3D scene (no depth-tested, depth-written draw: menus, films,
  loading screens) is shown at the game's own shape with bars at the sides after three such frames in a row, the wide
  shape back at the first frame with a scene (the sink counts the scene's draws, `ViewerWindow::setGameShape` places the
  picture; the window keeps its size). Each change is logged ("Picture shape at flip"). Checked: from the start into a
  fight the game's shape from flip 3 and wide from the fight's first 3D at flip 76; the Dueling menu at the game's shape
  throughout. Menus that draw 3D (a scene behind them) stay wide and stretched.
- **Menus in proportion** (2026-12-05, night; the user at 21:9 turned "Menus at 4:3" off as the menus looked stretched,
  and asked, chose "the menu spread across the width, like the fight's HUD" over 4:3 with bars or with blurred sides):
  the setting "Menus" (UI): In proportion (default), 4:3, Stretched (`menus = in_proportion|four_three|stretched`; the
  old `menus_four_three` key is left, `BT2_MENUS` for tool runs). The menus' 2D was studied in GS dumps of the main
  menu, Dueling, Options and Evolution Z: a few dozen textured quads and sprites, each in its own GIF tag with its
  texture uploaded just before, many of them 512 wide with only a part visible (titles, item names), backgrounds as one
  quad or as eight opaque tiles. In a menu frame (no 3D scene for three flips) `gs/cpu/menu_layout.*` rewrites each
  element in a copy of its transfer: backgrounds (visible across 90% of the width, or large and opaque) stay; an element at
  least half on a bar already placed (three times as wide as tall, four times its size) moves with it (an icon or a name
  on its bar, a roster's portraits); one with even margins away from the edge
  stays centred (the title screen's logo, a question); others go to the left edge (starting in the left quarter), the
  right edge (ending in the right quarter) or the nearer one, drawn `stretch` times narrower. The visible part comes from
  the texture's texels, read with a copy of GS memory and the CLUT (`GsTextureNames`), once per texture, palette and
  region. A run with no element to move for three frames (a film, a loading picture) is shown at 4:3. Checked at 21:9
  (pictures in `work/frames/menu-ultrawide/`): the title screen and its memory card question, the main menu, Dueling,
  Options, Evolution Z, the character select (each side toward its edge, the divider in the middle) and its "Normal,
  Custom, Evolution Z" choice; the intro films at 4:3. Tests: `menu-layout` (each rule, a texture visible in half).
  Menus over a 3D scene stay wide and stretched.
- **Every option** (the user, 2026-12-05: "I'd like all the options to be there"): "Menus" also has "4:3, blurred sides",
  the third choice of the pictures shown before deciding: the bars beside the 4:3 picture filled with the picture itself,
  made 128 then 24 pixels wide and stretched back (a soft blur of its colours), darkened to 55%
  (`gs/gpu/present_sides.*`, `shaders/present_sides.comp`; the window composes into its own image when the bars are
  filled, as for the in-game menu). GPU test: the picture's columns unchanged, a darkened red and blue beside a red and
  blue picture. Not yet seen in the window: the run's window did not come to the front for a screenshot.
- **Open:** story mode's screens, super attacks and other fights' HUD elements not yet looked at; Tenkaichi3Decomp's
  third choice, menus at their true shape across the whole picture.

### Release v0.3.2-linux (2026-12-05)

Built at the user's word with all of phase 2 (live settings, 120 and 240, Screen, the HUD in proportion, menus at 4:3):
the tag `v0.3.2-linux` (local) on `1807341`, `dist/BT2-Recomp-v0.3.2-linux-x64.tar.gz` (25 MB, the same 27 files) and
its signature (valid). The first container build stopped: GCC 12 needs `<bit>` included for `std::bit_cast` in the game
patch tests (GCC 16 brings it in by itself); fixed, the tag moved to the fix. In the container 36 of 36 tests, on this
PC the battle run `aeff76be1011da3b`; installed into a throwaway home from the archive, the runtime ran to its budget at
the Screen shape. v0.3.1-linux (built, never published) is superseded. Built again after the user's play (the tag moved
to `5d04f7e`: saves in one place, the HUD a beta, settings as tabs): in the container 36 of 36 tests, the battle run
`aeff76be1011da3b`, the signature valid, installed from the archive and run. Again with the continuous HD outline (the
tag on `1370e94`): the same checks passed. Again with 8x, smooth 2D art, the HUD from the game's code, the fine
outline, the effects, the menu over the game and the outline's blocks fixed (the tag on `5397960`, the notes updated): in
the container 37 of 37 tests, the battle run `aeff76be1011da3b`, the signature valid; installed on the user's PC over
v0.3-linux at their word (2026-12-05: "Instalalo"; the installed programs equal the package's, SDL3 from `lib/`). A first
build that night came out as `v0.3.2-linux-dirty` (the notes not yet committed) and was deleted. Built again with fights at
120 and 240 that never slow the game and menus in proportion (the tag on `969bf77`), then with the combo counter in
proportion and menus with blurred sides (the tag on `ed77dcf`): 38 of 38 tests, the battle run `aeff76be1011da3b`, the
signature valid; installed on the user's PC (the installed programs equal the package's). Built again for the user's
try with smoother fights (the tag on `448b8e1`, 2026-12-06: in-between pictures following the GPU, cheaper ink passes,
8x video memory in bounds), then on `1527ed8` (the stage kept super-sampled), then on `648e3bb` (2026-12-15: the stage's
depth kept super-sampled, replays not drawn, FSR 1 in the window; the notices carry FSR's MIT text), then on `fcce422`
(the effects shaded per sample), then on `2dda961` (FSR 1 the default upscaler), then on `fe1f01a` (8x as 32 samples, fights at 60), then on `b20ab50` (8x up to 120), then on `b3e8d1f` (8x holds 120 through most of a fight), then on `d7f742b` (the setting "Lighter in-between pictures"), then on `de5a9b4` (the memory growth fixed, 8x lighter at 150), then on `6c5f766` (less video memory), then on `f29993f` (less video memory, part two), then on `70fcb9c` (fights drawn from their display lists a frame early, the setting "Lowest input lag"; 41 tests), then on `72177c5` (the setting "Run-ahead"): 39 of 39 tests, the
battle run `aeff76be1011da3b`, the signature valid; installed (the installed programs equal the package's). Release notes:
[RELEASE_NOTES_v0.3.2-linux.md](../../guides/release/RELEASE_NOTES_v0.3.2-linux.md). Publishing: the user's word.

## Phase 3: the updater (2026-12-04)

- **What the player sees:** when the launcher of a release starts, it asks GitHub's API (`/repos/<owner>/<name>/releases/latest`,
  the repository from the build's `origin` remote) whether a newer release is out; one is offered as "Update" on the first
  screen. Pressing it downloads the archive and its signature, checks the signature, unpacks it; pressing again ("Ready")
  swaps the program's files and starts the new launcher. "Check for updates" (Settings, Game files) turns the check off.
- **What is safe:** only the program's files are swapped (the package's list, `Updater::program_files`); the disc, saves,
  settings and texture packs are not among them. The old files stay as `<name>.old` until the next start, and a failed
  swap puts them back. A development build (a version that is not a tag) never updates, nor a build in the repository.
- **The signature:** Ed25519 (RFC 8032) by Monocypher 4.0.3 (pinned, `tools/build/fetch_monocypher.py`) against the public
  key in `runtime/host/release_key.h`. `tools/build/release_key.py --create` makes the key (the private half in
  `~/.config/bt2-recomp/`, never in the repository), `release_linux.py` signs each archive (`<archive>.sig`, 64 bytes).
  With no key (all zero) the programs check for nothing.
- **Downloads and unpacking** go through the system's `curl` and `tar`.
- **Checked:** `bt2-release-check-tests` (RFC 8032's vectors, a changed message, key or signature refused, GitHub's answer
  read, which builds offer a release) and `bt2-updater-tests` (from start to finish without the network: a signed archive
  announced through `BT2_UPDATE_SOURCE`, found, downloaded, checked, swapped in, the new launcher started; another key's
  archive refused with nothing changed; saves and settings untouched; the next start tidies).
- **Open:** the user's key (`release_key.py --create`) and the first signed release; Windows (no release of this fork).

## Phase 4: mods

- **Stages and songs from outside the disc:** where the game keeps its stage and music lists and how it loads a stage's
  files and a song's stream has to be found first (the disc's archives, the stage select's tables).
- **Lua script mods:** Lua 5.4 (MIT) in the runtime, a mod's script run each field with what it may read of the fight
  (the fighters' health, ki, positions: their addresses found first) and a drawing call over the picture (the presenter's
  status image generalised). Mods change nothing of the fight, so they do not touch online play.

## Phase 5: online like T3

Lobbies by a short code through a small matchmaking service (a Cloudflare Worker the user deploys: their account), up to
eight places (two players, spectators), and rollback: the game's whole state saved each field and restored to replay
fields when the other player's buttons arrive late. The state is main memory (32 MB), the EE runtime, VIF1 and VU1,
the services' and the GS's state; saving it every field and replaying several fields within one needs measuring first.
Linux and Windows together need both built from the same source and hashed by it, not by their files.

## Phase 6: an OpenGL renderer

paraLLEl-GS draws with Vulkan compute; an OpenGL fallback is a second GS renderer (the removed CPU renderer was the
port's other one). Possibly the last phase: Vulkan is on every machine of the system requirements.
