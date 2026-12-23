# MNG Launcher

The Mac app that builds and starts the games of this repository: a SwiftUI window over the build engine in
`tools/builder_jobs`. Players download the signed Launcher from the releases (`launcher-v*`); this folder is its source,
open so that the community can add games and test the Launcher.

| Path | What |
|---|---|
| `Sources/MNGBuilder/` | The window: Cover Flow home page, the opened case, settings, mods, controls, storage, saves, terminal |
| `make_app.py` | Builds `MNG Launcher.app` from this folder and a MacNativeGames checkout (this one by default) |
| `bundled_job.py`, `launcher_releases.py`, `launcher_update.py` | The Python a Launcher carries in its own `Contents/Resources`: runs every job, finds and installs a newer Launcher |
| `code_updates.py`, `code_package.py` | Carried too: the newest code without a newer Launcher, its download and its checks |
| `Resources/` | The Launcher's own icon, the update notes (`whats-new.json`) |
| `tests/` | The Launcher's tests |

## Build and test

```sh
python3 launcher/make_app.py -o "$HOME/Applications/MNG Launcher.app"   # a development Launcher (its window says 开发版)
python3 -m unittest discover -s launcher/tests -v
python3 -m unittest tests.test_launcher_open_source -v
```

A development Launcher runs this checkout's `tools/builder_jobs`, so a change to the engine or to the window is tried by
building it again. Released Launchers get newer code by themselves
([docs/builder-app.md](../docs/builder-app.md#new-code-without-a-new-launcher)), so what the window asks of
`tools/builder_jobs` must keep its meaning: every question is in `Sources/MNGBuilder/Questions.swift`, and
`tests/test_launcher_questions.py` gives it the code's own answers. Each case shows its built game app's icon, which the
build made from the player's own game files; a game not built yet is a plain case. No game's picture is in this
repository or in the app (`tests/test_no_game_art.py`).

## Adding a game

A game appears in the Launcher once the engine knows it (`tools/builder_jobs/repo.py` `GAMES`, `tools/builder/games.py`)
and the window has its case (`GameStrings.swift` `GameCatalog`, its name and colours).
`launcher/tests/test_porting_contract.py` checks that both halves agree. Open a pull request with the game, the case and
a test; say what you ran (the build, and the game on which Mac).

## Releases

Only the maintainer publishes the Launcher. Pull requests are welcome; please do not publish builds of it as "MNG
Launcher". The official release is signed and notarized, and draws its cases in 3D with an add-on that is not part of
this repository (`make_app.py --add-on`, `CoverAddOn.swift`); without it, this folder builds a complete Launcher with
flat cases.
`tests/test_launcher_open_source.py` keeps that add-on's code and data out of the repository.
