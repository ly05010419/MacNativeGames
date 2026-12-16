# Mario Kart 8 Deluxe on the Zelda-line runtime (bring-up)

Mario Kart 8 Deluxe **4.0.1** (with the Booster Course Pass, when you own it) running natively on Apple silicon Macs
on the same code as Tears of the Kingdom, Animal Crossing, Super Mario Odyssey and Pokémon Legends: Arceus: the game's
ARM64 code rewritten ahead of time (`third_party/d2r`), a Horizon host (`runtime/`, much of it linked from `shared/`),
and NVN rebuilt on Metal 4 (`third_party/d2r_gfx`). No nxnative code is used (`games/mk8d` was only read for findings).
Where each part comes from: [third_party/COPIES.md](third_party/COPIES.md). What was found and done, and how each step
was checked: [CHANGELOG.md](CHANGELOG.md).

**No game content is in this repository.** You need your own dump of the game, its 4.0.1 update, your own `prod.keys`
and your own Switch firmware (the system fonts and the Mii parts come from it). The work folder holds game data: never
commit or share it.

## One command, an app, or MNG Launcher

`build.py` runs the steps below in order, reuses what an earlier run in the same work folder made from the same files,
and packages **Mario Kart 8 Deluxe.app**:

```sh
python3.14 games/mk8dx/build.py "<base v0>.nsp" -k prod.keys --update "<4.0.1 update>.nsp" --firmware <firmware NCA folder> \
  [--dlc "<Booster Course Pass>.nsp" ...] [--shared-fonts <fonts folder of an earlier build>] [--work <folder>] [-o <app>]
```

The app runs 4.0.1 only (the code from the update, the RomFS of the base and the update merged, both checked against
`assets/expected-4.0.1.json`), so `--update` is required. The game does not start without the console's Mii parts, which
come from your firmware, so `--firmware` is required until the work folder holds them; `--shared-fonts` serves the
system fonts only. `--dlc` takes the Booster Course Pass (0100152000023001, checked against `assets/expected-dlc.json`;
two copies of it are read once). The files are told apart by their tickets, never by their names, and a swapped or
foreign file stops the build before any step; compressed packages (`.nsz`, `.xcz`) are refused with the reason. The
nine stages (code, data, add-ons, firmware, rewrite, runtime, shaders, icon, app) log to `<work>/logs/`, and each one
whose checked output is already in the work folder is skipped. The shaders follow Super Mario Odyssey's route: the
whole-game seed (`scripts/prepare_mk8dx_shader_seed.py`, about 20 minutes the first time) and its Metal libraries
compiled ahead with Xcode's Metal compiler.

