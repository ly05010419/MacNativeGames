# Super Mario Party Jamboree 2.3.0 on Apple silicon

Experimental standalone Mac build for the original Switch release, title ID
`0100965017338000`, update v458752. Uses the project's shared ARM64 runtime,
NVN on Metal and TotK shader translator. 中文说明见下方。

**MNG Launcher** builds it: drop your own base game (XCI or NSP) and its 2.3.0 update (NSP) on its window
([`build.py`](build.py) reads and merges them, then runs the steps below). The rest of this page is the build by hand
from an extraction already merged.

## What works

On an Apple silicon Mac running macOS 27.3, the opening movie, character selection,
plaza, balloon map, Minigame Bay, free play, practice, gameplay and results have
been exercised with keyboard input. On Mega Wiggler's Tree Party, a solo player
and three CPUs completed turn one, including the shop, a minigame and its results,
and started turn two. The in-game settings panel opens with **1**.
The shared host handles profiles, saves and backups. See [test notes](CHANGELOG.md)
for the exact scope and remaining graphics warnings.

## Prepare once

Use a complete Git checkout with symlinks intact, macOS 26 or later, Apple silicon,
recent Xcode Command Line Tools, Git with `--no-lazy-fetch` and Python 3.14 with
`compression.zstd`. Start at the repository root in a single shell. Set LOCAL to a
new, writable directory outside the repository and the extraction. This dependency
preparation can use the network. It can be done ahead of time.

```sh
LOCAL="/absolute/path/to/private-jamboree"
mkdir -p "$LOCAL"
export MNG_DEPS_CACHE="$LOCAL/deps"
python3.14 -m venv "$LOCAL/venv"
PY="$LOCAL/venv/bin/python"
"$PY" -m pip install -r games/jamboree/requirements.txt
export OPUS_PREFIX="$(python3 tools/deps prefix opus)"
export VPX_PREFIX="$(python3 tools/deps prefix libvpx)"
FONTS="$(python3 tools/deps fonts)"
CROSS="$LOCAL/SPIRV-Cross"
git init -q "$CROSS"
git -C "$CROSS" fetch --depth=1 https://github.com/KhronosGroup/SPIRV-Cross.git \
    aa217aeb6c9f0ace7a0ab233b28807edf45eb165
```

A local Git repository containing that revision and its blobs also works. The build
reads the pinned tree directly. It ignores changes in the SPIRV-Cross working tree.
The project's open fonts are sufficient.

## Build offline

Set INPUT to your own merged, unmodified **2.3.0** extraction with real sibling
directories `ExeFS` and `RomFS`. The five required ExeFS files and the expected
digests are listed in [expected-2.3.0.json](assets/expected-2.3.0.json). A local
`icon.jpg` beside the directories is optional. Keep the extraction, generated files,
app, logs, caches and saves private.

```sh
INPUT="/absolute/path/to/merged-extraction"
APP="$LOCAL/Super Mario Party Jamboree.app"
"$PY" games/jamboree/scripts/build_jamboree.py \
    --input "$INPUT" --shared-fonts "$FONTS" --spirv-cross-source "$CROSS" \
    --work "$LOCAL/work" --output "$APP" --jobs 6
codesign --verify --deep --strict "$APP"
"$APP/Contents/MacOS/Jamboree" --check
open "$APP"
```

Use an empty work directory and a new app name for each build. Omit `--output`
to stop before packaging. The builder checks the original files, rewrites the
three startup modules and 139 registered NROs, verifies the products, compiles the
native host and prepares the shader seed locally. It then stages and signs the
app and checks the launcher. Inspect `work/logs/` and `work/build/build-report.json`
if it fails. A hash mismatch calls for checking the dump and tool versions.
Do not replace the expected hashes to get past a failure.

## Play and settings

- Press **Return** for +, **Q + E** for L + R, **J** for A, **K** for B and **U** for Y.
  Use **WASD** for the left stick and **T F G H** for the D-pad.
- Press **1** to open or close the common panel. It includes output resolution,
  controller type, user selection, FXAA or SMAA, CAS sharpening, texture filtering,
  upscaling and MetalFX Temporal edge smoothing where available. The game controls
  internal render resolution. Scaling the output changes the drawable size.
