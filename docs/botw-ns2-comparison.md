# Breath of the Wild: Switch 2 Edition vs Switch 1 (1.6.0 / 1.9.0)

[← README](../README.md) · [中文](botw-ns2-comparison.zh-CN.md) · [NS2 port notes](ns2-port.md) · [BotW 1.9.0 port notes](botw-v1.9.0-port.md)

This page compares the current feature set on `main` of **The Legend of Zelda: Breath of the Wild – Nintendo Switch 2 Edition** (`bw2`, `GAME_BOTW2`, program `04007EF00011E001`) against the **Switch 1** versions (`1.6.0` and `1.9.0`, `GAME_BOTW`). For implementation notes, see [docs/ns2-port.md](ns2-port.md#breath-of-the-wild-nintendo-switch-2-edition-bw2-2026-12-16).

> **Legend:** 🏆 NS2 ahead of NS1 · ✅ Supported / Parity · ⚠️ Partial / Earlier maturity · ❌ Not in `main` yet

---

## Summary

- **macOS parity**: The Switch 2 Edition (`bw2`) now matches Switch 1 `1.9.0` across resolution presets, aspect ratios (including Auto), HDR / EDR (RenoDX), post-processing and Effects controls, 4K/5K CJK font and UI capture scaling, sharp UI texture packs, button icons, direct mouse camera, controller tilt mode, DualSense adaptive triggers, RomFS / code mods, Characters tab, MNG Launcher tabs, and runtime stability patches.
- **Where Switch 2 Edition goes further**: Native 2560×1440 / 60 fps base target, native ≥6 physics substeps, ProMotion `own_clock` + `present_repeat` frame pacing enabled by default on macOS, async staged write-back landing, 12 built-in Mac-safe cheats, and double-checked `+0x408`/`+0x410` protection in the aimed-rune destroyed-object guard.
- **Where Switch 1 is still ahead on `main`**: Full-playthrough testing depth, larger pre-collected `shader_list.tsv` coverage (31,920 vs 23,257 rows), MetalFX moving-object motion vectors, zeldaVR / Labo stereo rendering, one-click third-party cheat downloads, and iPhone / iPad builds.

---

## Feature-by-Feature Comparison

### 1. Base Runtime, Saves, DLC & Stability

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Build input & base target | ✅ XCI / NSP (`1.6.0` or `1.9.0`, 1080p / 30 fps base) | ✅ `.nup` (`1.9.0`, **2560×1440 / 60 fps** base + `aocup:` Upgrade Pack) | 🏆 NS2 ahead | NS2 overlays `aocup:` (AOC3) over the 1.9.0 base RomFS |
| Save compatibility | ✅ Native Switch 1 saves | ✅ Compatible with Switch 1 saves | ✅ Parity | Same save owner; Switch 1 saves load directly |
| Expansion Pass DLC (`aoc:`) | ✅ Mac & iOS | ✅ Mac (`aoc_romfs.c`) | ⚠️ Mac only | Bundled from the `.nup` add-on contents |
| Languages (including `pt-BR`) | ✅ `1.9.0` supports `pt-BR` | ✅ Supported | ✅ Parity | Matches `1.9.0` localization set |
| High-FPS real-time pacing & timers | ✅ Patched from 30 fps base | ✅ Patched from 60 fps base (full patch set) | ✅ Parity | `bw2_patches.h` + `ns2_edition_patches.h` |
| Physics substeps & Havok `phys_tick` | ✅ Fixed 6-substep patch + `TOTK_PHYS_TICK` | ✅ Native ≥6 adaptive substeps + `TOTK_PHYS_TICK` | 🏆 NS2 ahead | `bw2` skips class-2 scaling already handled by game code |
| Pre-rendered movie 30 fps hold | ✅ Supported | ✅ Supported | ✅ Parity | Prevents double-speed video playback at high refresh rates |
| Manual save caption thumbnails | ✅ Supported | ✅ Supported | ✅ Parity | Retains pinned caption textures across repeated manual saves |
| Aimed-rune destroyed-object guard (`botw_picked.h`) | ✅ Main record guarded (`1.9.0`) | ✅ Main record + `+0x408` / `+0x410` stores guarded | 🏆 NS2 ahead | Prevents dangling actor dereference during async GPU readback |
| Playthrough maturity | ✅ Extensively played | ⚠️ Early (opening and Switch 1 saves verified) | ⚠️ NS1 ahead | Not played through end-to-end yet |

### 2. Resolution, Aspect Ratio, Upscaling & Post-Processing

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Resolution presets | ✅ 720p, 1080p, 2K, 4K, 4K→5K, native 5K | ✅ 720p, 1080p, **2K (default)**, 4K, 4K→5K, native 5K | 🏆 Higher default | Includes MetalFX pairings (`ns2_edition_output.h`) |
| Aspect ratios | ✅ 16:9, 16:10, 21:9, 32:9, Auto | ✅ 16:9, 16:10, 21:9, 32:9, Auto | ✅ Parity | Includes pouch Link camera scaling (`bw2_patch_pouch`) |
| MetalFX upscaling & frame interpolation | ✅ Supported | ✅ Supported | ✅ Parity | `TAA_COMPOSE` and upscaler keys mapped |
| MetalFX Divine Beast & moving-object motion vectors | ✅ Supported (`1.9.0`) | ❌ Not in `main` yet | ❌ NS1 ahead | Static scene motion vectors work; moving-object vectors pending |
| Anti-aliasing & sharpening | ✅ Off, FXAA, SMAA (4 levels), RCAS (0–100%) | ✅ Same | ✅ Parity | Effects page (`botw_effects.h`) |
| 3D LUT colour filter (`color-filter.cube`) | ✅ Supported (`1.9.0`) | ✅ Supported | ✅ Parity | First row of Effects page |
| Ambient occlusion & effect switches | ✅ 8-tap SSAO (Off / 1.5× / 2× / 3×), grass & shadow toggles | ✅ Same | ✅ Parity | Matches `1.9.0` |
| Field of view (FOV), shadows & AF | ✅ Live 1.0×–1.5× FOV, 2048 shadows, 2×–16× AF | ✅ Same | ✅ Parity | Live FOV; shadow resolution applies on next launch |
| 4K/5K CJK font rasterization & UI capture scaling | ✅ Supported (`1.9.0`) | ✅ Supported | ✅ Parity | Crisp text and scaled UI captures at 4K/5K |
| Sharp UI texture pack | ✅ Supported (`games/botw/assets/ui_pack_keys.tsv`) | ✅ Supported (`games/botw2/assets/ui_pack_keys.tsv`) | ✅ Parity | Replaces low-res UI textures when installed |

### 3. HDR & Display Pacing

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Mac scene-referred HDR / EDR (RenoDX) | ✅ Supported (`1.9.0`) | ✅ Supported | ✅ Parity | Off / Auto / On + HDR game brightness on Effects page |
| ProMotion `own_clock` + `present_repeat` (macOS) | ❌ Default off (env override available) | ✅ **Default on** on macOS ProMotion displays | 🏆 NS2 ahead | Uniform 60 fps pacing on 120 Hz ProMotion displays |

### 4. Shaders, Pipelines & GPU Runtime

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Shader translator & cutscene upscaler | ✅ Shared Maxwell translator | ✅ Dedicated Ampere translator (`games/botw2/prebuilt`, 21,203 shaders) | ✅ Parity | Includes LDSM shared-memory barriers and register-resident `HMMA.16816` for pre-rendered cutscenes |
| Metal 4 pipeline archive (`PSO4_BUILT`) & variant precompile | ✅ Supported | ✅ Supported | ✅ Parity | Precompiles patched shader variants during packaging |
| Write-back & GPU sync | ✅ Late-slots & sync-lag | ✅ Late-slots, sync-lag, sharded copy index & **async staged write-back** | 🏆 NS2 ahead | Reduces readback replay stalls; `OOT_QO_ASYNC` remains opt-in |
| Transition hold, dirty split & memory saver | ✅ Supported | ✅ Supported | ✅ Parity | Matches `1.9.0` runtime defaults |
| Pre-collected `shader_list.tsv` rows | ✅ 31,920 rows | ⚠️ 23,257 rows | ⚠️ NS1 ahead | Expandable via `shader_update.py` and player contributions |

### 5. Input, Mods, Cheats & Tooling

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| Keyboard, mouse, controllers & DSU motion | ✅ Supported | ✅ Supported | ✅ Parity | Includes Switch Pro 0x30 HID fallback and BotW key labels |
| Direct Mac mouse camera & controller tilt mode | ✅ Supported | ✅ Supported | ✅ Parity | Auto mouse mode when no controller is connected; stick tilt for motion shrines |
| DualSense R2 adaptive bow trigger | ✅ Supported | ✅ Supported | ✅ Parity | Trigger resistance scales with bow draw |
| Controller button icons mod (PlayStation / Xbox) | ✅ Supported | ✅ Supported | ✅ Parity | Works via Launcher Controls tab and build scripts |
| Code & RomFS mods (`--mod`, PCHTXT, Characters tab) | ✅ Supported | ✅ Supported | ✅ Parity | `aocup:` overlay + `bw2_runtime_sites.txt` conflict guard + GameBanana 6386 Characters tab |
| Built-in Mac-safe cheats | ✅ 4 built-in (`1.9.0`) | ✅ **12 built-in** | 🏆 NS2 ahead | Durability, invincible, stamina, arrows, Master Sword, Champion abilities, items, rupees, one-hit kill, move speed, moon jump, freeze time |
| One-click online cheat download | ✅ Supported (`banwe1/Switch1-cheats`) | ⚠️ No NS2 build-ID list at that source yet | ⚠️ NS1 ahead | Built-in cheats cover common options locally |
| MNG Launcher tabs & diagnostic tools | ✅ All 5 tabs + `shader_update.py` + `ashot` | ✅ All 5 tabs + `shader_update.py` + `ashot` | ✅ Parity | Matches Switch 1 Launcher and Builder workflow |

### 6. VR & Platforms

| Feature | Switch 1 (`1.6.0` / `1.9.0`) | Switch 2 Edition (`bw2`) | Status | Notes |
| :--- | :--- | :--- | :---: | :--- |
| zeldaVR / Labo stereo rendering (Quest) | ✅ Supported (`1.6.0` 1st/3rd person; `1.9.0` 3rd person) | ❌ Not in `main` yet | ❌ NS1 ahead | Mac stereo rendering is Switch 1 only on `main` |
| iPhone / iPad (`iOS` / `iPadOS`) | ✅ Supported (`1.6.0` / `1.9.0`) | ❌ Not in `main` yet | ❌ NS1 ahead | Mac-only on `main` |
