# BT2 Recomp v0.3.2 for Linux

Fights at 120 and 240 pictures a second, real ultrawide, and picture settings that take effect at once. **The game is
not included**: you need your own disc image of the USA version (SLUS-21441) as an `.iso` file.

## Updating

If you have v0.3 for Linux, the launcher offers **Update** on its first screen: press it, then **Ready**. Your saves,
settings and disc stay as they are; your 60 fps battles setting becomes a battle frame rate of 60. Or install it as
v0.3 is installed: unpack `BT2-Recomp-v0.3.2-linux-x64.tar.gz` and run `./install.sh` in that folder.

## What is new

- **Battle frame rate: 30, 60, 120 or 240.** Fights still run at 30 frames a second, as on the PS2; 60, 120 and 240
  draw pictures between them, so motion is smoother while the fight itself is unchanged. 120 and 240 need a display
  that fast and a strong PC: a picture that is not ready in time is left out, and the game never slows down for them.
  The frame rate limit caps them (a 144 limit gives 120). The pictures between frames need the next frame, so a button
  shows about 27 ms later than at 30 with Low input lag; for the quickest response keep 30.
- **Aspect ratio "Screen":** exactly your screen's shape, ultrawide included (3440 x 1440, 2560 x 1080 and others),
  besides 4:3, 16:9, 16:10, 21:9 and 32:9.
- **HUD in proportion (beta, off by default):** at a wider shape the fight's gauges, portraits and radar keep their
  shape at the screen's edges instead of being stretched. In story mode it can move text and the map's place names, so
  it is off until it is made sure.
- **Menus at 4:3** (on): at a wider shape, menus, films and loading screens are shown at the game's own shape with bars
  at the sides instead of stretched.
- **Settings as tabs**, like the Tenkaichi 3 port's: Video, Effects, Audio, Controls, UI and Misc; L1 and R1 (Q and E,
  Page Up and Page Down) move between them, in the launcher and over the game. "Skip the intro" (Misc) starts at the
  main menu with your save loaded.
- **Picture settings take effect at once** in the in-game menu (Escape, or the PS button), even in the middle of a
  fight: resolution, aspect ratio, battle frame rate, frame rate limit, VSync and variable refresh. In v0.3 they waited
  for the next start.
- **Continuous HD outline:** above 1x the fighters' ink outline no longer breaks into dashes on level edges (shoulders,
  the top of the hair): the game finds edges only between side-by-side pixels, and the outline now also follows those
  above and below. "HD outline" (Effects): Continuous, As the game (the old look), or Off.
- **Resolution** names what it draws: 1x (640 x 448), 2x (1280 x 896) or 4x (2560 x 1792), each also with smoother
  edges. 4x needs fullscreen or a window taller than 896 pixels.

## Fixed

- **Saves kept in one place:** every copy of the game on your PC (installed, unpacked elsewhere, built from the source)
  now keeps its memory cards in `~/.local/share/bt2-recomp/saves`. Before, a copy started from another folder had a
  card of its own, so a save seemed lost. Cards found next to another copy are copied there on its first start; a card
  with the same name and other saves is kept as "Card 1 (copy)", so nothing is lost or replaced.
- Turning 60 fps battles on while the game ran could freeze it.

## Known problems

- With "HUD in proportion (beta)" on, story mode's dialogue text and the map's place names can be moved apart.
- Menus that draw a 3D scene behind them stay wide and stretched.
- As in v0.3: opening the router's port by UPnP for online battles is not on Linux yet (forward the UDP port by hand),
  and online battles between a Linux and a Windows PC do not connect. With 60 fps battles on, the destroyed Namek stage
  can flicker. With HD textures, fighters under water are not in HD.

If something goes wrong, `user/last-run.log` in the game's folder (`~/.local/share/bt2-recomp` when installed)
describes what happened; please attach it to your report.

## Checking the download

`BT2-Recomp-v0.3.2-linux-x64.tar.gz.sig` is its Ed25519 signature by this project's release key (the public key is in
`runtime/host/release_key.h`). With this repository: `python3 tools/build/release_key.py --verify <archive>`.
