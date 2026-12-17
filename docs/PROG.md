# Current progress

BT2 Recomp is a port of *Dragon Ball Z: Budokai Tenkaichi 2* (USA version, SLUS-21441) to Windows, and in this fork
to Linux. The game's own code is translated into C++ and runs as an ordinary PC program, on a small layer that stands
in for the PS2. It is not an emulator. The [implementation plan](project/IMPLEMENTATION_PLAN.md) explains the approach.

<!-- progress-summary:start -->
![BT2 port status](progress/dashboard.svg?v=737ae6f2)

| Part of the game | Status | What this means |
| --- | --- | --- |
| Startup | ✅ Matches the original | The game starts and reaches its main loop. Its state at key moments is the same as in PCSX2. |
| Controller and memory card checks | ✅ Matches the original | The checks at boot work, and the "no memory card" message appears as on the PS2. |
| Films | ✅ Matches the original | The logo and opening films play with sound. Every picture is decoded exactly as PCSX2 decodes it. |
| Title and menus | ✅ Matches the original | The main menu, the Dueling menu and character selection behave exactly as in PCSX2. Every mode has been played. |
| Versus battle | ✅ Matches the original | A fight runs exactly as in PCSX2, frame by frame. All 130 fighters and all 16 stages have been run. |
| Story mode | 🟢 Tested | Partly played. All 200 story parts and 73 towns have been run. |
| Sound | 🟢 Tested | Music, voices and effects are mixed the way the game's own sound driver mixes them. Checked by listening. |
| Saves | ✅ Matches the original | Save files are identical, byte for byte, to the ones the original game writes. |
| Enhancements | 🟢 Tested | HD textures, super-sampling up to 16x (64x on AMD cards, new), smooth 2D art (new), widescreen, 60 fps battles, fast loading and quick start. |
| Online battle | 🟢 Tested | Two players on different PCs fight over the internet, joined by a code. Played between two homes. |

**Code:** all 11,139 functions of the game's main program, and the 494 in its `DBZP.BIN` file, are compiled to
native code. **Checks:** every change must pass the gate before it is committed: the unit tests, 31 comparisons of
startup with the original game, and a scripted fight whose result must equal a recorded one.
<!-- progress-summary:end -->

What the statuses mean ([full definitions](project/PROGRESS_TRACKING.md), [how each part was checked](progress/VALIDATION.md)):

- ✅ **Matches the original:** compared with the original game running in PCSX2, for the part described.
- 🟢 **Tested:** played or listened to on several PCs, but not compared with PCSX2.
- 🔵 **Runs:** reached by automated runs only.
- 🔧 **Incomplete**, ⛔ **Blocking**, ⏳ **Not reached yet.**

## Where things stand

