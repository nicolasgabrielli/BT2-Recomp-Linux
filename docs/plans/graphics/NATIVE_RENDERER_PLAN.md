# Native renderer: the GS on the GPU's rasterizer, toward 240 pictures a second

**Stopped by the user on 2026-12-06** ("it no longer applies, we only optimize what we have"), after hearing it would
take 30 to 50 passes: smooth motion is made by cheaper paraLLEl-GS pictures instead
([smooth motion plan](SMOOTH_EVERYWHERE_PLAN.md), 2026-12-06). What was done of stage 2 stays behind `BT2_GS_DRAW_LIST`
(nothing runs without it): the GS front end and frame record in `runtime/gs/drawlist/` (`b09b972`), `check` with 0
register differences against the command sink over the CPU fight, story episode 0 and the battle run, draw and kick
counts equal `gif_dump_draws.py`'s, 0.97 ms a fight frame. The plan below is kept as it was written.

The user decided on 2026-12-06 that BT2-Recomp gets a native renderer like the Tenkaichi 3 port's. The GPU's own rasterizer draws the GS primitives the game sends, and the VU1 vertex programs run on the GPU. The aim is smooth motion up to 240 pictures a second at high resolution. paraLLEl-GS stays the default renderer and the reference while the native renderer is built beside it. It is replaced only by the user's decision (stages 11 and 12).

Three written proposals were reviewed for game-visible exactness, for the 240 goal and for delivery risk. This plan follows the one scored best overall: a GS-level hardware renderer behind the command sink, with GS memory kept as a 1x plane in GS layout and scaled surfaces as views of it. It takes these parts from the others:
- the fight-first order;
- a comparison per render pass that never lets differences add up;
- a processor-side census of the whole game;
- one frame record replayed for every picture;
- deterministic VU float rules on the GPU.

## Documents cited

Evidence is given as file name and line, or as section name.
- In this folder:
  - [SMOOTH_EVERYWHERE_PLAN.md](SMOOTH_EVERYWHERE_PLAN.md)
  - [NATIVE_FIGHT_RENDERING_PLAN.md](NATIVE_FIGHT_RENDERING_PLAN.md)
  - [HYBRID_RENDERING_PLAN.md](HYBRID_RENDERING_PLAN.md)
  - [HIGH_FRAME_RATE_PLAN.md](HIGH_FRAME_RATE_PLAN.md)
  - [QUALITY_BEYOND_4X_PLAN.md](QUALITY_BEYOND_4X_PLAN.md)
  - [IMAGE_QUALITY_PLAN.md](IMAGE_QUALITY_PLAN.md)
  - [GPU_COMPATIBILITY.md](GPU_COMPATIBILITY.md)
  - [GS_READBACK_PLAN.md](GS_READBACK_PLAN.md)
  - [VU1_PIPELINE_PLAN.md](VU1_PIPELINE_PLAN.md)
  - [HD_TEXTURES_PLAN.md](HD_TEXTURES_PLAN.md)
- Elsewhere in `docs/`:
  - [PERFORMANCE_PLAN.md](../ee/PERFORMANCE_PLAN.md)
  - [PCSX2_COMPARISON_PLAN.md](../validation/PCSX2_COMPARISON_PLAN.md)
  - [LINUX_RELEASE_PLAN.md](../launcher/LINUX_RELEASE_PLAN.md)
  - [ONLINE_BATTLE_PLAN.md](../online/ONLINE_BATTLE_PLAN.md)
  - [SOFDEC_PLAN.md](../video/SOFDEC_PLAN.md)
  - [IMPLEMENTATION_PLAN.md](../../project/IMPLEMENTATION_PLAN.md)
  - [REFERENCE_ARCHITECTURE.md](../../reference/REFERENCE_ARCHITECTURE.md)
  - [RUNTIME_LAYOUT.md](../../guides/RUNTIME_LAYOUT.md)
  - [TOOLS.md](../../guides/TOOLS.md)
  - [VALIDATION.md](../../progress/VALIDATION.md)
  - the monthly histories [2026-10.md](../../progress/2026-10.md), [2026-11.md](../../progress/2026-11.md) and [2026-12.md](../../progress/2026-12.md)
- [AGENTS.md](../../../AGENTS.md)

Code paths are relative to the repository root.
- `work/` paths are local analysis output, not committed.
- The Tenkaichi 3 port is cited from the user's checkout of Tenkaichi3Decomp (HEAD `48d66c1`). It was read for ideas only.

Resolutions use the launcher's names:
- 1x, 2x and 4x are pictures of 640 x 448, 1,280 x 896 and 2,560 x 1,792 (`LINUX_RELEASE_PLAN.md:19`).
- 4x is 4 x 4 samples per game pixel and 8x is 8 x 8 (`QUALITY_BEYOND_4X_PLAN.md:51-71`).

## The user's decision (2026-12-06)

**What was decided.** BT2-Recomp builds a native renderer like the Tenkaichi 3 port's:
- GS primitives are rasterized by the GPU;
- vertex programs run as GPU programs.

The goal is smooth motion up to 240 pictures a second at high resolution.

**Why.** paraLLEl-GS emulates the GS in compute shaders.
- At 4x, a fight frame costs 3.64 ms of GPU; at 8x it costs 17.46 ms (`SMOOTH_EVERYWHERE_PLAN.md:15-21`).
- Each in-between picture costs about 5.7 ms of processor time and about 9 ms of GPU at 4x (`SMOOTH_EVERYWHERE_PLAN.md:62-66`).
- 240 a second leaves 4.17 ms per picture (see "What is known").

**What it reopens.**
- **The user's decision of 2026-10-21 that paraLLEl-GS is the only renderer** (`AGENTS.md:16`, `IMPLEMENTATION_PLAN.md:13`, `2026-10.md:2803-2805`).
  - It answers item 6 of the plan beyond 4x, "a hardware-rasterised GS renderer ... only if 1 and 2 fall short" (`QUALITY_BEYOND_4X_PLAN.md:125-126`).
  - It also answers the smooth motion plan's "the user's call" (`SMOOTH_EVERYWHERE_PLAN.md:46-47`).
- **Two later decisions, each put to the user again when its stage is reached:**
  - The rule of 2026-11-03: a native pass must not take the in-between renderer off the async compute queue (`NATIVE_FIGHT_RENDERING_PLAN.md:18-20`). This comes up at stage 8.
  - The decision of 2026-11-02 against GPU skinning (`NATIVE_FIGHT_RENDERING_PLAN.md:14`). This comes up at stage 10.

**What stays.**
- The game steps 30 times a second. In-between pictures are interpolations, never extrapolations (`HIGH_FRAME_RATE_PLAN.md:5,15,21`).
- Nothing native touches the game's state, which the state hash checks (`NATIVE_FIGHT_RENDERING_PLAN.md:15`).
- Effects are recognised by GS state, never by guest PCs (`HYBRID_RENDERING_PLAN.md:13-17`).

**How this plan reads "like the Tenkaichi 3 port's".** It takes the port's two ideas:
- the GPU's rasterizer draws the GS output;
- an in-between picture is the recorded frame drawn again with blended data.

It does not take:
- the port's code, which is AGPL-3.0-only since `06e4671` (`SMOOTH_EVERYWHERE_PLAN.md`, "How the Tenkaichi 3 port does it");
- its dropped PS2 memory tricks and its approximations;
- its markers placed in decompiled code.

The main frame's VU1 stays on the processor:
- it costs 1.2 to 3 ms once per game frame (`PERFORMANCE_PLAN.md:80`);
- its output feeds the state hash, the gate's kick hash, `scene_draws` and the HUD's `scene_frame`.

GPU vertex programs serve the in-between pictures, where their cost is paid up to seven times a frame. Open question 5 asks whether the user wants the main frame's VU1 on the GPU too.

## What is known

### Costs today

Unless named otherwise, these are Release builds on the developer's PC: Ryzen 7 5700X3D, RX 9070 XT, Linux with RADV.

