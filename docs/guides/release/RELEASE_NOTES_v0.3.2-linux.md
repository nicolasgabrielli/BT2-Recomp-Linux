# BT2 Recomp v0.3.2 for Linux

Fights at 120 and 240 pictures a second, real ultrawide, 8x resolution, a fine outline, the game's effects as
settings, the in-game menu over the running game, and picture settings that take effect at once. **The game is
not included**: you need your own disc image of the USA version (SLUS-21441) as an `.iso` file.

## Updating

If you have v0.3 for Linux, the launcher offers **Update** on its first screen: press it, then **Ready**. Your saves,
settings and disc stay as they are; your 60 fps battles setting becomes a battle frame rate of 60. Or install it as
v0.3 is installed: unpack `BT2-Recomp-v0.3.2-linux-x64.tar.gz` and run `./install.sh` in that folder.

## What is new

- **Battle frame rate: 30, 60, 120 or 240.** Fights still run at 30 frames a second, as on the PS2; 60, 120 and 240
  draw pictures between them, so motion is smoother while the fight itself is unchanged. 120 and 240 need a display
  that fast and a strong PC: a picture that is not ready in time is left out, and the game never slows down for them.
  The frame rate limit caps them (a 144 limit gives 120). With Low input lag the pictures between frames are drawn
  from the game's commands as soon as it has built them, about 25 ms before it sends them: at 8x and 120 the first
  picture of each fight frame comes about 40 ms sooner than without, and its own picture 35 to 45 ms sooner. "Lowest
  input lag" (Video) shows each fight frame's own picture early too (about 60 ms sooner), for fewer pictures a second
  at 8x.
- **Aspect ratio "Screen":** exactly your screen's shape, ultrawide included (3440 x 1440, 2560 x 1080 and others),
  besides 4:3, 16:9, 16:10, 21:9 and 32:9.
- **HUD in proportion** (on): at a wider shape the fight's gauges, portraits, timer, radar, combo counter, damage and
  the attacks' names keep their shape at the screen's edges instead of being stretched. The HUD is found by the game code
  that draws it, so story text and the story map stay as the game draws them.
- **Menus in proportion** (UI, "Menus"): at a wider shape the menus' pictures, titles, items and text keep their shape,
  spread across the screen toward its sides like the fight's HUD, the backgrounds widened behind them; films and
  loading pictures are shown at 4:3. "4:3" shows the menus at the game's own shape with bars at the sides, "4:3, blurred
  sides" fills those bars with the picture itself, blurred and darkened, and "Stretched" widens everything.
- **Fights at 120 and 240 never slow the game:** the pictures between frames go only into the graphics card's idle
  time, and a fight the card cannot keep up with lowers its frame rate a step and raises it again when it can (said in
  `user/last-run.log`). At 8x on an RX 9070 XT at 3440 x 1440 the setting 120 holds 120 through most of a fight and 90
  in its heaviest moments (109 on average over the test fight); at 240 (VSync off) 8x gives 120 to 150 and 4x 150 to
  180. "8x, smoother edges" stays at 60 at most.
- **Lighter in-between pictures** (Video, off by default): with 8x and a battle frame rate above 60, the pictures between
  the fight's frames are drawn at 4x while the fight's own frames stay at 8x. About twice as many fit: on an RX 9070 XT at
  3440 x 1440 the setting 120 holds 120 through the whole test fight, and 240 (VSync off) holds 150 through it (151 on
  average). Edges in those pictures are less smooth (small steps along the outline). Applies at once.
- **Less video memory and smoother high frame rates:** textures the renderer no longer needed were kept and made again
  whenever it skipped drawing; fixed, and at 4x the pictures between frames are now drawn beside the main ones (159 a
  second at the setting 240 on an RX 9070 XT at 3440 x 1440). The copies kept for the pictures between frames hold only
  what they use, freed memory is no longer kept around, the renderer's buffers are made at the size they use and the
  game's GS memory matches the resolution: 8x with lighter in-between pictures uses about 2.2 GB of video memory (3.1
  before), 4x 1.9, 1x 0.7, and about half a gigabyte less of the computer's memory. Resolution 8x chosen while playing
  now applies at once.
