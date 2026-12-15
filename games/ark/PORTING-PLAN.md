# ARK: Survival Evolved — port plan

NS1. Copied from `games/totk` at `c1a7beca`. Identity is `GAME_ARK`. Engine: Unreal 4.26.2 (62 GB engine region, `FMallocBinned3`), SDK 18.3.7, NVN.

| Stage | Gate | State |
|---|---|---|
| 0 identity | `GAME_ARK` on every line that builds this binary; `GAME_TOTK` unset | done |
| 0 survey | ExeFS hashes, 64-bit npdm, build ids, engine string | done |
| 1 rewrite | structck 0, equiv 0 missed, two rewrites byte-identical, front patch (`-0x2000000`) | done |
| 2 nnMain | host `FMallocBinned3` (`ue_malloc.c`), headless boot, multi-pak + Oodle VFS | done |
| 3 first frame | `first presented frame`, geometry-as-compute, 3D LUT `renderTargetArrayLength`, MetalFX | done |
| 4 playable | TheIsland & Scorched Earth 3D gameplay, live CVar presets, 60–120 fps, all 8 DLCs mounted | done |
| 4.5 optimize | streaming `pak_fs`, TLS parallel Oodle, lock-free small-block `ue_malloc`, ARK shader list, CI green | done |
| 5 package | self-contained `ARK Survival Evolved.app` (`scripts/package_app.py`, `build.py`), MNG Launcher integration | done |
| 5.5 regression | remaining 5 DLC maps, `.bk2` movies, long-play save/memory soak | next |

## Playable milestones

- **2026-12-08:** single-player TheIsland loads and renders in 3D; terrain, vegetation, rocks, water, sky, the wake-up animation and the full HUD are present, and the player spawns and survives on solid ground. Keyboard/trackpad input, audio and saves work.
- **2026-12-08:** all 8 Add-On Content packages mount (`1, 2, 3, 4, 6, 8, 12, 13`); the nine `.pak` files index 221,334 paths; DLC maps enter the world (Scorched Earth and Genesis Part 2 verified).
- **2026-12-08:** live 设置 → 画面 controls: frame cap, quality preset, render scale, beach overexposure/bloom, MetalFX upscaling.
- **2026-12-09:** map smoke runs (TheIsland 21,900 frames, Genesis Part 2 12,000 frames, and three more runs) with no `FAIL` and a graceful shutdown each.

## Memory layout

Applied: the four `AllocateAddressRegion(0xf80000000)` immediates (62 GiB) are `movz` of 4 GiB, and the `FMallocBinned3` constructor call at main+0x11a40c4 is a host gate — the guest uses a host heap (mmap for blocks of 16 KiB and up), and the 37 GiB pool is never built. The region lands 1 GiB into the alias, after the SDK's 1022 MiB node area. See CHANGELOG.md (2026-12-08).

Not applied: the `sdk` node-area (1022 MB) and `AllocateAddressRegion` alignment cuts, the `nvn.NumBufferedFrames` cut at main+0x3403b88, and `depth_mode` (the host default stays until a frame exists; the reference build recorded `zero`). Original bytes are checked in the changelog.

## Open

- `.bk2` movie playback (the movie library is `subsdk0`).
- Online/multiplayer: `nifm:u` and `bsd:s` are offline stubs.
- Long soak and performance characterization (no MetalFX benchmark record yet).