- **The main renderer per fight frame.** Measured with `BT2_GPU_PASS_TIMES` on the CPU fight, flips 900 to 1,400 (`SMOOTH_EVERYWHERE_PLAN.md:15-21`).
  - At 4x: 3.64 ms of GPU (shading 2.65, the port's native passes 0.98).
  - At 8x: 17.46 ms (shading 10.14, native passes 7.32).
- **paraLLEl-GS's cost is mostly fixed per frame.**
  - Shading over a fight is 3.73, 4.54 and 7.53 ms at 1, 4 and 16 samples per pixel (`PERFORMANCE_PLAN.md:89`).
  - 64 samples cost 15.9 ms against 3.4 at 16 (`QUALITY_BEYOND_4X_PLAN.md:51-71`).
- **An in-between picture at 4x and 240.**
  - It takes about 5.7 ms of the worker's processor time: VIF1/VU1 run again about 2 ms, and the second renderer's GS thread about 3 ms.
  - The GPU is 93 to 95% busy, which is about 9 ms of GPU per picture (`SMOOTH_EVERYWHERE_PLAN.md:62-66`).
  - At 1x it still takes 5.68 ms with the GPU 72% busy, so most of the cost does not depend on the samples (`SMOOTH_EVERYWHERE_PLAN.md:71-76`).
  - With one picture in flight, about 125 pictures a second are shown at 4x and about 180 at 1x. Video memory reaches 7.6 GB at 4x (`SMOOTH_EVERYWHERE_PLAN.md:80-83`).
- **Where the 9 ms go is not measured.** The candidates (`SMOOTH_EVERYWHERE_PLAN.md:67-70`) are:
  - the scanout;
  - the window's Lanczos resample of each 2,560 x 1,792 picture to 3,440 x 1,440;
  - the state copies;
  - the re-made textures.

  The second renderer and the presenter have no GPU timestamps.
- **Fixed costs that come with the second paraLLEl-GS.**
  - keepState copies GS memory: 144 MB at 16 samples, 530 MB at 64 (`runtime/gs/gpu/gpu_gs_backend.cpp:35-38`).
  - takeState then drops every texture with invalidate_vram (`runtime/gs/gpu/gpu_gs_backend.cpp:342-368`).
  - Each picture made 62 MB of images at 4x and 240 MB at 8x (`LINUX_RELEASE_PLAN.md:100-119`).
- **8x.**
  - An in-between picture takes 39.3 ms at 64 samples against 8.7 at 16.
  - 8x needs 64-lane subgroups, so it runs on AMD only (`QUALITY_BEYOND_4X_PLAN.md:51-71`).
  - At 8x, 21:9 and 240, the governor lowers fights to 30 (`LINUX_RELEASE_PLAN.md:100-119`).
- **The game's thread.**
  - VIF1 plus VU1 take about 2 to 3 ms a flip in a fight; VU1 alone about 1.2 ms (`PERFORMANCE_PLAN.md:80`).
  - The skinned programs take 0.52 ms per in-between picture (`NATIVE_FIGHT_RENDERING_PLAN.md:40`).
- **A frame's GPU work at 16x with HD.** This is an older measurement, from 2026-11-01 (`NATIVE_FIGHT_RENDERING_PLAN.md:26`).
  - About 52 render passes and 7.9 ms.
  - The fighters take 0.4 to 1 ms, the stage 0.75 ms and the outline 1.2 ms.
  - Each full-screen blended pass of the depth of field and effects takes 0.4 to 0.85 ms.
- **Latency.**
  - A main picture reaches the panel 6.9 ms after its flip.
  - With the in-between renderer's work ahead of it on the graphics queue, it took 16.7 ms. That was measured on Windows with an RX 6800 XT (`NATIVE_FIGHT_RENDERING_PLAN.md:20`).
  - At 120 and 240 the second renderer already works on the graphics queue, because on the compute queue the window's copies waited about 7 ms behind scanouts (`LINUX_RELEASE_PLAN.md:88-91`).
- **The 240 arithmetic.**
  - A fight frame is two NTSC fields, 33.37 ms (`runtime/gs/gpu/in_between_frames.h:122`).
  - 240 a second is 8 pictures per game frame, 4.17 ms each with everything included.

### How the Tenkaichi 3 port draws (ideas only, AGPL-3.0)

Read from its `port/` folder and documents, never its `src/` (`SMOOTH_EVERYWHERE_PLAN.md`, "How the Tenkaichi 3 port does it").

**Front end and deferred replay.**
- A processor-side front end walks the VIF1 chain and the GIF packets.
- It keeps 4 MB of GS memory, but only for uploads, texture decoding and palettes.
- It records each primitive with a pipeline key.
- At frame end it replays the list, one render pass per run of draws to the same target (its `docs/port/README.md:317-322`; `gs_draw.h:132-150`).

**Vertex programs.**
- Eight of the nine VU1 programs are recognised by their uploaded instruction count and replaced by vertex shaders.
- An interpreter stays as the reference and the fallback (`port/src/gs/gs_vu1.c:83-87, 505-781`).
- The shaders differ from the originals:
  - the GPU clips instead of the VU clipper;
  - the clipper's 0.5% enlargement is dropped;
  - ADC triangles are clipped rather than dropped;
  - the position is negated when w < 0 (its README.md:604-612).
- Program 0 against the interpreter: 587 of 917,504 pixels differ (its README.md:571-573).

**Targets.**
- Each target is 1024 x 1024 GS pixels times the scale, with three attachments:
  - RGBA8 colour, with alpha stored as 1.0 = 0x80;
  - an R8 attachment holding the exact alpha byte;
  - D32F depth.
- That is 144 MB per target at 4x, with 7 to 16 targets in a fight. Sizing targets by need is listed as not done (`gs_gpu.c:115-186`; its README.md:822-828, 2141-2145).

**GS state on the GPU.**
- Blending uses fixed-function factors, with 1+C taken as 1. A source alpha above 0x80 is premultiplied in the shader (`gs_draw.c:1045-1071`).
- The alpha test is an integer compare in the shader. Any fail mode other than KEEP turns the test off (`gs.frag:135-149`; `gs_draw.c:1443`).
- DATE reads a copy of the alpha bytes taken at each run of DATE draws, limited to the run's region. Stencil covers overlap inside a run (`gs_draw.c:1548-1641`; its README.md:734-739, 2122-2135).
- Partial FBMSK masks are ignored (`gs_draw.c:1086-1091`).
- Depth ties follow a floor(z)+0.5 rule. Writing fragment depth cost a quarter of the frame rate on an integrated chip, so draws that need no exact ties use a variant without it (its README.md:1500-1512, 1949-1969).

**Texture cache.**
- Textures are cached by content.
- The game re-uploads one address (0x2A00) dozens to hundreds of times a frame. Keyed by upload generation, 2,048 entries churned and decoding took about 30% of the time (its README.md:395-396, 464-467).

**PS2 memory tricks are dropped**, about 240 primitives per battle frame (`gs_draw.c:1204-1323`):
- 16-bit views;
- drawing into the depth page;
- reading a byte of a buffer as an 8-bit index.

Effects are placed by 52 hook call sites in decompiled game code (`port/src/gs_marker.c`).

**Processor cost.**
- Pipelines are created from a key file at start, because creating them at first use caused hitches of 46, 21 and 21 ms (its README.md:620-626).
- Issuing about 1,890 to 2,233 draws a fight frame took 1.7 to 2.3 ms on an i5 12th gen. Draws are never reordered (its README.md:1036, 1194-1197).
- OpenGL gave 14% fewer frames than Vulkan (its README.md:1305-1329).

**Smooth motion.**
- The finished list is replayed 1, 3 or 7 times with blended uniforms.
- Measured 60.0, 120.0 and 239.8 pictures a second at 2x.
- It is bound by one processor core, at about 243 a second (`SMOOTH_EVERYWHERE_PLAN.md:23-45`).
- Speed changes were proven by byte-identical screenshots. Nothing is byte-exact against the GS or PCSX2 (its README.md:1161-1163).

### BT2's VU1 programs

**Size and use.**
- `.vutext` holds 1,946 instruction pairs in nine program images (`readelf -S` of the local ELF; `tools/ps2recomp/runtime_census.py:240-258`).
- The census of the extended fight found 14 program keys with 1,720 pairs. Five of them carry about 94% of VU1 time (`PERFORMANCE_PLAN.md:70, 102`).
- That is about 1,600 starts a frame on average; one versus-fight frame had 2,664 (`HIGH_FRAME_RATE_PLAN.md:26`).

**The hand-written programs.**
- Three programs under six keys: skinned two lists, skinned one list, and the clipped strip.
- They ran 1,638,737 of the scripted fight's 2,140,195 starts (`runtime/vu/vu1_handwritten_registry.cpp:17-25`; `PERFORMANCE_PLAN.md:107`).
- The rest is a 428-pair strip variant (720 starts a run) and start stubs of 6 to 36 pairs (`PERFORMANCE_PLAN.md:111`).
- This Linux checkout has no generated translations, so those starts are interpreted (`CMakeLists.txt:199-203`).

**The skinned programs** (`runtime/vu/vu1_skinned_vertex_programs.cpp:60-157`):
- They blend two bones, project, take Q from a DIV and convert with FTOI4.
- They do no clipping. A triangle whose last three CLIP results hit the FCAND mask gets the caller's ADC marker.
- The first vertex's transform uses VF1-VF4 as the program before left them. VF30, VF31, VF18 or VF9, and VI13 also come from the caller (same file, `:34, 40-52`).

**The strip program** (`runtime/vu/vu1_triangle_strip_program.cpp`; `runtime/vu/vu1_triangle_clipper.cpp:15-205`):
- It emits per-vertex ST/Q, colour and XYZ.
- A triangle that crosses the view volume is first scaled about its centroid by the I value.
- It is then clipped against six planes in the order z−, z+, x−, x+, y−, y+.
- The result goes out as a fan in its own packet, sent before the strip.

**Two clipper facts are game-visible.**
- The clipper's centre is visible on screen: PCSX2 showed a wrong centre, which was fixed (`VALIDATION.md:72`).
- 107,223 triangles are clipped in the 5,100-frame run (`PERFORMANCE_PLAN.md:109`). The fans have no partner between frames (`NATIVE_FIGHT_RENDERING_PLAN.md:65`).

**Float and pipeline rules** (`runtime/vu/vu1.cpp:1-6, 40-49`; `runtime/vu/vu1_simd.h:10-23`):
- Round toward zero; denormals read as zero; infinities and NaNs clamped.
- Q is visible 7 cycles after DIV, and the clip flags 4 cycles after CLIP. The programs never read them inside those delays.

**What changes between frames.**
- About 100 unpacks: 95 bone blocks of 34 quadwords and 5 camera blocks of 12.
- About 150 DIRECT blocks.
- Vertex data does not change (`HIGH_FRAME_RATE_PLAN.md:26`).

**What does not pass through VU1.** Auras, dust, the sky, the radar, the HUD, the palette relighting and the full-screen chains are GS packets the game builds itself (`runtime/vu/gs_packet_blend.h:1-12`; `NATIVE_FIGHT_RENDERING_PLAN.md:72-76`).

**Not measured.**
- No VU1 census exists for story, menus or the tournament (`PERFORMANCE_PLAN.md:116`).
- Nothing shows any EE code reading VU1 memory back. No handler for 0x1100xxxx was found in `runtime/ee` or `runtime/vu`.

### GS features BT2 uses, ranked by difficulty for a GPU rasterizer

The counts come from four fight dumps read with `gif_dump_draws.py`:
- `work/frames/effects/f1799.txt` (CPU fight, flip 1,799);
- `work/frames/hud-beam/d999r.txt` (beam struggle);
- `work/frames/hud-story/d2099.txt` (story fight);
- `work/frames/hud/draws.txt` (flip 700).

A binary scan of five dumps adds the CLUT, PRMODECONT and XYOFFSET fields. Menus, the story map, films, loading, cut-scenes, the pause and the other modes were not dumped.

| # | Feature (per fight frame) | Why it is hard on a GPU rasterizer | Path in this plan |
|---|---|---|---|
| 1 | **Frame alpha used as data:**<br>• material ids, depth-of-field weights, ink strength<br>• DATE (DATM 0) with FBA on 538 draws at flip 1,799: each pixel blended once, so a draw reads alpha its own triangles wrote<br>• the HUD: alpha test EQUAL 0x53 with RGB_ONLY (4 draws), DATE with DATM 1 (10 draws)<br>• blend factors from destination alpha<br>(`HIGH_FRAME_RATE_PLAN.md:82`; `f1799.txt:13901-13904, 14041-14044`) | A GPU cannot read the attachment it draws into. Alpha is per-sample data and must never be averaged (`HYBRID_RENDERING_PLAN.md:53-54`). | A stencil mirror of alpha bit 7 for DATE. The exact path for RGB_ONLY and destination-alpha factors. |
| 2 | **GS memory read and written in other formats:**<br>• a Z16 view of the Z24 buffer drawn into a CT16 view of the CT32 frame, mask 0x3FFF<br>• T8H reads of the depth word's top byte and of the frame's alpha<br>• a CT32 alpha-only draw into the Z pages, with GREATER against that same memory<br>• CT24 reads with TEXA AEM (the shadow map)<br>• 0x2a00 in five roles<br>• the radar drawn into the Z pages at another width<br>(f1799 draws #2853-2860, #5691-5703; `IMAGE_QUALITY_PLAN.md:28,35`) | Fixed function has no view of one image through another swizzle. | Page holders and view mapping per sample. The exact compute path for writes through a view. |
| 3 | **Palettes the game draws:** 1,278 fighter T4 draws load their palette from pages 0x3C00 and 0x3AC0, drawn in the same frame. There are 2,600-4,000 CLD 1 loads with 74 bases (`HD_TEXTURES_PLAN.md:68`; `runtime/gs/cpu/gs_command_sink.cpp:262-265`). | The palette comes from GPU memory drawn earlier in the frame. | A CLUT ring copied from the reference sub-pixel. |
| 4 | **Palette textures filtered after the lookup:**<br>• T4 and T8 are about 98% of textured primitives<br>• every palette is CT32, CSM1, CSA 0<br>• TEX1 is 0x60 on 99.3-99.6% of textured draws<br>• every upload is CT32 and is read as T4 or T8 (`GS_TEXTURE_PLAN.md:31`) | Hardware filtering of index images is wrong. Decoding per (texture, palette) pair churns. | Index images cached by content. Palette lookup and GS bilinear filtering in the shader. |
| 5 | **Blending and partial writes:**<br>• 0101 on 45% of draws, 0121 FIX 0x80 on 35%, 2021 FIX 0x80 on 19%, 0201 on 1-11%<br>• rare: 1022, 0221, 0111, 2011, 0211, 2001<br>• COLCLAMP 0 (wrap) on 3-4 draws<br>• per-bit CT16 masks on 5 draws | The GS truncates with >>7 where fixed function rounds. Fixed function cannot wrap and has no bit masks. | Fixed function where its result equals the GS's or is within ±1 level. The exact path otherwise. |
| 6 | **Depth:** Z24 only, at 0x1c00. GEQUAL on 60-85% of draws. The cel layer (1,278 strips) ties the base layer at equal depth (`NATIVE_FIGHT_RENDERING_PLAN.md:45`). | Interpolation differs. Ties must compare exactly. | D32 holding z/2^24. Identical inputs tie. An integer floor only where a measurement asks for it. |
| 7 | **Rasterization rules of 1:1 copy chains:**<br>• XYOFFSET shifts of +0.5, +1 and ±1 pixel<br>• sky fans reaching past ±1,024 px (109-222 draws)<br>(`HIGH_FRAME_RATE_PLAN.md:83`) | The GS samples at the pixel's corner and a GPU at its centre. Vulkan requires only that a shared edge is covered once; it does not fix which side. | Viewport x·S + 0.5. A coverage conformance test per driver. Sprites on the exact path. |
| 8 | **Render-to-texture and persistence:**<br>• depth-of-field 2:1 and 4:1 chains, glare ping-pong, shadow map, ink chain, palette relighting, radar, under water<br>• the glare buffers 0x3f40 and 0x3f80 are read before they are written (f1799 #2876, #5719) | Targets must persist and alias like GS memory. | Surfaces persist across frames. |
| 9 | **Rare but game-visible:**<br>• readbacks: the store-image routine 12 times; the fight opening's 344 KB five times; the intro's end, CT24 512 x 224 twice<br>• films upload 16 x 448 strips into the displayed buffer<br>• AA1 lines, in the radar only (7 draws, 75 kicks)<br>(`GS_READBACK_PLAN.md:19`; `NATIVE_FIGHT_RENDERING_PLAN.md:58`; `GPU_COMPATIBILITY.md:13`; `SOFDEC_PLAN.md:36`) | Readbacks enter EE state. | A 1x resolve at the reference sub-pixel. Uploads into surfaces. AA1 checked against paraLLEl-GS. |

**Never seen** in about 187,000 kicks:
- fog, dithering, mipmaps, PABE, SCANMSK;
- TEX2 or TEXCLUT writes; CSM2; CSA≠0; CLD 2-5;
- T4HL, T4HH, CT16S, Z16S, Z32, or a Z16 depth buffer;
- points, the HIGHLIGHT modes, REGION_REPEAT;
- local->local transfers;
- a draw sampling the memory it renders into.

**Load per fight frame:**
- 3,223-6,807 draws (a draw is a run ended by a PRIM write or a state change: `tools/graphics/gpu/gif_dump_draws.py:133-163`);
- 31,650-56,151 vertex kicks;
- 47-56 render-target switches;
- 1,344-2,797 texture or palette changes and 1,310-2,743 blend, test or mask changes;
- 187-349 uploads (1.7-2.1 MB).

### Past attempts and why they stopped

| When | What | Result | Why it stopped | Evidence |
|---|---|---|---|---|
| 2026-10-21 | The CPU GS renderer | The Release startup run took 19.1 s with it and 2.3 s GPU-only. | Removed: it was the bottleneck. | `GPU_RENDERING_PLAN.md:3,104,107`; `2026-10.md:2803-2805` |
| 2026-10-26 | Hybrid form 2: native passes inside paraLLEl-GS on its GS memory, exact at 1x | Built: ink-edges, ink-band, glow, alpha-to-depth, dof-weight, underwater, glare-off, depth-tint-off. | In use. | `HYBRID_RENDERING_PLAN.md:3,13-17`; `runtime/gs/gpu/native/native_passes.cpp:22-54` |
| 2026-10-27 | Glow as a compute pass | At the beam's peak at 16x, 16.4 to 10.0 ms. | Not exact at 1x, so used only with super-sampling. | `HYBRID_RENDERING_PLAN.md:41-46` |
| 2026-11-02 | Full-screen sprites shaded once per pixel | 7.25 to 6.09 ms, but the picture broke: green specks, wrong depth-of-field weights and outline ids. | Alpha and depth are per-sample data. Limited to layers that leave alpha alone, it saved nothing (7.32 against 7.25 ms). | `HYBRID_RENDERING_PLAN.md:52-54` |
| 2026-11-02 | The fighters drawn by the GPU's rasterizer (`fighters.cpp`) | 9.55 to 8.56 ms at 16x. 1,220 px differ at 1x (2 by more than 16 levels); 18,000-25,000 of 4.6M samples differ at 16x. | Off by default since 2026-11-03: the graphics queue put in-between work ahead of main pictures (16.7 against 6.9 ms to the panel). | `NATIVE_FIGHT_RENDERING_PLAN.md:18-20, 92` |
| 2026-11-02 | GPU skinning, planned on 2026-11-01 | Not built. The skinned programs take 0.52 ms a picture and the first vertex inherits registers. The cost was the GS thread's per-vertex work (14.6 to 8.0 ms without it). | Dropped by the user. | `NATIVE_FIGHT_RENDERING_PLAN.md:14, 40` |
| 2026-11-02 | The fighters' triangles appended to paraLLEl-GS in bulk | Pictures identical, 0.05 ms saved. | Not worth a patch. | `NATIVE_FIGHT_RENDERING_PLAN.md:47` |
| 2026-11-02 | The stage drawn natively | The stage is 0.83 of 7.2 ms. | Not built. | `NATIVE_FIGHT_RENDERING_PLAN.md:97` |
| 2026-12-05 | Selective texture invalidation in the second renderer | 6.12 against 6.03 ms a picture. | Reverted: the GPU is the bound. | `SMOOTH_EVERYWHERE_PLAN.md:62-66` |

**Lessons that carry over:**
1. **A GPU rasterizer is not exact against paraLLEl-GS.** Coverage can be tested exactly, but interpolation differs.
2. **Alpha and depth are game data per sample.** They are never averaged before the scanout.
3. **Rasterization needs the graphics queue**, so ordering on that queue is a measured condition.
4. **An in-between picture's cost is mostly fixed work**, not shading.
5. **The game's effects work in whole game pixels**, and how they look above 1x is the user's choice. The outline took four of the user's decisions (`HYBRID_RENDERING_PLAN.md:23-37`; `QUALITY_BEYOND_4X_PLAN.md:127-143`).

### Verification tools available

- **State hash.** `BT2_STATE_HASH` with `compare_state_hash.py` covers EE RAM, the scratchpad and the VU memories per field (`TOOLS.md:398-402`; `runtime/ee/state_hash.h:8-14`).
- **GS memory hashes.** `BT2_GS_MEMORY_HASHES` hashes GS memory after each flip. A run with a native pass must equal one without it at 1x (`TOOLS.md:493-494`).
- **The battle run.** 5,100 frames, with `BT2_VU1_VERIFY` and `BT2_VU1_KICK_HASH` (`tools/gate/battle_run.py:7-9, 32`; `TOOLS.md:663-684`).
  - Its baseline is kick hash `aeff76be1011da3b`, 724,712,690 pairs and 2,140,194 starts.
  - It hashes VU1's GS packets, not pictures.
- **60 fps check mode.** `BT2_SIXTY_FPS=check`: an in-between picture drawn at t = 1 must equal the main picture (`TOOLS.md:644-648`).
- **GPU unit tests.** `runtime/tests/gpu_gs_tests.cpp` compares native passes with emulated GS memory. There is none for `fighters`.
- **PCSX2 comparison.** `gs_compare.py` replays a call from a PCSX2 save state at 1x with the native passes off (`PCSX2_COMPARISON_PLAN.md:303-375`).
  - Fight frame 300: textures, palettes and work buffers 0 words differ, and Z differs in 1 word.
  - Of 229,376 pixels at frame 300: 130,475 differ by 1 level, 14,690 by 2, 1,021 by 3 to 16, and 26 by more than 16 (largest 52).
  - Frames 900 to 3,000: at most 53 px a frame differ by more than 16 levels.
  - The captures are not on this Linux PC (`2026-12.md:48`).
- **Inspection and timing tools:**
  - `BT2_GIF_DUMP` with `gif_dump_draws.py`; `BT2_GS_PEEK`; `BT2_VIF1_DUMP`;
  - `BT2_GPU_PASS_TIMES` (main renderer only);
  - `BT2_PRESENT_TIMES`, `BT2_VIEWER_STATS`, `BT2_SAMPLE_GS_THREADS`, `BT2_LATENCY_LOG`;
  - the Vulkan validation layer with synchronization validation (`TOOLS.md:528-531, 584-609, 714-741`; `GPU_COMPATIBILITY.md:36`).

## Architecture

### Placement

The native renderer takes the GIF stream at seam A, `GsCommandSink::on_accepted_transfer` (`runtime/gs/cpu/gs_command_sink.h:73`). That point comes after validation and after the online hidden view, the HUD layout and the menu layout copies (`runtime/gs/cpu/gs_command_sink.cpp:13-66`). The native renderer therefore receives laid-out data, as paraLLEl-GS does.

What stays on the processor, unchanged:
- **The game's thread:** EE, VIF1 and the processor's VU1 for every main frame. The state hash, the kick hash, `scene_draws` and the HUD's `scene_frame` keep their meaning (`runtime/gs/cpu/gs_command_sink.cpp:122-135`).
- **The command sink:** validation, the layout copies, CSR FINISH, local->host sizing and the SIGNAL/LABEL bookkeeping.
- **GsTextureNames,** and the menu layout's texel reads from its CPU copy of GS memory (`runtime/gs/cpu/menu_layout.h:45`).

```
game thread  EE -> VIF1 -> VU1 (processor, unchanged) -> GsCommandSink (copies, checks, CSR, scene_draws)
                                                            | accepted transfers (seam A)
GS thread 0  front end (gs/drawlist) -> record of frame F -> native renderer (gs/raster):
             1x plane, scaled surfaces, hardware raster, exact path        [both mode: paraLLEl-GS 1x after it]
flip         scanout (compute, at scale) -> Vulkan image -> presenter thread (resample near 1:1, panel, swapchain)
worker       pairing and blend (vu/vif1_blend) -> VU1 again (stages 8-9) or registers + GPU VU1 (stage 10)
             -> vertex arenas -> F's record replayed at t = k/(n+1) -> scanout -> presenter
```

### Components and files

These follow `RUNTIME_LAYOUT.md` ("gs: graphics"). `gs/gpu/` stays the paraLLEl-GS renderer until stage 12.

| Path | Built | Purpose |
|---|---|---|
| `runtime/gs/drawlist/gif_reader.*` | always | The GIF tag walk (PACKED, REGLIST, IMAGE), taken out of `gs_command_sink.cpp`. The sink and the front end share it, so there is one parser. |
| `runtime/gs/drawlist/gs_front_end.*` | always | The GS register file; PRMODECONT and PRMODE; the XYZ2/XYZF2/XYZ3 vertex queue; assembly of lines, triangles, strips, fans and sprites; ADC; XYOFFSET in integers. Unmodelled values are refused by name. |
| `runtime/gs/drawlist/gs_draw_state.h` | always | The draw-state key and its named refusals. |
| `runtime/gs/drawlist/gs_draw_list.h` | always | The frame record, in GS order: target changes; draws (state key, primitive, vertex range, source byte range); uploads (rectangle, PSM, content hash); CLUT loads; readbacks; page events; the display registers. |
| `runtime/gs/drawlist/gs_page_table.*` | always | 512 pages of 8 KB, each with a holder, a generation and a content id. Holder changes become explicit resolve and load entries at record time. |
| `runtime/gs/drawlist/gs_census.*` | always | The census counters, written into the probe's report. |
| `runtime/gs/cpu/gs_layout.h` | always | The sink's layout functions (`gs_command_sink.h:23, 86, 97, 111`) moved here, with CT16, Z16 and Z24 (block XOR 1536) added. It is the one CPU reference layout. |
| `runtime/gs/gs_renderer.h` | always | The narrow interface the probe and InBetweenFrames call: transfer, flip, vsync, readFifo, readVram, memory hashes, GPU points, windowPresenter and scale. GpuGsMirror and the native renderer implement it. |
| `runtime/gs/raster/native_renderer.*` | `BT2_GPU_GS` | The runtime-facing renderer on a GsRenderThread (`runtime/gs/gpu/gs_render_thread.h:1-9`). |
| `runtime/gs/raster/gs_memory_plane.*` | `BT2_GPU_GS` | The 4 MB plane: uploads, resolves and readbacks. |
| `runtime/gs/raster/surfaces.*` | `BT2_GPU_GS` | Scaled surfaces, the Z surface with its top-byte plane, and the stencil mirror. |
| `runtime/gs/raster/views.*`, `shaders/gs_views.glsl` | `BT2_GPU_GS` | GS swizzles in both directions, and view mapping per sample. |
| `runtime/gs/raster/textures.*` | `BT2_GPU_GS` | Index and colour images, the CLUT ring and HD binding. |
| `runtime/gs/raster/pipelines.*` | `BT2_GPU_GS` | Fixed-function keys, VkPipelineCache and a key file preloaded at start. |
| `runtime/gs/raster/raster_draws.*` | `BT2_GPU_GS` | Hardware draw recording, merging and per-draw records read by index. |
| `runtime/gs/raster/exact_path.*`, `shaders/exact.frag`, `shaders/exact.comp` | `BT2_GPU_GS` | The exact path. |
| `runtime/gs/raster/scanout.*` | `BT2_GPU_GS` | The CRT merge at scale. |
| `runtime/gs/raster/compare.*` | `BT2_GPU_GS` | Diffs by region class against the paraLLEl-GS follower, and the resync. |
| `runtime/gs/raster/looks/` | `BT2_GPU_GS` | The user's looks, one file each. |
| `runtime/gs/raster/replay.*` | `BT2_GPU_GS` | In-between pictures from the record (stage 9). |
| `runtime/gs/raster/vu1/` | `BT2_GPU_GS` | GPU VU1 for in-between pictures (stage 10). |
| `runtime/gs/raster/shaders/` | — | GLSL compiled into committed `*_spv.h` headers by `tools/graphics/gpu/build_native_shaders.py`, as the native passes are. |
| `runtime/tests/drawlist_tests.cpp` | always | Front end, page table and census, without a GPU. |
| `runtime/tests/native_raster_tests.cpp` | `BT2_GPU_GS` | The native renderer against paraLLEl-GS's GS memory, one test per feature. |
| `runtime/tests/gpu_vu1_tests.cpp` | `BT2_GPU_GS` | GPU VU1 on synthetic batches (stage 10). |
| `tools/graphics/gpu/native_compare.py` (with its test) | — | Summarises both-mode diff reports. |
| `tools/graphics/gpu/driver_check` | — | Extended into the capability table. |

The probe (`runtime/probe/entry_probe.cpp`) takes:
- `BT2_GS_RENDERER=parallel|native|both`;
- `BT2_GS_DRAW_LIST=census|check|reencode`;
- `BT2_NATIVE_RESYNC=pass|flip|off`.

It routes `gs_download_source` (`entry_probe.cpp:892-893`).

### GS memory model

**The plane.**
- 4 MB in GS layout at 1x. It is the authority for uploads, CLUT sources, readbacks, `BT2_GS_MEMORY_HASHES`, readVram for `gs_compare.py`, and `BT2_GS_PEEK`.
- A surface's content reaches the plane only when something needs it at 1x: a readback, a hash, a holder change.

**Surfaces.**
- There is one surface per drawn view (base page, BW, PSM class), at Sx x Sy sub-pixels per game pixel.
- Each is sized to the extent actually drawn, rounded to pages. The fight's frame is 512 x 448 (FBW 8, at 0x0 and 0xe00).
- Colour is RGBA8 holding the raw GS bytes; alpha 0 to 255 is never rescaled. It has an R32_UINT view for compute.
- Z24 is a D32_SFLOAT_S8_UINT image holding z/2^24, which is exact for 24-bit integers. Beside it, an R8 plane holds the top byte of each Z word, where the game copies material ids (`runtime/gs/gpu/native/alpha_to_depth.cpp:1-9`).
- There is no MSAA and no averaging before the scanout (`HYBRID_RENDERING_PLAN.md:53-54`).

**The reference sub-pixel.**
- The viewport maps a GS coordinate x to x·S + 0.5. GPU pixel (S·g + i) then samples GS position g + i/S.
- Sub-pixel (0, 0) samples exactly the GS's sampling point, the pixel's top-left corner. Every 1x answer is taken there.
- At 2x2, 4x4 and 8x8 this is paraLLEl-GS's regular sample grid (`NATIVE_FIGHT_RENDERING_PLAN.md`, "How it works"), so pictures compare sample for sample.

**The page table** (processor):
- Each of the 512 pages has a holder (the plane, or a surface view), a generation and a content id. The content id is a hash of uploaded bytes, or the holder's generation for drawn pages.
- Every texture read, CLUT source and write maps through it.
- A read through another view maps word addresses to the holder's coordinates and keeps the sub-pixel: sample s of pixel p is read as sample s of pixel p'. This is the per-sample behaviour paraLLEl-GS's sample planes give (`HYBRID_RENDERING_PLAN.md:13-17, 26`), without copies.
- A write that the hardware rasterizer cannot make in the holder's layout changes the holder. Two examples:
  - an upload, which has no samples;
  - the radar's CT32 draws into the Z pages, which compute cannot write into a D32 image.
- On a holder change, the old holder's pages are resolved into the plane at the reference sub-pixel, and the new holder loads them with the value broadcast to every sample. The event is logged and counted.
- These decisions are made on the processor at record time, so the record is a complete GPU program and a replay decides nothing.

**Persistence.** Surfaces persist across frames, as GS memory does. The glare buffers are read before they are written.

### Two drawing paths

**(a) Hardware raster** (graphics pipelines). It takes triangles, strips, fans and lists whose state maps exactly or within ±1 level:
- frame and Z in their surface's own layout;
- whole-byte FBMSK as colour write masks;
- COLCLAMP 1;
- blends 0121, 0221 and 2021 with FIX 0x80 (exact);
- blends 0101, 0201, 1022 and fractional FIX (within ±1 level);
- alpha-test fail mode KEEP as a discard;
- DATE and FBA through the stencil mirror.

How it records:
- Pipelines are keyed by fixed-function state only: blend, depth, stencil, write mask, topology.
- Texture, CLUT instance, TFX, TCC, alpha test, TEXA, CLAMP and FBA are per-draw records read by index. Texture and palette changes therefore change neither pipelines nor descriptor sets.
- Consecutive primitives with identical state are merged. Draws are never reordered.

**(b) The exact path.** It runs the GS pixel pipeline in integer arithmetic:
- texture through view mapping, with UV and STQ stepping and bilinear weights as the GS computes them;
- TFX and every alpha-test mode;
- DATE and the Z test;
- blend ((A−B)·C>>7)+D, with clamp or wrap;
- FBA and bitwise FBMSK.

It has two forms:
- **Exact fragment.** For draws on a surface in its own layout that need integer arithmetic or write Z: depth clears, the full-screen sprite that writes depth (f1799 #6964), the sprite chains, RGB_ONLY.
  - The destination region is copied first. The hardware rasterizes the primitives.
  - The fragment shader reads the copy and writes colour without blending, and depth through gl_FragDepth.
  - This is correct only when no two primitives of the draw cover the same sample. The processor checks that at record time: sprites by rectangle, triangles by bounding box and then edges.
  - A draw that fails the check is split into non-overlapping groups, each after a fresh copy. The split count is a cost metric.
- **Exact compute.** For writes through a view the surface does not hold, and for lines. Examples: the CT16 view of the CT32 frame (ink chain, the Z16 view), alpha into the Z top-byte plane, per-bit FBMSK through views.
  - An invocation covers a tile of samples and loops over the run's primitives in GS order, so read-modify-write inside a draw is exact.
  - It writes the R32_UINT view of colour surfaces and the R8 top-byte plane. It never writes D32 depth: a compute-path draw that writes Z is refused by name.
  - Triangles on this path are capped per frame. The cap starts at 256 primitives and is set from the census; more is refused by name.

AA1 lines (the radar only) go to the exact compute path. If their coverage cannot be matched to paraLLEl-GS's at 1x, they are recorded as the one named approximation.

### GS semantics on the GPU

| GS behaviour | Native form | Tier |
|---|---|---|
| XY in 12.4 minus XYOFFSET; sampling at the pixel corner | XYOFFSET subtracted in integers. Viewport x·S + 0.5. At 1x the 1/16 positions are exact in an 8-bit sub-pixel grid. | Coverage tested to 0 differences per driver |
| Top-left fill | The GPU's tie rule, checked by a conformance test on random 12.4 triangles with exact ties, sprites and shared edges, on each driver | Must be 0 |
| Sprites | Two flat triangles with the GS's sprite rules; on the exact path where they carry data | Exact |
| Attributes | All interpolated without perspective, as the GS interpolates in screen space. S/Q and T/Q divided per fragment. Positions `invariant`, so the cel layer ties the base layer across pipelines. | Picture |
| Z24, GEQUAL/GREATER/ALWAYS | D32 = z/2^24. Stored back to Z24 by truncation, as the GS does. A floor-to-integer variant (the Tenkaichi 3 port's idea) only for pipelines a measurement shows need integer ties, because writing fragment depth costs early-z. | Ties exact for identical inputs, other values picture |
| Alpha test | Integer compare in the shader. KEEP is a discard. RGB_ONLY on the exact path. | Exact |
| DATE / FBA | Baseline for every driver: at each DATE run that follows an alpha write not mirrored, a region pass reads the frame's alpha and sets the stencil without stencil export. FBA is stencil REPLACE 1 and bit 7 OR-ed in the shader. Vulkan keeps primitive order for stencil, so a draw that reads alpha its own triangles wrote is exact. Where `VK_EXT_shader_stencil_export` is present, alpha-writing pipelines export bit 7 and no re-init runs. A render pass without a Z surface binds a stencil-only image. | Exact |
| Blending | Dual-source factor As/128. Colour factor 1 for FIX 0x80. Frame alpha written unblended (ONE/ZERO). As > 0x80 with a Cd term, destination-alpha factors (0111, 2011) and COLCLAMP 0 go to the exact path. | Exact or ±1 level |
| FBMSK | Byte masks as colour write masks; other masks on the exact path | Exact |
| Textures | T4/T8/T8H as R8_UINT index images. Palette lookup, then GS bilinear (four index and four palette fetches). CLAMP and REGION_CLAMP in the shader. TEXA AEM for CT24 and CT16 reads. MODULATE, DECAL, TCC. | Exact on the exact path, picture on hardware |
| Same-format reads of a surface | Sample the surface itself, keeping its samples | — |
| Never-seen values | Refused by name: fog, DTHE 1, PABE, mipmaps (MXL > 0), CSM2, CSA ≠ 0, CLD > 1 (the sink already refuses these: `gs_command_sink.cpp:252-268`), T4HL/T4HH, Z16/Z32 depth buffers, points, HIGHLIGHT, REGION_REPEAT, local->local transfers | — |

### Textures, palettes and HD textures

- **Index and colour images.**
  - Decoded on the GPU from the plane or from a surface: T4, T8 and T8H into R8_UINT; CT32, CT24, CT16 and Z16 into colour images.
  - Keyed by TEX0 geometry and the pages' content ids, so the re-uploads of 0x2a00 hit by content.
  - Nothing is decoded per (texture, palette) pair. The fighters' palettes are relit every frame, so a per-pair cache would miss each frame.
- **CLUT loads (CLD 0 and 1).**
  - Each load becomes a copy into a CLUT instance ring, deduplicated by (CBP, content id).
  - Drawn palette pages are read at the reference sub-pixel.
  - Loads between two draws of one render pass are expected to read pages that pass does not write; the census checks this. They are therefore copied before the pass begins.
  - The ring persists like the GS's CLUT memory, so CLD 0 reuses the current instance.
- **HD textures.**
  - GsTextureNames names textures as today (`runtime/gs/textures/gs_texture_names.h:35-56`).
  - The drawn palette pages are copied back from the plane after each flip, as `copyDrawnPalettes` does today (`runtime/gs/gpu/gpu_gs_backend.cpp:399-469`).
  - Replacement images and lit variants come from `hd_texture_pack.*` and are filtered by the hardware.

### Readbacks, CSR and the game's state

- **CSR stays with the sink and the EE** (`runtime/ee/ee_gs_privileged.cpp:116-126`): FINISH, FIELD, the VBLANK bits and the 0x551B4000 revision. Channel and path status reads always show idle (`runtime/ee/ps2_runtime_memory.cpp:282-295`). Nothing there depends on the renderer.
- **Local->host transfers.** `gs_download_source` calls the presenting renderer's readFifo. In the native renderer:
  - at TRXDIR 1, the surfaces holding the source pages are resolved into the plane at the reference sub-pixel;
  - the work is submitted and waited for;
  - the rectangle is read in the source PSM (CT32 and CT24 are seen).
- **The bytes then no longer depend on scale or HD.** Today they do (`ONLINE_BATTLE_PLAN.md:19`).
- **Where the region was rasterized, the bytes differ from paraLLEl-GS's** within the picture tier. The intro's end is a 3D close-up (`GPU_COMPATIBILITY.md:13`). EE state then differs from a paraLLEl-GS run in those buffers only.
- **In both mode the paraLLEl-GS follower answers the game, and the native answer is compared.** The game's state therefore stays the PCSX2-compared reference's in every development and gate run. What native sessions answer is open question 2.

### Scanout and presentation

- **The CRT merge** is a compute pass at scale. It takes:
  - PMODE (EN1, EN2, ALP), DISPFB1/2, DISPLAY1/2, BGCOLOR, SMODE1/2 and the field;
  - the 15 privileged registers plus SMODE1, as `GpuGsMirror::vsync` hands them over (`runtime/gs/gpu/gpu_gs_mirror.cpp:80-86`).
- **paraLLEl-GS's force_progressive and anti_blur behaviours are adapted**, not copied.
- **Modes seen:** PMODE 0x66, films rewriting both circuits every field, NTSC only (`runtime/ee/ee_gs_privileged.cpp:139-142`). Others are refused by name until the census finds them.
- **The output** is a Vulkan image in TRANSFER_SRC for `renderer_picture` (`runtime/gs/gpu/gpu_window_presenter.h:41-61`). The presenter is unchanged. Low input lag's early scanout uses the same call (`entry_probe.cpp:866-882`).
- **The scale is integer per axis, and any value works.** At 21:9 on 3,440 x 1,440, a game pixel spans about 5.4 screen columns and 3.2 rows (`SMOOTH_EVERYWHERE_PLAN.md` step 5). A scale near that ratio makes the presenter's per-picture resample close to 1:1. Today that resample is part of the in-between picture's fixed GPU cost (`SMOOTH_EVERYWHERE_PLAN.md:67-68`).

### The user's looks

- **Each chosen look becomes a hook over runs of the record**, recognised by GS state as `native_draw_kind` does today (`runtime/gs/gpu/native/native_passes.cpp:119-128`). The looks:
  - outline Fine, Thick, As the game, Original and Off;
  - ink-band;
  - the lighter depth of field (dof-weight);
  - underwater;
  - glare off;
  - depth tint off.
- **The look hooks work on surfaces with the same per-sample conventions** as the native passes. Each is compared with paraLLEl-GS plus the same look on the shared 4x4 grid, and approved by the user (stage 7).
- **Not ported unless a comparison shows the native picture needs them:**
  - alpha-to-depth, which repairs paraLLEl-GS's loss of Z24 samples (`QUALITY_BEYOND_4X_PLAN.md:162-175`);
  - glow, which exists for paraLLEl-GS's per-sample shading cost (`HYBRID_RENDERING_PLAN.md:41-46`);
  - fighters and alpha-fill.

### In-between pictures

Today, a second paraLLEl-GS runs again on the blended VIF1 lists. It starts from a full GPU copy of the main renderer's state and drops every texture (`runtime/gs/gpu/in_between_frames.cpp:265-313`; `gpu_gs_backend.cpp:342-368`). The native path replaces this in three steps, each measured on its own.

- **L1 (stage 8): a second native instance.**
  - It is fed as today, by the blended run of VIF1/VU1 into its own sink.
  - It starts from a snapshot of only the surfaces and pages frame F reads before it writes them. The game's full-surface clears count as writes when they write every channel with no test or blend reading the destination, matched by GS state (the Tenkaichi 3 port's render-pass clear idea).
- **L2 (stage 9): replay of the frozen frame.**
  - F's record is frozen when F's VIF1 transfer has run: nothing follows it, about 33 ms before its flip (`in_between_frames.h:14-15`). The first picture keeps today's overlap with the game's frame (`in_between_frames.h:24-27`).
  - Per picture, the blended rerun's output passes the in-between sink as today, with its layouts and the online hidden view (`entry_probe.cpp:1269`). The front end then decodes it into a vertex arena at F's draw indices.
  - Draw counts are written as indirect arguments, so clipper fans whose count changes with the blended camera need no new recording.
  - The main picture at t = 1 and every in-between picture come from one renderer and one record. 60 fps check mode is therefore like against like.
- **L3 (stage 10): GPU VU1 for the hand-written programs' keys.** It is used for in-between pictures only.

Rules kept from today:
- At camera cuts and scene changes the real picture is shown again: more than 25 degrees, or more than 5% of pairs refused (`in_between_frames.cpp:210-261`).
- The governor steps 240, 120, 60, 30 (`LINUX_RELEASE_PLAN.md:100-119`). It also steps back up when there is room (the Tenkaichi 3 port's cost cap).

### Threads and queues

| Thread | Vulkan index | Work |
|---|---|---|
| The game's thread | 0, shared with GS thread 0 one at a time | EE, VIF1, processor VU1, sink (unchanged) |
| GS thread 0 | 0 | Front end, record, native recording with a submit per render pass. In both mode, the paraLLEl-GS follower right after the native renderer, transfer by transfer. |
| In-between worker | 1 | Pairing and blend; VU1 again (L1, L2) or the register replay and GPU VU1 dispatch (L3); the second instance or the replay |
| Presenter | 2 | Unchanged (`gpu_window_presenter.h:62`) |
| HD loader | 3 | Unchanged |
| Pipeline compiler | 4 (new) | Compiles keys missing from the key file and appends them |

- **One Granite device with 8 frame contexts.** Frame changes happen only at flips, readbacks and pictures shown, with the other GS threads paused (`runtime/gs/gpu/gpu_gs_mirror.h:1-16`). The `whilePaused` protocol is unchanged.
- **Replays use command pools owned by the renderer**, because Granite's per-frame pools come round at every picture shown.
- **Every allocation is persistent.**
- **All raster work goes on the graphics queue**, the only queue with a rasterizer.
- **In-between submissions** are chunked per render pass, ordered after the main flip's submission, and gated on `gpuPassedPoint` (`gpu_gs_backend.h`). A main picture waits behind at most one in-between render pass.

### Video memory (estimate, arithmetic only)

At 4x, a 512 x 448 surface is 2,048 x 1,792 (3.67 Mpx).

| Item | Size at 4x |
|---|---|
| Two frame surfaces | 29 MB |
| Z (D32S8) and the top-byte plane | About 22 MB |
| Work surfaces (0x2a00, 0x2e00, the 64 x 64 buffers, palettes, radar, shadow map) | About 10 MB |
| Plane and CLUT ring | About 8 MB |
| Three scanout images of 2,560 x 1,792 | 55 MB |
| The in-between set | About 60 MB |
| Index images | Tens of MB |

- **Total:** about 0.2 to 0.3 GB at 4x before HD, and about 1 GB at 8x.
- **Today:** up to 7.6 GB at 4x and 240 (`SMOOTH_EVERYWHERE_PLAN.md:80-83`).

### Builds and devices

- **The same code on both systems:** Linux (GCC or Clang, RADV, RX 9070 XT) and Windows (MSVC, RX 6800 XT; NVIDIA when one is at hand).
- **Built on Granite** from the paraLLEl-GS checkout (`CMakeLists.txt:340-351`). There is no new library, no second device and no OpenGL backend; the Tenkaichi 3 port's OpenGL backend was 14% slower.
- **Required, checked at device creation:**
  - Vulkan 1.2 and descriptor indexing;
  - D32_SFLOAT_S8_UINT as an attachment and as a sampled image;
  - dual-source blending;
  - RGBA8 images with an R32_UINT storage view.

  A missing one is a named error, and paraLLEl-GS stays.
- **Optional, chosen from the capability table:** stencil export (DATE without re-init passes) and line rasterization.
- **VU float on the GPU has one implementation on every driver** (stage 10). It does not rely on optional float controls.
- **No 1-byte-aligned vector loads through buffer device addresses**, because of the RX 9070 XT driver's mis-load (`GPU_COMPATIBILITY.md:17-34`).
- **Shaders are compiled ahead of time** into committed `*_spv.h` headers.

### How paraLLEl-GS stays the reference and the default

| Stages | Players | Development and gate |
|---|---|---|
| 1-6 | paraLLEl-GS only, unchanged | `both` mode, described below. `native` sessions from stage 6. |
| 7-10 | paraLLEl-GS default. Native offered as a setting once the gate and sweeps show 0 refusals (open question 3). | As above, plus `native` at scale |
| 11 | The user decides the default | `both` in the gate's native window |
| 12 | paraLLEl-GS leaves the player build (user's decision) | Optionally kept as a test-only reference |

How `both` mode works:
- paraLLEl-GS runs at 1x, without native passes, as a follower on the same accepted stream and device. This is the pattern of the VU1 interpreter checking the hand-written programs (`runtime/vu/vu1_handwritten_registry.cpp:1-5`).
- The follower answers readbacks and presents until stage 6.
- After each render pass (`resync=pass`), each flip, or never (`off`), the two 1x memories are diffed on the GPU by region class:
  - uploads and textures;
  - CLUT sources;
  - drawn palettes;
  - frame RGB and frame alpha;
  - Z low 24 bits and Z top byte;
  - work buffers.
- Then the native plane takes the follower's words over the pages written since the last check. Differences never pile up, and a pass the native renderer does not draw yet is taken from the follower and counted by kind.
- The record keeps each draw's source byte range, so both renderers can be stopped at the same draw.

In `native` mode a refused state stops at a checked boundary that names it (`AGENTS.md`, "Fail explicitly"). There is no silent switch to paraLLEl-GS within a session.

## Verification: two tiers, kept apart in every record

**Exact tier: 0 differing words or bytes.**
- The game's state:
  - the state hash on every field in both mode, against a paraLLEl-GS 1x run;
  - the battle run's kick hash and counts, unchanged because the processor's VU1 stays;
  - CSR and FINISH answers.
- The record:
  - the register file against a lockstep GsCommandSink;
  - the record re-encoded and fed to paraLLEl-GS at 1x, giving identical memory hashes.
- Memory that is copied, not drawn:
  - uploads in every format; CLUT instances; decoded texels; the swizzles against `gs_layout.h`;
  - local->host format conversion of uploaded data;
  - scanout against paraLLEl-GS's vsync on identical memory.
- Everything the exact path draws, per pass from identical input (`resync=pass`):
  - the palette relighting; the 2:1 and 4:1 downscales; the pause and underwater copies; the glare buffers;
  - the ink chain's CT16 steps and the depth-of-field weights;
  - RGB_ONLY, COLCLAMP 0, per-bit masks and destination-alpha blends.
- At scale: exact-tier regions at the reference sub-pixel equal the 1x run's.
- GPU VU1 against the processor's VU1, per kick, at t = 1 and at blended t.
- 60 fps check mode: the t = 1 picture equals the main picture at every scale.

**Picture tier: bounded differences against the paraLLEl-GS follower at 1x.** This covers triangle coverage that is not a tie, attribute and depth interpolation, and fixed-function rounding.
- The user sets the thresholds in stage 1, before any measurement. They are anchored on how far paraLLEl-GS and PCSX2 differ (`PCSX2_COMPARISON_PLAN.md:303-375`).
- Proposed, per frame at 1x:

| Check | Proposed limit | Basis |
|---|---|---|
| Frame RGB differing by more than 16 levels | At most 53 px | The most paraLLEl-GS and PCSX2 differ, frames 900 to 3,000 |
| Frame RGB differing by more than 2 levels | At most 0.5% of pixels (1,147 of 229,376) | 0.46% at frame 300 |
| 1-2 level differences | Counted and reported, no limit | — |
| Frame alpha and Z top byte (material ids and other game data) | Equal on at least 99.9% of written pixels | — |
| Z low 24 bits | Counted | — |

- Above 1x: sample counts on the shared grid, plus the user's inspection of saved pictures in `work/frames/native-sN/`. What the user confirms is recorded apart from the comparisons.
- Hashes of rasterized output are never used as baselines across GPUs or drivers. Only exact-tier hashes, thresholds and like-against-like checks are.

**Gate additions:**
- Stage 2: `gs-draw-list` in ctest.
- Stage 3: the native raster tests in the GPU build's ctest.
- Stage 6: "native compare (Release)": 600 flips of the battle run's fight in both mode at 1x. Exact tier 0, thresholds met, 0 refusals.
- Stage 8: "native 60 fps check" at four flips.
- Stage 10: `battle_run.py` judges 0 GPU VU1 mismatches.

All of these run on Linux and on Windows.

**A stage is done when:**
- its criteria hold on a Release run named in the record (flips, settings, machine);
- the full gate passes;
- the user has looked where pictures are involved;
- verified results are written apart from operational ones.

## The budget for 240

**Per picture.** 4.17 ms, everything included. Targets at 4x on the RX 9070 XT:
- the main frame at most 2 ms of GPU;
- each in-between picture at most 3 ms of GPU, its scanout and present included;
- 2 + 7 x 3 = 23 ms of a 33.37 ms frame.

**Fill (estimate, not measured).**
- A fight frame has about 8 to 15 full-screen layers; the T8H palette passes alone are 9 to 10.
- Each moves about 12 bytes per sample, over 3.67 M samples at 4x: 0.35 to 0.66 GB.
- At the card's 640 GB/s (its specification, not a measurement here), that is about 0.5 to 1 ms at 4x and about 2 to 4 ms at 8x.
- 240 at 8x therefore looks out of reach. 120 at 8x, or a scale matched to the window, are the measured alternatives (open question 9).

**Processor.**
- The front end: at most 1 ms per fight frame.
- Draw issue: 3,223 to 6,807 draws, merged, with per-draw data read by index. The Tenkaichi 3 port took 1.7 to 2.3 ms for about 2,200 draws on an i5.
- The worker per in-between picture:
  - at most 3 ms with L1;
  - at most 1 ms plus the VU1 rerun with L2;
  - at most 0.5 ms with L3.

**What disappears per in-between picture:**
- the second GS thread (about 3 ms of processor time);
- the full state copy (144 MB or 530 MB) and invalidate_vram's re-made textures;
- images made per picture (62 MB or 240 MB);
- most of the resample, with a window-matched scale;
- with L3, the VU1 rerun (about 2 ms).

**What stays:** the main frame's VU1 on the game's thread (1.2 to 3 ms a flip), which is paid once per game frame.

Each figure is measured at its stage. Stage 1 measures today's fixed costs first, so the gains are not overstated.

## Stages

### Stage 1. Decision record and baselines (no renderer code; 1-2 passes)

**Goal.** Record the decision where the project's rules state the old one. Fix the stale licence note. Measure what later stages are judged against.

**Work.**
- Commit this plan.
- Amend these to say that paraLLEl-GS is the default renderer and the reference, and that the native renderer of this plan is built beside it and replaces it only by the user's decision:
  - `AGENTS.md:16` (Graphics);
  - `IMPLEMENTATION_PLAN.md:13` (the Graphics row) and its "Current next step";
  - `QUALITY_BEYOND_4X_PLAN.md:125-126` (item 6);
  - `SMOOTH_EVERYWHERE_PLAN.md:46-47`;
  - the "gs: graphics" introduction of `RUNTIME_LAYOUT.md` ("There is only this one renderer").
- `REFERENCE_ARCHITECTURE.md:22`: Tenkaichi3Decomp's `port/` is AGPL-3.0-only since `06e4671`, not MIT (its README.md:172-176, as `SMOOTH_EVERYWHERE_PLAN.md` records). Ideas only.
- Smooth motion step 2b: extend `BT2_GPU_PASS_TIMES` with GPU timestamps for:
  - the second renderer: its submits, its scanout, the keepState/takeState copies (`runtime/gs/gpu/gpu_gs_backend.cpp`, `runtime/gs/gpu/in_between_frames.cpp`);
  - the presenter: present_scale's Lanczos, side fill, panel and blit (`runtime/gs/gpu/gpu_window_presenter.cpp`).

  Run the CPU fight (`BT2_START_BATTLE=0,1,0`), Release, fullscreen 3,440 x 1,440, 21:9, 240, flips 900 to 1,400, at 1x and at 4x.
- `BT2_VU1_CENSUS` (`TOOLS.md:663-684`) per mode:
  - story episode 0's map and cut-scenes (`BT2_START_EPISODE=0,0,marker:14`);
  - character select;
  - a tournament fight;
  - the super-attack sweep.
- Extend `tools/graphics/gpu/driver_check` into a capability report:
  - D32_SFLOAT_S8_UINT as an attachment and as a sampled image;
  - dual-source blending;
  - RGBA8 with an R32_UINT storage view;
  - stencil export and line rasterization;
  - subPixelPrecisionBits, viewportBoundsRange, maxViewportDimensions and the framebuffer limits;
  - descriptor indexing;
  - float controls (for information).

  Run it on RADV with the RX 9070 XT, and on Windows with the RX 6800 XT when that PC is at hand.
- The user's answers to open questions 1 to 4.

**Checked by:** numbers from named runs.

**Done when.** The plan holds, as numbers only:
- the GPU split of an in-between picture at 1x and 4x by part, adding up to the measured busy share within 10%;
- a VU1 census table per mode (key, pairs, starts, share of time);
- the RADV capability table.

The user's thresholds, readback answer, player-session rule and queue rule are recorded.

**Risks.** Low. If most of the 9 ms turns out to be scanout and presenter work, the window-matched scale carries more of the gain and stages 8 and 9 carry less. That is recorded and judged at stage 7's stop-or-go. Some modes need start markers or pad scripts to reach.

### Stage 2. Front end, record and the game-wide census (processor only; 3-4 passes)

**Goal.**
- One processor-side decoder of the accepted stream into a frame record. The main renderer and the replays both use it later.
- A census of every GS feature, alias and cost driver in every scene the gate and the sweeps reach, before any GPU code depends on it.

**Work.**
- `runtime/gs/drawlist/` with `gif_reader`, `gs_front_end`, `gs_draw_state.h`, `gs_draw_list.h`, `gs_page_table` and `gs_census` (see "Components and files").
- `runtime/gs/cpu/gs_layout.h`.
- `gs_command_sink.cpp` uses `gif_reader`.
- The hook: the GS-thread callback in `GpuGsMirror::startThread` (`runtime/gs/gpu/gpu_gs_mirror.cpp:41-52`) also hands each accepted transfer, and each flip, to the record when `BT2_GS_DRAW_LIST` is set. This is for the main renderer only. Unset, nothing runs.
- `runtime/tests/drawlist_tests.cpp`, target `bt2-drawlist-tests`, ctest `gs-draw-list`.

**The census, per scene class and per frame:**
- draws, kicks, primitives by type, target switches, state and texture changes, uploads, and CLUT loads with distinct bases;
- every register field value against the never-seen list;
- view pairs over the same pages (written PSM/BW against read PSM/BW), with holder changes and their page counts per frame;
- pages read before they are written per frame, with clears recognised (the restore size per picture);
- DATE runs, unmirrored alpha writes between them, and DATE+FBA draws whose triangles overlap;
- exact-path draws by reason, their primitives and overlap splits;
- As, vertex alpha and FIX above 0x80 used with a Cd term; destination-alpha factors;
- Z values above 2^24 sent to Z24;
- fail modes, FBMSK kinds, COLCLAMP, TEX1, CLAMP;
- CLUT loads from pages the current render pass writes;
- textures overlapping their frame or Z pages; frame and Z on the same pages, with ZMSK;
- PMODE, SMODE2 and display combinations; uploads into displayed pages;
- local->local and local->host transfers;
- the largest coordinates after XYOFFSET.

**Checked by.**
- Unit tests per feature: strip, fan, list, sprite and line assembly; PRMODECONT; XYOFFSET; UV and STQ; A+D; REGLIST; IMAGE; ADC; CLD 0 and 1.
- `BT2_GS_DRAW_LIST=check`: a GsCommandSink fed the same transfers on the GS thread. After every transfer the front end's register file equals its `State.regs` (`gs_command_sink.h:54-55`).
- `BT2_GS_DRAW_LIST=reencode`: paraLLEl-GS at 1x is fed the record in canonical form instead of the original stream: A+D register writes, PACKED vertices in kick order, IMAGE uploads, and the readbacks in their places.

**Done when.**
- The unit tests pass.
- `check` gives 0 differences over the CPU fight at 1x (1,300 flips) and story episode 0.
- With `reencode`, `BT2_GS_MEMORY_HASHES` equal the original stream's after every flip, and the state hash equals on every field.
- Draw and kick counts equal `gif_dump_draws.py`'s on the four fight dumps (3,223-6,807 draws, 31,650-56,151 kicks).
- The census table is committed for:
  - the battle run (films, title, menus, character and map select, fight: `battle_run.py:4-5`);
  - the CPU fight, story episode 0 and the super-attack sweep;
  - every class pad scripts reach.

  Unreached classes are named.
- 0 refusals in fights; every refusal elsewhere is named in the table.
- The front end costs at most 1 ms per fight frame on GS thread 0 (Release). The game's thread per flip is unchanged within run-to-run noise.
- The battle run is unchanged (`aeff76be1011da3b`) and the gate is green.

**Risks.** Medium.
- Menus, films, the story map or modes may use features the fight never does. The census turns that into a list now.
- The shared parser sits on the sink's hot path, so its cost is measured.

### Stage 3. The GPU memory plane and the comparison harness (nothing drawn natively; 3-4 passes)

**Goal.**
- The native renderer's GS memory and data plumbing.
- The renderer interface.
- Both mode: paraLLEl-GS at 1x follows the same stream, answers readbacks, is compared region by region, and supplies whatever the native renderer does not draw yet.

**Work.**
- `runtime/gs/gs_renderer.h`; GpuGsMirror implements it.
- `runtime/gs/raster/native_renderer.*`.
- `gs_memory_plane.*` with `upload.comp` and `readback.comp`:
  - every format the sink sizes (`gs_command_sink.cpp:162-209`);
  - CT24 keeping each word's top byte (`GPU_COMPATIBILITY.md:13, 20`).
- `shaders/gs_views.glsl`: CT32, CT24, CT16, Z24, Z16, T8, T4 and T8H, in both directions.
- `textures.*` with `decode.comp`, and the CLUT ring.
- `compare.*` with `diff.comp`, against paraLLEl-GS's resolved plane (`get_vram_buffer`: `work/dependencies/parallel-gs-cc6184af7e0c/gs/gs_interface.hpp:382-386`), and the resync.
- `entry_probe.cpp`: `BT2_GS_RENDERER`, `BT2_NATIVE_RESYNC`, and readbacks answered by the follower in both mode.
- `runtime/tests/native_raster_tests.cpp`.
- `tools/graphics/gpu/native_compare.py` with its test.

**Checked by** the GPU unit tests, and both-mode runs with `resync=pass`. Every draw is taken from the follower at this stage.

**Done when.**
- Unit tests, 0 differences each:
  - the swizzles against `gs_layout.h`;
  - every upload format, including the CT24 top-byte case, against paraLLEl-GS;
  - CLUT instances;
  - decoded images against a CPU decode of the same memory;
  - CT32 and CT24 readbacks of uploaded regions.
- CPU fight in both mode, 1,300 flips:
  - uploaded pages and never-drawn palettes: 0 differing words after every flip;
  - CLUT instances: 0;
  - resynced pages: 0 (this checks the resync itself).
- Readbacks: the native answer against the follower's, 0 bytes, at the fight opening (5) and the store-image calls (12).
- The state hash in both mode equals a paraLLEl-GS 1x run on every field. The battle run is unchanged.

**Risks.** Medium.
- Two renderers on GS thread 0 and one device: frame changes (`whilePaused`) must cover both.
- Every later comparison stands on the resync, which is why it has its own 0 check.

### Stage 4. The fight's 3D on the hardware path at 1x (4-6 passes)

**Goal.** The GPU's rasterizer draws the fight's 3D with BT2's GS semantics, pass by pass, against paraLLEl-GS from identical input.

**Work.**
- `surfaces.*`: colour, Z with the top-byte plane, a stencil-only image, holder loads and resolves.
- `pipelines.*` with the key file.
- `raster_draws.*` with `raster.vert` and `raster.frag`.
- The DATE re-init pass.
- Taken natively:
  - the stage's strips and clipped fans;
  - the fighters' base and cel layers;
  - the shadow-map draws into 0x2a00;
  - the DATE+FBA stage layers and the shadow projection (CT24 AEM read of a CT32 surface: a same-layout read);
  - the GEQUAL 0x7F cut-outs;
  - the sky's fans;
  - effect triangles (DIRECT);
  - HUD triangles.

  Everything else is taken from the follower and counted.

**Checked by.**
- Conformance tests in `native_raster_tests`, at 1x against paraLLEl-GS:
  - 100,000 random 12.4 triangles with exact ties, shared edges, sprites and guard-band fans, flat and unblended;
  - cel-on-base ties;
  - DATE+FBA overlapping strips;
  - AREF 0x7F;
  - XYOFFSET half-pixel shifts;
  - Z store truncation.
- Per-pass histograms by region class (`resync=pass`), with the first pass over a threshold named.
- Frames with `resync=flip` against the user's thresholds.

**Done when.** Measured over the CPU fight (1,300 flips), the battle run's fight frames and the super-attack sweep, at 1x:
- coverage conformance gives 0 differences on RADV, and on the Windows driver when at hand;
- the other conformance cases are exact;
- every listed pass kind is taken natively, with 0 refusals of those kinds;
- frames are within the thresholds;
- the state hash in both mode equals a paraLLEl-GS 1x run; the battle run is unchanged;
- the user has looked at frames in `work/frames/native-s4/`, saved from the plane at chosen flips.

**Risks.** High on exactness.
- The fighters pass differed on 1,220 px at 1x (`NATIVE_FIGHT_RENDERING_PLAN.md:92`).
- Coverage is tested to 0, but interpolation cannot be guaranteed. Alpha and Z bytes that later passes read as data carry differences into stage 5's chains.
- This is not a speed stage.

### Stage 5. The game's GS-memory chains on the exact path; fight frames wholly native at 1x (4-6 passes)

**Goal.** Everything the hardware path cannot express exactly, so that a fight frame runs natively from its first draw to its flip.

**Work.**
- `exact_path.*` with `exact.frag` and `exact.comp`.
- `views.*`.
- Render-to-CLUT from surfaces.
- The overlap check and split in the record.
- AA1 lines.
- Taken natively:
  - the palette relighting (64 x 64 into 0x3C00 and 0x3AC0);
  - the depth-of-field chains: depth into alpha through the Z16 view into a CT16 view; 2:1 to 0x2a00 and 4:1 to 0x2e00; blended back by destination alpha;
  - the glare chains;
  - depth tint (T8H of the Z top byte through palettes);
  - alpha-to-depth (CT32 alpha into the Z pages with GREATER);
  - the ink chain (CT16 at 0x2a00, COLCLAMP 0 subtractions, the copies 2, 0 and 1 rows down, the 2011 darkening);
  - the radar in the Z pages;
  - underwater (stage 14);
  - the pause copy;
  - the HUD gauges (RGB_ONLY) and the DATM 1 draws.

**Checked by.** The exact tier per pass (`resync=pass`), then whole frames with `resync=off`.

**Done when.** The same runs as stage 4 show:
- 100% of fight render passes native, 0 taken from the follower, 0 refusals.
- Per pass, 0 differing words in:
  - drawn palettes and CLUT instances;
  - the 2:1 and 4:1 downscales;
  - the 128 x 128 pause copy and the 512 x 224 underwater copy;
  - the glare buffers;
  - the ink chain's CT16 steps;
  - the depth-of-field weights;
  - alpha-to-depth's top bytes;
  - RGB_ONLY, COLCLAMP 0, per-bit masks and destination-alpha blends.
- Whole frames (`resync=off`) within the thresholds.
- Textures, uploads, drawn palettes and CLUT instances: 0 words at every flip. The relighting reads only uploaded data, so it stays exact as differences accumulate elsewhere.
- Holder changes per frame equal the census's; exact-path splits per frame are recorded.
- AA1 is exact against paraLLEl-GS, or recorded as the named approximation.
- The state hash (both mode) and the battle run are unchanged.
- The user has looked at 1x frames of a beam, an explosion, stage 14 under water and the pause.

**Risks.** High.
- The chains read alpha and depth the hardware 3D wrote, so stage 4's differences reach the depth-of-field weights and the outline ids. This is measured frame by frame.
- Many splits show up as cost.
- A compute-path draw that writes Z stays refused until it is moved to the fragment form.

### Stage 6. Every scene class the gate reaches, whole frames at 1x; scanout; native sessions (3-5 passes)

**Goal.** Native drawing of:
- the title, menus, films and loading screens;
- the intro's end;
- the story map and cut-scenes.

Also the CRT merge, and native sessions for development.

**Work.**
- `scanout.*` with `scanout.comp`, and the presenter hookup.
- Uploads into surfaces holding their pages: the films' 16 x 448 strips into the displayed buffer.
- The intro's end: CT24 512 x 224 read twice, re-uploaded as CT24 into 0x1c00 keeping the top byte (`GPU_COMPATIBILITY.md:13`).
- Story text: T4 font sprites drawn twice, one pixel right and two down (`QUALITY_BEYOND_4X_PLAN.md:84-87`).
- Menu art (sprites and flat triangles).
- `BT2_GS_RENDERER=native` presents and answers readbacks from the plane.

**Done when.**
- 0 refusals with `BT2_GS_RENDERER=native` at 1x in the gate's probe runs, the startup films, the battle run and story episode 0.
- Both mode, in every class at every flip:
  - uploads, CLUT instances, the films' strips and sprite-only buffers: 0 words;
  - frames within the thresholds.
- Scanout is byte-exact against paraLLEl-GS's vsync on identical memory at 1x, for every PMODE and circuit combination the census found.
- Readbacks: the differing bytes against the follower are counted and recorded per readback. This is rendered content, so 0 is not required.
- The state hash, native against a paraLLEl-GS 1x run, is equal on every field except the named readback pages (from flip 173: `ONLINE_BATTLE_PLAN.md:19`). In both mode it is equal everywhere.
- The gate step "native compare (Release)" is added and green.
- The user has looked at the title, menus, a film, loading, the story map, a cut-scene and a fight at 1x.

**Risks.** Medium to high.
- Classes beyond the dumped fights: the census bounds them.
- Film field handling.
- Half-pixel rules of story text.

### Stage 7. Resolution, the user's looks and HD textures; stop or go (4-6 passes)

**Goal.** The native renderer at the player's resolution, with the user's looks and HD textures, and the measurement that decides whether the plan goes on.

**Work.**
- Integer scales per axis, including window-matched ones.
- paraLLEl-GS's super-sampled-effect rules, adapted as behaviour (`tools/graphics/gpu/parallel_gs_super_sampled_effects.patch`):
  - a pass into a 16-bit buffer that reads a neighbour is evaluated once per game pixel and broadcast;
  - region clamps stop at the texture's own size.
- The depth view resolved per pixel for the depth of field (`IMAGE_QUALITY_PLAN.md`, step 4).
- Readbacks from the reference sub-pixel.
- `looks/`.
- HD textures and 2D upscale.
- `BT2_GPU_PASS_TIMES` for native passes, the exact path, resolves and the scanout.

**Done when.**
- On the CPU fight, flips 900 to 1,400, with the looks on: the main frame takes at most 2 ms of GPU at 4x and at most 6 ms at 8x (today 3.64 and 17.46).
- The exact tier at the reference sub-pixel at 4x and 8x equals the native 1x run.
- With the user's choice of readback answer, the state hash of native 1x and native 4x runs is equal on every field.
- Sample counts against paraLLEl-GS at 4x on the shared grid are recorded.
- Video memory peaks at no more than 0.5 GB at 4x and 1.2 GB at 8x without HD.
- 8x is drawn on a device without 64-lane subgroups, or recorded as not checked.
- The user has approved each look from pictures in `work/frames/native-looks/`, set beside paraLLEl-GS's: fight, beam, stage 14, pause, story text, HUD at 43:18. These are recorded as user-confirmed.
- **Stop or go:** if the main frame at 4x is not clearly under 2 ms, or the user rejects the picture-tier budgets, the plan stops for the user's decision with the measurements.

**Risks.**
- Looks tuned on paraLLEl-GS's sample planes may read differently.
- Full-screen passes at 8x are bandwidth-bound.
- Until this stage the GPU numbers are arithmetic.

### Stage 8. In-between pictures on the native renderer, L1 (2-3 passes)

**Goal.** Replace the second paraLLEl-GS with a second native instance, and remove the fixed costs per picture.

**Work.**
- InBetweenFrames drives a GsRenderer: a second native instance (index 1, graphics queue), fed as today.
- The read-before-write snapshot instead of keepState/takeState and invalidate_vram.
- Persistent allocations and command pools owned by the renderer. Images made per picture are what filled 11.8 GB (`LINUX_RELEASE_PLAN.md:100-119`).
- Ordered, chunked submissions.
- The 2026-11-03 queue rule is replaced by the latency condition below (open question 4).

**Done when.**
- 60 fps check mode is byte-exact at 1x, 4x and 8x at flips 300, 500, 900 and 1,100, one of them in a super attack.
- At 4x, the worker takes at most 3 ms of processor time per picture (5.7 today).
- At 4x, an in-between picture takes no more GPU than the main frame plus 0.5 ms, scanout included. The presenter is recorded beside it.
- The main picture reaches the panel in at most 6.9 ms (median) at 60, 120 and 240 (`BT2_LATENCY_LOG`).
- CPU fight at 4x, 21:9, 3,440 x 1,440 and 240: at least 200 pictures a second shown, with the game at 59.94 fields a second.
- Video memory is at most 1.5 GB at 4x and 240.
- The state hash and the battle run are unchanged.
- The gate step "native 60 fps check" is added.

**Risks.**
- The one graphics queue: the 2026-11-03 lesson.
- If clears are not recognised, the restore is the frame's colour and depth: about 37 MB at 4x and 150 MB at 8x, or about 0.1 and 0.5 ms (estimate).

### Stage 9. Replay of the frozen frame, L2 (3-4 passes)

**Goal.** Remove the second front end per picture. Every picture comes from F's record.

**Work.**
- `replay.*`.
- Vertex arenas and indirect counts.
- F's commands recorded once and submitted per picture, if re-recording measures above 0.3 ms a picture.
- A structural mismatch (another draw count, key or order) re-records that picture and is counted.
- The governor steps back up.

**Done when.**
- 60 fps check mode is byte-exact at 1x, 4x and 8x over at least 1,000 flips, including a super attack.
- The worker takes at most 1 ms per picture, the VU1 rerun excluded.
- Fewer than 1% of pictures are re-recorded over the battle run.
- At 4x, an in-between picture takes at most 3 ms of GPU, with its scanout and present.
- CPU fight at 4x, 21:9 and 3,440 x 1,440:
  - at least 235 pictures a second with the game at 59.94 fields a second;
  - the main picture to the panel in at most 6.9 ms (median) at 240.
- Story episode 0's map and scenes meet the same figures.
- Video memory is at most 1.5 GB.

**Risks.**
- Granite's one-shot command buffers, and arena lifetimes across frame changes.
- Pairing faults carry over: the destroyed-Namek flicker, and about 10% of bones left at the newer pose (`HIGH_FRAME_RATE_PLAN.md:86`).
- At 240 the worker's VU1 rerun (7 x about 2 ms) may stay the bound.

### Stage 10. VU1 programs on the GPU for in-between pictures, L3 (4-6 passes; only if needed)

**Goal.** Remove the VU1 rerun from in-between pictures for the hand-written programs' keys.

It is built if:
- stage 9 does not hold 240 at 4x with one worker; or
- the user wants the load gone. The user's rule of 2026-11-02 is that less load counts too (`NATIVE_FIGHT_RENDERING_PLAN.md:48`).

It reopens the decision of 2026-11-02 for in-between pictures only. The main frame keeps the processor's VU1.

**Work.**
- `raster/vu1/`: `gpu_vu1.*`, `vu1_skinned.comp` (two lists and one list), `vu1_strip_clip.comp` and `vu_float.glsl`. Each follows the hand-written program's behaviour:
  - two-bone blend, DIV and FTOI4;
  - the ADC rule over the last three vertices' FCAND results;
  - the clipper: scale about the centroid by the I value; six planes in order; fans compacted by prefix sum in kick order, each before its strip.
- VU float, one implementation on every driver:
  - round toward zero, from the rounded result and its exact error. The EE FPU already does this on the processor (`NATIVE_FIGHT_RENDERING_PLAN.md:55`);
  - `precise`, so there is no contraction;
  - DIV by an integer mantissa divide;
  - denormals as zero, and infinities and NaNs clamped;
  - FTOI4 truncation and saturation.
- Entry registers per start: VF1-VF4, VF30, VF31, VF18 or VF9, and VI13. They come from a register-only replay of each start at the blended t, on the processor:
  - the stubs run as today;
  - the registers a heavy program leaves are taken from its blended inputs.

  The result is uploaded as a table.
- Unknown keys, the 428-pair variant and the stubs stay on the processor's rerun.
- `BT2_GPU_VU1=check` names the first mismatch by key, start, vertex and field. The same GLSL also builds an oracle compute that writes GIF bytes.

**Done when.**
- Per kick, 0 bytes differ from the processor's VU1 on the same blended VIF1, at t = 1 and at blended t. This holds over 2,000 flips of the CPU fight and the 5,100-frame battle run, on RADV and on the Windows driver. `battle_run.py` gets a judge rule for it.
- `gpu_vu1_tests.cpp` passes on synthetic batches:
  - rounding edges, DIV and clamps;
  - negative w (particles at −750: `NATIVE_FIGHT_RENDERING_PLAN.md:65`);
  - clipper fans.
- The worker takes at most 0.5 ms per picture. 240 at 4x takes at most half a core for in-between work.
- 60 fps check mode is exact.

**Risks.** High.
- GPU float exactness rests on fp32 add and multiply being correctly rounded. That is general Vulkan knowledge, tested by the oracle.
- Inherited registers at blended t.
- The clipper's data-dependent output.

### Stage 11. Remaining modes; the default (user's decision) (4-8 passes)

**Goal.** Every scene class native with 0 refusals. Then the user decides the default.

**Work.** For each class not yet covered:
- Ultimate Battle Z, the tournament, split screen, online (the hidden view is applied in the sink: `gs_command_sink.h:80-84`);
- the other super attacks;
- story episodes beyond 0;

first its census, then the stage 4 to 6 checks, then 60 fps check mode in each 3D class.

**Done when.**
- The full gate, the sweeps and the story episodes reached run with `BT2_GS_RENDERER=native` with 0 refusals.
- Both mode is within thresholds in every class, with the exact tier at 0.
- 60 fps check mode is exact in each 3D class.
- Two native peers at different scales online have equal state hashes.
- The user's play sessions are recorded, and the user decides the default.

**Risks.** Open-ended: modes that were never dumped.

### Stage 12. paraLLEl-GS out of the player build (user's decision) (1-2 passes)

**Work.**
- Remove from the player build what only paraLLEl-GS's path needed:
  - the paraLLEl-GS backend and the second-renderer path;
  - keepState/takeState;
  - `runtime/gs/gpu/native/`;
  - their patches: vram_backup, native_passes, quad_scanout, 64_samples, compute_queue, super_sampled_effects, texture_replacement, texture_upscale and the others only that path used.
- Granite still comes from the same checkout.
- Update `AGENTS.md`, `RUNTIME_LAYOUT.md` and `TOOLS.md`.
- The user's call: paraLLEl-GS may stay as a test-only reference behind its own CMake option, never linked into the player build, until PCSX2 captures exist on this PC (`2026-12.md:48`).

**Done when.**
- Stage 11's criteria have held for a release cycle, with the user's play sessions recorded.
- The gate passes without paraLLEl-GS.
- `gs_compare.py` on the native readVram compares fight frames 300 and 900 to 3,000 at 1x within paraLLEl-GS's envelope: at most 53 px over 16 levels, and 0 words in textures and palettes. This runs on the PC with the captures.
- Patch and line counts are recorded before and after.

**Risks.** The local exact reference goes away, and PCSX2 cannot run here today.

### Effort and milestones

| Stage | Passes (estimate) |
|---|---|
| 1 | 1-2 |
| 2 | 3-4 |
| 3 | 3-4 |
| 4 | 4-6 |
| 5 | 4-6 |
| 6 | 3-5 |
| 7 | 4-6 |
| 8 | 2-3 |
| 9 | 3-4 |
| 10 | 4-6, if needed |
| 11 | 4-8 |
| 12 | 1-2 |
| **Total** | **About 36-56** |

**Milestones.**
- Stages 2 to 6 deliver correctness and tooling, not speed.
- The first measurable speed is the main frame at stage 7.
- Pictures between frames speed up at stages 8 and 9, about 60% of the way in.
- Stage 7's stop-or-go and stage 8's GPU-per-picture figure are the two points to reconsider.

### Next session: where stage 1 starts

1. **Commit the documents.** Commit this plan and the five amendments. Correct `REFERENCE_ARCHITECTURE.md:22`.
2. **Add the timestamps.** Add GPU timestamps to the second renderer and the presenter (`runtime/gs/gpu/gpu_gs_backend.cpp`, `runtime/gs/gpu/in_between_frames.cpp`, `runtime/gs/gpu/gpu_window_presenter.cpp`). Then run the CPU fight at 1x and 4x, 240, fullscreen 3,440 x 1,440, Release, with a timestamped log in `work/logs/` that the user can follow with `tail -f`. Record the split.
3. **Run the VU1 census per mode** and record the tables.
4. **Extend the capability report** in `tools/graphics/gpu/driver_check` and record the RADV table.
5. **Ask the user** open questions 1 to 4.
6. **Then stage 2's first files:**
   - `runtime/gs/cpu/gs_layout.h`, with the sink calling it and `runtime/tests/gs_command_tests.cpp` unchanged and passing;
   - `runtime/gs/drawlist/gif_reader.*`, with the sink using it and the game thread's time per flip measured before and after;
   - `gs_front_end.*` with `runtime/tests/drawlist_tests.cpp`;
   - then the `check` mode.

## Out of scope

- **No Tenkaichi 3 port code and no decompiled game code.** No marker packets and no handlers gated on guest PCs.
- **No dropping of PS2 memory tricks.** The Tenkaichi 3 port drops about 240 primitives a frame. No ignored partial FBMSK, no 1+C taken as 1, and no fail modes switched off.
- **No GPU hardware clipping in place of the VU clipper.** Its enlargement is game-visible (`VALIDATION.md:72`). ADC triangles are dropped, as the GS drops them.
- **No GPU VU1 for main frames, no change to the game's 30 steps, and no extrapolation.**
- **No reordering of draws.** Only consecutive draws with identical state are merged.
- **No MSAA, and no averaging of alpha or depth before the scanout.**
- **No compute triangle rasterizer for the bulk of the drawing.** That would be paraLLEl-GS again.
- **No 1024 x 1024 targets per frame-buffer address.**
- **No decoding per (texture, palette) pair**, and no texture decoding on the processor.
- **No hosted adapter inside paraLLEl-GS.** It would be deleted later; the native renderer grows beside paraLLEl-GS in both mode instead.
- **No always-on 1x paraLLEl-GS in player sessions to answer readbacks.** It would cost about 3.7 ms of GPU a frame (`PERFORMANCE_PLAN.md:89`) plus a GS thread, and keep two implementations drawing every frame.
- **No second Vulkan device, no OpenGL backend and no new graphics library.**
- **No picture hashes as gate baselines across GPUs.**
- **No native renderer as the players' default** before stage 11 and the user's decision.

## Open questions for the user

1. **The exactness bar.** A GPU rasterizer's triangles cannot be byte-exact against the GS. The fighters pass differed on 1,220 px at 1x.
   - Proposed picture-tier limits, per frame at 1x: at most 53 px more than 16 levels off; at most 0.5% more than 2 levels off; frame alpha and Z top byte equal on at least 99.9% of written pixels.
   - Coverage, copies, palettes, scanout and VU1 output stay byte-exact.
   - If only byte-exact triangles are acceptable, only a compute rasterizer such as paraLLEl-GS meets the rule, and this plan stops at stage 1.
2. **Readbacks in native sessions.** Three possible answers:
   - (a) The native plane at the reference sub-pixel (proposed). The bytes are independent of scale and HD, but differ from paraLLEl-GS's within the picture tier. Online peers must use the same renderer.
   - (b) The native renderer at the player's scale, resolved. This is settings-dependent, as today.
   - (c) An always-on 1x paraLLEl-GS, which is out of scope above unless the user wants it.
3. **Player sessions.**
   - One renderer per session (proposed). A refusal stops by name, and native is offered as a setting once the gate and sweeps show 0 refusals.
   - Or routing by scene class, with handoffs between renderers. The gain reaches players earlier, but two renderers run in one session, and a handoff loses samples of persisted buffers for a frame.
4. **The queue rule of 2026-11-03.** Proposed replacement: in-between work on the graphics queue, ordered after the main picture's, with the main picture to the panel in at most 6.9 ms (median) as a done condition.
5. **VU1 on the GPU.** This plan uses it for in-between pictures only, and only if stage 9 does not hold 240 or the load matters. Does the user want the main frame's VU1 on the GPU as in the Tenkaichi 3 port? It would need the state hash's VU memory and the kick-route signals answered another way.
6. **Looks.** Each look re-expressed on the native renderer needs the user's approval again. alpha-to-depth, glow, fighters and alpha-fill are not ported unless the comparison shows a need.
7. **Smooth motion plan steps 3 to 5 on paraLLEl-GS** (second worker, the native passes at 8x, 8 x 4 samples). Do they go on meanwhile, for the players' default renderer, or wait for this plan?
8. **paraLLEl-GS after stage 11.** A test-only reference? A player setting named "exact renderer"?
9. **8x at 240 looks out of reach** by the bandwidth estimate. Is 120 at 8x, or a scale matched to the window at 240, acceptable?
10. **Windows.** When is the RX 6800 XT PC available for the capability table, the conformance tests and the stage 10 VU1 check?
11. **The intro's fade.** Today the readback makes it 1x. The Tenkaichi 3 port substitutes an on-card copy at full resolution. Matched by equal data here, that would be a look, not exactness. Is it wanted?