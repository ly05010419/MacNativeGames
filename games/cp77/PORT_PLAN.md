# CP77 后续移植计划

基线为 `cp77` 分支 `71e3684c8b`（2026-12-14，Switch 2 `0400DDB020648000` 更新 `v262144`）。
当前已完成：NSO 改写与着色器发布竞态补丁、Bink 开场、标题屏、`ShowUserSelector`、`sav:` 个人资料/配置、用户协议、主菜单、捏脸（3D LUT + `totk_vpool_sync` 脏页竞态 + GMEM 骨骼池），进入流浪者序章 3D 车库（`perf9.log` 稳态整帧 p50 `42.52 ms` / ~23.5 FPS）。

## 阶段 1：16 GB 内存尖峰止血 + 序章可玩闭环

1. **定位帧 13182+ 换页雪崩**：拆解 `perf9.log` 在帧 12600 → 13194 新增的 ~2,000 个驻留对象与 ~2.7 GB 常驻增量，核查 `CP77_EVICT_OWNED` / `TOTK_TEX_EVICT_IDLE` / 虚拟池重映射释放路径，消除 16 GB 机型 1–9 秒 swap 卡顿。
2. **走通流浪者序章全流程**：固定路线从车库镜前 `[Y] 撕掉标志` 推进到对话、出车库、驾驶与战斗/进夜之城，记录首个可控帧与阻塞点。
3. **存档闭环**：实测游戏内手动存档 + 自动存档 → 退出进程 → 重启读档，核对位置、任务与设置完整保留。
4. **音频实测**：开启真实音频输出验证 Wwise 音乐、环境音、对话与 Bink 过场音轨（无静音、无噼啪/underrun、无路径失效）。
5. **输入与残留瑕疵**：验证手柄、鼠标视角与按键映射；排查镜面 UI 闪烁青块、胸前水平暗线，逐条收口剩余 4 类红字（`阶段 5 cb0 未绑定`、`缓冲贴图存储不在内存池`、`logic op 6 / alpha test 8`、`src=0` 软跳过拷贝）。
- **验收门**：序章连续游玩 ≥10 分钟 0 崩溃 / 0 GPU fault / 0 秒级换页长帧；手动存读档通过；音频正常出声。

## 阶段 2：DLSS → MetalFX 时域升采样与 30+ FPS 性能攻坚

1. **实现 NVN2 DLSS → `MTLFXTemporalScaler`**：改造 `cp77_nvn_dlss.h`、`hle_nvn.c`、`nvn_mtl.m`，按档位返回真实推荐内部分辨率，接入 color / motion vectors / depth / exposure 与独立 MetalFX 队列。
2. **补齐 REDengine 4 / NVN 渲染优化**（对照 `nxnative` 已落地项与 `main` 新提交）：
   - 活跃 RT 进入 bindless 无压缩别名表导致 pass 坍缩的保护 + 池深度快照；
   - 控制段 early-fragment-tests 与 bindless 贴图池读标记修复（恢复 TBDR 隐藏面消除）；
   - 稀疏虚拟池延迟缓冲实体化 + 阴影页复用（压低加载首帧 3D 的脏页与拷贝尖峰）；
   - 1D wrapped fetch 丢缓冲贴图与 3D 体积动态尺寸查询修复；
   - Raw GMEM 查找优化（4 GiB 拆分、同基址合并、2-entry 缓存）。
3. **压低 CPU 调度与提交开销**：针对 `runtime_gate` / `core_take` / `_sigtramp` / 锁 `G` 热点做 A/B 调优，目标将 NVN 提交+出图 CPU 压至 `≤15 ms`。
- **验收门**：站姿车库稳态 **≥30 FPS（p50 ≤33.3 ms）**，动态分辨率与 MetalFX 时域画面无重影/左上角黑块。
- **阶段 2 实测结果（`stage2_default.log`，默认无性能覆盖变量）**：
  - 过场 Bink 视频（`Morning, Night City!`）与车库均正常出图（修复 `img_pool_gpu` 缺少 `cp77_img_pf_fit` 与 `img_pool_track_eligible` 忽略无 `NVN_TEXTURE_FLAGS_IMAGE` 的 `R32Uint` 间接派发缓冲贴图导致的黑屏）。
  - 流浪者车库 `AutoSave-0` 稳态（帧 6000–6900，连续 4 个 300 帧窗口）：整帧 **p50 `28.04–28.16 ms`（~35.5–35.7 FPS）** / **p95 `29.55–30.59 ms`**，**NVN 提交+出图 p50 `14.20–14.38 ms`**，GPU p50 `21.82–22.22 ms`，`等 GPU 0 次`，MetalFX 时域升采样 `768x432 -> 1536x864` 画面干净。

## 阶段 3：REDengine 4 离线全量着色器覆盖与管线预建

1. 在 `games/cp77/scripts/` 接入 `shaderemporium_final.cache` 离线提取，覆盖全部 6,754 个去重着色器。
2. 全量跑 `totk_xlate`，补齐剩余 Ampere ISA 缺口并重建预编译 `totk_xlate`。
3. 生成完整 `assets/shader_list.tsv`、采集多场景 `pso_manifest.tsv`，跑通 `ShaderData-cp77.bundle` 与 `Pipelines-cp77.bundle` 离线构建。
- **验收门**：6,754/6,754 着色器离线翻译 0 失败、0 未解码绑定；暖缓存切区无编译卡顿。

## 阶段 4：仓库洁净化与 `main` 上游对齐

1. 移除误提交的 `tools/totk_xlate/obj/**` 与 `0038-...patch.tmp`；确保诊断开关默认关闭、无本机绝对路径残留。
2. 对齐 `main` 新提交（含 `#2560` HMMA 矩阵单元与跳无用 raw write log、`4516743889`、`603f1c8313`、`ae8640f422`、`f4ff3eb91c` 及 `shared/` 共享层）。
- **验收门**：`git status` 洁净、源级测试与 `verify_rewrites` 全通过。

## 阶段 5：画质/帧率设置面板与长时烤机

1. 清理 `settings_game.h` 无关项，提供 CP77 分辨率/MetalFX 档位、宽屏比例与 30/40/60 FPS 锁帧控制（含步长计时验证）。
2. 检查 `LSSupportsGameMode` 与 ProMotion / 100Hz+ 屏幕出图节拍。
3. 16 GB Mac 完成 1 次冷缓存 + 2 次暖缓存、≥30 分钟实机烤机（车库/驾驶/夜之城/狗镇）。

## 阶段 6：自包含 `.app` 打包、文档更新与 Launcher 接入

1. 干净工作目录跑通 `python3 build_app.py "<Cyberpunk 2077.nup>" -o Cyberpunk2077.app` 并验证双击启动。
2. 更新 `games/cp77/README.md` 与 `CHANGELOG.md`，稳定达标后接入 MNG Launcher 并回写 `ns2mac-port` 技能。
