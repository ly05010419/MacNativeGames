# Fire Emblem: Fortune's Weave native port

Fire Emblem: Fortune's Weave for Nintendo Switch 2 (title `04007EF01F8AE000`, version `1.1.1` / update `v131072`) as a native Mac app on Apple silicon and macOS 26+. The game's own ARM64 code runs natively after this repository's offline rewrite; the runtime in this folder answers Horizon / SDK 20 services and rebuilds NVN2 graphics on Metal 4. No CPU emulator is used, and nothing from the game is stored in this repository: you build the app from your own `.nup` package or Switch 2 dump folder.

## Building

Via **MNG Launcher**: drop your `1.1.1` (`v131072`) `.nup` package (or Switch 2 dump folder with `updates/131072/`) onto the Fire Emblem: Fortune's Weave card. No `prod.keys` are needed; open-source Noto fonts are prepared automatically when no `shared-fonts` folder is supplied. Full Xcode with the Metal Toolchain (`xcodebuild -downloadComponent MetalToolchain`) is required to compile the game's Metal shader libraries.

From the command line:

```sh
python3 build_app.py "/path/to/Fire Emblem Fortune's Weave.nup" -o "$HOME/Applications/Fire Emblem Fortune's Weave.app"
```

Express runtime updates reuse the recorded work folder:

```sh
python3 update_runtime.py "$HOME/Applications/Fire Emblem Fortune's Weave.app"
```

## Status (Mac, Apple Silicon, macOS 26/27)

- Verified on an Apple silicon Mac (M5, macOS 27.2.1): boots through title screen, AV1 movies (host `dav1d` decode with 60 fps PTS pacing), menus, exploration, and tactical battle maps (`btl004`), with real saves read back across restarts.
- Real-time game clock: bypasses the 30/60 fps minimum frame-step clamp in `app::time::Manager::ComputeFrameStep` while keeping the clock hierarchy and hitstop/pause/slow-motion intact, so uncapped high frame rates run at normal speed.
- Uncapped FPS by default; Native 1080p runs at ~96–100 fps (~10.0–10.5 ms frame time) on M5 with fast 1:1 GPU TAA, dirty-split uniform uploads, and fullscreen `MTLLoadActionDontCare` optimization.
- Offline shader translation, Metal library compilation, and compute/render pipeline archive packaging (`assets/shader_list.tsv`).

## Settings

Key **1** opens the in-game settings panel:

- **Resolution** (live switch without restart): 720p, 1080p, 2K, 4K.
- **Rendering mode** (live switch without restart):
  - **Native (DLSS 1/1)**: renders 1:1 at the target resolution with fast GPU TAA resolve (default).
  - **MetalFX upscale**: renders at tier base resolution and upscales with MetalFX Temporal Scaler (`360p → 720p`, `720p → 1080p`, `1080p → 2K`, `2K → 4K`).
- **Frame lock**: off (default), 30, 40, 45, 60, 72, 90, 120.
- **Frame interpolation (MetalFX)**: optional frame generation.

## Development

- Self-contained under `games/fefw/`: runtime (`runtime/`), NVN2/Metal 4 backend (`third_party/d2r_gfx/gfx/nvn/`), offline AOT rewriter (`third_party/d2r/`), shader translator (`prebuilt/macos-arm64/fefw_xlate`), build & packaging (`build.py`, `Makefile`, `scripts/`, `work_prune.py`).
- Source provenance and licenses: [third_party/COPIES.md](third_party/COPIES.md).
