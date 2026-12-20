# Hyrule Warriors: Definitive Edition on this project's runtime (bring-up)

Hyrule Warriors: Definitive Edition **1.0.1** (title `0100AE00096EA000`, update v65536; Koei Tecmo's KTGL on NVN,
SDK 3.5.1) on the same code as Tears of the Kingdom, Animal Crossing, Super Mario Odyssey, Pokémon Legends: Arceus,
Mario Kart 8 Deluxe and Red Dead Redemption: the game's ARM64 code rewritten ahead of time (`third_party/d2r`), a
Horizon host (`runtime/`, much of it linked from `shared/`), and NVN rebuilt on Metal 4 (`third_party/d2r_gfx`).

This folder was copied from `games/aocx` (Age of Calamity on this runtime, the same engine) and adapted; where each
part comes from, and what was changed, is in [third_party/COPIES.md](third_party/COPIES.md). **No nxnative code is
used, and `runtime/host`, `dmsh_xlate` and `dm/` trees are absent**: `tests/test_one_implementation.py` passes on this
tree. The earlier port of this game (PR #2477) was built on nxnative's runtime and was closed for that reason; this is
the rewrite the owner asked for.

What was found and how each step was measured: [CHANGELOG.md](CHANGELOG.md), sections 1–14.

**No game content is in this repository.** You need your own base game NSP, its 1.0.1 update, and your own
`prod.keys`. The work folder holds game data: never commit or share it.

## Status (9 December 2026, Mac)

This is bring-up, not a playable port. One screen draws and answers the controller; nothing beyond it is shown.

| Works | Evidence |
|---|---|
| The game boots, runs its main loop and presents frames | boot logs, CHANGELOG §12–13 |
| The first-start difficulty prompt draws: the parchment panel, its three lines of English text, `Yes` / `No` | `DM_NVN_SHOT_FRAME=1` capture of frame 600, md5 `bc781d58…`, CHANGELOG §14 |
| It answers a button: the D-pad moves the selection from `No` to `Yes` | frames 540 / 700 / 900 of a run with `TOTK_INPUT_SCRIPT="10:3:150"`, CHANGELOG §14 |
| The shader upload path (a GPU copy the host still had pending) | CHANGELOG §10–11 |
| The NVN clip-z convention: this game never calls `nvnDeviceSetDepthMode`, so the host starts at `NEAR_IS_MINUS_W` | `tests/test_depth_mode.py`, CHANGELOG §14 |

| Not yet | |
|---|---|
| Anything past that prompt: confirming it, the title screen, the opening movie, play | next |
| In a run with no input, frame 1800 is black again (md5 `1b38251e…`) — measured, not diagnosed | open |
| The 3D path: nothing here measures it. One UI screen draws | open |
| The two geometry shaders | open |
| A control field at `+0x20` reads `0xa28`, outside `ctl_key_len`'s `0x7cc..0x880` window | open defect; its meaning is unconfirmed |
| The preparation scripts in `scripts/` and `tests/test_aocx.py` still carry Age of Calamity's names and content | see below |
| There is no iPhone / iPad app: `ios/` and `runtime/frontend_ios.m` were Age of Calamity's and were removed | later |
| MNG Launcher card, `.app` packaging | later |

## Build

The runtime builds from this folder with the work folder outside the checkout:

```sh
WORK=/absolute/path/outside/the/checkout/hwdex
PY=/path/to/a/venv/bin/python      # capstone, cryptography, lz4
make prepare WORK="$WORK" PY="$PY"     # the generated tables, the RomFS and font config
make runtime WORK="$WORK" PY="$PY"     # -> $WORK/build/hwdex-native
```

`make probe` and `make boot` run it (`./build/hwdex-native rewritten/local probe|boot` from the work folder).
Nothing is submitted to the GPU without `TOTK_GPU_ALLOW_SUBMIT=1`.

**What is not reproducible from this folder yet.** `scripts/` is still `games/aocx`'s: `build_aocx.py`,
`prepare_aocx_shader_seed.py`, `extract_dlc.py` and `merge_nsp_romfs.py` name Age of Calamity, and
`scripts/build_aocx.py` has not been run for this game. The work folder used for every measurement above
(`extracted/local/romfs/romfs.bin`, `rewritten/local`) was prepared outside this tree. Making one script drive the
extraction and rewrite for this title, and renaming what is this game's, is the next piece of work on the build side.

## Run a headless session

From the work folder, with screenshots instead of a window:

```sh
cd "$WORK" && TOTK_HEADLESS=1 TOTK_GPU_ALLOW_SUBMIT=1 TOTK_ROMFS_MMAP=1 \
  DM_NVN_SHOT_FRAME=1 DM_NVN_SHOT="600,900:/tmp/hwdex-f%d.png" \
  TOTK_INPUT_SCRIPT="10:3:150" ./build/hwdex-native rewritten/local boot
```

`TOTK_INPUT_SCRIPT="sec:keycode:ms,…"` presses a key at a time; `TOTK_INPUT_FILE` drives a run line by line (`key`,
`down`, `up`, `shot`, `shotn`, `passdump`, `texdump`, `flag`, `threads`). The key map is `runtime/input.c`: 38 (J) = A,
40 = B, 36 (Return) = +, 3 (F) = D-pad Left, 17 / 4 / 5 = Up / Right / Down. The diagnostics the CHANGELOG uses are
`DM_NVN_PASSDUMP`, `DM_NVN_PASSDUMP_ALL`, `DM_NVN_GEODUMP_VS` with `DM_NVN_CBDUMP`, `DM_NVN_TEXDUMP` and
`TOTK_DUMP_AFTER`. Never kill a run with SIGKILL during GPU work; SIGTERM ends a headless run cleanly.

## Tests

```sh
python3 -m unittest discover -s tests      # from this folder: 66 tests, 2 skipped
```

They cover KTGL's shader containers and the seed tool's game side, the rewriter, the host's answers, the headless
layer, the shader-upload fix (§10–11) and the clip-z gate (§14, `tests/test_depth_mode.py`). The repository's
`tests/test_one_implementation.py` and `tests/test_no_game_content.py` both pass with this folder in the tree.
`tests/test_aocx.py` is still Age of Calamity's file, kept running until it is rewritten for this game.
