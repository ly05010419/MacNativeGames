# iOS / iPadOS (TotK & BotW, NS1 & NS2): Feature Parity & macOS Comparison

[← README](../README.md) · [中文](ios-zelda-comparison.zh-CN.md) · [iPhone & iPad install](install.md#iphone-and-ipad) · [NS2 port notes](ns2-port.md)

This page compares **iOS / iPadOS** against **macOS** across **Tears of the Kingdom** (`1.4.3` & Switch 2 Edition `tk2`) and **Breath of the Wild** (`1.6.0` / `1.9.0` & Switch 2 Edition `bw2`) on `main`, and classifies every missing capability by **platform feasibility** (hard OS/hardware limits vs constrained workarounds vs 100% feasible backlog).

> **Legend:** 🏆 iOS-exclusive / ahead · ✅ Supported on `main` (parity) · ⚠️ Partial / Constrained · 🟠 Feasible backlog (no OS blocker) · 🚫 Impossible on stock iOS (hard OS/hardware limit) · ❌ Not on `main` yet · ➖ N/A

---

## Summary

- **Supported on `main` today**: Switch 1 **Tears of the Kingdom (`1.0.0`–`1.4.3`)** and **Breath of the Wild (`1.6.0` / `1.9.0`)** build and run on iPhone and iPad (iOS/iPadOS 26, iPhone 14 or newer), with build-time static code export (`TOTK_EXPORT_IOS` into signed `__TOTKX`), external split RomFS in `Documents/GameData`, shared Maxwell on-device shader translator (`games/totk/prebuilt/ios-arm64`), MetalFX scene/screen upscaling, touch controls, device gyro/haptics, external controllers/keyboard, inactive GPU watchdog pause/resume, and RX-safe toggleable built-in cheats for BotW `1.9.0` (`botw190_ios_cheats.h`).
- **Switch 2 Editions (`tk2` / `bw2`) on `main`**: Neither `tk2` nor `bw2` has iOS/iPadOS packaging, per-game Ampere `ios-arm64` device translators, or NS2 iOS runtime patches merged to `main` yet (though the shared `!TARGET_OS_OSX` link fix for `mtl_display_holds_any()` is already on `main`).
- **Hard limits vs feasible backlog**: Every iOS gap falls cleanly into either a **hard OS/hardware wall** (W^X / code signing, no `IOHIDManager`, Jetsam RAM ceiling, sandbox `fork`/`exec` ban) or a **100% feasible backlog item** (HDR/EDR, Effects/Clarity UI, MetalFX frame interpolation, RX-safe cheat veneers, ProMotion uniform pacing, DualSense R2 adaptive trigger, pure-data RomFS mods).

---

## Feature Comparison: macOS vs iOS / iPadOS (TotK & BotW, NS1 & NS2)

### 1. Base Runtime, Packaging, Saves & DLC

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Switch 1 native run (TotK `1.4.3`, BotW `1.6.0` / `1.9.0`) | ✅ Full support | ✅ Full support (iOS/iPadOS 26, iPhone 14+) | ✅ Parity | Static build-time code export (`TOTK_EXPORT_IOS` → signed `__TOTKX`) |
| Switch 2 Edition native run (`tk2` & `bw2`) | ✅ Full support | ❌ Not on `main` yet | 🟠 Feasible | Requires per-game Ampere `ios-arm64` translators, packaging & NS2 iOS runtime patches |
| External split main RomFS (`Documents/GameData`) | ➖ Local `.app` bundle | ✅ NS1 supported | 🏆 iOS-tailored | Keeps multi-GB image outside `.app`; boot screen shows copy progress |
| BotW Expansion Pass DLC (`aoc:`) | ✅ NS1 & NS2 | ✅ NS1 (bundled in `.app`); ❌ NS2 | 🟠 Feasible (NS2) | NS1 copies `aoc/` into `.app`; NS2 needs external split AOC for bundle-size budgets |
| Save sync (`Files.app` / iCloud folder picker) | ➖ Local filesystem | ✅ Supported (`cloud_save.m`) | 🏆 iOS-tailored | Enabled via `SHELL_SAVE_SYNC=1` |
| High-FPS pacing & physics patches | ✅ NS1 & NS2 | ✅ NS1 supported; ❌ NS2 | 🟠 Feasible (NS2) | Inherits shared runtime patches once NS2 iOS is wired |
| On-device `.nup` / XCI / NSP build & self-signing | ✅ One-script local build | ❌ Must build & sign on Mac (`build_ipa.py`) | 🚫 Hard OS limit | Sandbox forbids compiling/loading unsigned Mach-O on-device; free accounts require 7-day re-sign |

### 2. Resolution, Aspect Ratio, Upscaling & Effects

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Native canvas ceiling | ✅ Up to 4K / 5K | ✅ NS1 720p handheld / 1080p docked | ⚠️ Jetsam RAM cap | NS2 targets native 1152p (`tk2`) / 1440p (`bw2`) on iOS once ported |
| 4K / 5K GPU & swapchain heap expansion | ✅ Supported | ❌ Skipped on iOS | 🚫 Hard RAM limit | Exceeds Jetsam termination ceilings (~3.5–5.5 GB on 6–8 GB iPhones, ~10–12 GB on 16 GB iPad Pro) |
| In-app picture presets & MetalFX scene/screen upscaling | ✅ Supported | ✅ NS1 supported (`picture_profile.c`) | ✅ Parity (NS1) | `advanced_view.m` exposes presets up to `1920x1080` with `TOTK_MFX_UPSCALE` / `TOTK_MFX_OUTPUT` |
| MetalFX frame interpolation (`MTL4FXFrameInterpolator`) | ✅ Supported | ⚠️ Engine-ready, no iOS UI | 🟠 Feasible | `totk_mfx.m` only disables `TARGET_OS_VISION`; needs iOS UI toggle & thermal/RAM fallback |
| Aspect ratio toggle & live UI layouts (`16:10` / iPad `4:3`) | ✅ 16:10 / 21:9 / 32:9 / Auto + live 16:10 | ⚠️ TotK NS1 `16:9` vs full-screen; hidden on BotW | ⚠️ Constrained / Feasible | `layouts_live.h` patches guest data (W^X-safe), but iPad needs a 4:3 / 3:2 table rather than 16:10 |
| Effects & Clarity (FXAA / SMAA / RCAS / 3D LUT / SSAO / FOV / 2048 shadows) | ✅ Full UI & live controls | ❌ Gated under `!TARGET_OS_IPHONE` | 🟠 Feasible | Post-processing uses Metal shader swaps and FOV/shadows read writable data slots |
| 4K / 5K CJK font rasterization (`bw2_font_capture.h`) | ✅ Supported | ❌ Excluded on iOS | ⚠️ High-RAM iPad only | Extra capture textures add RAM pressure on phones; viable at 2K on M-series iPads |

### 3. HDR & Display Pacing

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| HDR / EDR output (RenoDX & NS2 native 10-bit PQ HDR) | ✅ NS1 RenoDX (NS2 PQ in progress) | ❌ Gated under `#if TARGET_OS_OSX` in `nvn_mtl.m` | 🟠 Feasible | `CAMetalLayer.wantsExtendedDynamicRangeContent` + `RGBA16Float` are public iOS 16+ APIs |
| 30 / 60 fps cap & `CAMetalDisplayLink` pacing | ✅ Supported | ✅ Supported (`TOTK_PHONE_FPS`) | ✅ Parity | Uses native `CAMetalDisplayLink` on iOS/iPadOS |
| ProMotion `own_clock` + `present_repeat` uniform pacing | ✅ Supported (`bw2` default on) | ❌ Not enabled on iOS yet | 🟠 Feasible | Benefits 120 Hz ProMotion iPads/iPhones; needs pacing & thermal step-down validation |

### 4. Shaders, Memory, Thermal & GPU Performance

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| On-device shader translator (`ios-arm64/libtotk_xlate.a`) | ✅ NS1 Maxwell + NS2 Ampere | ✅ NS1 shared Maxwell; ❌ NS2 | 🟠 Feasible (NS2) | NS2 needs per-game Ampere `ios-arm64` static libraries (incl. LDSM & register-resident `HMMA.16816`) |
| Inactive / background GPU watchdog pause & resume | ✅ Shared (`nvn_mtl.m`) | ✅ Supported on `main` | ✅ Parity | Prevents false GPU watchdog aborts on screen lock or app switch |
| Purgeable idle textures (`TOTK_TEX_PURGE`) | ❌ Default off | ✅ Default on | 🏆 iOS ahead | Reclaims idle Metal textures automatically under iOS memory pressure |
| Sparse guest backing files, working-set eviction & archive LRU | ➖ Larger unified RAM | ❌ Not on `main` yet | 🟠 Feasible | Keeps working set & open Metal pipeline archives inside Jetsam budgets |
| Thermal frame-rate guard | ➖ Active cooling | ❌ Not on `main` yet | 🟠 Feasible | Steps down target FPS under `NSProcessInfoThermalState` to avoid abrupt throttling |

### 5. Input, Audio, Mods, Cheats & Tooling

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| On-screen touch pad, device gyro & Taptic Engine haptics | ➖ N/A | ✅ Supported | 🏆 iOS exclusive | `touch_pad.m`, `phone_motion.m`, `phone_haptics.m` |
| External `GCController` & `GCKeyboard` | ✅ Supported | ✅ Supported | ✅ Parity | Supports official Switch Pro, Joy-Con, DualSense & Xbox controllers via `GameController` |
| Controller tilt mode (`gyro_tilt`, BotW shrines) | ✅ Supported | ❌ Gated under `!TARGET_OS_IPHONE` | 🟠 Feasible | Pure input mapping with no iOS platform blocker |
| DualSense combat haptics, R2 adaptive bow trigger, arrow auto-attach & prompt icons | ✅ Supported | ❌ Not wired on iOS yet | 🟠 Feasible | `CoreHaptics` (`GCController.haptics`) & `GCDualSenseAdaptiveTrigger` are public iOS APIs |
| Direct mouse camera control | ✅ `CGAssociateMouse...` | ❌ Excluded (`!TARGET_OS_IPHONE`) | ⚠️ iPadOS only | iPadOS 14+ offers `GCMouse` + `prefersPointerLocked`; N/A on iPhone |
| Raw `IOHIDManager` (Switch Pro `0x30` HID & raw DualSense audio HID) | ✅ Supported | ❌ Unavailable on iOS | 🚫 Hard OS limit | `IOKit/hid/IOHIDManager.h` is macOS-only; use `GameController`, `CoreHaptics` or UDP DSU |
| 5.1 surround & Apple Spatial Audio (AirPods Head Tracking) | ⚠️ Stereo on `main` | ⚠️ Stereo `AVAudioSession` on `main` | 🟠 Feasible | Public `AVAudioSession` multichannel & spatialization APIs exist on iOS/iPadOS |
| Built-in RX-safe toggleable cheats | ✅ 26 (TotK/`tk2`), 12 (`bw2`), 4 (BotW `1.9.0`) | ✅ BotW `1.9.0` 4 cheats (`botw190_ios_cheats.h`); ❌ others | 🟠 Feasible | Build-time RX veneers reading a writable RAM bitmask bypass W^X cleanly |
| Data-only Cheat VM (RAM-only cheats) | ✅ Supported | ❌ Gated under `!TARGET_OS_IPHONE` | 🟠 Feasible | Writing only to writable guest RAM pages is fully W^X-compliant |
| Code-cave cheats & runtime ExeFS / IPS / PCHTXT code mods | ✅ Supported | ❌ Blocked by W^X & code signing | 🚫 Hard OS limit | `mprotect(PROT_WRITE \| PROT_EXEC)` is denied; use build-time `--mod` or RX veneers |
| Runtime pure-data RomFS mods (textures, Clarity, Characters, Blueprints, Amiibo) | ✅ In-app UI + RomFS overlay | ⚠️ Build-time `--mod` only | 🟠 Feasible (data only) | Pure-data RomFS overlays from `Documents/Mods` do not touch executable code pages |
| Desktop MNG Launcher subprocesses (`shader_update`, `ashot`) & `TOTK_SURVEY` | ✅ Supported | ❌ No `fork`/`exec` on iOS | 🚫 Hard OS limit | Use in-process diagnostics and `TOTK_CONTRIBUTE_SHADERS` upload instead |

### 6. VR & Spatial Platforms

| Feature | macOS | iOS / iPadOS (`main`) | Feasibility / Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| zeldaVR (Meta Quest 6DoF stereo streaming) | ✅ TotK NS1 / `tk2` / BotW NS1 | ❌ Not supported | ⚠️ Not practical | Dual-eye GPU/RAM load exceeds mobile thermal & Jetsam budgets with no low-latency USB link |
| Apple Vision Pro (`visionOS`, windowed early) | ➖ Shares iOS shell | ✅ TotK NS1 (`1.4.3`); ❌ NS2 / BotW | 🟠 Feasible (NS2) | Reuses `games/totk/ios/` shell; MetalFX frame interpolation stays off on `TARGET_OS_VISION` |

---

## Platform Boundary Takeaways

1. 🚫 **Hard OS / hardware limits (theoretically impossible on stock iOS)**: runtime code patching / code-cave cheats / hot-loading ExeFS code mods (W^X & kernel code signing), on-device `.nup`/XCI/NSP compilation & self-signing (and 7-day free-account re-signing), raw `IOHIDManager` USB/BT HID access, unlimited 4K/5K GPU heap expansion under Jetsam RAM limits, desktop launcher subprocess orchestration, and raw private DualSense HID audio-stream packets.
2. 🟠 **100% feasible engineering backlog (no OS blocker)**: NS2 (`tk2` / `bw2`) packaging & per-game Ampere `ios-arm64` translators, iOS/iPadOS **HDR / EDR**, in-app **Effects / Clarity** controls, **MetalFX frame interpolation** (`MTL4FXFrameInterpolator`), `tk2`/`bw2` **RX-safe built-in cheat veneers**, **data-only Cheat VM**, **ProMotion uniform pacing**, **DualSense R2 adaptive trigger** & haptics, **5.1 / Spatial Audio**, and **pure-data RomFS mods** from `Documents/`.