Every mode of the game can be played. The current release is
[v0.2](https://github.com/oric212/BT2-Recomp/releases/tag/v0.2). It works with a keyboard, Xbox controllers,
DualSense, DualShock 4 and most other gamepads.

The port has been checked against the original game running in PCSX2, the PS2 emulator. The fight, the menus
checked so far and the PS2 services all match, and wherever something differs, the reason is known. The next
section has the details.

Besides the development PC, the port has been played on several other PCs, and online between two homes.

What remains are a few graphics glitches that players reported (see [Open reports](#open-reports)).

## Comparison with PCSX2

**How it was done:** PCSX2 runs the original game and pauses at a chosen moment. The port then loads PCSX2's exact
state from that moment, runs the same piece of game code, and the two results are compared byte for byte. Because
both start from the same state, any difference is a fault in the port and not a matter of timing.
The [comparison page](plans/validation/PCSX2_COMPARISON_PLAN.md) has the full plan and record.

| What was compared | Result |
| --- | --- |
| The fight's logic | Every step of a fight frame is identical, for 300 frames in a row and for a whole battle. |
| The fight's graphics | The graphics programs (VU1) leave identical memory, and all textures are identical. The finished pictures differ only by small rounding differences between the two renderers. |
| Memory when a fight starts | The fighters' and the stage's data are identical. Every other difference has a known, harmless cause. |
| PS2 services (disc, sound, memory card, controllers) | From boot to the title demo, every answer the game receives is identical or the difference is explained. |
| Menus | The main menu, the Dueling menu and character selection are identical. |
| Input lag | The game's own delay is the same. From button press to screen: 104 ms in the port, 108 ms in PCSX2. |

The comparison was finished on 2026-11-16, because it covers everything the port needs. Two optional items are left
for later: comparing the story map and a town, and adding the stored fight comparisons to the gate.

It found eight faults, all now fixed: three in how CPU instructions were translated (`sqrt.s` twice, and
`movn`/`movz`), one in the VU1 graphics programs, three in the answers of the port's PS2 services, and one in the
film decoder's rounding.

## Latest

- **2026-12-17 (evening): run-ahead.** A new setting, "Run-ahead" (Video, Linux, off by default), shows each fight frame
  a frame before the game draws it. A second copy of the game runs beside it without pictures or sound, fed the same input
  field by field, and at each fight frame it splits off a copy that runs two fields ahead with the input it had; the game
  draws the display list that copy reads. At 8x and 120 (the scripted fight), the first picture showing a frame comes 28 to
  34 ms before the game sends its list (11 ms before with "Lowest input lag") and the frame's own picture 6 to 11 ms before
  (1 to 6 ms after), at 88 to 92 pictures a second. Every frame run ahead was the game's own when the input did not change,
  its own pictures equal the original renderer's byte for byte, and the copy stays the same game over whole sessions. It
  costs about 42% of one processor core ([run-ahead plan](plans/ee/RUN_AHEAD_PLAN.md)).
- **2026-12-17: fights drawn from their display lists a frame early.** With Low input lag in fights above 30 fps, each
  fight frame's display list is read as soon as the game has built it, about 25 ms before it sends it, and its pictures
  between frames are drawn from it; each list is checked when the game sends it. At 8x and 120 (the scripted fight), the
  first picture showing a frame comes 6 ms before to 6 ms after the game sends its list (40 ms after before) and the frame's
  own picture 19 to 30 ms after (65 before), at 107 to 113 pictures a second (117 before). A new setting, "Lowest input
  lag" (off by default), draws the frame's own picture early too: -14 and 5 ms, at 88 pictures a second at 8x. The pictures
  equal the original renderer's, byte for byte ([responsiveness plan](plans/ee/RESPONSIVENESS_PLAN.md), step 7).
- **2026-12-16 (late night): less video memory, part two.** The renderer's buffers in the computer's memory are made at the
  size they use, its scratch buffers a quarter as large, the window enlarges the picture without copying it first, and the
  game's GS memory matches the starting resolution, growing when it is raised while playing (8x chosen while playing now
  applies at once): 8x with lighter in-between pictures uses 2.2 GB instead of 2.6, full 8x 2.8 instead of 3.1, 4x 1.9
  instead of 2.1, 1x 0.7 instead of 1.1, and about 560 MB less of the computer's memory at 8x, at the same speed
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), "less video memory, part two").
- **2026-12-16 (night): less video memory.** The copies of the game's state kept for the pictures between frames now
  hold only what those pictures use, the second renderer's memory matches its resolution, and the graphics library no
  longer keeps up to 600 MB of freed memory around: 8x with lighter in-between pictures uses 2.6 GB instead of 3.1, 4x 2.1
  instead of 2.6, 1x 1.0 instead of 1.4, at the same speed ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md),
  "less video memory").
- **2026-12-16 (evening): a memory leak fixed; 8x holds 150.** The renderer kept the images of textures it no longer
  needed whenever it skipped drawing, and made them again, filling the graphics card's memory in test runs and costing
  time in play. With it fixed, 8x with "Lighter in-between pictures" holds 150 pictures a second through a whole fight
  (151 to 153 on average at the setting 240, VSync off), and 4x reaches 159 (the second renderer now works beside the main
  one at 4x too) ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), "the issues fixed").
