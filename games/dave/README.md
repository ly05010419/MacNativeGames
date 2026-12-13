# 潜水员戴夫：Apple silicon 原生移植（实验性）

将玩家自己的 **DAVE THE DIVER Switch 本体 v1.0.0.209** 离线改写后，在 Apple silicon 上
直接执行 ARM64 代码；Horizon 服务由本地宿主应答，NVN 图形转换为 Metal。
**不是 CPU 模拟器，没有在运行游戏时使用 Unicorn、JIT 或动态二进制翻译。**

本目录不包含游戏、字体、着色器内容、存档或密钥。构建出的 App 含玩家自己的游戏资源，
仅供个人使用，**不要上传至 PR、Releases 或其他分发位置**。

## 当前状态

历史实机验证环境：Apple M3、16 GB 内存、macOS **27.2.1**、Command Line Tools SDK **27.2**。
贡献分支的构建目标与上游统一为最低 macOS **26.0**；更早系统、其他 Mac、iOS 尚未验证，
这不代表已在 macOS 26 上实测。

| 项目 | 已有证据与范围 |
|---|---|
| 本体与更新识别 | 已读取控制数据：本体 `v1.0.0.209`，更新 `v1.0.5.1111`；两者 ExeFS/NSO 已提取并校验 |
| 当前运行版本 | **只运行本体 v1.0.0.209**，不是把本体伪报成更新版 |
| ARM64 | `main/subsdk0/sdk` 均完成离线重写；原生跨模块计时器探针通过：4 线程、4,000 次调用 |
| 游戏启动 | 三个模块初始化完成，进入 `nnMain`，创建 Metal 交换链与音频输出 |
| 游戏画面 | 已实际查看加载画面、标题菜单和序章场景截图；用户确认开场对话、控制已正常 |
| 音频路径 | AudioToolbox AAC 配置与原生 AudioOut 已运行；所有音效、同步与长时间表现仍需人工测试 |
| 独立 App | 已打包、严格校验 ad-hoc 签名，并通过实际启动观察；首帧后运行超过 17 分钟未见崩溃 |
| 存档基础 | 原生存档探针通过 18 项检查，包含挂载状态、写入、提交与卸载；完整游戏存读档仍需系统测试 |
| 自动回归 | `make test`：Python 回归、50 项 HID ABI 检查、NVN 分阶段绑定检查 |
| 画面与输入设置 | `1` 或 `⌘,` 打开设置；原生 1080p / 1440p / 4K、窗口模式、30 / 60 / 120 FPS 或不限帧、手柄类型与输入选项 |
| 过场与计时 | 宿主解码 VP8/VP9 与 Vorbis；修正系统时钟上下文及寿司店移动步长 |
| 可选存档同步 | App 菜单选择同步文件夹（如 iCloud Drive），本机保留存档与冲突备份；未选择文件夹时不启用 |
| 尚未完成 | 全流程、所有场景及画面一致性、更新版、DLC、联网、跨机器验证 |

**这里的“已运行”不等于全游戏兼容。** 用户正在做系统性人工测试；不承诺无崩溃或完整通关。
建议按 [人工系统测试清单](TESTING.md) 记录结果。
图标、截图和详细运行日志留在本地忽略目录，不放入仓库。

### 已修正的问题与仍需覆盖的场景

- 早期寿司店客人与订单异常对应的 `nn::time` 时钟上下文已修正；店内移动改用固定时间步长，避免高帧率下变慢。完整营业流程仍按人工清单验证。
- 已检查的菜谱和设置界面，其中文、图标、数值及按键提示可完整显示；这不代表全部 UI 都正确。
- 用户报告水下动作提示可能不完整，尚待具体场景/截图复现。

## 从自己的文件构建

