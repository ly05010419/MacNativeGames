# ARK: Survival Evolved

Nintendo Switch title `0100D4A00B284000`, version 2.0.15 (update `v1114112`). Unreal Engine 4.26.2, SDK 18.3.7, NVN. A native Apple silicon Mac port: the game's own ARM64 code, rewritten where the operating system requires it, running on the Horizon HLE + NVN-to-Metal runtime in this folder.

Bring your own XCI and `prod.keys`. This folder contains no game data.

## What works

- **Playable 3D world & all 8 DLCs**: Main menu, single-player **TheIsland**, **Scorched Earth**, **Aberration**, **Extinction**, **Ragnarok**, and **Genesis Part 1/2** load and render in 3D (terrain, foliage, rocks, water, sky, first-person hands/implant, full HUD, and audio). All 8 DLC packs (`aoc0:`–`aoc7:`: Scorched Earth, Aberration, Extinction, Ragnarok, Genesis Part 1/2, Ark Season Pass, Genesis Season Pass) mount and index into the unified multi-pak VFS (`221,334` paths).
- **Live graphics & MetalFX upscaling (`1` → `画面` / `画面效果`)**: Live UE4 CVar switching with no restart — FPS cap (`30 / 60 / 90 / 120 / Uncapped`), 4 quality presets (`原版 / 中 / 高 / 史诗`), internal render scale (`动态 / 75% / 100% / 125% / 150%`), beach bloom reduction, and **MetalFX spatial upscaling** (`Window / 2K / 4K / 5K`). Live CVar updates run on UE4's GameThread (`GGameThreadId`) so render-thread scalability mirrors (`r.StaticMeshLODDistanceScale`, etc.) propagate correctly without 60 fps terrain LOD degradation.
- **PC keyboard & trackpad/mouse controls**: `WASD` move, mouse/trackpad look (`` ` `` toggles lock; when unlocked, clicks work on menu buttons), `Left Click / J` = `ZR`, `Right Click / Q` = `ZL`, `Space / Return` = `A`, `E / F` = `X`, `I / Backspace` = `B`, `R / O` = `Y`, `Shift` = `L3`, `C / Control` = `R3`, `Esc` = `+`, `Tab / M` = `-`.

The graphics menu also supports live aspect ratios and ten individual effects controls. Online play is unavailable. See [saves.md](docs/saves.md) for save locations.

See [CHANGELOG.md](CHANGELOG.md) for the full porting and optimization log.

## Build

Package from **MNG Launcher** (`build.py`) or from this folder after `make dependencies`:

```sh
# One-command self-contained .app build (recommended)
.venv/bin/python build.py /path/to/ark-v2.0.15.xci -k /path/to/prod.keys
```

Or step-by-step via `make` (note: clean checkouts contain no precompiled `build/shader-libs` or `build/ark-seed-meta`, so shaders translate on demand unless prepared caches exist in `build/`):

```sh
make extract ROM=/path/to/ark-v2.0.15.xci KEYS=/path/to/prod.keys
make extract-aoc ROM=/path/to/ark-v2.0.15.xci KEYS=/path/to/prod.keys
make rewrite-sdk
make rewrite-main
make game-data  # writes runtime-tables.bin, romfs-config.txt, and aoc-config.txt
make runtime
make app        # packages build/ARK Survival Evolved.app (self-contained with all 8 DLCs)
make boot
```

Saves go under `~/Library/Application Support/MacNativeGames/ARK`. The log is `~/Library/Logs/MacNativeGames/ark.log`.
