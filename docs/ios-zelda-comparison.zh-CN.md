# iOS / iPadOS（王国之泪 & 旷野之息，NS1 & NS2）：能力现状与 macOS 对比

[← 返回 README](../README.md#中文说明) · [English](ios-zelda-comparison.md) · [iPhone 与 iPad 安装说明](install.zh-CN.md#iphone-和-ipad) · [NS2 移植记录](ns2-port.md)

本文对比 `main` 分支上 **iOS / iPadOS** 与 **macOS** 在《王国之泪》（`1.4.3` 与 Switch 2 Edition `tk2`）及《旷野之息》（`1.6.0` / `1.9.0` 与 Switch 2 Edition `bw2`）上的逐项能力差异，并将所有未实现项按**平台可行性**分类（非越狱系统硬限制、平台受限子集、100% 可实现待办）。

> **图例：** 🏆 iOS 独占 / 领先 · ✅ `main` 已支持（与 Mac 持平） · ⚠️ 部分支持 / 受限 · 🟠 100% 可实现待办（无系统阻塞） · 🚫 平台硬限制（非越狱 iOS 理论不可行） · ❌ 尚未合入 `main` · ➖ 不适用

---

## 概览

- **`main` 当前已支持**：Switch 1 版《王国之泪（`1.0.0`–`1.4.3`）》与《旷野之息（`1.6.0` / `1.9.0`）》均可在 iPhone / iPad 上构建并运行（需 iOS / iPadOS 26、iPhone 14 及以上），具备构建期静态代码导出（`TOTK_EXPORT_IOS` 写入已签名 `__TOTKX`）、`Documents/GameData` 外部拆分主 RomFS、共享 Maxwell 设备端着色器翻译器（`games/totk/prebuilt/ios-arm64`）、MetalFX 场景/屏幕超分、屏幕触控、机身陀螺仪与 Taptic 震动、外接手柄/键盘、锁屏/切后台 GPU 看门狗暂停恢复，以及旷野之息 `1.9.0` 的 RX 安全内置金手指（`botw190_ios_cheats.h`）。
- **Switch 2 Edition（`tk2` / `bw2`）在 `main` 的现状**：两者的 iOS/iPadOS 打包、分游戏 Ampere `ios-arm64` 设备端翻译器与 NS2 iOS 运行时补丁尚未合入 `main`（共享 `nvn_mtl.m` 的 `!TARGET_OS_OSX` 链接修复已合入）。
- **平台硬边界 vs 工程待办**：iOS 与 macOS 的全部差异可清晰划分为两类——受系统/硬件硬限制**理论不可行**的项（W^X 与内核代码签名、无 `IOHIDManager`、Jetsam 内存上限、沙盒禁 `fork`/`exec`），以及无平台阻塞、**100% 可实现**的工程待办（HDR/EDR、效果与清晰度 UI、MetalFX 补帧、RX 安全内置金手指跳板、ProMotion 均匀节拍、DualSense R2 自适应扳机、纯数据 RomFS Mod）。

---

## macOS vs iOS / iPadOS 逐项对比（王国之泪 & 旷野之息，NS1 & NS2）

### 1. 基础运行、打包、存档与 DLC

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| Switch 1 原生运行（TotK `1.4.3`、BotW `1.6.0`/`1.9.0`） | ✅ 完整支持 | ✅ 完整支持（iOS/iPadOS 26，iPhone 14+） | ✅ 持平 | 通过构建期静态导出（`TOTK_EXPORT_IOS` → 已签名 `__TOTKX`）运行 |
| Switch 2 Edition 原生运行（`tk2` 与 `bw2`） | ✅ 完整支持 | ❌ 尚未合入 `main` | 🟠 100% 可实现 | 需补齐分游戏 Ampere `ios-arm64` 翻译器、打包脚本与 NS2 iOS 运行时补丁 |
| 外部拆分主 RomFS（`Documents/GameData`） | ➖ 本地 `.app` | ✅ NS1 已支持 | 🏆 移动端专属 | 将数 GB 主镜像外置出 `.app`，启动界面实时展示导入进度 |
| 旷野之息季票 DLC（`aoc:`） | ✅ NS1 & NS2 | ✅ NS1（随包）；❌ NS2 | 🟠 100% 可实现（NS2） | NS1 随 `.app` 打包；NS2 受安装包体积限制需外部拆分 AOC |
| 存档同步（`文件` App / iCloud 目录选择） | ➖ 本地文件系统 | ✅ 已支持（`cloud_save.m`） | 🏆 移动端专属 | 通过 `SHELL_SAVE_SYNC=1` 启用 |
| 高帧率时间步与物理补丁 | ✅ NS1 & NS2 | ✅ NS1 已支持；❌ NS2 | 🟠 100% 可实现（NS2） | 接入 NS2 iOS 构建后直接复用共享运行时补丁 |
| 设备端直接构建 `.nup`/XCI/NSP 与自签名 | ✅ 一键本机打包 | ❌ 须经 Mac `build_ipa.py` 构建签名 | 🚫 平台硬限制 | 沙盒禁止设备端编译加载未签名 Mach-O；免费账号另受 7 天重签限制 |

### 2. 分辨率、比例、超分与画面效果

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 原生画布上限 | ✅ 最高 4K / 5K | ✅ NS1 掌机 720p / 底座 1080p | ⚠️ Jetsam 内存上限 | NS2 接入 iOS 后保持原生 1152p（`tk2`）/ 1440p（`bw2`）画布堆 |
| 4K / 5K GPU 与交换链堆扩容 | ✅ 已支持 | ❌ iOS 跳过扩容 | 🚫 硬件内存硬限制 | 会突破 Jetsam 强杀上限（6–8 GB iPhone 约 3.5–5.5 GB，16 GB iPad Pro 约 10–12 GB） |
| 应用内清晰度档位与 MetalFX 场景/屏幕超分 | ✅ 已支持 | ✅ NS1 已支持（`picture_profile.c`） | ✅ 持平（NS1） | `advanced_view.m` 提供最高 `1920x1080` 档位与 `TOTK_MFX_UPSCALE` / `TOTK_MFX_OUTPUT` |
| MetalFX 补帧（`MTL4FXFrameInterpolator`） | ✅ 已支持 | ⚠️ 引擎层已通，缺 iOS 界面开关 | 🟠 100% 可实现 | `totk_mfx.m` 仅屏蔽了 `TARGET_OS_VISION`，iOS 仅缺 UI 开关与温控/内存回退 |
| 画面比例与实时免重启 UI 布局（16:10 / iPad 4:3） | ✅ 16:10 / 21:9 / 32:9 / Auto + 16:10 热切 | ⚠️ TotK NS1 仅 16:9/全屏，BotW 隐藏 | ⚠️ 受限 / 可实现 | `layouts_live.h` 仅改写数据页（不触 W^X），但 iPad 需适配 4:3 / 3:2 比例表 |
| 效果与清晰度页（FXAA/SMAA/RCAS/LUT/SSAO/FOV/2048 阴影） | ✅ 完整页面与实时调节 | ❌ 被 `!TARGET_OS_IPHONE` 屏蔽 | 🟠 100% 可实现 | 后处理为 Metal 着色器切换，FOV/阴影走可写数据槽，无 W^X 冲突 |
| 4K / 5K 中日韩高精字体光栅化（`bw2_font_capture.h`） | ✅ 已支持 | ❌ iOS 未启用 | ⚠️ 仅高配 iPad | 额外高分纹理在手机端易增内存压力，M 系大内存 iPad 可在 2K 档启用 |

### 3. HDR 与显示节拍

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| HDR / EDR 输出（RenoDX 与 NS2 原生 10-bit PQ HDR） | ✅ NS1 RenoDX（NS2 PQ 推进中） | ❌ 在 `nvn_mtl.m` 中被 `#if TARGET_OS_OSX` 屏蔽 | 🟠 100% 可实现 | `CAMetalLayer.wantsExtendedDynamicRangeContent` + `RGBA16Float` 为 iOS 16+ 公开 API |
| 30 / 60 fps 限帧与 `CAMetalDisplayLink` | ✅ 已支持 | ✅ 已支持（`TOTK_PHONE_FPS`） | ✅ 持平 | iOS/iPadOS 原生由 `CAMetalDisplayLink` 驱动显示节拍 |
| ProMotion `own_clock` + `present_repeat` 均匀节拍 | ✅ 已支持（`bw2` 默认开） | ❌ iOS 尚未开启 | 🟠 100% 可实现 | 120 Hz ProMotion iPad/iPhone 同样受益，待实测节拍与温控降档协同 |

### 4. 着色器、内存、温控与 GPU 性能

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 设备端着色器翻译器（`ios-arm64/libtotk_xlate.a`） | ✅ NS1 Maxwell + NS2 Ampere | ✅ NS1 共享 Maxwell；❌ NS2 | 🟠 100% 可实现（NS2） | NS2 需分游戏编译 Ampere `ios-arm64` 静库（含 LDSM 与寄存器驻留 `HMMA.16816`） |
| 锁屏 / 切后台 GPU 看门狗暂停与恢复 | ✅ 共享（`nvn_mtl.m`） | ✅ `main` 已支持 | ✅ 持平 | 避免锁屏或切换应用后触发误判 GPU 看门狗崩溃 |
| 闲置纹理可回收（`TOTK_TEX_PURGE`） | ❌ 默认关 | ✅ 默认开 | 🏆 iOS 领先 | 在 iOS 内存压力下自动回收闲置 Metal 纹理 |
| 稀疏客体文件、工作集驱逐与管线归档打开上限 LRU | ➖ 统一内存充裕 | ❌ 尚未合入 `main` | 🟠 100% 可实现 | 将工作集与打开的 Metal 管线归档压在 Jetsam 预算内 |
| 温控帧率守护 | ➖ 主动散热 | ❌ 尚未合入 `main` | 🟠 100% 可实现 | 依据 `NSProcessInfoThermalState` 平滑降帧，避免过热骤降或强杀 |

### 5. 操控、音频、Mod、金手指与工具链

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| 屏幕虚拟按键、机身陀螺仪与 Taptic 震动 | ➖ 不适用 | ✅ 已支持 | 🏆 iOS 独占 | `touch_pad.m`、`phone_motion.m`、`phone_haptics.m` |
| 外接 `GCController` 手柄与 `GCKeyboard` 键盘 | ✅ 已支持 | ✅ 已支持 | ✅ 持平 | 经 `GameController` 支持 Switch Pro、Joy-Con、DualSense、Xbox 等手柄 |
| 手柄倾斜模式（`gyro_tilt`，BotW 体感神庙） | ✅ 已支持 | ❌ 被 `!TARGET_OS_IPHONE` 屏蔽 | 🟠 100% 可实现 | 纯输入映射，无 iOS 平台阻塞 |
| DualSense 战斗震动、R2 自适应扳机、自动附魔与按键图标 | ✅ 已支持 | ❌ iOS 尚未接线 | 🟠 100% 可实现 | `CoreHaptics`（`GCController.haptics`）与 `GCDualSenseAdaptiveTrigger` 均为公开 iOS API |
| 鼠标直接视角控制 | ✅ `CGAssociateMouse...` | ❌ 被 `!TARGET_OS_IPHONE` 屏蔽 | ⚠️ 仅 iPadOS | 仅 iPadOS 14+ 提供 `GCMouse` + `prefersPointerLocked`，iPhone 不适用 |
| 原始 `IOHIDManager`（Switch Pro `0x30` HID / DualSense 原始音频流震动） | ✅ 已支持 | ❌ iOS 不可用 | 🚫 平台硬限制 | `IOKit/hid/IOHIDManager.h` 仅限 macOS；iOS 须走 `GameController` / `CoreHaptics` / UDP DSU |
| 5.1 环绕与 Apple 空间音频（AirPods 头部追踪） | ⚠️ `main` 为双声道 | ⚠️ `main` 为双声道 `AVAudioSession` | 🟠 100% 可实现 | iOS/iPadOS 提供公开多声道与空间音频 `AVAudioSession` 接口 |
| RX 安全内置开关金手指 | ✅ 26 项（TotK/`tk2`）/ 12 项（`bw2`）/ 4 项（BotW `1.9.0`） | ✅ BotW `1.9.0` 4 项（`botw190_ios_cheats.h`）；❌ 其余 | 🟠 100% 可实现 | 构建期预烘焙 RX 跳板 + 运行期读可写 RAM 位掩码，完全合规绕过 W^X |
| 纯数据安全模式 Cheat VM（仅改可写 RAM） | ✅ 已支持 | ❌ 被 `!TARGET_OS_IPHONE` 屏蔽 | 🟠 100% 可实现 | 仅写可写客体数据页，严格满足 W^X 安全约束 |
| Code-cave 金手指与运行期热加载 ExeFS / IPS / PCHTXT 代码 Mod | ✅ 已支持 | ❌ 被 W^X 与代码签名禁止 | 🚫 平台硬限制 | 系统拒绝 `mprotect(PROT_WRITE \| PROT_EXEC)`，须改用构建期 `--mod` 或 RX 跳板 |
| 运行期纯数据 RomFS Mod（贴图包、清晰度、角色替换、蓝图、Amiibo） | ✅ 游戏内 UI + RomFS 覆盖 | ⚠️ 仅构建期 `--mod` | 🟠 纯数据可实现 | 从 `Documents/Mods` 挂载纯数据 RomFS 覆盖不触及可执行代码页 |
| 桌面 MNG Launcher 子进程编排（`shader_update`、`ashot`）与 `TOTK_SURVEY` | ✅ 已支持 | ❌ 沙盒禁止 `fork`/`exec` | 🚫 平台硬限制 | 移动端改由应用内诊断与 `TOTK_CONTRIBUTE_SHADERS` 上报替代 |

### 6. VR 与空间计算平台

| 功能项 | macOS | iOS / iPadOS（`main` 现状） | 状态 / 可行性 | 说明 |
| :--- | :--- | :--- | :---: | :--- |
| zeldaVR（Meta Quest 6DoF 立体串流） | ✅ TotK NS1 / `tk2` / BotW NS1 | ❌ 不支持 | ⚠️ 无实用价值 | 双眼渲染内存与发热超标且无低延迟 USB 通道，苹果生态应走原生 `visionOS` |
| Apple Vision Pro（`visionOS` 窗口化早期） | ➖ 复用 iOS 壳层 | ✅ TotK NS1（`1.4.3`）；❌ NS2 / BotW | 🟠 100% 可实现（NS2） | 复用 `games/totk/ios/` 壳层；`TARGET_OS_VISION` 保持关闭 MetalFX 补帧 |

---

## 平台能力边界速览

1. 🚫 **平台硬限制（非越狱 iOS 理论不可行）**：运行期改写代码页 / code-cave 金手指 / ExeFS 热加载代码 Mod（W^X 与内核代码签名）、设备端编包与自签名（含免费账号 7 天重签限制）、原始 `IOHIDManager` USB/BT HID 访问、4K/5K GPU 堆无限扩容（Jetsam 物理内存上限）、桌面 Launcher 子进程编排，以及 DualSense 私有原始 HID 音频流震动。
2. 🟠 **100% 可实现待办（无系统阻塞，待接线与排期）**：NS2（`tk2`/`bw2`）iOS 打包与分游戏 Ampere `ios-arm64` 翻译器、iOS/iPadOS **HDR / EDR**、应用内**效果与清晰度设置页**、**MetalFX 补帧**（`MTL4FXFrameInterpolator`）、`tk2`/`bw2` **RX 安全内置金手指跳板**、**纯数据安全模式 Cheat VM**、**ProMotion 均匀节拍**、**DualSense R2 自适应扳机**与震动、**5.1 / 空间音频**，以及 `Documents/` **纯数据 RomFS Mod**。
