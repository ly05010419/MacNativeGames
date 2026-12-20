# Cyberpunk 2077 native port

Cyberpunk 2077 for Nintendo Switch 2 (title `0400DDB020648000`, update `v262144`) as a native Mac app on Apple silicon. The game's own ARM64 code runs after this repository's offline rewrite. The runtime in this folder answers Horizon / SDK 20.5.3 services and rebuilds NVN2 on Metal. No CPU emulator is used. Nothing from the game is stored here: you build the app from your own `.nup`.

Early bring-up: builds from a `.nup` via `build_app.py` (not in the launcher catalog yet). iPhone / iPad is not a target: the game's guest address space goes past the iPhone alias layout.

## Building

```sh
python3 build_app.py "/path/to/Cyberpunk 2077.nup" -o "$HOME/Applications/Cyberpunk2077.app"
```

The update package inside the `.nup` is the whole RomFS (the base is a subset, and shared paths differ). `games/cp77/scripts/import_nup.py` imports version `262144` only. The work folder stays outside the git checkout. A full import is about 60 GiB.

`subsdk0` and `subsdk1` (C / libc) are in the ExeFS and are not loaded. The loader binds `main` and `sdk`.

## Status

- Identity, RomFS pin (150 files, hashes only) and the runtime code patches (including `CP77_SEM_SPIN` worker spin clamp and `CP77_NATIVE_1080P` DLSS display dimensions) are in this tree. Offline shader corpus extraction (`scripts/ns2_shader_corpus.py`, `nvn2-ctl48-zero-08-20-30`) covers `6,737` shaders across modules and `staticshaderemporium_final.cache`, translating `6,731` default variants plus `738` listed variants (`6` untranslatable shaders skipped) and prebuilding `6,727` `.metallib` files (`cp77-fm2-fold1-strip1`) alongside `1,143` archived pipelines (`803` render, `340` compute, `0` failed).
- The Nomad prologue 3D garage runs natively at `1920x1080` through `MTLFXTemporalScaler`, sparse `totk_vpool` (`alias_note` coalescing 1,204+ `MapVirtual` ranges), hardware `NVN_LOGIC_OP_XOR` tile-read emulation, and adaptive host memory caps (`dm_mem_cap_default_gb`).
