# Ocarina of Time native port

The Legend of Zelda: Ocarina of Time for Nintendo Switch 2 (title `0400486024DEC000`, update `v131072`) as a native Mac app on Apple silicon and macOS 26. The game's ARM64 code runs natively after the repository's offline rewrite; the runtime in this folder supplies the Horizon / NVN services and renders through Metal 4. No CPU emulator is used, and nothing from the game is in this repository: you build the app from your own dump.

**Install:** [docs/install.md](docs/install.md) ([中文](docs/install.zh-CN.md)).

## Status (Mac, 2026-11-10)

- Plays on an M4 Mac from the title into Kokiri Forest and the village, with real saves read back on the next start. The whole game has not been played through.
- Frame rates, Kokiri village, standing still, M4, 100 Hz display, no frame lock:

  | Resolution (settings) | 3D picture | Upscaler: the game's | Upscaler: MetalFX |
  |---|---|---|---|
  | **720p (native), the default** | 1280×720 | 81.4 fps | 81.5 fps |
  | 1080p (from 720p) | 1280×720 | 80.8 fps | 83.4 fps |
  | 1080p (native) | 1920×1080 | 65.4 fps | 65.2 fps |
  | 2K (from 1080p) | 1920×1080 | 61.0 fps | 69.8 fps |
  | 2K (2560×1440 native) | 2560×1440 | 44.8 fps | 45.9 fps |

  The table was measured with the docked quality profile and the end-of-frame network running. In a busier place (about 2,200 draws a frame) at 1080p (native): 44 fps so, 52 fps with the handheld quality profile, 48 fps with the network skipped, 58 fps with both, which are the defaults now.
  Busier places and new areas are slower; the first visit to a place can stutter briefly.
