# Where copied files in `games/fefw/` came from

Per [CONTRIBUTING.md](../../CONTRIBUTING.md), `games/fefw/` carries its own self-contained copies of the runtime, NVN2/Metal 4 graphics layer, offline AOT rewriter, and packaging scripts so changes to other games cannot break this port.

## Base snapshot

Copied from this repository's `games/totk/` and `games/oot/` (Switch 2 / NVN2 path) at commit `ed067d81` (2026-12), then detached into `games/fefw/` with all FEFW-specific files renamed (`fefw_*`) and cross-game references removed:

- `runtime/` and `app/launcher.m`: copied from `games/totk/runtime/` and `games/totk/app/launcher.m` (with `runtime/hud_box.h` symlinked to `../../../shared/runtime/hud_box.h`). Extended for `GAME_FEFW` (`04007EF01F8AE000`, `1.1.1` / `v131072`): high guest alias (`GUEST_ALIAS_HIGH`), Switch 2 built-in font API (`nn::pl::GetBuiltInFontData*`), `clock_gettime` HLE, AV1 movie decode via pinned `dav1d`, real-time frame-step patch (`app::time::Manager::ComputeFrameStep`), live 720p/1080p/2K/4K resolution switching, and Native / MetalFX tier switching (`360p->720p`, `720p->1080p`, `1080p->2K`, `2K->4K`).
- `third_party/d2r_gfx/`: copied from `games/totk/third_party/d2r_gfx/` (NVN2 / Metal 4 backend). Adapted for FEFW (`fefw_*` modules): 1:1 fast GPU TAA resolve, dirty-split UBO uploads, fullscreen `DontCare` load-action detection, and MetalFX temporal scaler integration.
- `third_party/d2r/`: copied from `games/totk/third_party/d2r/` (NSO AOT rewriter `patch_nso.py` and structural verifier `structck.py`).
- `third_party/nup/`: copied from `games/oot/third_party/nup/` (Switch 2 `.nup` container reader).
- `third_party/smaa/` and `third_party/ryujinx/`: copied from `games/totk/third_party/` (shader translation and SMAA lookup tables; licenses retained in place and in `prebuilt/macos-arm64/`).
- `build.py`, `work_prune.py`, `scripts/`: adapted from `games/oot/build.py`, `games/oot/work_prune.py`, and `games/oot/scripts/` for standalone Switch 2 `.nup`/dump import, offline shader/library/pipeline archive builds, and original app icon generation (`assets/app-icon-original.json`).
- `prebuilt/macos-arm64/fefw_xlate`: standalone macOS arm64 Ampere shader translator built from `tools/fefw_xlate/` and pinned SPIRV-Cross; see `prebuilt/macos-arm64/README.md` and the accompanying `.LICENSE` files.
