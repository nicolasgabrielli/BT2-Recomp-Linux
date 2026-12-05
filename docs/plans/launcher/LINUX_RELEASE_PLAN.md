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
| Internal resolution 1x to 8x | Super-sampling 1x to 16x, which draws at 1x (640 x 448) or from 4x on at 2x (1280 x 896); the value now says which | done |
| 4:3, 16:9, 21:9 and wider, the fight not stretched | 4:3, 16:9, 16:10, 21:9, 32:9 (the setting "Aspect ratio"): the fight and the story map wider, menus and the HUD stretched | 2, done |
| Frame rate meter | The setting "Frame rate display" | done before |
| (FPS limit) | "Frame rate limit": 30, 60, 120, 144 or 240 pictures a second at most, or none; "VSync": auto, on, off | 2, done |
| Smooth motion: 60, 120 or 240 pictures a second in fights | 60 ("60 fps battles", one picture between two frames); 120 and 240 to do | 2b |
| Rebindable keyboard and controllers, two players | The same | done before |
| Clashes counted by Square | "Beam struggles by buttons" | done before |
| PCSX2 texture packs | "HD textures" | done before |
| The settings over the game (F1, START + SELECT) | The in-game menu (Escape, the PS button, both sticks or Start + Select) | done before |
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

### 2b: smooth motion at 120 and 240

The in-between picture of a 60 fps battle is the fight's next frame drawn from VIF1 data blended halfway between two
frames (`gs/gpu/in_between_frames.*`, `vu/vif1_blend.*`), about 12 to 15 ms of processor time each on the
developer's PC. 120 needs three pictures a frame and 240 seven: more than one thread can draw in a frame's 33 ms. The
work: the blend at any fraction, several in-between renderers working at once, their pictures timed a quarter or an
eighth of a frame apart. Measure first how far a second renderer thread goes.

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