需要 Apple silicon Mac、对应 macOS SDK、Python 3.9+（本目录测试也覆盖 3.14）、Git 和 C/C++ 编译工具。
常规构建不要求 .NET 或完整 Xcode；译码工具的预编译副本会核对 SHA-256。
音频/视频静态库由仓库的 `tools/deps` 下载并按固定版本构建，首次构建需要联网；
已有依赖可通过 `OPUS_PREFIX`、`VPX_PREFIX`、`OGG_PREFIX`、`VORBIS_PREFIX` 覆盖。

在仓库的 `games/dave` 目录执行：

```sh
python3 -I -m venv .venv
.venv/bin/python -I -m pip install -r requirements.txt

# 替换为你自己导出的文件路径，不把密钥内容写在命令中。
GAME="/path/to/Dave the Diver.nsp"
KEYS="/path/to/prod.keys"
FIRMWARE="/path/to/unpacked-firmware"
PY="$PWD/.venv/bin/python"

"$PY" -I scripts/extract_exefs.py "$GAME" --keys "$KEYS" --output extracted/base/exefs
"$PY" -I scripts/extract_app_icon.py "$GAME" --keys "$KEYS" \
  --output extracted/base/AppIcon.icns --info extracted/base/game.json
"$PY" -I scripts/extract_romfs.py --keys "$KEYS" \
  --manifest extracted/base/extraction-manifest.json --output extracted/base/romfs
"$PY" -I scripts/extract_shared_fonts.py --keys "$KEYS" --firmware "$FIRMWARE" \
  --output extracted/firmware/shared-fonts --inventory extracted/firmware/inventory.json

make rewrite
make -j4 runtime
make test
make app
```

- 提取器要求**新的输出目录及父级凭据路径**，不会覆盖先前提取记录。已经完成的提取步骤无需重跑。
- `make rewrite` 先校验本体 ExeFS 哈希，再从原始 NSO 重新生成；不会在旧重写二进制上叠加补丁。
- 每个模块记录输入、工具及辅助脚本、依赖版本、规则选项和全部重写产物哈希。
  输入或工具变化后，旧产物不能直接复用，必须重新执行 `make rewrite`。
- 运行时模块表、RomFS 和系统字体都绑定具体校验值；不支持的版本会停止，而不是猜测地址。
- App 默认生成到 `~/Applications/DAVE THE DIVER.app`。已有 App 不自动覆盖，可选择新路径：
  `make app APP="$HOME/Applications/DAVE THE DIVER PR-test.app"`。
- 已编译好的运行时也可单独打包：`"$PY" -I scripts/package_app.py --out "/new/path/DAVE THE DIVER.app"`。
  打包器拒绝过期构建、非系统动态库、缺失/不符的资源和已有输出，优先使用 APFS clone。
- 不在 Downloads、固件目录或解出的 ExeFS 内执行 Python；使用 `-I`，脚本与游戏数据分开存放。

## 画面、帧率与输入

按 `1` 或 `⌘,` 打开设置，`Esc` 关闭。默认原生 **2560×1440、60 FPS**；
原生分辨率可选 1920×1080、2560×1440 或 3840×2160。分辨率补丁在启动时应用，修改后需重启游戏；
切换窗口尺寸本身不改变内部渲染分辨率。也可通过 `DAVE_NATIVE_RES=3840x2160` 指定启动分辨率，
`DAVE_NATIVE_2K=1` 是 2560×1440 的兼容别名；显式环境变量优先于保存的设置。

帧率选项为 30 / 60 / 120 / 不限，默认开启垂直同步。120 FPS 是上限选项，实际帧率取决于
场景、芯片、显示器和分辨率，不承诺原生 4K 恒定 120 FPS。寿司店移动步长修正默认启用，
可用 `DAVE_SUSHIBAR_SPEED_FIX=0` 临时关闭以作对照。

输入页可选自动、Xbox、PlayStation 或 Switch 手柄类型，并提供后台输入、震动和体感选项。
自动/Xbox 模式按手柄实体 A/B/X/Y 标签映射面键；请结合游戏提示检查自己的型号。

## App 的存档与日志