- **2026-12-16 (later): 8x at 150 with lighter in-between pictures.** A new setting, "Lighter in-between pictures"
  (Video, off by default), draws the pictures between the game's frames with 4x's samples while the game's own frames
  keep 8x's: a fight held 150 pictures a second up to its heavy stretch and 120 there (139 on average against 105), and
  120 through the whole fight at the setting 120. Edges in those pictures show small steps
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), "In-between pictures with fewer samples").
- **2026-12-16 (later): toward 240, the graphics card is the limit.** Measured where each extra picture's time goes,
  with a new sampling profiler for Linux: on this card the GPU's work per picture is the bound at every resolution (at
  8x about 7 ms a picture, so 240 would need half of that), not the processor. The second renderer's thread does a tenth
  less work (the effects' passes it checks are now taken once a frame), and the frame rate's governor lowers the rate
  by as many pictures as are missing instead of always to 150 (1x held 210 for several seconds). Letting its two
  threads overlap was tried and dropped: no gain at 8x, a loss at 1x. 240 is not reached
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-16, "Then").
- **2026-12-16: 8x holds 120 through most of a fight.** With the battle frame rate at 120, "8x" now shows 120 pictures a
  second from a fight's start to its heaviest stretch and 90 there (109 on average over the scripted fight on the
  user's display, against 84 to 95 before). Textures the renderer makes for every picture are now reused, so the video
  memory in use stays near 30% instead of filling; the frame rate's governor now counts the pictures that actually reach
  the screen; and three of the effects' passes cost less (the outline's darkening drawn natively, GS memory unchanged;
  the outline's band and edges faster; the far plane's ids left out while nothing reads them). At the setting 240, 8x
  settles at 120 to 150 and 4x at 150 to 180: 240 is not reached on this card (each picture needs more GPU time than eight
  a frame allow at 8x, and at 4x the second renderer's processor thread and many small GPU steps are the limit)
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-16).
- **2026-12-15: 8x up to 120 frames a second.** With the battle frame rate at 120, "8x" now draws as many pictures
  between the game's frames as the graphics card manages: on the user's 3440 x 1440 display, 120 a second in a fight's
  calmer stretches and 90 or 60 in its heavier ones (80 on average over the scripted fight; it never falls to 30 now).
  The picture costs less: with "Distance blur" off its blends are no longer drawn (GS memory unchanged, checked over
  1,500 flips), the picture is scanned out at half the height a 1440-line screen needs, and the second renderer works
  beside the main one at 8x. The frame rate's governor no longer counts freed memory the graphics library keeps for
  reuse as full. An even 120 through a whole fight does not fit this card with this renderer, and at 120 the game's own
  picture reaches the screen later than at 60 (about 41 against 14 ms after the flip); battles at 60 keep the lower
  latency ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-15, night).
- **2026-12-15: 8x at 60 frames a second.** "8x" now draws 32 samples per pixel in a checkerboard on the same 8 x 8 grid
  instead of 64: every row and column of the grid keeps samples, so on a 3440 x 1440 screen the picture matches the
  64-sample one (a mean difference under 1 of 255 levels) for 40% of the work, 7.3 against 18.3 ms of GPU a fight frame.
  Measured fullscreen on the user's display: the whole scripted fight at 60 pictures a second, none left out. The
  64-sample mode stays as "8x, smoother edges" (30 in fights). The fight's frame rate also stopped falling to 30 for a
  full "video memory" that was only the small heap the processor writes through
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-15).
- **2026-12-15: effects without pixel blocks.** Above 1x a ki blast on the ground was in blocks of the PS2's pixels and
  an aura showed a faint grid of them: the renderer took the blast's flat quads for menu elements and coloured them once
  per PS2 pixel, and the port's own drawing of the glow did the same. Both now colour every sample, for about 2% more GPU
  time ([image quality plan](plans/graphics/IMAGE_QUALITY_PLAN.md), item 11).
- **2026-12-15: FSR 1 for a clearer picture.** A new Video setting, "Upscaling": FSR 1 (AMD FidelityFX Super
  Resolution) rebuilds and sharpens the edges where the picture is enlarged to the screen, as the 4x picture is across
  a 21:9 screen; it is the default, the user's choice after the comparison pictures ([image quality plan](plans/graphics/IMAGE_QUALITY_PLAN.md),
  item 10). An edge filter (SMAA) was not added: at 4x and 8x every edge is already super-sampled (item 7).
