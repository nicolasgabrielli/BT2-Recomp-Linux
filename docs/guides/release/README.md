BT2 Recomp
==========

BT2 Recomp lets you play Dragon Ball Z: Budokai Tenkaichi 2 as a normal
Windows or Linux program. It is not an emulator: the game's own code has been
turned into a PC program.

The game itself is not included. You need your own copy.


What you need
-------------
- Windows 10 or 11, 64-bit; or Linux, 64-bit, with glibc 2.35 or newer
  (Ubuntu 22.04, Debian 12, Fedora, Arch, SteamOS and newer ones).
- A graphics card with Vulkan and up-to-date drivers. On Linux: your
  distribution's Vulkan driver (Mesa for AMD and Intel, NVIDIA's own for
  NVIDIA) and its Vulkan loader.
- A disc image (.iso file) of your own copy of the game. It must be the USA
  version, SLUS-21441. Other versions do not work; the game tells you if
  yours is not the right one.


Setting up on Windows
---------------------
1. Unzip this folder wherever you like, for example in Documents or in a
   Games folder. Don't put it in "Program Files".
2. Put your game's .iso file into the "data" folder.

That's all.


Setting up on Linux
-------------------
1. Unpack the archive, open a terminal in its folder and run:
       ./install.sh
   This puts the game in ~/.local/share/bt2-recomp and adds "BT2 Recomp" to
   your applications menu (and a bt2-recomp command). No password is needed.
   You can also skip this and start ./bt2-launcher from the unpacked folder.
2. Start BT2 Recomp and choose Play. The first time, a file window asks for
   your game's .iso file; it is checked and linked into the "data" folder
   (nothing is copied, so keep the .iso where it is).

To update: when a newer version is out, the launcher offers "Update" on its
first screen; press it, then press it again to restart into the new
version. Or unpack the new version and run its ./install.sh. Either way
your saves, settings and disc stay. To remove the game: ./install.sh --uninstall (your
saves stay in ~/.local/share/bt2-recomp until you delete that folder).


Playing
-------
1. Open the launcher (bt2-launcher.exe on Windows; BT2 Recomp in the menu
   or bt2-launcher on Linux).
2. If you like, look through Settings first. Then choose Play.

After the first time, you can open bt2-game (bt2-game.exe) instead. It skips
the launcher and starts the game straight away with your settings.

Keys to know:
- Escape opens the menu during the game. On a PlayStation controller, the
  PS button does the same.
- Hold Tab to fast-forward.

Controllers that work: Xbox controllers, DualSense, DualShock 4, and most
USB or Bluetooth gamepads. 8BitDo pads work in D-input or Switch mode.

To change the buttons, open the launcher and go to Settings > Controls.

To play against a friend on the same PC, plug in a second controller.

To change the volume, go to Settings > Sound. Music, voices and effects each
have their own slider.


Your saves
----------
Your saves are kept in the "saves" folder.

When you update to a new version, copy the "saves" folder into the new
version's folder, and your saves come with you.

To bring over saves from PCSX2 or a PS2, read SAVES.txt.


Extras
------
You find all of these in the launcher's Settings. None of them changes how
the game plays.

- HD textures: put a PCSX2 texture pack for this game in its own folder
  inside "data/textures" (data\textures on Windows). Then switch on HD
  textures in Settings > Effects.
- Resolution: 1x (640 x 448), 2x (1280 x 896), 4x (2560 x 1792, in
  fullscreen or a window taller than 896 pixels) or 8x (5120 x 3584, for
  ultrawide and 4K screens; AMD graphics cards only, others draw 4x; about
  five times 4x's work, so play fights at 30 with it). Chosen while playing,
  8x waits for the next start.
- Smooth 2D art (Effects, on by default): above 1x, the game's text, HUD,
  menus and portraits are drawn from their pictures made four times as large,
  with diagonal edges smoothed instead of in pixel steps.
- Outline (Effects): Fine (a thin, smooth dark line; the default), Thick,
  As the game, Original (the game's own, in pixel steps) or Off.
- Distance blur (Original, Light, Off), Glare and Depth tint (Effects): the
  game's post-processing, on or off as in the Tenkaichi 3 port.
- Battle frame rate: 30 (the original), 60, 120 or 240 pictures a second in
  fights, drawn between the game's own frames; the fight is unchanged.
- The in-game menu (Escape) opens over the running game: the picture settings
  (resolution, aspect ratio, battle frame rate, frame rate limit, VSync,
  variable refresh) and the effects change at once and show behind it, even
  in the middle of a fight. The game goes on behind the menu: in a fight,
  pause with Start first.
- Aspect ratio: 4:3 (the original), 16:9, 16:10, 21:9, 32:9 or Screen (your
  screen's exact shape, ultrawide included). The fight is
  shown wider, not stretched; the fight's gauges, portraits, timer, radar
  and combo counter keep their shape at the screen's edges (HUD in
  proportion, UI tab, on); the menus' pictures and text keep their shape too,
  spread across the screen toward its sides, while films and loading pictures
  are shown at 4:3 (Menus: In proportion, 4:3 with bars at the sides, 4:3
  with the picture blurred at the sides, or Stretched).
- Frame rate limit (30 to 240 pictures a second, or none) and VSync (Auto,
  On, Off) under Settings > Video. The game always keeps its
  own speed.
- Skip the intro (Misc): skips the logos, the opening film and the title screen, and
  goes straight to the main menu with your save loaded.
- Online battles against a friend on another PC: read ONLINE-SETUP.txt.


Known problems
--------------
This is an early version. Versus battles, the menus and saving have been
tested the most. The rest has been played less.

- Story mode has only been partly tested. Please tell us if something goes
  wrong in it.
- With 60 fps battles on, the destroyed Namek stage can flicker.
- With HD textures on, fighters under water are not shown in HD. A texture
  can also look wrong for a moment in the first fight.
- In online battles, the "press O to recover" message sometimes does not
  appear.


If something goes wrong
-----------------------
The file "user/last-run.log" (user\last-run.log on Windows) describes what
happened. Please attach it when you report a problem.

If you see "This disc image is not Dragon Ball Z: Budokai Tenkaichi 2 (USA,
SLUS-21441)", your .iso is a different version of the game, or it is
damaged.


What is in this folder
----------------------
(The programs end in .exe on Windows.)
- bt2-launcher: opens the launcher (settings, online battles, play).
- bt2-game: starts the game straight away.
- bt2-entry-probe: the game itself. The two programs above start it; you
  don't need to open it yourself.
- On Linux: install.sh (installs the game, see above) and lib (the SDL3
  library the programs use).
- data: your game's .iso file and HD texture packs go here.
- saves: your memory cards.
- user: your settings and the log of the last run.
- assets: pictures the programs use.
- README.txt, SAVES.txt, ONLINE-SETUP.txt: these guides.
- LICENSE.txt, THIRD-PARTY-NOTICES.txt, SOURCE.txt: license details.