App 自带运行时、重写模块、资源、系统字体和本次测试收集的着色器种子，不再依赖仓库或 Downloads。
首次启动把种子导入自己的可写缓存；未覆盖的着色器仍在遇到时转换。

- 长期存档/设置：`~/Library/Application Support/MacNativeGames/Dave/profile`
- 着色器缓存：`~/Library/Application Support/MacNativeGames/Dave/shader-cache`
- 日志：`~/Library/Logs/MacNativeGames/Dave/dave-<时间>-<PID>.log`

旧开发测试存档仍在 `build/runs/boot-*/profile`，**不会被自动覆盖或导入**。
同一个长期存档一次只运行一个 App。关闭窗口时会等待正在进行的保存。
App 使用本机 ad-hoc 签名，没有 Developer ID 公证；不要为此关闭 SIP、Gatekeeper 或系统安全检查。

App 菜单的“存档同步”可选择 iCloud Drive 或其他同步文件夹，下一次启动生效；
副本位于所选目录的 `DAVE THE DIVER` 子目录，本机存档仍在上述 `profile` 中。
同步会保留备份并检查冲突，仍应避免两台设备同时游玩同一进度。
新 Mac 或丢失本地 profile 后，若同步文件夹只有一个存档身份，会自动采用它；本机 `account.uid`
与存档目录不变，身份映射写入本机同步状态。首次采用其他身份前会备份本地进度，再读取远端进度，
不会因为本地文件时间较新就覆盖要恢复的存档。之后上传仍使用同一个远端身份。

若文件夹里已有多个身份且本机没有映射，同步会暂停并保留进度；可从同步目录的 `Users` 子目录中
选取对应的 32 位十六进制目录名，通过 `DAVE_CLOUD_USER` 指定后启动，例如：

```sh
DAVE_CLOUD_USER="<Users 子目录中的身份 ID>" \
"$HOME/Applications/DAVE THE DIVER.app/Contents/MacOS/Dave"
```

选择成功后会保存映射，以后无需继续设置此变量。不要把别人的身份当作自己的存档；
远端目录不完整或暂时不可见时会保留本地进度，等待后续启动，不会自动改用另一个身份。
`TOTK_CLOUD_SAVE_FOLDER` 可指定同步父目录，`TOTK_CLOUD_SAVE_DIR` 可指定游戏同步目录；
开发或隔离测试请设置 **`TOTK_CLOUD_SAVE_DIR=0`**，避免继承个人的同步配置。
这些 `TOTK_*` 名称沿用宿主服务接口，不代表本游戏依赖另一款游戏的目录。

独立 App 默认不发送使用统计；可用 `DAVE_USAGE_STATS=1` 启用上游的匿名活跃统计，
仍受 MNG Launcher 全局使用统计开关控制。测试局不发送；数据限于随机安装标识、游戏标识、平台与 App 版本。

## 开发验证

```sh
make test
build/dave-native rewritten/base probe
build/dave-native rewritten/base probe-fs
build/dave-native rewritten/base probe-save
.venv/bin/python -I scripts/smoke_boot.py --seconds 120
```

`smoke_boot.py` 使用独立存档并记录日志、输入通道和截图；观察期结束会关闭该测试进程。
如果检测到用户真实操作，则交还用户、不再定时关闭。其退出码 124 表示观察期结束，
**不是游戏通过全流程测试**；仍须查看截图。它不是给玩家日常使用的启动器。

重写检查需要另行准备 LLVM，可使用 `third_party/d2r/structck.py`，将 `LLVM_BIN` 指向其 `bin` 目录
（需含 `llvm-objcopy` 和 `llvm-objdump`）。历史验证中 SDK 与多媒体模块分别通过 14,184 和 10,541 处结构检查。
主模块使用前置补丁区，通用整模块结构/等价检查尚不支持这一布局，本目录不再携带旧 `equiv.py`；
新增 FCSEL 调用窗口已单独使用 Unicorn 比较完整寄存器、浮点状态、标志及返回地址，
但**不能把这项测试称为主模块完整等价证明**。Unicorn 只属于开发验证，不进入 App。