- **2026-12-15: effects meet the stage without steps.** The stage's depth lost its super-samples when the game wrote a
  byte into its top, so the fighters, dust and effects drawn after met the ground in steps of the PS2's pixels even at
  8x. It now keeps them through the whole frame (a paraLLEl-GS change and a fix in a native pass); at 1x nothing changed
  ([image quality plan](plans/graphics/IMAGE_QUALITY_PLAN.md), item 9).
- **2026-12-06 (afternoon): the stage at the full resolution.** At 8x the stage, trees and effects looked like the PS2's
  own resolution while the fighters were sharp: one pass of the game (its depth copied into the frame through 16-bit views)
  made the renderer drop every sample drawn before it. A pass of the port's own now keeps them. At 4x it costs nothing
  (143 pictures a second as before); at 8x pictures cost 14.5 ms of GPU, so fights there stay at 30. Alternatives to
  paraLLEl-GS were researched: none is reachable in days ([image quality plan](plans/graphics/IMAGE_QUALITY_PLAN.md),
  item 8; [smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md)).
- **2026-12-06: smoother fights from cheaper pictures; the native renderer stopped.** The user stopped the native
  renderer (weeks of work) and asked for the game to run at the frame rate the graphics card gets. The pictures between
  the game's frames now follow what the card manages instead of fixed places that left gaps, the frame rate steps back
  up after a heavy moment, and no more pictures are drawn than the display shows (150 a second on a 175 Hz screen). Each
  picture costs less: half the state copied, and at 8x the fine outline's two passes about 7 times cheaper (5.3 to 1.4
  ms of GPU), with GS memory unchanged. The video memory at 8x no longer fills (the second renderer's image pool and the
  frames in flight cut), and a card that falls behind gets the pictures back after a rest instead of losing them for
  the session. Measured at 3440 x 1440 and 175 Hz: 4x went from 114 to 143 pictures a second (gaps under 14 ms); 8x
  holds 60 in lighter stretches and 30 in heavy ones (it was 30 throughout)
  ([smooth motion plan](plans/graphics/SMOOTH_EVERYWHERE_PLAN.md), 2026-12-06).
- **2026-12-05 (late night): the combo counter and damage in proportion; menus with blurred sides.** At 21:9 the
  fight's "HITS!" counter and damage numbers kept being stretched: they are drawn by two functions of the game apart from
  the rest of the HUD, now found and laid out too. "Menus" gets every option shown before choosing: "4:3, blurred
  sides" fills the bars beside a 4:3 menu with the picture itself, blurred and darkened. On the user's "blurry stage":
  with Distance blur Off the stage is sharp at 4x and 8x; what stays coarse is the game's own low-resolution foliage.
- **2026-12-05 (late night): menus in proportion on wide screens.** At 21:9 and other wide shapes the menus' titles,
  items, characters, text and buttons keep their shape, spread across the screen toward its sides like the fight's HUD,
  with the backgrounds widened behind them; films and loading pictures are shown at 4:3. The port finds each element
  in the game's drawing and how much of its texture is visible, so no screen needs its own rules. Checked on the title
  screen, the main menu, Dueling, the character select, Options and Evolution Z. The setting "Menus" (UI) also offers
  4:3 with side bars and Stretched ([release plan](plans/launcher/LINUX_RELEASE_PLAN.md), 2c).
- **2026-12-05 (late night): fights at 120 and 240 no longer slow the game.** At 8x and 240 a player's fight ran at half
  speed and filled the graphics card's memory. The extra pictures now go only into the card's idle time, its memory is
  freed as soon as the card is done with it, and a fight the card cannot keep up with lowers its frame rate a step
  instead of slowing down. Measured at 3440 x 1440: 4x and 240 at full speed with 3.4 GB of video memory (was 14 GB),
  4x and 120 with every picture; 8x drops to 30 pictures a second on this card
  ([release plan](plans/launcher/LINUX_RELEASE_PLAN.md), 2b).