The app (`app/launcher.c` on the ports' shared `shared/app/app_launcher.h`, `scripts/package_app.py` on
`tools/port_app/bundle.py`) carries the runtime, the rewritten modules, the merged RomFS (an APFS clone of the work
folder's), the system fonts, the Mii parts, the add-on content, the translator with SPIRV-Cross, the shader seed and
the precompiled Metal libraries, all checked before packaging. It is signed ad hoc with its bundle ID
`org.macnativegames.mk8dx` as the designated requirement. The player's data is in
`~/Library/Application Support/MacNativeGames/MK8DX` (`profile/` saves, `shader-cache/`, `last-run.log`;
`MK8DX_DATA_DIR=<folder>` uses another one). MNG Launcher builds it from the dropped files (the base, the update, the
Booster Course Pass, the firmware folder and `prod.keys`) and updates it without them: `update_runtime.py "<app>"` is
the express update (`build.py --update-app`: the runtime again, the app packed again; the game files, the seed and the
libraries are reused while the work folder checks out). Its card has the Controls, Storage and Saves pages.

## Status (9 December 2026, Mac)

| Works | Evidence |
|---|---|
| Boot to the title screen ("Press L R to start", Ver. 4.0.1 with the Booster Course Pass star), its demo race loading | screenshots through `TOTK_INPUT_FILE` `shot` |
| Select a Mii: the six default Miis **with their heads** (the MiiModel parts from your firmware); on a first start "Create a Mii" is cancelled and a default Mii is picked | screenshots; `Mii editor: not available on this host` |
| Main menu, mode menu with the playing H.264 preview, VS Race, character select, cups and courses, "Start Race?" | screenshots |
| A VS race at Mario Kart Stadium: driving, HUD, map; 60 fps (p50 16.67 ms) once the shaders are built, GPU ~4 ms (Apple M4, 22 November) | screenshots, frame log |
| Grand Prix: A opens the engine-class menu at once (it waited a minute or more: the preview's pacing across a seek, fixed 22 November), cup, a Grand Prix race at Mario Kart Stadium | screenshots, CHANGELOG |
| Sound (audio renderer REV4), saves (device and user saves apart), add-on content | logs |
| **The app**, built from your files by `build.py` or MNG Launcher: 14 min with the work folder reused, the express update 6-7 min (Apple M6, 9 December) | `tests/test_launcher_mk8dx.py`, CHANGELOG 9 December |
| Starts: first frame at 85 s on a new data folder (the RomFS checked and the seed imported once), at 17.6 s after that; at 13.0 s the first time after an express update (the update keeps the app's folder and its unchanged files, `tools/port_app` `install_app`; it was 191.8 s) | game log `[totk-boot]`, `RomFS unchanged; reused`, CHANGELOG 9 December |
| 60 fps on a 100 Hz screen: frames shown for 10 and 20 ms in turn, mean 16.7 ms (before, every frame 20 ms: 50 fps); a Grand Prix race at 59.3-59.7 fps, GPU p50 3.8-4.1 ms, on screen 1,908 of its 1,914 frames at a mean 16.69 ms (the rest: the test's screenshots) (Apple M6) | per-frame record (`DM_NVN_TSV`, `@presented_ms`), CHANGELOG 9 December |

| Not yet | |
|---|---|
| A race seen through to the results; no stutter on first sight | the first race on a new data folder builds pipelines and shader libraries on the spot: 18 frames of 50 ms or more (47 pipelines, 15 libraries, 2.2 s). The pipelines played are built before the title at the next start (the third start's race: one such frame, 3 + 3, 75 ms). The packaging builds no pipeline archive yet (`tests/test_packaging_standard.py`) |
| The iPhone / iPad app (built, see below) run on a device | first install 22 November |
| Mii editor (cancelled), online, local wireless | answered as offline |
| The graphics probe's pipeline prediction check | stops the probe with a crash (see Tests) |

## Build (bring-up)

```sh
WORK=/absolute/path/outside/the/checkout/mk8dx
PY=/path/to/a/venv/bin/python      # capstone, cryptography, lz4
"$PY" scripts/build_mk8dx.py --work "$WORK" --extracted <folder with ExeFS/ and RomFS.img of base + 4.0.1> \
    --keys prod.keys --firmware <your firmware NCA folder> [--aoc <the Booster Course Pass's RomFS image or files>]
```

or step by step: `scripts/index_romfs_image.py`, `scripts/extract_mii_model.py`, `third_party/d2r/patch_nso.py` on
`main`, `sdk`, `subsdk0` (`DM_RULESET=native DM_PRIVATE_GATES=0`), then `make prepare runtime WORK=$WORK PY=$PY`.

## Run a test session

From the work folder, as the Zelda launchers do (`games/totk/app/launcher.m`):

```sh
cd "$WORK" && TOTK_PROFILE_DIR=/tmp/mk8dx-profile TOTK_GPU_ALLOW_SUBMIT=1 TOTK_GPU_WIDEN=1 TOTK_GPU_BLOCKRT=1 \
  TOTK_GPU_MIDCLEAR=1 TOTK_INPUT_FILE=/tmp/mk8dx-input.txt ./build/mk8dx-native rewritten/local boot
```

`TOTK_PROFILE_DIR` keeps the saves out of the player's data folder. Lines appended to the input file drive the game
(`down 12` / `up 12`: Q = L, `down 14`: E = R, `key 38 300`: J = A for 300 ms, `key 5 300`: G = d-pad down,
`shot /path.png`: the next frame). The keyboard layout is Odyssey's (J/K/I/U = A/B/X/Y, Q/E = L/R, Option/Shift = ZL/ZR,
WASD left stick, arrows right stick, F/T/H/G d-pad, Return = +). `TOTK_MOVIE_LOG=1` logs the menu previews' decoder
queues, `TOTK_INPUT_LOG=1` / `TOTK_INPUT_TRACE=1` the controller reads.

## iPhone / iPad

On the Zelda line's shared app and tools, as Super Mario Odyssey and Pokémon Legends: Arceus: `ios/tools/build_ipa.py`
is this game's profile for `games/totk/ios/tools/build_port_ipa.py` (the shell `games/totk/ios/Sources` with its
`GAME_MK8DX` branches), `ios/Sources/ios_front.m` its answers to the shell, `runtime/frontend_ios.m` the shared front end.
The phone carries the rewritten modules as the Mac leaves them (`export-ios`: no game patch, so no word of the text is
changed), the player's firmware fonts and Mii parts, the Booster Course Pass's files, and no 12 GB image (it is copied
once into Documents/GameData). It cannot translate shaders, so first make the whole-game seed:

```sh
"$PY" scripts/prepare_mk8dx_shader_seed.py --work "$WORK"        # build/shader-seed (Odyssey's seed tool on this game)
python3 ios/tools/build_ipa.py --work "$WORK" --out "<folder>/Mario Kart 8 Deluxe.ipa" --image-outside \
    --device-gpu applegpu_g14p --device-gpu applegpu_g15p          # iPhone 14 (A15), iPad A16
python3 ../totk/ios/tools/install_device.py "<folder>/Mario Kart 8 Deluxe.ipa" --device <name or id> \
    --game-data "$WORK/extracted/local/romfs/romfs.bin"
```

The build merges into the seed what the Mac translated while playing (`build/shader-cache`), compiles every shader for
the device (`compile_seed.py`) and the pipelines the Mac collected for each GPU named (`device_pipelines.py`); the seed
goes beside the IPA (`<name>-shader-seed`) and the installer pushes it once per content.

## Tests

`python3 -m unittest tests.test_mk8dx` (from this folder): the Mii database answers and the add-on content cache size
(`tests/mii_probe.c`), the movie decoder's pacing across a seek or loop without Flush (the repository's
`tests/movie_pace_probe.c`, which `tests/test_movie_pacing.py` runs for every port; the Grand Prix wait; libvpx from `tools/deps`), the RomFS image index, the rewriter rows, and that the port is on the Zelda line (no nxnative,
the shared links). The repository's `tests/test_hud_panel_shared.py` lists this game on the shared panel, and
`tests/test_ios_ports_unified.py` keeps its iPhone / iPad app on the shared build (`Mk8dxPort`).
`tests/test_launcher_mk8dx.py` (16 tests) keeps the app and MNG Launcher's card: the files the plan accepts and refuses
(the update required, the firmware asked for until the work folder has the Mii parts, compressed packages refused,
files told by their tickets), the build command, the express update allowed only while every part of the work folder
checks out and the seed is of the runtime's translation chain, the app's identity, the Controls / Storage / Saves pages
and the app launcher's `--check`. `tests/test_packaging_standard.py` lists what the packaging does and does not do yet.
The 100 Hz pacing (CHANGELOG, 9 December) is checked by the graphics probe: `build/mk8dx-native rewritten/local
probe-gfx` runs `dm_nvn_probe_present_interval` (108 cases), and `TOTK_PROBE_NEGATIVE=42` must make it fail. The probe
goes on to the pipeline prediction check, which stops the probe with a crash in `dm_nvn_probe_prediction`, with or
without the pacing change (not looked into yet).