- **Settings as tabs**, like the Tenkaichi 3 port's: Video, Effects, Audio, Controls, UI and Misc; L1 and R1 (Q and E,
  Page Up and Page Down) move between them, in the launcher and over the game. "Skip the intro" (Misc) starts at the
  main menu with your save loaded.
- **Picture settings take effect at once** in the in-game menu (Escape, or the PS button), even in the middle of a
  fight: resolution, aspect ratio, battle frame rate, frame rate limit, VSync and variable refresh. In v0.3 they waited
  for the next start.
- **A fine outline:** above 1x the fighters' ink outline is a thin, smooth dark line that follows them all around,
  without the steps and dashes of the game's whole-pixel outline. "Outline" (Effects): Fine, Thick, As the game,
  Original (the game's own look) or Off.
- **The game's effects as settings**, as in the Tenkaichi 3 port (Effects): Distance blur (Original, Light, Off), Glare
  (the bloom over bright parts) and Depth tint (the haze by distance). They apply at once. With Distance blur off its
  blends are not drawn at all, which makes every picture lighter for the graphics card.
- **The in-game menu over the running game:** Escape (or the PS button) opens the menu over the game, which stays
  visible and moving behind it, so a change of the picture or the effects shows at once. The game goes on without your
  input: in a fight, pause it first with Start.
- **Resolution** names what it draws: 1x (640 x 448), 2x (1280 x 896), 4x (2560 x 1792) or, new, 8x (5120 x 3584) for
  ultrawide and 4K screens, each also with smoother edges. 4x needs fullscreen or a window taller than 896 pixels. 8x
  works on AMD graphics cards (others draw 4x) and draws 32 samples a pixel in a checkerboard: fights at 60 pictures a
  second and more on an RX 9070 XT at 3440 x 1440. "8x, smoother edges" draws 64, about 2.5 times the work: fights at 30.
- **Upscaling** (Video): how the picture is fitted to a screen of another size. "FSR 1" (AMD FidelityFX Super
  Resolution, the default), which rebuilds and sharpens the edges where the picture is enlarged, as 4x is across a 21:9
  screen, or "Sharp" (a Lanczos filter, as before). It applies at once and costs a fraction of a millisecond.
- **Smooth 2D art** (on): above 1x the game's text, HUD, menus and portraits are drawn from their pictures made four
  times as large on the graphics card, with diagonal edges smoothed instead of in pixel steps. It costs no measurable
  time.

## Fixed

- **Saves kept in one place:** every copy of the game on your PC (installed, unpacked elsewhere, built from the source)
  now keeps its memory cards in `~/.local/share/bt2-recomp/saves`. Before, a copy started from another folder had a
  card of its own, so a save seemed lost. Cards found next to another copy are copied there on its first start; a card
  with the same name and other saves is kept as "Card 1 (copy)", so nothing is lost or replaced.
- Turning 60 fps battles on while the game ran could freeze it.
- Above 1x, light blocks showed along the fighters' outline where they stand against the ground or dust.
- Above 1x the stage, the trees and the effects drawn with them were at the PS2's own resolution, with steps you could
  count, while the fighters were sharp; they are now drawn at the chosen resolution, and effects meet the ground without
  steps. Ki blasts and auras are no longer in blocks of the PS2's pixels either.
- Fights above 30 pictures a second place the pictures between frames where the graphics card can show them, step back
  up after a heavy moment and never draw more than the display shows.

## Known problems

- "HUD in proportion" has not yet been checked during super attacks' close-ups or in split-screen fights.
- Menus that draw a 3D scene behind them stay wide and stretched.
- As in v0.3: opening the router's port by UPnP for online battles is not on Linux yet (forward the UDP port by hand),
  and online battles between a Linux and a Windows PC do not connect. With 60 fps battles on, the destroyed Namek stage
  can flicker. With HD textures, fighters under water are not in HD.

If something goes wrong, `user/last-run.log` in the game's folder (`~/.local/share/bt2-recomp` when installed)
describes what happened; please attach it to your report.

## Checking the download

`BT2-Recomp-v0.3.2-linux-x64.tar.gz.sig` is its Ed25519 signature by this project's release key (the public key is in
`runtime/host/release_key.h`). With this repository: `python3 tools/build/release_key.py --verify <archive>`.
