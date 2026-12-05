# BT2 Recomp v0.3 for Linux

The first Linux release of BT2 Recomp: *Dragon Ball Z: Budokai Tenkaichi 2* (USA, SLUS-21441) as a native Linux
program. It is not an emulator: the game's own code is compiled for the PC. **The game is not included**: you need your
own disc image of the USA version as an `.iso` file.

## Installing

1. Download `BT2-Recomp-v0.3-linux-x64.tar.gz` and unpack it.
2. In a terminal in the unpacked folder: `./install.sh` (no password needed). **BT2 Recomp** appears in your
   applications menu. Or skip installing and start `./bt2-launcher` where you unpacked it.
3. Start it and choose **Play**. The first time, a file window asks for your `.iso`; it is checked and linked into the
   game's `data` folder (nothing is copied).

**You need** a 64-bit Linux with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora, Arch, CachyOS, SteamOS and newer)
and a graphics card with a Vulkan driver (Mesa for AMD and Intel, NVIDIA's own driver for NVIDIA).

## What is new compared with the Windows v0.2

- **Linux:** the whole program runs natively (SDL3 for the window, sound and controllers). The game plays as the
  Windows build does: its scripted test fight, from the boot into a battle, gives exactly the same result.
- **Installer and first-start setup:** `install.sh` (menu entry, icon, `bt2-recomp` command, updates in place,
  `--uninstall`), and the disc chosen with your desktop's file window.
- **Updates:** the launcher tells you when a newer version is out and installs it for you after checking it is signed
  by this project. Your saves, settings and disc are never touched. (Settings, Game files: Check for updates.)
- **Aspect ratios:** 4:3, 16:9, 16:10, 21:9 and 32:9. Fights, cut-scenes and the story map are shown wider, not
  stretched; menus and the gauges are stretched.
- **Frame rate limit** (30 to 240 pictures a second, or none) and **VSync** (Auto, On, Off). The game keeps its own
  speed either way.
- **Super-sampling** now says which resolution it draws at.

## Controllers

Keyboard, Xbox controllers, DualSense, DualShock 4, 8BitDo and the other gamepads SDL knows. Every button can be
changed under Settings, Controls. Escape (or the PS button) opens the menu in the game; hold Tab to fast-forward.

## Known problems

- Opening the router's port by UPnP for online battles is not on Linux yet: forward the UDP port by hand if your friend
  cannot connect. Online battles between a Linux and a Windows PC do not connect.
- Story mode has been tested less than versus battles and the menus.
- With 60 fps battles on, the destroyed Namek stage can flicker. With HD textures, fighters under water are not in HD.

If something goes wrong, `user/last-run.log` in the game's folder (`~/.local/share/bt2-recomp` when installed)
describes what happened; please attach it to your report.

## Checking the download

`BT2-Recomp-v0.3-linux-x64.tar.gz.sig` is its Ed25519 signature by this project's release key (the public key is in
`runtime/host/release_key.h`). With this repository: `python3 tools/build/release_key.py --verify <archive>`.
