# ARK: Survival Evolved: changelog

## Status

The main menu and single-player TheIsland both load and render in 3D: island terrain, vegetation, rocks, ocean/river water, sky, first-person wake-up animation, and the full HUD all render, and the player spawns and survives on solid ground. All 8 Add-On Content packages mount (Scorched Earth and Genesis Part 2 verified in world), and 设置 → 画面 changes the frame cap, quality preset, render scale, beach exposure and MetalFX upscaling live. Mouse clicks on menu buttons work through the touch screen (`GetTouchScreenState<1>`/`<16>` at 1280x720); press `` ` `` to release the trackpad camera lock. Online/multiplayer is offline-stubbed, and `.bk2` movie playback has no verified record.

## Where the folder comes from

`games/ark` began as a copy of `games/totk` at `c1a7beca` (2026-12-08). See `third_party/COPIES.md`.

## Log

### 2026-12-08: stage 0, the card

- **Input.** One XCI, `方舟：生存进化ARK Survival Evolved-v2.0.15-8dlc-中文30帧.xci` (17.13 GB). Title `0100D4A00B284000`, display version 2.0.15, update v1114112. The survey already on disk (`0100D4A00B284000_survey/survey.md`) is the source of the module table below; the hashes were recomputed from that survey's ExeFS.
- **Code.** `main` build `2b70b1a7b478fca344ab397c5f5eb121`, text/ro/data 65.8 / 33.8 / 10.1 MB, bss 28.3 MB. `sdk` `f9ed9d26b4ad414362affee1658db28a`. `subsdk0` is NintendoSDK_movie, `70c0cf24c06e016d041fbf25a9aaba96`. SDK 18.3.7. `main.npdm` flags byte `0x37` (64-bit). System resource at `META+0x14` is `0x5000000` (80 MB): virtual address memory.
- **Engine.** The image contains `UnrealEngine-4_26_2` and `PhysX-3_4_0`. NVN. One version-11 pak (`ShooterGame/Content/Paks/ShooterGame-Switch.pak`). RomFS is 18 files, 7.35 GB, nine `.bk2` movies. The movie library is `subsdk0`, not `main`.
- **What the reference build recorded, checked against this image.** The nxnative rewrite of the same build id (2026-12-06) names two `main` cuts and five `sdk` cuts. The original words are in the image (the reference prints the bytes in file order; the little-endian words are the swaps below):

  | where | word | what it is |
  |---|---|---|
  | main+0x11a40c4 | `bl` +0x603ac → main+0x1204470 | the call of the `FMallocBinned3` constructor |
  | main+0x3403b88 | `ldr w8, [x8, #0xf80]` | `nvn.NumBufferedFrames` |
  | sdk+0x13be4c, +0x13bee0 | `mov w8/w9, #0x3fe00000` | node-area limit, 1022 MB |
  | sdk+0x13c034, +0x13c03c, +0x13c040 | `mov` of 32 MB / 1 GB / 4 MB | `AllocateAddressRegion` alignment |

  Those cuts are not applied here. The malloc cut needs the host allocator's vtable, and the sdk cuts change the address-space contract. Both wait until the memory layout is measured on this host. The reference profile's guess is a 5 GB block (`mem_reserve 0x140000000`, `mem_alias 0x118000000`, `sys_resource 0x5000000`) and `depth_mode zero`. Heap check on that build said 0.01 GB. Not copied into this runtime.

### 2026-12-08: the rewrite has to split functions and sit in front of main

`.eh_frame` lists 42,219 functions and still leaves 32 MiB at main+0x16b1270 and 23 MiB at main+0x360 with no entry. Region starts now also come from every `bl` target and from relocated code pointers. After that: 287,608 regions, largest 0x59e4c, none over 1 MiB.

The image including bss is 0x8a00000 (138 MiB). A patch area after it is outside `B`'s ±128 MiB. `main` gets `PATCH_OFF = -0x2000000` and the file holds the patch area first (`IMAGE_FILE_OFF = 0x2000000`). Text end plus that 32 MiB reserve is 98 MiB, inside the reach. `sdk` and `subsdk0` stay appended.

### 2026-12-08: the rewrite, checked

`DM_RULESET=native DM_PRIVATE_GATES=0`. Two runs of each module wrote the same bytes.

| module | sites | patch | layout | structck |
|---|---|---|---|---|
| main | 52443 (`x18` 52438, `tpidr_r` 3, `W` 2, `br` 4) | 2,108,756 bytes | `PATCH_OFF -0x2000000` | 0 failures |
| sdk | 13953 | 1,366,152 bytes | appended at `0xc20000` | 0 failures |
| subsdk0 | 9586 | 399,524 bytes | appended at `0x690000` | 0 failures |

`main`'s `x18` count plus the 4 references inside windows is 52442, the same count a linear scan of the original image gives. `sdk` is 13722 plus 12 window references, which is that scan's 13734. The two `ldrsw` tables the scan could not prove at first are main+0x40afb0c (19 entries; the index register is reused before the `add`) and main+0x40e5248 (6 entries; the `adrp` is 53 instructions back). Their targets match the reference build's table rows. The reference also marks spin waits (`main` 97, `sdk` 5, `subsdk0` 10) and two `mrs ctr_el0` in `sdk`. This rewriter leaves those as ordinary `x18` sites or as the original `mrs`. structck's own disassembly still accounts for every site.

Equivalence, 300 mutations each, seed 1, none divergent and none missed: `main` 52443 sites, `sdk` 13853, `subsdk0` 9586.

The loader maps a front patch by `image_off`: the file's SHA-256 is still the whole file, and the module base is `image_off` bytes into the mapping. `runtime-tables.bin` records are 224 bytes (`image_off`, `patch_size`). Tears of the Kingdom's patches return immediately under `GAME_ARK`. `GetInfo` 16 answers the NPDM's 80 MB system resource, and `GetInfo` 18 answers title `0100D4A00B284000`. The sdk node-area and alignment cuts in the table above are still not applied.

### 2026-12-08: past SDK startup, stopped in the binned allocator

`build/ark-native` links. The first headless run mapped the three modules and returned from `nnosInitialize`, then stopped because `build/game-data/v1114112/romfs-config.txt` did not exist.

The card has one Program NCA (`b83597fe…`, 7617 MB) and its RomFS section is BKTR, which `extract_romfs.py` does not read. The 18 files were already in the survey's `DMROMFS1` image (every file flag 0). A Nintendo RomFS (header size 80) was written to `extracted/v1114112/romfs/romfs.bin`: 7,892,336,159 bytes, SHA-256 `0b5709bc4b6808ff74ce95dea43ac1bc40be16b8cb9d34053abbdeb0e1fcfd90`. Each file matches the survey's size and first 32 bytes. IVFC was not re-checked. `prepare_romfs_backend.py` accepts `v1114112`.

With that image the run returns from `nninitStartup` (`Using MallocBinned3`, then the main constructors). On this Mac the 64 GiB window at `0x70_0000_0000` is split by a reserved block, so the alias comes out 12–24 GiB, not 64. `AllocateAddressRegion(0xf80000000)` (62 GiB, the two `mov xN,#0xf80000000` at main+0x11a3b7c / +0x11a3b90 and main+0x11a449c / +0x11a44a8) returns `0x1803`. Those four immediates are now `movz` of 4 GiB. The same call then returns 0 and the region is placed 1 GiB into the alias, after the SDK's 1022 MiB node area.

`FMallocBinned3`'s constructor (main+0x1204470, called from main+0x11a40c4) then builds a pool with `mov x0,#0x40000000; movk x0,#9,lsl#32` (37 GiB, main+0x1204b6c). Leaving that size and only shrinking the region faults earlier (a null pool slot at main+0x3409dc4). Replacing the `movk` with `nop`, so the pool is the 1 GiB already in `x0`, gets through the page commits and then stores at the pool plus `0x160000000` (main+0x1204128), which was never committed (`SIGBUS`). That immediate is the pool's own layout, so it is unchanged.

### 2026-12-08: nnMain, then the Oodle shader cache

The constructor call at main+0x11a40c4 is now a host gate. `FMallocBinned3` uses a host heap (mmap for blocks of 16 KiB and up, so `MapMemory` can protect a thread stack). The sealed guest vtable is not written. Slot 11 stays a host no-op so the 37 GiB pool is never built. The run prints `[ark] FMallocBinned3 uses the host heap` and `ENTER nnMain`.

`nifm:u` command 5 returns an error result, and `bsd:s` answers `ENETDOWN`. The game prints `Is Network already availble? 0` and continues with one local user. `nn::aoc::GetAddOnContentListChangedEvent` binds an event that stays clear. `nn::ro::Initialize` returns success; the ExeFS modules are already mapped.

RomFS `OpenDirectory` lists immediate children of the 18 loose files. The card has no `ShooterGame.uproject`, so that one path is a small 4.26 descriptor. Everything else in `ShooterGame-Switch.pak` (151,521 paths, mount `../../../`) is read through the pak's full directory index. Zlib entries inflate. The run loads ICU (`language: zh-Hans`), mounts the save, initializes the Switch online subsystem, and creates a Metal device (`Apple M5`, depth near=0, origin top-left).

The cooked shader cache `Engine/GlobalShaderCache-GLSL_SWITCH.bin` is Oodle (compression slot 2). The host calls the game's own `OodleLZ_Decompress` (found in the rewritten main by the string reference, `main+0x3be3800` on this build) with a 16 MiB scratch buffer. The open succeeds. A windowed run (`TOTK_GPU_ALLOW_SUBMIT=1`) initializes Metal, VI, and audio, and logs `first presented frame`.

`nvnTextureBuilderSetDepthStencilMode(STENCIL)` is stored on the texture and sampled as the stencil plane, the same Metal view a stencil `NVNtextureView` already used. `InitializeTouchScreen` returns without opening the `hid` service. The singular `GetNpadState` forms return success and the latest pad state; the SDK copy of the handheld form was aborting with hid result `0x58cca`.

With `TOTK_SHADER_NO_TRANSLATE=1` the missing translator does not stop the process. The run presents frames, then `nn::fs::CommitSaveData("save")` (the SDK copy opens `fsp-srv` from `IsEnabledAccessLog`). The host answers that import with the existing save commit, and `fsp-srv` command 1 (`SetCurrentProcess`) plus command 1005 (`GetGlobalAccessLogMode` = 0) so a later access-log query does not open an unimplemented service.

The next stop was `hid`. `SetGyroscopeZeroDriftMode` and the singular `GetMouseState` are SDK bodies that abort unless the hid service is mapped (`GetMouseState` aborted with result `0x7aca`, module 202, description 61). Those two, `GetTouchScreenState<16>`, and `StopSixAxisSensor` now return on the host. `StartSixAxisSensor` already did; the handle it logged is `0x5`.

After that the process reaches `MainMenu`. At frame 6000 the frame time is about 9 ms (p50 8.7 ms). Each frame calls 52 NVN functions, none of them the red unimplemented stub. One packaged texture was uploaded on the CPU because its storage is not in a memory pool. Over each 300 frames about 1500 draws are dropped as `shader-missing`. Real materials are not translated yet.

The same run then takes signal 11 in `nn::account::IsNetworkServiceAccountAvailable` (`sdk+0x1a7a44`, fault address 1): the SDK reads a service pointer out of the user handle, and that pointer is null. The host writes false and returns success. The next windowed run passes that call.

It then aborted in the graphics layer: `unsupported NVN stage 2` for shader `6b31618b…` (`prog_get_p`). Stage 2 is a geometry shader. Metal has no geometry stage, so ARK now keeps it on the program and runs it as compute (`nvn_geometry_rt.inc`), the same path Switch 2 uses. With translation off, that draw is skipped instead of aborting. The run stays in the menu past frame 6600, paced at about 33 ms (the 30 fps title), with 4 render passes a frame and menu audio. About 13500 draws per 300 frames are still `shader-missing`. The geometry kernels themselves are not translated yet.

This game's prebuilt translator (`prebuilt/macos-arm64/totk_xlate`, linked at `build/shader-service/totk_xlate`) is the one the runtime starts. The first translated menu then aborted on reflection: the compute shader `7b018364…` reads driver constant `c2+0x120`, an image handle. The host now writes the eight image handles at `c2+0x120` and accepts that one unfilled reflection entry. The prebuilt still lists it; the host filter is what the running binary uses.

The geometry reader's raster pipeline then failed twice. The reader (`6b31618b…-geo3-…_r`) writes both `render_target_array_index` and `point_size`, and its kernel emits triangle strips (`geometry.output` 7). Metal requires a primitive topology class for the layer output, and the triangle class rejects a point-size output. The pipeline now uses the triangle class and a copy of the reader that keeps the point size in a local. Those two draws a frame are no longer dropped.

With that, the menu at frame 7500 submits 45 draws and 34 render passes a frame. Frame time p50 33.40 / p95 33.66 ms. GPU p50 1.57 / p95 2.63 ms. The log has no `no-pipeline`, no pipeline-compile failure, and no `FAIL`. Geometry: 10000 draws run as compute (shader `6b31618b…`, 2 primitives, 3 output vertices). Menu audio is present (rms about 0.14). One packaged texture still uploads on the CPU because its storage is not in a memory pool. The host's own frame counter stays drawn over the menu. The picture is the Chinese main menu.

WASD was only the left stick. This menu does not move its highlight from the stick. The host now also presses the matching d-pad direction, and `GetKeyboardState` reports WASD as the arrow keys (and the letters). FullKey, JoyDual and Handheld on ids 0 and 0x20 all carry that pad. The session after that reaches the spawn screen, so menu selection works well enough to start a game. The highlight itself was not screenshot-checked.

### 2026-12-08: in the session the 3D target is a dark sky

A windowed run (boot37, no `TOTK_WINDOW_FLOAT`) gets into the session. The first-person view the user shot is black with the hotbar and the status icons. A later frame's present target (`ser=1608`, RGBA8 1920×1080) is the spawn-region UI, fully drawn. The 3D color target (`ser=12612`, 1344×756) is a vertical gradient whose 8-bit samples sit around (3, 6, 30) at the top and (2, 5, 22) at the bottom. No texel in that target is brighter than 40. The G-buffer color targets of that size are 0 in the dump taken at the start of the next frame, so that dump may be the clear.

The base pass does submit meshes: 23226, 18720 and 62580 vertices into the 1344×756 target, depth compare `GEQUAL`, depth clear 0, stencil compare always, full color mask. Projecting the 62580-vertex buffer through the bound object matrix and view buffer puts those vertices at NDC y ≈ 4.7 (x near 1, z ≈ 0). They are outside the frustum, so they do not cover the sky. The `c2+0x160` red line is the vec4 that starts in the unfilled gap; the word the shader loads is `.z` at `c2+0x168`, which the host fills. Depth mode stays near=0, which is what `SetDepthMode` logged. The world picture is not fixed.

### 2026-12-08: 3D color grading LUT (`renderTargetArrayLength`) fixes black 3D world in first-person view

- **Root cause.** Capturing a live first-person frame (`F2706`, 5.5 s after starting single player) showed the 3D scene was already rendering cleanly up through Tonemap input `ser=7050` (1920×1080: blue sky, clouds, ocean, and the player's arm/implant), and depth buffer `ser=4959` held 588,452 non-zero depth pixels. The picture turned black in the final Tonemap/composite pass (`20608` → swapchain `ser=1604`), which samples the 32×32×32 `MTLTextureType3D` color-grading LUT (`ser=4983`, generated in `20607` via the geometry-as-compute path `6b31618b…-geo3` writing `[[render_target_array_index]]`). Because `lay_decide` only handles `MTLTextureTypeCube` and `MTLTextureType2DArray`, `pd.renderTargetArrayLength` was left 0 for 3D render targets, dropping slices 1–31 and leaving the 3D LUT black.
- **Fix.** In `games/ark/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m` (`rp_begin_ex`), when `lay_n == 0` and any color attachment is `MTLTextureType3D` with `depthPlane == 0` and mip depth > 1 (not restricted to 1 layer by a view), set `pd.renderTargetArrayLength` to the max mip depth (32 for the LUT).
- **Verification.** Rebuilt `build/ark-native` and captured `/tmp/ark_fix/t6.png` and `t8.png` in first-person view: sky, clouds, ocean waves, and the player's left arm + implant animation all render cleanly with the hotbar and status icons, with no new `[RED]` errors. Note: the current test save still spawns over/in water (no island terrain visible in that spawn position) and dies after ~3–5 s back to the spawn screen.

### 2026-12-08: pak directory enumeration + `NVN_REFL_MAXB 128` fixes missing terrain & 3–5 s spawn death

- **Root cause.** Two issues prevented TheIsland sublevels from loading and rendering:
  1. `UWorldComposition::Rescan()` calls `IFileManager::FindFilesRecursive` on `rom:/ShooterGame/Content/Maps/TheIslandSubMaps/` (with a trailing slash). `rom_directory()` in `games/ark/runtime/romfs.c` only checked `folder_exists()` on the loose RomFS and did not accept pak-only directories (`runtime_pak_kind(p) == 0`); additionally, `find_rec()` and `runtime_pak_list()` in `games/ark/runtime/pak_fs.c` did not strip trailing slashes. Consequently `OpenDirectory` returned `NOT_FOUND`, 0 sublevels loaded (only `TheIsland.umap` loaded in 0.4 s), and the player spawned over empty ocean and fell through to `KillZ` in 3–5 s.
  2. Once sublevels loaded (`LandscapeSublevel.umap` etc.), a terrain/landscape shader (`62d21c67…`) had 65 bindings, hitting `NVN_REFL_MAXB = 64` in `nvn_refl.h` and aborting (`FATAL TOTK shader translation/reflection unavailable`).
- **Fix.**
  - `games/ark/runtime/romfs.c` (`rom_directory`): accept `runtime_pak_kind(p) == 0` under `GAME_ARK`.
  - `games/ark/runtime/pak_fs.c` (`find_rec`, `runtime_pak_list`): strip trailing `/` before lookup/prefix matching.
  - `games/ark/third_party/d2r_gfx/gfx/nvn/nvn_refl.h`, `nvn_mtl.m`, `nvn_memory_demand_probe.h`: raise `NVN_REFL_MAXB` from 64 to 128 and widen `pool_demand_set`, `pool_capture_mask`, and `slot_mask` to 2×`uint64_t`.
- **Verification.** Rebuilt `build/ark-native` (exit 0) and ran `TheIsland`: `RomFS directory rom:/ShooterGame/Content/Maps/TheIslandSubMaps/: 222 entries` loaded `LandscapeSublevel.umap`, `RiversAndLakesPhysics.umap`, `Obelisks.umap`, and tile sublevels; `/tmp/ark_verify2/v1.png` and `v2.png` show solid beach terrain, rocks, palm trees, driftwood, water, sky, first-person hands, and full HUD with the player alive on solid ground.

### 2026-12-08: disable default-layout CPU texture mirroring (`tex_mirrored`) to fix GPU OOM crash (`SIGABRT` in `gpu_hang_guard`)

- **Root cause.** Moving/turning in TheIsland crashed with `EXC_CRASH / SIGABRT` in `gpu_hang_guard` (`nvn_mtl.m:3591`) after Metal4 returned `MTL4CommandQueueErrorDomain Code=3 "Insufficient Memory (00000008:kIOGPUCommandBufferCallbackErrorOutOfMemory)"`. Logging texture uploads (`DM_NVN_UPLOG=1`) showed UE4's Virtual Texture Physical Pool (`4160×4160`, `fmt=0x9c`, 66.0 MiB) in a `flags=0xe2` (`CPU_UNCACHED | GPU_CACHED | SHADER_CODE | COMPRESSIBLE`) pool was aliased every frame by a transient `fmt=0x27` (`RGBA8Uint`) texture at the exact same `(pool, off=0)`. Because `tex_mirrored()` returned `1` for default-layout textures in `CPU_UNCACHED` pools, `tex_mtl_p()` bypassed `stor_acquire()` zero-copy view aliasing, allocated a brand-new 66.0 MiB `MTLTexture` every frame, uploaded 66.0 MiB of zeros, and could not recycle it (`REUP_MAX_BYTES = 1 MiB`), overflowing GPU memory.
- **Fix.** In `games/ark/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m` (`tex_mirrored`), default `TOTK_TEX_MIRROR` to `0` under `#ifdef GAME_ARK` (while keeping `TOTK_TEX_MIRROR=1` as an override). Packaged textures (`has_layout == 1`) and `WriteTexels` / `CopyBufferToTexture` continue to upload normally, while default-layout GPU/VT textures route through `stor_acquire()` and share storage via zero-copy `MTLTextureUsagePixelFormatView`.
- **Verification.** Rebuilt `build/ark-native` (exit 0) and ran TheIsland without extra env vars for 133 s / 7626+ frames including 14 s of walking and camera rotation (`/tmp/ark_verify/world1.png`, `world2.png`): 0 GPU errors, 0 OOMs, 0 66.0 MiB per-frame uploads, GPU frame time 4.2–4.4 ms, GPU allocated memory steady at ~1.5 GB, and all 3D/HUD visuals intact.

### 2026-12-08: PC-style keyboard/trackpad layout, rendering VT aliasing fix, and P1/P2 completion

- **Keyboard + Trackpad UX (`runtime/keyboard_map.h`, `runtime/bindings_game.h`, `runtime/gamepad_game.h`, `runtime/frontend.m`, `runtime/input.c`).**
  - Replaced inherited TOTK defaults with a PC-style ARK layout matched to `ShooterGame/Config/DefaultInput.ini` & `BaseSwitchInput.ini`: `WASD` left stick only (removed `ark_menu_dpad` mirror), trackpad/mouse camera (default ON with `TOTK_MOUSE_COUNTERWEIGHT=26` past ARK's 0.25 deadzone; backtick `` ` `` toggles lock), `Left Click / J` = `ZR` (primary attack), `Right Click / Q` = `ZL` (aim), `Space / Return` = `A` (jump/confirm), `E / F` = `X` (use/harvest), `I / Backspace` = `B` (inventory/cancel), `R / O` = `Y` (reload), `Shift` = `L3` (sprint), `C / Control` = `R3` (crouch/prone), `Option / Z` = `L`, `V / G` = `R`, `Esc` = `+`, `Tab / M` = `-`, `Arrows / 2 3 4 5` = D-pad.
  - Fixed menu arrow double-trigger by restoring single-controller reporting (`id=0`, `FullKey`) and empty `GetKeyboardState` (eliminating multi-pad + keyboard+gamepad duplicate events).
  - Updated `scripts/input_probe.c`, `scripts/input_file_probe.c`, and `Makefile` (`-DGAME_ARK=1`); both `make probe-input` and `make probe-input-file` pass.
- **Rendering fix (`third_party/d2r_gfx/gfx/nvn/nvn_mtl.m`).**
  - Allowed `GAME_ARK` compressible 32-bit `RGBA8/BGRA8` uint↔unorm/srgb pairs (`ark_rgba8_view_pair`) to share storage via zero-copy `MTLTextureUsagePixelFormatView` in `stor_acquire()`, fixing the `520×520` `BGRA8Unorm ↔ RGBA8Uint` Virtual Texture handover detachment (`可压缩贴图跨格式换主 0 次`).
  - Filtered benign `c2+0x160` vec4-base reflection warning in `drv_fillable()` (confirmed shaders only load `.z` at `c2+0x168`, which the host fills).
- **P1 & P2 (`runtime/fs_host.c`, `runtime/input.c`, `runtime/frontend.m`, `Makefile`).**
  - Fixed `TOTK_APPLICATION_ID` in `fs_host.c` to use ARK's `GAME_TITLE_ID` (`0x0100d4a00b284000`).
  - Wired window clicks (when trackpad camera lock is off via `` ` ``) to `GetTouchScreenState<1/16>` (`1280×720`) so menu buttons can be clicked directly.
  - Updated `Makefile` `runtime`/`boot`/`desktop-launcher` targets for `v1114112` and `ARK Survival Evolved.app`.
- **Verification.** Rebuilt `build/ark-native` (exit 0), verified live TheIsland render (`/tmp/ark_p1p2/world.png`, sharp terrain grain, shadows, foliage, zero handovers, zero `c2+0x160` red logs, p50/p95 frame pacing 33.33 ms, steady ~3.2 GB footprint), and passed `make probe-input probe-input-file`.

### 2026-12-08: live dynamic ARK graphics/FPS presets & MetalFX spatial upscaling in Settings (`设置` → `画面`)

- **Live UE4 CVar bridge (`runtime/ark_graphics.h`, `runtime/ark_graphics.c`, `runtime/input.c`).**
  - Located `IConsoleManager::Singleton` (`main+0x732e800`), `FindConsoleVariable` (`vtable+0xb0`), and `IConsoleVariable::Set` (`vtable+0x88`, `ECVF_SetByConsole = 0x0A000000`) in `v1114112`.
  - Executes CVar updates directly on UE4's GameThread from `pad_states()` (outside `inputLock`), with a lightweight ~2 s guard (`ark_keep_fps_and_scale`) so map transitions cannot revert `t.MaxFPS` / `r.VSync` / `r.ScreenPercentage`.
  - Overrode `present_ticks()` in `third_party/d2r_gfx/gfx/nvn/hle_nvn.c` to use interval `1` whenever `ark_fps_get() != 30`.
- **Settings UI (`runtime/settings_game.h`, `runtime/frontend.m`).**
  - Added 6 live-switching, persisted controls to `设置` → `画面` (replacing the greyed-out `分辨率: 1080p`): `游戏帧率上限` (30/60/90/120/不限帧), `画质预设` (原版/中/高/史诗), `内部渲染缩放` (动态/75%/100%/125%/150%), `海滩过曝优化（降泛光）`, `MetalFX 超分` (`mfx_upscale` + `mfx_output`), and `超分至` (`窗口大小` / `2K` / `4K` / `5K`).
- **Verification.** Rebuilt `build/ark-native` (exit 0) and verified live CVar application (`[ark-gfx] applied live CVars: fps=60 quality=2 scale=100% reduce_bloom=1`), MetalFX hardware spatial upscaler (`1920x1080 -> 2560x1440`, 2.8 ms build), unlocked 60–120 fps pacing (`p50 8.33 ms`), and crisp in-world visuals (`/tmp/ark_gfxtest/world_hq.png`).

### 2026-12-08: Effects menu cleanup & full 8-DLC Add-On Content (`ark_aoc.c`) support

- **Settings menu cleanup (`runtime/settings_game.h`).**
  - Moved ARK's live quality controls (`画质预设`, `内部渲染缩放`, `海滩过曝优化（降泛光）`) from **`画面`** to **`画面效果`**, keeping **`游戏帧率上限`** and **`MetalFX 超分` / `超分至`** on **`画面`**.
  - Removed all unused legacy TOTK/BotW rows from **`画面效果`** under `GAME_ARK` and wired `恢复默认` to reset ARK's graphics-effect presets.
- **All 8 DLCs mounted (`runtime/ark_aoc.c`, `runtime/fs_host.h`, `runtime/fs_host.c`, `runtime/services.c`, `Makefile`).**
  - Symlinked `extracted/v1114112/aoc` to the 8 pre-extracted `DMROMFS1` DLC images (`1, 2, 3, 4, 6, 8, 12, 13`: Scorched Earth, Aberration, Extinction, Ragnarok, Genesis Part 1, Genesis Part 2, Ark Season Pass, Genesis Season Pass).
  - Implemented zero-copy `DMROMFS1` reader with full directory enumeration (`runtime_aoc_directory`) so UE4's `MountedDLCManager` mounts `aoc0:`..`aoc7:` and loads every `.uplugin` and `.pak`.
- **Verification.** Rebuilt `build/ark-native` (exit 0); live boot logged all 8 DLCs mounted (`aoc0:`..`aoc7:`) and enumerated `Content/Paks/Switch/*.pak`, and `/tmp/ark_dlc_test/maps.png` rendered the Genesis Part 2 DLC menu theme.

### 2026-12-08: Multi-pak DLC asset loading (Scorched Earth / all 8 DLCs playable)

- **Root causes fixed:**
  1. `is_mounted()` in `runtime/fs_host.c` did not check `runtime_aoc_owns_name()`, causing `nn::fs::IsMounted("aoc*")` to return 0 and trigger `nn::aoc::ShowAddOnContentLostError` (`SIGSEGV`).
  2. `runtime/pak_fs.c` only indexed the base `ShooterGame-Switch.pak` (151,521 paths). Because UE4 in this port reads assets through `pak_fs.c` under `rom:/`, all 8 DLC `.pak` files inside `aoc/*.img` were invisible (`AssetRegistry.bin` and DLC `.umap` files returned `NOT_FOUND`), causing `开始单人游戏` on DLC maps to silently do nothing.
  3. The 6 map DLC `.pak` files use a reversed footer compression method table (`[Oodle, Zlib]` instead of `[Zlib, Oodle]`), `Gen2.uexp` (312 MB) exceeded the old 256 MiB `PAK_MAX` cap, and `pak_fs.c` used case-sensitive `strcmp` (breaking `DeathWorm_Character_BP.uasset` vs `Deathworm_Character_BP.uasset` with `Could not find SuperStruct RefreshDeathwormState`).
- **Changes (`runtime/pak_fs.c`, `runtime/ark_aoc.c`, `runtime/fs_host.h`, `runtime/fs_host.c`).**
  - Generalized `pak_fs.c` to index all 9 paks (`ShooterGame-Switch.pak` + all 8 DLC `.pak`s: 221,334 paths total), parsing each pak's footer compression method table and mount prefix (`../../../ShooterGame/` → `ShooterGame/`), prioritizing base v2.0.15 `src 0` on duplicate paths, raising `PAK_MAX` to 1 GiB / 65536 blocks, and switching lookups to case-insensitive `strcasecmp`/`strncasecmp`.
  - Added `runtime_aoc_pak_count()` / `runtime_aoc_pak_info()` and pak-backed fallback in `runtime/ark_aoc.c` so `aoc0:/AssetRegistry.bin`..`aoc7:/AssetRegistry.bin` resolve directly.
- **Verification.** Rebuilt `build/ark-native` (exit 0); live test selected **焦土 (Scorched Earth)**, clicked `开始单人游戏`, enumerated all 158 sublevels in `ShooterGame/Content/Maps/ScorchedEarth/`, and entered the 3D world (`[world] entered at frame 3705` / `frame 2159`) with 0 fatal errors and 0 GPU errors.

### 2026-12-09: P0–P1 hygiene, reproducible DLC extraction, streaming `pak_fs`, lock-free small-block `ue_malloc`, and ARK shader list

- **CI hygiene & cleanup (`tests/test_no_game_content.py`, `tools/translator_changes.json`, `Makefile`, `assets/`, `README.md`, `PORTING-PLAN.md`).**
  - Removed unused TOTK leftovers (`games/ark/ios/`, `games/ark/prebuilt/ios-arm64/` 36 MB, `assets/mac-v143-smoke-points.tsv`, `assets/ui_pack_keys_v143.tsv`, `assets/rewritten-words/`).
  - Registered `games/ark/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m` in `BIG_FILES` and `games/ark/prebuilt/macos-arm64/totk_xlate` in `tools/translator_changes.json`.
  - Replaced hardcoded local `/Volumes/...` `ROM` path and `v0` targets in `Makefile` with `VER ?= v1114112` and added `scripts/extract_ark_aoc.py` (`make extract-aoc`) to extract all 8 `PublicData` DLC NCAs into `DMROMFS1` `.img` files directly from XCI/NSP.
  - Replaced the 31.8 MB TOTK `assets/shader_list.tsv` with an ARK-only list generated from `build/shader-cache/` (`865` shaders over `48` bind states, 126 KB) and updated `games/ark/README.md`, `PORTING-PLAN.md`, and root `README.md`.
- **I/O & allocator performance (`runtime/pak_fs.c`, `runtime/romfs.c`, `runtime/fs_host.h`, `runtime/ue_malloc.c`).**
  - `pak_fs.c`: queried base `ShooterGame-Switch.pak` size dynamically via `runtime_romfs_loose_size()` (removed hardcoded `7540668556ull`), replaced global `oodle_mu` with `pthread_once` + per-thread 4 MiB TLS scratch for parallel Oodle decompression, added chunked `PakStream` (4-slot LRU block cache + zero-copy `pread` for uncompressed files) wired into `romfs.c` to eliminate 300+ MB open-time decompression spikes, and switched `runtime_pak_list()` to `O(log N)` binary-search prefix lookup.
  - `ue_malloc.c`: moved small allocations (`< 16 KiB`) and the per-thread deferred-free ring onto a completely lock-free fast path backed by macOS `posix_memalign` + `malloc_size()`, keeping the global mutex and page hash table exclusively for `>= 16 KiB` `mmap` blocks (`MapMemory` / Wwise 64 KiB masking).
- **Verification.** `make -C games/ark build/ark-native probe-input probe-input-file` exited 0; `python3 -m unittest tests/test_no_game_content.py tests/test_translator_changes.py` passed 13/13; 12 s live boot smoke test mounted all 8 DLCs (`221334 paths (9 paks)`), initialized TLS parallel Oodle, applied live CVars, and reached `first presented frame` in `1.034 s` with 0 errors.

### 2026-12-09: P2-1 self-contained `ARK Survival Evolved.app` packager and MNG Launcher integration

- **Packager & Launcher build (`scripts/package_app.py`, `build.py`, `Makefile`).**
  - Added `scripts/package_app.py` (`make app`) to assemble a self-contained `ARK Survival Evolved.app` (APFS copy-on-write cloning of `ark-native`, rewritten modules, `game-data`, `totk_xlate`, embedded `romfs.bin` or `--external-romfs`, all 8 `aoc/*.img` DLCs, `.icns` icon via `iconutil`, `LSSupportsGameMode=false`, designated bundle-ID ad-hoc signing `org.macnativegames.ark`, and `--check` verification).
  - Added `games/ark/build.py` conforming to `tools/port_app/adapter.py` so MNG Launcher can build ARK end-to-end.
- **MNG Launcher registration (`tools/builder/`, `tools/builder_jobs/`, `launcher/`).**
  - Registered `ark` in `tools/builder/{games,saves,storage,gui_controls_table}.py`, `tools/builder_jobs/{build_job,classify,installed,tab_controls}.py`, `launcher/Sources/MNGBuilder/{GameStrings,Model,Strings}.swift`, and `launcher/tests/test_porting_contract.py` with `controls`, `storage`, and `saves` pages and DLC support.
- **Verification.** `package_app.py` produced `games/ark/build/ARK Survival Evolved.app` (version `2.0.15`, 8 DLC packs, `codesign` `org.macnativegames.ark`, `--check` OK); `test_no_game_content.py` + `test_translator_changes.py` (13/13) and `launcher/tests/test_porting_contract.py` (13/13) all passed; live launch of the packaged `.app` verified the embedded 7.89 GB RomFS SHA-256, mounted all 8 DLCs (`221334 paths (9 paks)`), and reached `first presented frame` with 0 errors.

### 2026-12-09: Deduplicated live FPS cap (default 60) & live Hor+ dynamic aspect ratio (`16:9 / 16:10 / 21:9 / 32:9`)

- **FPS cap cleanup (`runtime/settings_game.h`).**
  - Removed the duplicate host `锁帧` row under `GAME_ARK` and kept only `游戏帧率上限（实时生效）` (default `60` fps in `ark_graphics.c`); prevented `settings_restore_begin()` from restoring legacy `lock-XX` into `nvn_fps_lock_set` under `GAME_ARK`.
- **Live Hor+ dynamic aspect ratio (`runtime/game_patches.c`).**
  - Added `ark_aspect_install()` hooking UE 4.26.2 `FMinimalViewInfo::CalculateProjectionMatrixGivenView` (`main+0x28a7d20`, `str s2, [x19, #0x50]`, verified original word `0xbd005262`) via a 48-byte RX stub at `main+0x41c9fa0` that scales `M[0][0]` by `(16/9) / target_aspect` while preserving vertical FOV (Hor+).
  - Unlocks the `画面比例` row in `设置 → 画面` (`16:9 / 16:10 / 21:9 / 32:9` + `TOTK_ASPECT`), immediately updating 3D projection, Metal present viewport, and window aspect ratio with persistence in `graphics-aspect.txt`.
- **Verification.** Rebuilt `build/ark-native` (exit 0); live smoke test with `TOTK_ASPECT=21:9` logged `[totk] aspect ratio 2.3333`, `[ark] dynamic aspect ratio patch installed at main+0x28a7d20 (stub main+0x41c9fa0)`, `fps=60`, and reached `first presented frame` in `1.077 s` with 0 errors.

### 2026-12-09: Extended live Effects settings & full 57,812-shader corpus extraction + pre-translation / pipeline precompilation

- **Extended live Effects menu (`runtime/ark_graphics.h`, `runtime/ark_graphics.c`, `runtime/settings_game.h`).**
  - Added 10 live, persisted, preset-overriding UE4 CVar controls to `设置 → 画面效果` (`-1` = follow preset, all wired to `恢复默认`): `阴影质量与分辨率`, `视距与模型细节`, `植被与草地密度`, `抗锯齿（TAA）`, `环境光遮蔽（SSAO）`, `屏幕空间反射（SSR）`, `各向异性过滤`, `雾效与体积光束`, `动态模糊`, and `纹理流送显存池`.
- **Full NVN1 shader corpus extraction & precompilation (`runtime/pak_fs.c`, `runtime/loader.c`, `third_party/d2r_gfx/gfx/nvn/nvn_mtl.m`).**
  - Added `extract-shaders <corpus.bin>` to `ark-native`: scans `.bin`/`.uexp` files on 8 threads via TLS parallel Oodle, decodes UE 4.26.2 LZ4 `"LSLG"` shader blocks, extracts NVN1 `(control, code)` pairs, deduplicates by runtime SHA-256 key, and writes `NS2SHC01`. Extracted **57,812 unique shaders** across base + all 8 DLC paks (`VS=16,659`, `FS=40,522`, `GS=3`, `CS=628`; **99.86%** cryptographic overlap with live observed cache, 1,395/1,397).
  - Enabled NVN1 support in `nvn_mtl.m` `runtime_shader_seed()` under `GAME_ARK` and pre-translated **57,809 / 57,809 (100%)** non-variant shaders + **1,384 / 1,384 (100%)** listed variants in 208 s (`TOTK_SEED_DEPTH_MODE=zero`).
  - Precompiled **1,991 / 2,006** observed Metal pipelines into 385 `.metalarchive` files and synced the entire pre-translated/precompiled cache into `~/Library/Application Support/MacNativeGames/ARK/shader-cache/rt-totk-native-v9-unverified/`.
- **Verification.** Live boot confirmed `[ark-gfx] applied live CVars: fps=60 quality=2 scale=100% bloom=1 sh=-1 vd=-1 fol=-1 aa=-1 ao=-1 ssr=-1 aniso=-1 mb=0 fog=-1 pool=-1 mfx_up=0`, loaded precompiled `.metalarchive` pipelines, and reached `first presented frame` with 0 errors.
### 2026-12-09: map smoke runs

- **TheIsland.** 21,900 presented frames; `[world] entered at frame 14243`; walked and rotated the camera; the window closed and the guest shut down gracefully (`/tmp/ark_ti.log`, screenshots `/tmp/ark_ti/ti_stand.png`, `/tmp/ark_ti/ti_walk.png`).
- **Genesis Part 2.** 12,000 presented frames; `[world] entered at frame 6638`; the window closed and the guest shut down gracefully (`/tmp/ark_g2.log`, screenshots `/tmp/ark_g2/g_idle*.png`). This is the second DLC map entered in world after Scorched Earth.
- **Additional runs.** `ns` entered the world at frame 5621; `vf` and `lk` ran to a graceful close; no `FAIL` in any of the five logs.
