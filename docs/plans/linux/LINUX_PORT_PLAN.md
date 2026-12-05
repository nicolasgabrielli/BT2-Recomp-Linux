# Linux port

This fork runs the same port natively on Linux (x86-64): the same generated game code, the same runtime and services,
the same GPU renderer. Only the host layer differs: the window, input, sound, clipboard, timing, the launcher's
process handling and the menus' text. Windows keeps building and behaving as before; nothing the game sees changes.

## Decisions (2026-12-04)

- **Compilers.** GCC (16) or Clang on Linux, MSVC on Windows. `CMakeLists.txt` gives GCC and Clang the meaning MSVC
  gives the code, which the game's results depend on: `-march=x86-64-v2` (the SSE4.1 intrinsics MSVC allows without a
  switch), `-ffp-contract=off` (no fused multiply-adds formed from separate operations), `-fno-strict-aliasing`
  (generated code reads guest memory through casts), `-fwrapv` (the EE's adds wrap), and `-frounding-math` on the
  sources that change the rounding mode for single operations (`ps2_fpu.cpp`, `vu1.cpp`; MSVC: their `fenv_access`
  pragma). Release is `-O2`, as MSVC's `/O2`.
- **Libraries.** SDL3 (3.4 or newer, for its PNG reader) stands in for the Win32 window, the Vulkan surface, the
  keyboard, every gamepad (Xbox, DualSense, DualShock 4, 8BitDo and the generic ones of SDL's database), the sound
  device (PipeWire, PulseAudio or ALSA), the clipboard and the launcher's logo. FreeType and fontconfig draw the
  menus' text. Everything else is the C++ standard library and POSIX.
- **Where the code is.** A Windows-only host header ends in `#else #include "host/linux/<name>.h"`: the Linux class
  has the Windows class's interface, in `runtime/host/linux/`. Headers that were Windows-only only because they used
  those classes (menus, launcher, in-game menu, player session) lost their guard. Small differences stay in place
  under `#ifdef _WIN32` (the frame pacer's sleep, the sockets' names, the fibers, the process start).
- **Keys.** The settings file stores Windows' virtual-key codes. Linux keeps them as the format, so a settings file
  moves between the systems unchanged: `host/linux/virtual_keys.h` reads each code from SDL's keyboard state (letters
  and digits by the keyboard's layout, as Windows' codes are, other keys by their place).
- **Menus.** The same renderer source (`host/menu_renderer.h`) draws on both systems: its GDI calls are done in software
  on Linux (`host/linux/gdi_drawing.h`). The system font stands in for Segoe UI (Noto Sans or DejaVu Sans).
- **The game's threads.** The EE's cooperative stacks are Windows fibers; on Linux they are `ucontext` contexts on a
  4 MB stack with a guard page (`ee/retained_ee_stack.cpp`). Both keep the floating-point control register per stack.
- **Presses between fields.** Windows reads the pads every millisecond on a thread; on Linux an SDL event watch records
  every key and button press as the window's events are pumped, so a tap shorter than a field still counts.
- **Presenting.** The GPU presenter makes the window's Vulkan surface through SDL; the instance asks for the Wayland
  and X11 surface extensions the system has. Pictures go out by MAILBOX (no tearing, the device not held), or
  IMMEDIATE where available with "Variable refresh rate", as Windows' DXGI flip model behaves.
- **The launcher.** Starts the runtime with `posix_spawn`, its messages in `user/last-run.log`; the game's window
  tells the launcher it has opened through a pipe (`BT2_WINDOW_SHOWN_FD`), since a program cannot look at another's
  windows on every Linux desktop.
- **Not on Linux yet, failing explicitly.** UPnP (the router's port is left to the player, as with a router without
  UPnP; STUN and hole punching still connect most players); the sampling profiler (`BT2_SAMPLE_PROFILE` stops the
  run and points to `perf record -g`).

## Status

Measured on one PC (2026-12-04): Ryzen 7 5700X3D, Radeon RX 9070 XT (RADV), CachyOS, Hyprland (Wayland), GCC 16.2.1,
SDL 3.4.22.

- **Builds:** Debug and Release, every runtime target, the tests and the player's programs, with paraLLEl-GS.
- **Unit tests:** 27 of 27 pass, among them the GPU renderer's on RADV, the frame pacer, the fibers, the FPU and VU1,
  and UDP hole punching on the PC.
- **Python suites of the gate:** pass, but `audio`, which needs `scipy` installed.
- **The launcher:** runs on Wayland, on X11 (XWayland) and headless; its screens drawn on Linux are in
  `work/frames/linux-menus/` (the menu tests' pictures, `BT2_MENU_PICTURES`).
- **The game on Linux (2026-12-04, the same evening):** generated from a fresh checkout on Linux (Ghidra 12.1.4 with
  the R5900 extension, PS2Recomp built here; 11,137 functions in the main program, 494 in `DBZP.BIN`, nothing left
  uncovered) and built by GCC (about 11,700 steps; 14 warnings, all unused labels in generated code).
  - **The gate's battle run equals Windows':** 5,100 flips from the boot through the menus into the scripted fight,
    VU1 hash `aeff76be1011da3b`, 2,140,194 VU1 starts (the baseline), 3,724 functions entered, every native VU1
    program verified against the interpreter (1,638,740 runs). The game's 3D output and the fight's course are the
    same as with MSVC on Windows.
  - **Quick start check:** passes (the save created, the progress structure equal to Continue by hand).
  - **Unit tests with the generated code:** 33 of 33 in Debug and in Release.
  - **In a window with sound:** 1,799 fields in 30 seconds (the PS2's 59.94 per second), the sound device never ran
    dry; pictures of the memory card question and the logos in `work/frames/linux-first-run/`.
- **Not run on Linux:** the gate's 31 comparisons with the original, which read PCSX2 captures that exist only on the
  original developer's PC (game-derived, never committed); playing with a keyboard or gamepad, the launcher's way into
  the game, HD textures, 60 fps battles, online battles.

## Next, in order

1. **Play (the user):** the launcher's way into the game, the keyboard and gamepads (Xbox, DualSense), fast forward,
   the in-game menu, quick start, 60 fps battles, HD textures; the user's look and listen.
2. **The gate on Linux:** `run_gate.py` runs the battle, the quick start check, the builds and the tests here, but its
   31 comparisons need the original developer's PCSX2 captures; the gate needs a way to run without them (or the
   captures made again with PCSX2 on this PC, `tools/pcsx2_compare/`).
3. **Online:** Linux with Linux. Linux with Windows does not connect today: both sides hash their program and refuse a
   different build (`probe/online_session.cpp`), and a Linux build always differs from a Windows one.
4. **UPnP on Linux** (an SSDP and SOAP client of the router's IGD service), the window's icon, and a release package
   for Linux (`tools/build/package.py` packages the Windows programs only).