- **2026-12-05 (night): a fine outline, the effects as settings, the menu over the running game.** The fighters' outline
  is a thin, smooth dark line by default ("Outline: Fine"; the game's whole-pixel copies, which made it step, are
  replaced), with Thick, As the game, Original and Off. The Effects tab turns the game's post-processing off as the
  Tenkaichi 3 port does: Distance blur (Original, Light, Off), Glare, Depth tint, all applied at once. The in-game menu
  opens over the running game, which stays visible behind it ([plan beyond 4x](plans/graphics/QUALITY_BEYOND_4X_PLAN.md),
  item 7). Not yet seen by the user. Then the light blocks along the fighters' outline against the ground are gone: the
  depth buffer keeps its samples where the game copies the material ids into it (native pass `alpha-to-depth`). All of
  this day's work is in v0.3.2-linux, built again and installed on the developer's PC; not yet published
  ([release notes](guides/release/RELEASE_NOTES_v0.3.2-linux.md)).
- **2026-12-05 (evening): the HUD in proportion, for real.** At wider shapes the fight's gauges, portraits, timer, radar
  and combo counter keep their shape at the screen's edges, while story text, the story map and other 2D stay as the
  game draws them: the HUD's packets are now found by the game code that writes them (four functions), not guessed from
  the drawing, which had torn story text apart. "HUD in proportion" is on by default
  ([plan beyond 4x](plans/graphics/QUALITY_BEYOND_4X_PLAN.md), item 5). Not yet seen by the user.
- **2026-12-05 (evening): smooth 2D art.** Above 1x the game's text, HUD, menus and portraits are drawn from their
  pictures made four times as large on the graphics card, with diagonal edges smoothed instead of in pixel steps
  ("Smooth 2D art", on by default; the fight's gauges and the menus' portraits show it most). Done as the renderer
  caches each texture, so nothing pops in and it costs no measurable time
  ([plan beyond 4x](plans/graphics/QUALITY_BEYOND_4X_PLAN.md), item 4). Not yet seen by the user.
- **2026-12-05 (evening): 8x resolution.** The renderer draws 64 samples per pixel on AMD graphics cards: the setting
  "Resolution" has 8x (5120 x 3584) for ultrawide and 4K screens, sharper edges than 4x where the picture is wide. The
  renderer's core summed only 16 of a pixel's samples (the first try drew the stage dark); fixed in a paraLLEl-GS patch,
  with the port's own passes (outline, glow, depth of field, under water) on the 8 x 8 grid and a window filter that
  makes a large picture smaller without skipping lines. About five times 4x's work: for fights at 30
  ([plan beyond 4x](plans/graphics/QUALITY_BEYOND_4X_PLAN.md), item 2). Not yet seen by the user.
- **2026-12-05: settings as tabs, saves in one place.** The settings window has tabs like Tenkaichi3Decomp's (Video,
  Effects, Audio, Controls, UI, Misc, L1/R1); on Linux every copy of the game keeps its memory cards in one folder; the
  larger picture work left is [planned](plans/graphics/QUALITY_BEYOND_4X_PLAN.md).
- **2026-12-05: real ultrawide.** The aspect ratio "Screen" takes the display's own shape (such as 3440 x 1440), and the
  fight's HUD can keep its proportions at the screen's edges ("HUD in proportion", a beta, off by default); menus, films and
  loading screens are shown at 4:3 with side bars ([release plan](plans/launcher/LINUX_RELEASE_PLAN.md), "2c"). Built
  with 120 and 240 fps as v0.3.2-linux ([release notes](guides/release/RELEASE_NOTES_v0.3.2-linux.md)).
- **2026-12-05: fights at 120 and 240 pictures a second.** The setting "Battle frame rate" (30, 60, 120, 240) draws 1, 3
  or 7 pictures between two of the fight's 30 frames a second, the fight itself unchanged; measured at 120 with every
  picture on time and at 240 with 97.5% ([release plan](plans/launcher/LINUX_RELEASE_PLAN.md), "2b").
