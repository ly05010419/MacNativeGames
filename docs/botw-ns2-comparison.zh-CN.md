# 旷野之息：Nintendo Switch 2 Edition 与 Switch 1（1.6.0 / 1.9.0）能力对比

[← 返回 README](../README.md#中文说明) · [English](botw-ns2-comparison.md) · [NS2 移植记录](ns2-port.md) · [1.9.0 移植记录](botw-v1.9.0-port.md)

本页对比当前 `main` 分支上 **《塞尔达传说：旷野之息 – Nintendo Switch 2 Edition》**（`bw2`、`GAME_BOTW2`，程序 ID `04007EF00011E001`）与 **Switch 1 版**（`1.6.0` / `1.9.0`，`GAME_BOTW`）的功能现状。底层实现细节见 [docs/ns2-port.md](ns2-port.md#breath-of-the-wild-nintendo-switch-2-edition-bw2-2026-12-16)。

> **图例：** 🏆 NS2 领先 NS1 · ✅ 已支持 / 持平 · ⚠️ 部分 / 仍在积累 · ❌ `main` 尚未合入

---

## 总览

- **Mac 端核心体验已基本追平 Switch 1 `1.9.0`**：分辨率预设、画面比例（含自动比例）、HDR / EDR（RenoDX）、抗锯齿/锐化/LUT/SSAO/FOV/阴影等效果页、4K/5K 中日韩高清字体与 UI 捕获缩放、高清锐利 UI 材质包、手柄按键图标、鼠标直控视角、体感倾斜模式、DualSense 自适应扳机、RomFS 与代码模组、角色替换页、MNG Launcher 全部标签页及高帧率稳定性补丁均已合入 `main`。
- **Switch 2 Edition 的原生与增强优势**：默认原生 2560×1440 / 60 fps 底子、原版代码自带 ≥6 物理子步、macOS ProMotion 屏幕默认启用 `own_clock` + `present_repeat` 均匀节拍、异步分段写回（async staged write-back）、内置 12 项 Mac 安全金手指，以及符文瞄准防崩溃补丁额外覆盖 `+0x408`/`+0x410` 缓存写点。
- **Switch 1 版在 `main` 上仍领先的部分**：长期实机通关验证深度、预收录 `shader_list.tsv` 管线数量（31,920 行 vs 23,257 行）、MetalFX 移动物体运动矢量、zeldaVR / Labo 立体渲染、外网社区金手指一键下载，以及 iPhone / iPad 原生构建。

---

## 分项详细对比

### 1. 基础运行、存档、DLC 与稳定性

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 构建输入与原生规格 | ✅ XCI / NSP（1.6.0 或 1.9.0，1080p / 30 fps 基准） | ✅ `.nup`（1.9.0，**原生 2560×1440 / 60 fps 基准** + `aocup:` 升级包） | 🏆 NS2 领先 | NS2 在 1.9.0 基础 RomFS 上叠加挂载 `aocup:`（AOC3） |
| 存档兼容 | ✅ Switch 1 原生存档 | ✅ 与 Switch 1 存档完全互通 | ✅ 持平 | 存档归属 ID 相同，可直接互读 |
| 扩充票 DLC（`aoc:`） | ✅ Mac 与 iOS | ✅ Mac（`aoc_romfs.c`） | ⚠️ 仅 Mac | 从 `.nup` 的追加内容打包加载 |
| 多语言（含巴西葡语 `pt-BR`） | ✅ `1.9.0` 支持 `pt-BR` | ✅ 已支持 | ✅ 持平 | 与 `1.9.0` 语言表一致 |
| 高帧率真实时间步与计时补丁 | ✅ 基于 30 fps 基准打补丁 | ✅ 基于 60 fps 基准打补丁（同款全套） | ✅ 持平 | `bw2_patches.h` + `ns2_edition_patches.h` |
| 物理子步与 Havok 休眠节拍 | ✅ 补丁固定 6 子步 + `TOTK_PHYS_TICK` | ✅ 原版自适应 ≥6 子步 + `TOTK_PHYS_TICK` | 🏆 NS2 领先 | `bw2` 跳过原版代码已按帧率缩放的 class 2 |
| 预渲染过场动画锁 30 fps | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 避免高刷新率下过场倍速或音画不同步 |
| 手动存档缩略图 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 修复第 2 次及以上手动存档黑屏缩略图 |
| 符文瞄准销毁物体防崩溃（`botw_picked.h`） | ✅ 保护主记录写点（`1.9.0`） | ✅ 保护主记录 + `+0x408` / `+0x410` 缓存写点 | 🏆 NS2 领先 | 防止 GPU 异步读回时访问已析构的 Actor |
| 通关验证成熟度 | ✅ 经过大量长期游玩 | ⚠️ 早期（开场与 Switch 1 存档已验证） | ⚠️ NS1 更成熟 | 尚未完整通关，持续实机验证中 |

### 2. 分辨率、画面比例、超分与后处理

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 分辨率预设 | ✅ 720p、1080p、2K、4K、4K→5K、原生 5K | ✅ 720p、1080p、**2K（默认）**、4K、4K→5K、原生 5K | 🏆 默认更高 | 均支持搭配 MetalFX 放大（`ns2_edition_output.h`） |
| 画面比例 | ✅ 16:9、16:10、21:9、32:9、自动（Auto） | ✅ 16:9、16:10、21:9、32:9、自动（Auto） | ✅ 持平 | 含背包界面的林克独立镜头比例修正（`bw2_patch_pouch`） |
| MetalFX 放大与补帧（插帧） | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 已映射 `TAA_COMPOSE` 与相关着色器键 |
| MetalFX 神兽室内与移动物体运动矢量 | ✅ 已支持（`1.9.0`） | ❌ `main` 尚未合入 | ❌ NS1 领先 | 静态场景运动矢量可用；动态物体抗鬼影待合入 |
| 抗锯齿与锐化 | ✅ 关、FXAA、SMAA（4 档）、RCAS 锐化（0–100%） | ✅ 相同 | ✅ 持平 | 位于效果页（`botw_effects.h`） |
| 3D LUT 调色滤镜（`color-filter.cube`） | ✅ 已支持（`1.9.0`） | ✅ 已支持 | ✅ 持平 | 位于效果页第一行 |
| 环境光遮蔽与效果开关 | ✅ 8 采样可调 SSAO（关 / 1.5× / 2× / 3×）、草地与阴影开关 | ✅ 相同 | ✅ 持平 | 与 `1.9.0` 一致 |
| 视野（FOV）、阴影与各向异性过滤 | ✅ 实时 1.0×–1.5× FOV、2048 阴影、2×–16× AF | ✅ 相同 | ✅ 持平 | FOV 立即生效，阴影分辨率下次启动生效 |
| 4K/5K 中日韩字体高清光栅化与 UI 捕获缩放 | ✅ 已支持（`1.9.0`） | ✅ 已支持 | ✅ 持平 | 解决高分辨率下文字发虚与菜单捕获偏小 |
| 高清锐利 UI 材质包 | ✅ 已支持（`games/botw/assets/ui_pack_keys.tsv`） | ✅ 已支持（`games/botw2/assets/ui_pack_keys.tsv`） | ✅ 持平 | 安装后替换低分辨率 UI 贴图 |

### 3. HDR 与显示节拍

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| Mac 场景参考 HDR / EDR（RenoDX） | ✅ 已支持（`1.9.0`） | ✅ 已支持 | ✅ 持平 | 效果页提供关 / 自动 / 开及 HDR 游戏亮度调节 |
| ProMotion `own_clock` + `present_repeat`（macOS） | ❌ 默认关（支持环境变量开启） | ✅ macOS ProMotion 屏幕**默认开启** | 🏆 NS2 领先 | 改善 120 Hz ProMotion 屏幕下 60 帧节拍均匀性 |

### 4. 着色器翻译、管线缓存与底层性能

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 着色器翻译器与过场神经超分 | ✅ 共用 Maxwell 翻译器 | ✅ 独立 Ampere 翻译器（`games/botw2/prebuilt`，21,203 个着色器） | ✅ 持平 | 已含预渲染过场超分所需的 LDSM 屏障与寄存器常驻 `HMMA.16816` 修复 |
| Metal 4 管线归档（`PSO4_BUILT`）与变体预编译 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 打包期预编译补丁着色器变体 |
| 写回与 GPU 同步优化 | ✅ late-slots 与 sync-lag | ✅ late-slots、sync-lag、分片拷贝索引与**异步分段写回落地** | 🏆 NS2 领先 | 降低写回重放停顿；`OOT_QO_ASYNC` 默认关闭可手动开启 |
| 切场景保持、dirty split 与省内存模式 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 与 `1.9.0` 运行时默认策略一致 |
| 预收录管线清单（`shader_list.tsv`） | ✅ 31,920 行 | ⚠️ 23,257 行 | ⚠️ NS1 更多 | 支持通过 `shader_update.py` 与玩家上报持续增补 |

### 5. 输入操控、模组、金手指与工具链

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 键鼠、手柄与 DSU 体感 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 含 Switch Pro 0x30 HID 兜底与旷野按键标签 |
| Mac 鼠标直控视角与手柄倾斜模式 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 无手柄时自动进入鼠标视角；支持摇杆模拟体感神庙 |
| DualSense R2 拉弓自适应扳机 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 拉弓力度联动扳机阻力 |
| 手柄按键图标模组（PlayStation / Xbox） | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 可通过 Launcher 控制页或脚本启用 |
| 代码与 RomFS 模组（`--mod`、PCHTXT、角色替换页） | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 支持 `aocup:` 叠加层、`bw2_runtime_sites.txt` 冲突保护与 GameBanana 6386 角色替换页 |
| Mac 安全内置金手指 | ✅ 内置 4 项（`1.9.0`） | ✅ **内置 12 项** | 🏆 NS2 领先 | 耐久、无敌、无限耐力、无限箭矢、大师剑充能、四英杰技能、物品不减、卢比不减、一击必杀、移速、月跳、冻结时间 |
| 金手指一键在线下载 | ✅ 已支持（`banwe1/Switch1-cheats`） | ⚠️ 暂无对应 NS2 Build ID 外网合集 | ⚠️ NS1 领先 | 常用项已由 12 项内置金手指覆盖 |
| MNG Launcher 标签页与诊断工具 | ✅ 全部 5 页 + `shader_update.py` + `ashot` | ✅ 全部 5 页 + `shader_update.py` + `ashot` | ✅ 持平 | 打包、设置、模组、控制、存储、存档全流程对齐 |

### 6. VR 与多平台支持

| 功能项 | Switch 1（1.6.0 / 1.9.0） | Switch 2 Edition（`bw2`） | 对比 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| zeldaVR / Labo 立体渲染（Quest） | ✅ 已支持（1.6.0 第一/第三人称；1.9.0 第三人称） | ❌ `main` 尚未合入 | ❌ NS1 领先 | 当前 `main` 仅 Switch 1 支持 |
| iPhone / iPad（iOS / iPadOS） | ✅ 已支持（1.6.0 / 1.9.0） | ❌ `main` 尚未合入 | ❌ NS1 领先 | 当前 `main` 仅支持 Mac |