- MetalFX frame interpolation works: at 50+50 on a 100 Hz display 595 of 600 game frames got an interpolated frame, about 3.7 ms of GPU each.
- iPhone and iPad: supported on iOS / iPadOS 26 via `--platform ios`; see [iPhone / iPad (iOS)](#iphone--ipad-ios).

## Mods and save editing

See [mods and save editing](docs/mods.md) for Switch 2 RomFS compatibility, controller prompt packs, and offline save editing on the Mac.

## Cheats (Mac)

The in-game **Cheats** page supports player-provided Atmosphère `.txt` files for update 131072. Its full main build ID is `E0F3CCFAF50065AE4EA01EB5AEB13B1A45DA3348`; Atmosphère filenames use the first 16 characters, so the file must be named `E0F3CCFAF50065AE.txt`.

Pass the file to `build_app.py --cheats` to install it in `~/Library/Application Support/MacNativeGames/OcarinaOfTime/cheats/` while building:

```sh
python3.14 build_app.py "<Ocarina of Time .nup or dump folder>" \
  --cheats "/path/to/E0F3CCFAF50065AE.txt" \
  -o "/Applications/Ocarina of Time.app"
```

You can pass a folder instead; the builder selects the file matching this build ID. To add or reload a file later, open the Cheats page with **1**, choose **Open folder**, then **Read again**. Ocarina of Time has no built-in cheat download source, and TalNX2 `.tnx` trainers are not supported. The runtime rejects code-cheat writes that overlap bytes changed by the app's rewrite, as well as unsupported instructions and conflicting writes. See [cheat controls](../../docs/controls.md).

## Settings

Key **1** opens the settings panel. The first page:

- **Resolution**, changed while the game runs: the size the 3D is rendered at. 480p, **720p (the default)**, 1080p, 2K (2560×1440) or 4K (3840×2160).
- **Upscale to (MetalFX)**, changed while the game runs: the size MetalFX makes of it, on which the game then draws its UI. **Off (the default)**, Window, or any size of the list larger than the 3D. Window is the picture's own size on the screen (at most 3840×2160), so nothing is stretched afterwards: 1080p to 3024×1700 on a 14-inch MacBook Pro in full screen, where a 2560×1440 picture is enlarged once more without MetalFX. It follows the window half a second after a resize.
- **Upscaler**: always MetalFX on the Mac (not a setting since 2026-12-08; `OOT_NET_BYPASS=0` keeps the game's own network for a test), for that one upscale. The title and opening movies use MetalFX too: the game runs its own network on each movie picture (about 28 ms a frame on an M4, so the movies played slowed down and out of sync with their sound); with MetalFX a movie frame takes about 1.5 ms on the GPU.
- **End-of-frame network at native resolution**: always skipped on the Mac (not a setting since 2026-12-08). At a native resolution the game would still run its upscaling network 1:1, about 2 ms a frame; the picture is copied to the canvas instead and has no anti-aliasing from the network. `OOT_NET_COPY=0` keeps the network for a test.
- **Quality profile**, changed while the game runs: handheld (the default) or docked. The game's own handheld profile draws less vegetation; the resolution stays the one chosen above.
- **Frame lock**: 30 (the default), off, 40, 45, 60, 72, 90, 120.
- **Frame interpolation (MetalFX)**: 30+30, 40+40, 50+50, 60+60 or uncapped. On a 100 Hz display, 50+50 adds one frame between every two game frames. Choosing it turns the frame lock off.

`defaults write org.macnativegames.oot TOTK_OPERATION_MODE handheld` starts the game in handheld mode with the handheld controller, whatever the quality profile row saved; `defaults delete org.macnativegames.oot TOTK_OPERATION_MODE` removes it. The environment variable of the same name wins.

## Switch 2 Pro Controller on Mac

In the game press **1**, open the input page and enable **Switch 2 Pro Controller (next launch)**. Restart the game and allow Bluetooth access. Press a button on a controller paired with this Mac or hold Sync until the lights sweep to pair one. Pairing points the controller at this Mac: a button press then wakes it for the Mac and no longer for the console it was paired with, so pair it with the console again to go back. Reopen the input page to see the estimated report interval. The rate shown is derived from the controller clock, so it can vary with rounding and gaps.

One Nintendo Switch 2 Pro Controller joins player 1 over Bluetooth LE. The regular button map, capture button, both sticks, gyro aiming and rumble settings apply. Home requests the settings panel. An active DSU source or another controller already supplying motion takes precedence. Joy-Con 2 and rear button bindings are outside this port.

The setting lives in `switch2-pro.txt` alongside the controller layout. `DM_SW2=0` or `1` overrides it. For diagnostics use `TOTK_DEBUG_LOG=1` and `DM_SW2_VERBOSE=1` for one report sample per second and the estimated loss counter. The protocol and transport are adapted from [nxnative](https://github.com/seedds/nxnative/tree/e80b2518f/dm/host) under MIT. Run `tests/test_switch2_pro.m` as documented in its header with no device needed.

## iPhone / iPad (iOS)

### Prerequisites

- **Build host**: an Apple silicon Mac running **macOS 26** or later with the full **Xcode** (Xcode 26+ with the iOS platform and Metal Toolchain) and your Apple ID added in Xcode › Settings › Accounts (a free Apple ID signs for 7 days; a paid developer account signs for a year).
- **Device**: an **iOS / iPadOS 26.0** device with Developer Mode enabled. Primary target: **iPad Pro 11" (M5)**; iPhone is also supported with landscape safe-area layout.

### Building and first-time install

From a `.nup` or dump folder, `build_app.py` drives the full iOS build and calls `games/oot/ios/tools/build_ipa.py` with `--version oot --listed-shaders-only --image-outside --app-name OcarinaOfTime --bundle-id org.macnativegames.oot`:

```sh
python3.14 build_app.py "<Ocarina of Time.nup>" --platform ios --ios-game-data documents -o "<folder>/OcarinaOfTime.app"
```

You can also invoke `games/oot/ios/tools/build_ipa.py` directly on an already prepared work tree (for example, to use a custom bundle identifier or rebuild after runtime changes):

```sh
python3.14 games/oot/ios/tools/build_ipa.py \
  --tree "<work folder>/oot" \
  --out "<folder>/OcarinaOfTime.app" \
  --version oot \
  --listed-shaders-only \
  --image-outside \
  --app-name OcarinaOfTime \
  --bundle-id "<your-id>" \
  --logs "<work folder>/logs"
```

Keep the iPad or iPhone connected over USB-C while building so `build_ipa.py` compiles the device's GPU pipeline archive automatically (or pass `--device-gpu <arch>`). Passing `--image-outside` (or `--ios-game-data documents`) leaves the 26 GB `romfs.bin` out of `OcarinaOfTime.app` and writes the precompiled `OcarinaOfTime-shader-seed` folder beside it.

Sign and install over USB-C with `games/oot/ios/tools/install_device.py`:

```sh
python3.14 games/oot/ios/tools/install_device.py "<folder>/OcarinaOfTime.app" --device "<device name as in Finder>" --game-data "<work folder>/oot/extracted/oot/romfs/romfs.bin"
```

- **First-time install**: `install_device.py` signs `OcarinaOfTime.app`, installs it on the device, and pushes `Documents/GameData` once over USB-C (`romfs.bin` in 1 GiB parts plus the precompiled `OcarinaOfTime-shader-seed`).
- **Incremental updates**: reinstalling with the same team and bundle identifier only replaces the lightweight `OcarinaOfTime.app` and skips `romfs.bin` and `OcarinaOfTime-shader-seed` whenever their hashes match, preserving `Documents/GameData` and your saves.

### iOS features and controls

- **Unified iOS Start Screen and Advanced View**: decouples 3D render resolution (`480p`–`1440p`) from the MetalFX upscaled canvas inside the game's native `2560×1440` / `305 MiB` render-target pool, with **Handheld** vs **Docked** quality modes, **Fill** (native screen aspect) vs **16:9** framing, and a 5-level Performance HUD (Off, Bare FPS, FPS + playtime, All, and FPS and frame debug info).
- **ProMotion displays (iPad Pro / iPhone Pro)**: selectable **30 / 40 / 60 / 120 fps** (30 / 60 fps on 60 Hz screens), including **40 fps** at an even `120/3` cadence (25 ms per frame), backed by static W^X real-time VFR, water substeps, and physics-step protection.
- **On-device shader translation**: embeds `totk_xlate` (`ios-arm64`) so uncached shader variants encountered during play translate on the device without returning to a Mac.
- **Ocarina microphone and built-in songs**: selectable **Off** / **Songs** (no-mic virtual input) / **Mic** (on-demand `PlayAndRecord` audio session), plus an in-game quick menu for adjusting settings while playing.
- **Launcher and save sync**: answers the `mng-oot://` URL scheme for iOS MNG Launcher integration and adds a Home Screen icon shortcut (**Save sync folder**) to choose the save sync folder.

### Known iOS W^X limitations

- **Code mods and Character Select (`--mod`)**: iOS enforces W^X and cannot patch executable code pages at runtime. Code mods (including Character Select) must be merged at build time on macOS before `export-ios`.
- **No 4K canvas on iOS**: the `4K (3840×2160)` canvas and expanded `686 MiB` render-target pool remain macOS-only to stay within iOS Jetsam memory limits; iOS stays inside the native `2560×1440` / `305 MiB` render-target pool.

## Shaders

A full build translates every shader of the game, compiles all of them into Metal libraries and builds a pipeline archive from the [shader list](assets/shader_list.tsv) (bind states and pipelines players recorded), so the game starts warm. A pipeline no one has recorded yet is built the first time it is drawn, a short stutter; the game writes it to `shader-list-contribution.txt` and, once you answer "Contribute shaders" (asked once before the game starts; a switch in Settings), sends it to the shader inbox on its own. What the inbox collects is merged into the list.

## Known issues

- The 90 fps frame lock once stopped showing new pictures for 11.6 s while the game kept running; under investigation.

## Development

- Code: the runtime (`runtime/`), the GPU backend (`third_party/d2r_gfx/gfx/nvn/`), the rewriter and the build scripts (`scripts/`, `build.py`) live in this folder. Source provenance and licenses: [third_party/COPIES.md](third_party/COPIES.md). The shader service can be rebuilt from pinned sources with `tools/build_shader_service.py` in an external workspace.
- Test builds: `OOT_SHADER_SUBSET=listed` compiles only the shaders the shader list uses, much faster than all of them. Every test run started through `scripts/dev/game_slot.py` skips the title movie and shortens the Kokiri opening (`OOT_AUTO_SKIP_OPENING=1`); a player's start does not.
- Notes: [frame rate work](docs/fps-60-90.md), [shader preparation](docs/shader-preparation.md), [float atomics](docs/float-atomics.md), [time step](docs/time-step.md), [GPU profiling](docs/gpu-profiling.md), [validation history](docs/validation-history.md).
