# ARK: Survival Evolved

Nintendo Switch title `0100D4A00B284000`, version 2.0.15 (update v1114112). Unreal Engine 4.26.2, SDK 18.3.7, NVN. A native Mac port in progress: the game's own ARM64 code, rewritten where the operating system requires it, on the host in this folder.

Bring your own XCI and `prod.keys`. This folder contains no game data.

## What works

Nothing plays yet. The tree is identified as this game (`GAME_ARK`), and the rewriter knows this `main` is too large for a patch area after the image. See [CHANGELOG.md](CHANGELOG.md).

## Build

From this folder, after `make dependencies`:

```sh
make extract    # ROM is the XCI path in the Makefile; KEYS is prod.keys
make rewrite-sdk
make rewrite-main
```

The default XCI path is the 2.0.15 card image used for the survey. Override `ROM` and `KEYS`.

Saves, when the game reaches them, go under `~/Library/Application Support/MacNativeGames/ARK`. The log is `~/Library/Logs/MacNativeGames/ark.log`.
