# Building BT2 Recomp from source

**Just want to play?** You don't need this page. Download the latest release from the [releases page](https://github.com/oric212/BT2-Recomp/releases) and follow its `README.txt`.

This page is for people who want to build the programs themselves or work on the project. Building takes a while the first time, and you need your own copy of the game: the build turns the game's code into C++ on your PC, and none of the game is in this repository.

> **Honest status:** the project is developed on one PC whose generated code and function map have grown over many passes. Nobody has yet tested a complete build from a fresh clone. The steps below are the right order, but expect to need the [developer tools guide](TOOLS.md) if a step stops. Reports are welcome.

**On Linux?** The steps are the same; [Building on Linux](#building-on-linux) at the end lists what differs.

## 1. Install the tools

- Windows 10 or 11, 64-bit.
- **Visual Studio 2022** with the "Desktop development with C++" workload.
- **CMake** 3.21 or newer, **Git**, and **Python** 3.10 or newer, all on your `PATH`.
- **Ghidra** with a JDK and the R5900 extension, for the one-time analysis of the game's code. The versions are listed in [`config/ghidra.lock.json`](../../config/ghidra.lock.json).

## 2. Get the code

```powershell
git clone https://github.com/oric212/BT2-Recomp.git
cd BT2-Recomp
```

All commands on this page run from this folder.

## 3. Add your game files

Make a folder called `rom` in the checkout. Git ignores it, so nothing in it is ever uploaded. Put these in it:

- your disc image of the **USA version (SLUS-21441)**, for example `rom/BT2-USA.iso`;
- `SLUS_214.41` and `SYSTEM.CNF`, copied out of the disc image with any tool that opens `.iso` files.

Check that they are the right version:

```powershell
python tools/verify_game/verify_game.py rom/SLUS_214.41 --system-cnf rom/SYSTEM.CNF
python tools/verify_game/verify_disc.py rom/BT2-USA.iso --executable rom/SLUS_214.41
```

Never commit your disc image, the game's files or anything made from them. See the [content rules](../project/LEGAL.md).

## 4. Fetch the open-source parts

These download pinned versions into the ignored `work/dependencies/` folder:

```powershell
python tools/ps2recomp/build_tools.py               # the recompiler (PS2Recomp)
python tools/graphics/textures/fetch_xxhash.py      # texture names for HD packs
python tools/graphics/gpu/fetch_parallel_gs.py      # the GPU renderer (paraLLEl-GS)
python tools/build/fetch_monocypher.py              # the updater's signature check (Monocypher)
```

## 5. Turn the game's code into C++

These steps were last run from a fresh checkout on 2026-12-04 (on Linux; the commands are the same on Windows).

1. **Analyse the game** with Ghidra (once):

   ```powershell
   python tools/ghidra/analyze_game.py --ghidra-home "C:\path\to\ghidra" --java-home "C:\path\to\jdk"
   ```

2. **Map and generate** the main program:

   ```powershell
   python tools/ps2recomp/prepare_map.py
   python tools/ps2recomp/generate_game.py --candidate-map work/bt2-generation/candidates.csv
   ```

3. **The overlay** (`DBZP.BIN`, a second program the game loads): take it from the disc, analyse, map and generate it:

   ```powershell
   python tools/ps2recomp/overlay_programs.py --extract rom/BT2-USA.iso
   python tools/ghidra/analyze_game.py --program dbzp --ghidra-home "C:\path\to\ghidra" --java-home "C:\path\to\jdk"
   python tools/ps2recomp/prepare_map.py --program dbzp
   python tools/ps2recomp/generate_game.py --program dbzp --candidate-map work/bt2-generation/dbzp/candidates.csv
   ```

4. **The interpreter and the kernel code.** The interpreter runs code the map does not hold yet; the two pieces of
   code the game copies into the PS2's kernel are generated from the executable:

   ```powershell
   python tools/ps2recomp/generate_interpreter.py
   python tools/ps2recomp/generate_kernel.py
   python tools/ps2recomp/generate_kernel.py --payload startup
   ```

5. **Configure the build** with the generated code, the kernel code and the GPU renderer:

   ```powershell
   python tools/build/msvc.py cmake -S . -B build/probe -G "Ninja Multi-Config" -DBT2_BUILD_GENERATED_PROBE=ON -DBT2_BUILD_KERNEL_PAYLOAD=ON -DBT2_BUILD_STARTUP_KERNEL_PAYLOAD=ON -DBT2_GPU_GS=ON
   ```

6. **Map the rest of the game.** The discovery loop maps every function the programs name, regenerates the C++ and
   builds the game's runtime:

   ```powershell
   python tools/ps2recomp/discovery_loop.py --map-all
   ```

Everything this makes stays in ignored folders (`game/generated/`, `work/`, `build/`).

## 6. Build the programs

Build Release (the build was configured in step 5, with the GPU renderer that draws the game's picture):

```powershell
python tools/build/msvc.py cmake --build build/probe --config Release
```

`tools/build/msvc.py` sets up the Visual Studio compiler for each command, so you don't need a Developer PowerShell.

The programs end up in `build/probe/Release`:

- `bt2-launcher.exe` opens the launcher;
- `bt2-game.exe` starts the game directly;
- `bt2-entry-probe.exe` is the game itself.

Put your `.iso` into the `data` folder next to them and start `bt2-launcher.exe`.

**How long it takes** (10-core PC):

| What changed | Release build |
| --- | --- |
| Everything (first build) | about 6 minutes |
| A runtime source file | about 15 seconds |
| Nothing | about 5 seconds |

Close the game before you rebuild: Windows can't replace a program that is running.

## 7. Check your build

The gate builds Debug and Release and runs every test, including a scripted fight checked against a recorded result:

```powershell
python tools/gate/run_gate.py --disc rom/BT2-USA.iso
```

It ends with `GATE PASSED` when everything is right.

## 8. Make a release package (optional)

```powershell
python tools/build/package.py
```

This makes `dist/BT2-Recomp-<version>/` and a zip of it: the programs, their runtime files and the player guides. It refuses to include anything from the game.

## Building on Linux

The port also builds and runs natively on Linux x86-64 ([Linux port plan](../plans/linux/LINUX_PORT_PLAN.md)). What
differs from the steps above:

- **Tools:** GCC or Clang with C++20 (tested with GCC 16 and Clang 23), CMake 3.21 or newer, Ninja, Git, Python 3.10
  or newer, and the development files of **SDL3** (3.4 or newer), **FreeType**, **fontconfig** and the **Vulkan**
  loader and headers. For example, on Arch-based systems:
  `sudo pacman -S base-devel cmake ninja sdl3 freetype2 fontconfig vulkan-icd-loader vulkan-headers`; on Debian and
  Ubuntu: `build-essential cmake ninja-build libsdl3-dev libfreetype-dev libfontconfig-dev libvulkan-dev`.
  The audio comparison tool needs `scipy` (`pip install scipy`). Ghidra runs with a Linux JDK.
- **Commands:** use `python3`. `tools/build/msvc.py` runs its command unchanged on Linux, so every command above
  works as written; you can also call `cmake` directly. Configure with Ninja's multi-configuration generator, which
  keeps the `build/probe/<config>` layout the tools expect:

  ```bash
  cmake -S . -B build/probe -G "Ninja Multi-Config" -DBT2_BUILD_GENERATED_PROBE=ON -DBT2_BUILD_KERNEL_PAYLOAD=ON -DBT2_BUILD_STARTUP_KERNEL_PAYLOAD=ON -DBT2_GPU_GS=ON
  cmake --build build/probe --config Release
  ```

- **Programs:** they have no `.exe`: `build/probe/Release/bt2-launcher`, `bt2-game` and `bt2-entry-probe`. Put your
  `.iso` into `data` next to them and start `bt2-launcher`.
- **A release package** for other Linux PCs: `python3 tools/build/release_linux.py --disc <iso>`, from a tagged commit,
  with Podman installed (it builds in an Ubuntu 22.04 container, so the programs run on glibc 2.35 and newer). Make the
  signing key once with `python3 tools/build/release_key.py --create` (and commit `runtime/host/release_key.h`), so the
  updater of each release can install the next ([release plan](../plans/launcher/LINUX_RELEASE_PLAN.md)).
- **Not on Linux yet:** opening the router's port by UPnP for online battles (forward it by hand if the other player
  cannot connect), the release package, and online battles between a Linux and a Windows PC.
- **Without the game's code:** before the game's code is generated, a configure with only `-DBT2_GPU_GS=ON` builds the
  runtime, its unit tests and the player's programs, so `ctest --test-dir build/probe -C Release` checks the Linux
  build on its own.
- **Ghidra on Linux:** the Linux archive of Ghidra 12.1.4 and a Linux JDK 25 (for example Eclipse Temurin's); build the
  R5900 extension with `gradle -PGHIDRA_INSTALL_DIR=<ghidra> buildExtension` in its pinned checkout and unzip it into
  `<ghidra>/Ghidra/Extensions/`.

## Where to go next

- [Developer tools](TOOLS.md): every tool and diagnostic in detail.
- [Runtime layout](RUNTIME_LAYOUT.md): where each part of the code lives.
- [Progress](../PROG.md): what works and what is being worked on.
