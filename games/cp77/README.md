# Cyberpunk 2077 native port

Cyberpunk 2077 for Nintendo Switch 2 (title `0400DDB020648000`, update `v262144`) as a native Mac app on Apple silicon. The game's own ARM64 code runs after this repository's offline rewrite. The runtime in this folder answers Horizon / SDK 20.5.3 services and rebuilds NVN2 on Metal. No CPU emulator is used. Nothing from the game is stored here: you build the app from your own `.nup`.

This is bring-up. It is not playable yet, and it is not in the launcher catalog. iPhone / iPad is not a target: the game's guest address space goes past the iPhone alias layout.

## Building

```sh
python3 build_app.py "/path/to/Cyberpunk 2077.nup" -o "$HOME/Applications/Cyberpunk2077.app"
```

The update package inside the `.nup` is the whole RomFS (the base is a subset, and shared paths differ). `games/cp77/scripts/import_nup.py` imports version `262144` only. The work folder stays outside the git checkout. A full import is about 60 GiB.

`subsdk0` and `subsdk1` (C / libc) are in the ExeFS and are not loaded. The loader binds `main` and `sdk`.

## Status

- Identity, RomFS pin (150 files, hashes only) and the one known code patch (shader-cache publish after initialization) are in this tree. `main` and `sdk` rewrite twice to the same bytes; `structck` and `equiv` pass. `cp77-native` links.
- Depth mode for the offline seed is `zero` (`nvnDeviceSetDepthMode` near = 0). The application pool default is 9 GiB. On this Mac the alias region is 64 GiB and crosses 2^39; the heap stays below it.
- Headless boot reaches `nnMain`, loads the REDGalaxy64 NRO, scripts, Metal device, and input devices — and **runs the frame loop with GPU submission, in a window too**: a windowed run presented 564 frames over 40 s (~14 fps through streaming, GPU 0.6 ms/frame in the fast phase); headless runs reached frames 310–583. The game's reserved alias span is demand-wired (the Ounce kernel wires virtual-address-memory accesses on demand; our host now does the same, charged to `alias_bytes`). The remaining crashes are the game's own streaming race (readers vs record attach, timing-dependent — the windowed runner `run-windowed.sh` in the work tree relaunches through it) and per-frame GPU cost in the streaming phase (530–870 ms).
- The game's sparse virtual pools map: the misaligned 2.75 GiB CPU-visible streaming pool is mirrored at Initialize (aligned remap target; the game keeps its own view; dirty-run tracking syncs it at each submission), and `MemoryPoolMapVirtual` serves hundreds of page requests per pool. `DeviceGetInteger` answers this title's own SDK table (175 items, decoded from `sdk+0x5c0000`). `GetStorageSize` answers 0 for MSAA-on-block-compressed descriptors (the streamed atlas's cached description; the game absorbs the zero through its own path). Many compute shaders still fail translation (`NotSupported`) and those draws are skipped. The nxnative corpus (which plays this title through Dogtown) is the reference for the remaining host work.
