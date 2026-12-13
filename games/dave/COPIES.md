# 复制来源与许可

下列游戏专用副本的初始基线取自 MacNativeGames 提交
`9fe3fdc1d08ce5e1a64d120f257d79cc2dc7c0ca`；后续 Dave 改动保留在本目录，
构建与运行不读取其他游戏的目录，通用基础文件复用仓库 `shared/`。
仓库本身的 MIT 许可见 [`../../LICENSE`](../../LICENSE)。

贡献整理以 `c40fd467` 为上游基线：

- 原样一致的 C / Objective-C / 汇编 / 头文件改为共享链接；`bsd_host.c`、`settings_host.c`、
  `totk_shader_rt.h` 从相同字节的 Ori / LM3 文件移至 `shared/`，四处旧路径也改为链接。
- `runtime/mng_active.h`、`movie_pace.h`，图形层的 `fps_overlay.c/.h`、`totk_sysload.c/.h`、
  `hud_panel.inc`、`nvn_pso_skey.h` 复用该基线的公共实现。
- `runtime/threads.c` 的让出调度锁修正、视频 seek/loop 计时、管线键归一化、RomFS 末尾斜杠查询，
  以及仅启动原生着色器服务的代码，沿用该基线的实现。
- `nsoimg.py` / `relr.py` 通过模块导入公共实现；重写凭据额外绑定共享 RELR 源码哈希。
  纹理头生成器改为调用公共函数并明确传入 DAVE 目录。

| 本目录内容 | 原始目录 | 许可及说明 |
|---|---|---|
| `scripts/extract_exefs.py`、`extract_romfs.py`、`extract_shared_fonts.py`、`extract_app_icon.py`、`prepare_modules.py`、`prepare_runtime.py`、`prepare_romfs_backend.py`、`prepare_shared_fonts.py` | `games/ori/scripts` | 仓库 MIT；已调整 Dave 标题 ID、版本绑定、隔离导入及完整性检查 |
| `runtime/` 的基线（下行例外） | `games/ori/runtime` | 仓库 MIT；上游音频来源的 MIT 文本保留在 `third_party/licenses/Ryujinx-Audio.txt` |
| `runtime/movie_host.c`、`movie_host.h` | `games/mvdk/runtime` | 仓库 MIT；复用 AudioToolbox AAC、VideoToolbox H.264 及 libvpx 解码路径；Dave 增加错误输出保护和 Vorbis 解码 |
| `third_party/d2r/` 的基线 | `games/ori/third_party/d2r` | MIT，保留 `third_party/d2r/LICENSE`；Dave 增加 FCSEL 调用窗口、隔离模式和逐模块来源凭据 |
| `third_party/d2r_gfx/` 的基线 | `games/ori/third_party/d2r_gfx` | 保留该目录的 `LICENSE`、`LICENSE.deko3d` 和 `third_party/bcdec/LICENSE`；Dave 修正按阶段绑定程序的状态维护 |
| `prebuilt/macos-arm64/totk_xlate` 及 SHA-256 | `games/ori/prebuilt/macos-arm64` | 原样复制的 NativeAOT 着色器工具，不含游戏着色器；说明见同目录 README 和 `tools/totk_xlate/LICENSE` |
| `tools/totk_xlate/` 基线及补丁 | `games/ori/tools/totk_xlate` | 保留其 MIT 许可；重建脚本已改为只使用本目录 `tooling/ryujinx`，输出候选到 `build/`，不会覆盖其他游戏工具 |
| `tools/hactool.patch` | `games/ori/tools/hactool.patch` | 仓库 MIT；本体提取使用 Python，不要求此可选工具 |
| `Makefile` 的基线 | `games/ori/Makefile` | 仓库 MIT；绑定 Dave、依赖校验、测试和 App 打包入口 |

以下为本次 Dave 适配新增的实现：`runtime/dave_ro.c`、`runtime/dave_hid.c`、
`nvn_program_bindings.h`、`scripts/plt.py`、`package_app.py`、`smoke_boot.py`、
`third_party/d2r/provenance.py` 及对应回归测试。

## 工具与链接依赖

- Python：`cryptography`、`lz4`、`capstone`、`unicorn`，版本固定在 `requirements.txt`。
  Unicorn 仅用于独立指令等价测试，**不是游戏运行时，也不进入 App**。
- SPIRV-Cross：构建时下载到本目录 `tooling/spirv-cross`，固定提交
  `aa217aeb6c9f0ace7a0ab233b28807edf45eb165`，采用其 Apache-2.0 许可。
- 可选 hactool：固定提交 `1d64a83450e025622f3468c28fc4164dad2c5ef6`，不参与当前本体构建。
- Opus、libvpx、libogg、libvorbis：由仓库 `tools/deps/pins.py` 固定版本并构建，静态链接到 App；
  遵循其上游 BSD 类许可，不是只在构建时使用的工具。也可显式指定本地静态库前缀。
- AudioToolbox、VideoToolbox、Metal 等由 macOS 提供，不随仓库或 App 复制系统框架。

若需要重建预编译翻译器，应将与上述提交中 `vendor/ryujinx` 一致的源码**事先独立准备**到
`games/dave/tooling/ryujinx`，再使用本目录可选重建脚本；默认构建不需要 .NET。
可选翻译器重建脚本在本次没有执行，不能宣称新重建二进制与现有 prebuilt 等同。

## 禁止纳入 PR 的内容

原始/重写的游戏代码、RomFS、字体、音视频、生成的 Metal 着色器和缓存、游戏图标、存档、
密钥、固件和 `.app` 全部保留在忽略目录或仓库之外。版本、模块哈希与构建 ID 只作为验证元数据保存。
不要把本地构建出的 App 上传到 PR 或 Releases。
