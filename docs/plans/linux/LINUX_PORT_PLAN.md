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
- **Not yet run, because the game's files are not on this PC:** anything with the game: the generated code built by
  GCC, the probe, the gate's comparisons and battle hash, sound, gamepads in play, online battles.

## Next, in order

1. **The game's files on the Linux PC:** `rom/` with the disc image, `SLUS_214.41` and `SYSTEM.CNF`; Ghidra with a JDK
   and the R5900 extension ([`config/ghidra.lock.json`](../../../config/ghidra.lock.json)).
2. **The pipeline on Linux:** `build_tools.py` (PS2Recomp builds with Ninja here), the Ghidra analysis, `run_pipeline.py`,
   `generate_interpreter.py`, `discovery_loop.py --map-all`. Expected trouble: GCC on the 11,000 generated units
   (warnings, build time, the link) and anything in them only MSVC accepts.
3. **The gate on Linux:** the 31 comparisons with the original and the battle hash (`aeff76be1011da3b`) must equal
   Windows'. A difference points first at floating point (contraction, rounding mode, a library function).
4. **Play:** the window and the GPU presenter, sound, gamepads (Xbox, DualSense), fast forward, the in-game menu, quick
   start, 60 fps battles, HD textures; the user's look and listen.
5. **Online:** Linux with Linux. Linux with Windows does not connect today: both sides hash their program and refuse a
   different build (`probe/online_session.cpp`), and a Linux build always differs from a Windows one.
6. **UPnP on Linux** (an SSDP and SOAP client of the router's IGD service), the window's icon, and a release package
   for Linux (`tools/build/package.py` packages the Windows programs only).