合成回归不需要游戏文件；在仓库根目录执行 `make check` 也会运行本目录的 Python 与 C 测试。
原生探针、重写产物校验和游戏画面验证需要玩家自己的提取数据，不能用合成测试替代。

## 本次实际适配

- `call_window.py`：支持 `FCSEL` 紧邻 `BLR x18` 的调用窗口，保留原始返回 PC、条件标志和 SIMD 状态。
- `scripts/plt.py`：按完整指令形状和 GOT 槽定位 PLT，不假设 PLT 位于代码段最后 64 KiB。
- `runtime/dave_ro.c`：已静态装载的本体不运行 Switch rtld 初始化；真正的动态 NRO 操作仍明确失败。
  本体 RomFS 哈希和“不含 NRO/NRR”条件在构建时核对。
- `runtime/fs_host.c`：真实挂载状态查询，补足 RomFS 卸载语义；测试使用独立新目录。
- `runtime/dave_hid.c`：按正确 ABI 提供 1–16 触点的空状态和未连接调试手柄；正常手柄走 GameController。
- `runtime/time_host.c`：修正 `nn::time` 时钟上下文，让寿司店顾客调度使用有效时间。
- `runtime/game_patches.c`：按本体指令校验原生分辨率与寿司店移动步长补丁，不匹配版本时停止。
- `runtime/display_settings.h`：DAVE 专用画面/输入面板，默认 60 FPS，设置独立保存。
- `runtime/movie_host.c`：宿主解码 VP8/VP9、H.264、AAC 与 Vorbis，修复过场崩溃；解码失败不提交旧缓冲内容。
- `runtime/cloud_save.m`、`frontend.m`：用户选择文件夹后启用存档同步，包含备份与冲突处理。
- `runtime/threads.c`：采用上游的让出优化，没有线程等核心时避免获取全局调度锁；`TOTK_YIELD_LOCK=1` 可对照旧行为。
- `nvn_program_bindings.h`：绑定/解绑只影响阶段掩码指定的槽，图形与计算状态分离，回放和预测共用规则。
- 基础代码复用上游 `shared/`：字节一致的宿主/图形辅助文件改为链接，Python NSO/RELR 通过模块导入；
  统一 HUD、视频 seek/loop 计时、管线键归一化及 RomFS 末尾斜杠查询沿用上游规则。
- `scripts/package_app.py`：白名单打包、来源/资源校验、独立用户数据路径、本机签名与打包回归。

## 更新版与 DLC

更新 `v1.0.5.1111` 的主代码段为 181,450,300 字节，超出现有单区跳转重写器的范围；
需要经过验证的多补丁区策略，不能删除范围断言来强行继续。本体的主代码段是 84,254,224 字节。
更新版只有提取/分析记录，未构建或运行。两个 DLC 仅做过容器/票据检查，未导入或验证。

## PR 范围与文件卫生

游戏实现位于本目录，基础组件复用仓库 `shared/`；根 README、测试入口和翻译器登记增加本移植所需的条目。
为满足上游不再新增代码副本的约定，Ori 的 `bsd_host.c`、`settings_host.c`，以及 Ori / LM3 的
`totk_shader_rt.h` 同时改为指向字节一致的共享文件，其内容与行为不变；纹理头生成器增加目录参数。
未加入 MNG Launcher。`.gitignore` 排除原始和生成的游戏数据、
字体、缓存、日志、存档、虚拟环境、工具下载和 App。`assets/expected-*.json` 只含版本、哈希及 build ID。
复制来源和许可证说明见 [COPIES.md](COPIES.md)。

提交前运行 `make test`，检查 `git status --short --untracked-files=all`，不要 `git add -f` 忽略的内容。
PR 中分清自动探针、实际画面与用户人工反馈；本次未做 iOS 构建，也未验证其他游戏。
