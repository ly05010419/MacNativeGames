# Tears of the Kingdom: Switch 2 Edition vs Switch 1 (1.0.0 / 1.2.1 / 1.4.3)

[← README](../README.md) · [中文](totk-ns2-comparison.zh-CN.md) · [NS2 port notes](ns2-port.md) · [TotK 1.4.3 port notes](v1.4.3-port.md)

This page compares the current feature set on `main` of **The Legend of Zelda: Tears of the Kingdom – Nintendo Switch 2 Edition** (`tk2`, `GAME_TOTK2`, program `0400F2C0115B6001`) against the **Switch 1** versions (`1.0.0`, `1.2.1`, and `1.4.3`, `GAME_TOTK`). For implementation notes, see [docs/ns2-port.md](ns2-port.md#tears-of-the-kingdom-nintendo-switch-2-edition-tk2-2026-12-10).

> **Legend:** 🏆 NS2 ahead of NS1 · ✅ Supported / Parity · ⚠️ Partial / Earlier maturity · ❌ Not in `main` yet

---

## Summary

- **macOS parity**: The Switch 2 Edition (`tk2`) matches Switch 1 `1.4.3` across save compatibility (`0x49e946`), localization (including `pt-BR`), high-FPS timing/physics/fade/quick-menu/game-over patches, resolution presets up to native 5K (plus `TOTK_FIXED_RES` / `TOTK_RENDER_RES`), aspect ratios (16:9, 16:10, 21:9, 32:9, Auto, notch fullscreen, corner HUD RomFS), MetalFX upscaling and frame interpolation, Effects and Clarity pages, vector HD UI and dedicated HD texture packs, DualSense haptics & R2 bow trigger, optional arrow auto-attach, RomFS/code mods, Blueprints, virtual Amiibo, all 26 built-in Mac-safe cheats, MNG Launcher tabs, `TOTK_SURVEY` benchmark camera, and zeldaVR (head look, per-eye canvas sizing, depth reprojection).
- **Where Switch 2 Edition goes further**: Native 2048×1152 / 60 fps base target with upgraded assets, native frame-ratio cloth and hair secondary animation (no veneer needed), dedicated Ampere shader translator (26,556 shaders) with register-resident `HMMA.16816` & LDSM barriers cutting pre-rendered cutscene GPU time to ~1/3, Metal 4 pipeline archive (`PSO4_BUILT`) with post-warmup archive close (~700 MiB saved in play), default-on memory saver mode (~1 GB saved), optional native-4K plain copy (skipping the game's sharpening draw, off by default), direct Mac mouse camera control, and NS2 runtime optimizations (5 µs render-stream spin, inline uniform compaction, off-queue diagnostic PNG, colour snapshot, cloud-edge fix).
- **Where Switch 1 is still ahead on `main`**: Full-playthrough validation depth, live 16:10 UI layouts without restart, Mac scene-referred HDR / EDR (RenoDX), larger pre-collected `shader_list.tsv` coverage (123,674 vs 39,881 non-comment rows), in-game Characters tab (GameBanana 7617), one-click online cheat downloads (`MyNXCheats`, 72 cheats for `1.4.3`), zeldaVR per-eye stereo replay, iPhone / iPad builds, and Apple Vision Pro (`visionOS`) builds.

---

## Feature-by-Feature Comparison

### 1. Base Runtime, Saves & Stability

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Build input & native base target | ✅ XCI / NSP (`1.0.0` / `1.2.1` / `1.4.3`, 900p dynamic / 30 fps base) | ✅ `.nup` (`1.4.3`, **native 2048×1152 / 60 fps** base + upgraded assets) | 🏆 NS2 ahead | Single program package (`0400F2C0115B6001`) whose RomFS includes the upgrade pack |
| Save compatibility | ✅ Native Switch 1 saves (`0x49e946`) | ✅ 100% compatible with Switch 1 `1.4.3` saves | ✅ Parity | Same save data owner; verified across 10 saves against `1.4.3` |
| Languages (including `pt-BR`) | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | Matches `1.4.3` localization set |
| High-FPS timing, trampoline, fade counters & min physics step | ✅ Patched from 30 fps base | ✅ Patched from 60 fps base (`tk2_patches.h`) | ✅ Parity | Trampoline normalized to 60 Hz; four fade sites and min-one physics step ported |
| Cloth & hair secondary animation at high FPS | ✅ Patched via veneers (`1.4.3`) | ✅ **Native** (no patch needed) | 🏆 NS2 ahead | NS2 game code scales this clock by `FrameRateMgr`'s frame-step ratio natively |
| Quick-menu capture timing & game-over retry | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | RomFS and capture-timing patches ported |
| Playthrough validation depth | ✅ Extensively played through | ⚠️ Early (10 saves compared & brief manual play) | ⚠️ NS1 ahead | Not played through end-to-end yet |

### 2. Resolution, Aspect Ratio, Upscaling & Effects

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Resolution presets & env overrides | ✅ 720p, native, 2K, 4K, 4K+MetalFX→5K, native 5K + `TOTK_FIXED_RES` / `TOTK_RENDER_RES` | ✅ 720p, **native 2048×1152 (default)**, 2K, 4K, 4K+MetalFX→5K, native 5K + `TOTK_FIXED_RES` / `TOTK_RENDER_RES` | 🏆 Higher default | Shared `ns2_edition_output.h` + `tk2_canvas.h` live canvas switching |
| Aspect ratios & fullscreen layout | ✅ 16:9, 16:10, 21:9, 32:9, Auto, notch fullscreen, corner HUD RomFS | ✅ Same | ✅ Parity | Auto tracks screen aspect in fullscreen and stays 16:9 in a window |
| Live 16:10 UI layouts without restart | ✅ Supported (`1.4.3`) | ❌ Not in `main` yet | ❌ NS1 ahead | Switch 1 `1.4.3` switches 16:10 layouts live without restarting |
| MetalFX upscaling & frame interpolation | ✅ Supported (`30+30`..`60+60`) | ✅ Supported (`30+30`..`60+60`) | ✅ Parity | `TAA_COMPOSE` and `EASU` shader keys mapped |
| Anti-aliasing, RCAS sharpening & 8-tap SSAO | ✅ Off, FXAA, SMAA, RCAS sharpening, tunable 8-tap SSAO | ✅ Same | ✅ Parity | Effects page shader rows mapped for `tk2` |
| Effects page & Clarity page | ✅ LOD, render distance, FOV, shadow resolution, DOF, effect switches, Clarity page | ✅ Same | ✅ Parity | Clarity palette packs reuse `1.4.3`'s format |
| Optional native-4K plain copy | ❌ Not available | ✅ **Supported** (off by default) | 🏆 NS2 ahead | Skips the game's sharpening draw at native 4K when enabled |
| Vector HD UI & dedicated HD texture pack loader | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | Both vector HD UI packs and dedicated HD texture packs work |

### 3. HDR & Display Pacing

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Mac scene-referred HDR / EDR (RenoDX) | ✅ Supported (`1.4.3`) | ❌ Not in `main` yet | ❌ NS1 ahead | HDR / EDR toggle and brightness controls are Switch 1 `1.4.3` only on `main` |
| ProMotion `own_clock` + `present_repeat` (macOS) | ❌ Default off (env override available) | ❌ Default off (env override available) | ✅ Parity | Both keep default pacing on `main`; `TOTK_OWN_CLOCK` / `TOTK_PRESENT_REPEAT` opt-in |

### 4. Shaders, Pipelines & GPU Runtime

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Shader translator & cutscene acceleration | ✅ Shared Maxwell translator | ✅ Dedicated Ampere translator (`games/totk2/prebuilt`, 26,556 shaders) | 🏆 NS2 ahead | Register-resident `HMMA.16816` & LDSM barriers cut pre-rendered cutscene GPU time to ~1/3 |
| Metal 4 pipeline archive (`PSO4_BUILT`) & post-warmup close | ❌ Legacy `MTLBinaryArchive` | ✅ **`PSO4_BUILT`** + archives closed after warm-up | 🏆 NS2 ahead | Saves ~700 MiB of memory in play after start-up warm-up |
| Memory saver mode | ❌ Not enabled on Switch 1 TotK | ✅ **Default on** (Launcher card switch) | 🏆 NS2 ahead | Saves ~1 GB of memory in play; listed pipelines do not emit contribution rows |
| GPU runtime & visual optimizations | ✅ Baseline TotK runtime | ✅ **5 µs render-stream spin**, inline uniform compaction, off-queue diagnostic PNG, colour snapshot, cloud-edge fix | 🏆 NS2 ahead | Reduces render-stream wait, inline uniform traffic, PNG stalls, ghost haze, and cloud-edge banding |
| Pre-collected `shader_list.tsv` rows | ✅ **123,674** non-comment rows (`games/totk/assets/shader_list.tsv`) | ⚠️ **39,881** non-comment rows (`games/totk2/assets/shader_list.tsv`) | ⚠️ NS1 ahead | Carried from Switch 1 list and growing via player contributions |

### 5. Input, Mods, Cheats & Tooling

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Keyboard, mouse, controllers, DSU & phone controller | ✅ Supported | ✅ Supported | ✅ Parity | Includes Switch Pro 0x30 HID fallback |
| Mac mouse camera control | ⚠️ Right-stick / gyro emulation | ✅ **Direct Mac mouse camera** | 🏆 NS2 ahead | Auto-enables when no controller is connected; falls back cleanly on the ability wheel |
| DualSense haptics, R2 bow trigger & combat rumble | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | Bluetooth haptics, R2 adaptive bow trigger, Link moves & enemy shield rumble |
| Optional arrow auto-attach & button prompt icons | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | Re-attaches last arrow material when enabled; PlayStation / Xbox button icons |
| Code & RomFS mods (`--mod`, `--install-mod-romfs`) | ✅ Supported | ✅ Supported | ✅ Parity | Includes NS2 resource memory pool expansion (`TOTK_RESOURCE_EXTRA_MB`) |
| Blueprints tab, virtual Amiibo & MNG Launcher tabs | ✅ Supported (`1.4.3`) | ✅ Supported | ✅ Parity | Blueprints shares Switch 1's list; all MNG Launcher tabs and `TOTK_SURVEY` benchmark camera work |
| In-game Characters tab (GameBanana 7617) | ✅ Supported (`SETTINGS_HAS_CHARACTERS=1`) | ❌ Not enabled on `main` yet | ❌ NS1 ahead | MNG Launcher Mods page works for RomFS/character mods on NS2 |
| Built-in Mac-safe cheats | ✅ **26 built-in** (`1.4.3`) | ✅ **26 built-in** (`tk2`) | ✅ Parity | 1:1 parity across both `1.4.3` and `tk2` (`cheats_mng.h`) |
| One-click online cheat download | ✅ Supported (`MyNXCheats`, 72 cheats for `1.4.3`) | ⚠️ Build ID `6FC84352F8FF2990` not at `MyNXCheats` yet | ⚠️ NS1 ahead | Local 26 built-in cheats cover common options |

### 6. VR & Platforms

| Feature | Switch 1 (`1.0.0` / `1.2.1` / `1.4.3`) | Switch 2 Edition (`tk2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| zeldaVR (Meta Quest 3, 6DoF) | ✅ Supported (`1.4.3`: head look, eye canvas, depth reprojection & per-eye stereo replay) | ✅ Supported (`tk2`: head look, per-eye canvas sizing, depth reprojection) | ✅ Parity (partial stereo) | NS2 does not yet render per-eye stereo replay passes due to queue-order replay |
| iPhone / iPad (`iOS` / `iPadOS`) | ✅ Supported (`1.4.3`) | ❌ Not in `main` yet | ❌ NS1 ahead | Mac-only on `main` |
| Apple Vision Pro (`visionOS`, windowed early) | ✅ Supported (`1.4.3`) | ❌ Not in `main` yet | ❌ NS1 ahead | Mac-only on `main` |