- **2026-12-04 (night): picture settings change while the game runs.** The user's report on v0.3-linux: 21:9, a higher
  resolution and 60 fps chosen in the in-game menu did nothing until the next start. Now the resolution (1x, 2x, 4x),
  the aspect ratio, 60 fps battles, the frame rate limit, VSync and variable refresh change at once, also mid-fight
  ([release plan](plans/launcher/LINUX_RELEASE_PLAN.md), "Applied while the game runs"). Built as v0.3.1-linux
  ([release notes](guides/release/RELEASE_NOTES_v0.3.1-linux.md)).
- **2026-12-04: the first Linux release, v0.3-linux, is built.** A package for Linux with glibc 2.35 or newer, an
  installer, the disc chosen at the first start, updates checked and signed, aspect ratios up to 32:9, a frame rate
  limit and VSync ([release notes](guides/release/RELEASE_NOTES_v0.3-linux.md)). Published as the GitHub release
  [v0.3-linux](https://github.com/nicolasgabrielli/BT2-Recomp-Linux/releases/tag/v0.3-linux).
- **2026-12-04: the game runs on Linux.** The runtime, the GPU renderer, the launcher and the in-game menu build with
  GCC or Clang, with SDL3 for the window, input and sound and FreeType for the menus' text; Windows builds as before.
  The game's code was generated and built on Linux from a fresh checkout, and the gate's scripted battle gives exactly
  the Windows result (VU1 hash `aeff76be1011da3b`). The tests pass (33 of 33), quick start works, and the game runs in a
  window with sound at the PS2's speed. Not yet tried on Linux: playing by hand, HD textures, 60 fps, online
  ([Linux port plan](plans/linux/LINUX_PORT_PLAN.md)).
- **2026-11-28: the game starts without a sound device.** A player's game closed at once with code 1
  ([issue 5](https://github.com/oric212/BT2-Recomp/issues/5)). Windows reported no playback device, and the game
  refused to start without one. It now runs without sound and writes "Sound off" and the reason in its log. The same
  happens if the device goes away during play. The HD textures named in the report were not the cause.
- **2026-11-16: v0.2 released.** Voices were far too quiet. They are now mixed the way the game's sound driver mixes
  them, with each voice's own volume and position, and they have their own volume slider. The release also adds the
  DualShock 4 and generic gamepads, and it was tested on several PCs and online.
- **2026-11-16: more controllers.** The DualShock 4 and generic gamepads (for example 8BitDo pads in D-input mode)
  now work alongside Xbox controllers and the DualSense. Two players can use any mix of them.
- **2026-11-16: comparison with PCSX2 finished.** The last unexplained differences at the start of a fight were
  explained or fixed; the film decoder now rounds the way PCSX2 does. PCSX2 can now press buttons from a script and
  reach the menus by itself; the main menu, Dueling and character selection match.
- **2026-11-13: v0.1 released.** The first download, with a player's guide and a list of known problems. It added
  **Quick start**, which goes straight to the main menu with your save loaded.
- **2026-11-12 and 13: the fight compared with PCSX2.** The fight's logic and graphics match. Four translation
  faults were fixed, and after three fixes the services' answers match from boot to the title demo.
- Older entries: [December](progress/2026-12.md), [November](progress/2026-11.md), [October](progress/2026-10.md).

## Open reports

Problems that players reported and that are not fixed yet:

- At 60 fps, the **destroyed Namek** stage still flickers, even after the lava fix
  ([60 fps plan](plans/graphics/HIGH_FRAME_RATE_PLAN.md)).
- With HD textures, **Frieza over the ocean** shows a doubled outline, broken lines and blocky water
  ([HD textures plan](plans/graphics/HD_TEXTURES_PLAN.md)).
- With HD textures, **characters under water** are drawn without them (same plan).
- Online, **"Press O to recover"** sometimes does not appear. No fault has been found in the port yet. It would help
  to know which fighters, which attack and which side ([online plan](plans/online/ONLINE_BATTLE_PLAN.md)).
- A texture looked wrong once in the first fight with HD textures. It has not happened again.

**Not yet tried by a player:** the new controllers (DualShock 4, 8BitDo in D-input mode), online between two PCs with
the release download, Low input lag, Variable refresh rate, beam struggles by buttons, and a second controller.

## Measurements

Measured on one PC (Core i9-10900K, Radeon RX 9070 XT) with the Release build, during a fight with every
enhancement on. More in the [performance findings](reference/PERFORMANCE_FINDINGS.md).

| What | Result |
| --- | --- |
| Game speed | 29.97 frames a second, the PS2's own speed, including during super attacks. |
| 60 fps battles | One extra picture between each two game frames, 6.3 ms to draw. |
| Processor time for the game | 10 to 14 ms of each 33 ms frame. |
| Graphics card time | 6 ms a frame with no enhancements; 8 to 10 ms with 16x super-sampling, HD textures and widescreen. |
| Button press to screen | 104 ms with Low input lag on (PCSX2: 108 ms); 111 ms at 60 fps; 133 ms with Low input lag off. |
| Memory | 0.7 to 0.85 GB of RAM, and 0.8 to 1.2 GB of video memory. |

## Parts of the port

For developers: the PS2's parts, and how the port handles each one.

| Part | Status | What it is, and how the port handles it |
| --- | --- | --- |
| EE CPU and kernel | 🟢 Tested | The PS2's main processor and its system calls. Every game function is compiled to native code. Floating-point rounding and register sizes were checked against PCSX2. Threads, semaphores and interrupts are handled natively. |
| IOP services | ✅ Matches the original | The PS2's second processor handles the disc, files, controllers, memory card, sound and the CRI middleware. The port answers these requests itself and runs no IOP code. Its answers equal PCSX2's from boot to the title demo ([plan](plans/iop/NATIVE_SERVICES_PLAN.md)). |
| GS and display | 🟢 Tested | The PS2's graphics chip. Its commands are drawn on your graphics card by paraLLEl-GS, on its own threads. The outline, glow and depth-of-field effects have their own native passes. |
| GIF / VIF / VU | ✅ Matches the original | The paths that carry graphics data to the GS, and the VU1 vector unit that prepares it. The VU1 programs run natively, and VU1's memory equals PCSX2's in fight frames; the gate checks this. |
| IPU / video | ✅ Matches the original | The PS2's video decoder. Both films are decoded by the game's own Sofdec video library, with PCSX2's arithmetic. |
| Sound | 🟢 Tested | Music and voice streams (ADX) are mixed the way the game's CRI sound driver mixes them, and a native player plays the sound effects, at 48 kHz stereo ([plan](plans/sound/SOUND_OUTPUT_PLAN.md)). |
| Input | 🟢 Tested | Keyboard, Xbox controllers (XInput), and the DualSense, DualShock 4 and generic gamepads (HID). Buttons can be changed in the launcher and in the in-game menu. |
| Memory card | ✅ Matches the original | Each memory card is a folder on the PC. Saves are byte-identical to the original's ([plan](plans/memory-card/MEMORY_CARD_PLAN.md)). |
| Disc and files | ✅ Matches the original | The game is read from your disc image. Its archive table and its `DBZP.BIN` file load byte-identical to the original. |

## Next

1. **Linux:** play it on Linux (the launcher, controllers, the enhancements), a gate that runs without the original
   developer's PCSX2 captures, then online and a release package ([Linux port plan](plans/linux/LINUX_PORT_PLAN.md), "Next").
2. **The open reports** above, as players give more detail.
3. **Picture and speed:** an edge filter, less processor and graphics load at 60 fps, and shorter input lag.
   These wait for the go-ahead.
4. **Later:** HD versions of the textures the HD pack lacks, upscaled by the port
   ([plan](plans/graphics/TEXTURE_UPSCALING_PLAN.md)), and an automated run of every fighter on every stage.
5. **Decisions for the project owner:** a matchmaking server and rollback for online play.

[Active handoff](progress/ACTIVE_PASS.md) · [Validation record](progress/VALIDATION.md) · [components.json](progress/components.json) · [Reference architecture](reference/REFERENCE_ARCHITECTURE.md) · [Runtime layout](guides/RUNTIME_LAYOUT.md) · [Tools](guides/TOOLS.md)