- The default data directory is `~/Library/Application Support/MacNativeGames/Jamboree`.
  For a separate folder, run the executable directly with an absolute path, e.g.
  `JAMBOREE_DATA_DIR="$LOCAL/data" "$APP/Contents/MacOS/Jamboree"`.
  Saves are in `profile/save/`, backups in `backups/`, runtime logs in `last-run.log`.
- The list contains 1,624 shader keys, 1,646 variants and 1,584 pipeline descriptors.
  Only keys and bind states are tracked. The first launch can pause while Metal
  compiles. New scenes may still introduce variants, pipeline states and texture
  uploads. Replaying the entire game is unnecessary for the listed scenes.
  A short white transition can also be part of the game's own fade.

## Tests without game files

```sh
"$PY" -m unittest discover -s games/jamboree/tests -v
```

The native tests require the macOS SDK. Two GPU probes need a Metal device.
See [provenance and licenses](third_party/COPIES.md).

## Optional board check after a private build

Three vertex passes compact visible objects into per-bucket buffers. Metal vertex
functions cannot use the subgroup operations emitted for these passes. The build
validates the shader keys and SPIR-V digests and uses one reservation per surviving
vertex. The shared translator still generates the bindings. The test below reads
the three local translations and draws synthetic records. It checks bucket counts,
record contents, duplicates, omissions and writes outside each allocated range.

```sh
SEED="$LOCAL/work/build/shader-seed"
xcrun clang -std=gnu11 -O2 -fobjc-arc -Igames/jamboree/third_party/d2r_gfx/gfx/nvn \
    games/jamboree/tests/compaction.m -framework Foundation -framework Metal \
    -o "$LOCAL/compaction-test"
"$LOCAL/compaction-test" "$SEED"/2b5485a2a7*_b.metal \
    "$SEED"/32815c0491*_b.metal "$SEED"/f442a85d50*_b.metal
```

For a gameplay check, select Mario Party, CPU opponents and the first board.
Disable motion minigames for keyboard play. Check arrival, roll the dice and
follow one round through the minigame, rewards and return to the board.

## 中文说明

这是《超级马力欧派对 空前盛会》Switch 原版 2.3.0 的独立 Mac 构建，
可以在 MNG Launcher 里打包：把自己的游戏本体（XCI 或 NSP）和 2.3.0 更新（NSP）拖进窗口就行。
下面是手动构建的步骤，需要 Apple 芯片、macOS 26 或更高版本、
命令行开发工具、Git、Python 3.14，以及自己已合并更新的原始游戏文件。

1. 在仓库根目录按上方 **Prepare once** 准备依赖。把 LOCAL 换成仓库和游戏文件夹以外的独立目录。
   这一步可以联网。项目提供的开源字体已通过测试。
2. 在同一终端运行 **Build offline**。INPUT 指向含 ExeFS 和 RomFS 两个真实子目录的文件夹。
   构建、翻译着色器、签名和检查均可断网执行。重新构建请使用空工作目录和新的应用名。
   游戏文件、工作目录、缓存、日志、存档和生成的应用均只供个人本地使用。
3. 按回车键进入，Q 与 E 同按对应 L 与 R，J 确认、K 返回、U 打开地图，WASD 移动。
   数字键 **1** 开关设置，可调输出分辨率、控制器类型、抗锯齿、锐化、纹理过滤、放大方式和
   MetalFX 边缘平滑。内部渲染分辨率由游戏决定。
4. 无需先通关一次。构建时准备清单内的 1,646 个着色器变体，启动时预热 1,584 条管线。首次进入其他场景仍可能
   短暂停顿。可在数据目录的 last-run.log 里查看长帧、新建管线和贴图上传耗时。
5. 已完成首张棋盘的第一回合并进入第二回合。键盘游玩可选 CPU 对手，在玩法设置中关闭体感小游戏。
   构建后可按上方 **Optional board check** 检查顶点写入。详见 [实测记录](CHANGELOG.md)。
