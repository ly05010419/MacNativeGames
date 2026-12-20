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
  - 流浪者车库 `AutoSave-0` 稳态（帧 6000–6900，连续 4 个 300 帧窗口）：整帧 **p50 `28.04–28.16 ms`（~35.5–35.7 FPS）** / **p95 `29.55–30.59 ms`**，**NVN 提交+出图 p50 `14.20–14.38 ms`**，GPU p50 `21.82–22.22 ms`，`等 GPU 0 次`。MetalFX 以 `768x432 -> 1536x864` 出图。连续帧的画面复查见下节。

### 原生 1080p 实验与车库画面复查

- 在 v262144 上以 `CP77_NATIVE_1080P=1 TOTK_MIP_DROP=0` 启动测试副本。帧 6030 的车库抓取确认颜色、深度以及时域抗锯齿的输入和输出均为 1920×1080。保持全套纹理 mip。当前模式仍需显式启用。
- Apple M5 16 GB 上，车库帧 4800–6000 的各 300 帧窗口整帧 p50 为 51.56–53.62 ms，GPU p50 为 51.33–53.49 ms。该轮包含车库提示和少量抓图，后续用纯性能回放复测。GPU 计时现已纳入独立 MetalFX 队列。
- 蓝框 HUD 错位与固定重影已通过 `PostProcessingReduction` 一次性安全迁移收口。旧存档的 `false` 改为 `true`，非法 `truee` 修复为 `true`，写 `.cp77-hud-safe-default` 后保留玩家显式选择；`CP77_HUD_SAFE_DEFAULT=0` 可关闭。`probe-save` 42 项检查通过，干净样本 `hud-tutorial` 与 `hud-objective` 平均 ΔY 分别为 0.405、0.564，`ΔY≥24` 像素占比均为 0.00%。
- MetalFX 在动态分辨率短暂下降时保留已分配的输入尺寸和历史。实测 768×432 降为 512×288 再回升后，仍使用 768×432 的 scaler。运行时已将启动用的断点探针改为显式启用。
- 原生 1080p 的新稳定车库样本（`garage-passgpu-stable-noq-1797509638`）在 `DM_NVN_DLSS_QUEUE=0` 下完成；帧 6000–6004 的合并 GPU 忙时为 `49.2–51.5 ms`。最大编码器约 `9.6–11.1 ms`，但它包含 24 个派发：1 个大 direct setup、5 个 direct setup 和 18 个 indirect deferred-lighting kernel，后续必须用 `OOT_DISPATCH_GPU_FILE` 逐派发计时再优化。
- CP77 的专用 MetalFX 队列在车库帧 4771 触发 MPS/ANE 断言，已把 `DM_NVN_DLSS_QUEUE` 默认值改为关闭；显式 `=1` 仍保留为诊断开关。默认队列车库流程已越过原崩溃点到帧 5100，无断言。
- CP77 的 MetalFX scale 锁定与 jitter 开关经成对 A/B 验证无收益；保持时域升采样原始输入 scale 与游戏 jitter。

### 阶段 2 当前状态：黄框闪烁已默认止血，纯 1080p A/B 与逐派发基线已完成

**黄色区域闪烁：主机侧 `OP_CLEAR_DS` 漏清 `2DArray` 次层已默认修复；残余天窗 8 帧微弱波动为游戏着色器自身模 16 时间采样计数。**

- `nvn_mtl.m` 的 `OP_CLEAR_DS` 补充清除多层 `2DArray` 深度附件的 `l0+1..l0+nl-1` 层（默认开启，`CP77_FIX_ARRAY_CLEARDS=0` 可退回），消除了 `garage-entrance`（`5.583 / 13.88% -> 1.132 / 0.00%`）与 `floor-by-post`（`2.123 / 3.46% -> 0.453 / 0.00%`）闪烁，并将 `skylight` 减半（`6.649 / 24.53% -> 3.537 / 12.15%`）。
- 对照 `constc4` 验证残余天窗 `-6` 脉冲源自 `48821d77` 的 `fp_c4._m0[51].z` 模 16 阴影旋转计数器（锁零后 `skylight` 降至 `1.977 / 0.19%` 且保留阴影）；按不改游戏原始数学原则不进默认路径，临时诊断开关已清理。

**原生 1080p 性能：纯 A/B 基线、两轮交替实验与逐派发 GPU 拆解已完成，暂无进入默认项的性能改动。**

- `$WORK/tools/cp77-pure-ab/` 已完成 `TOTK_TEX_EVICT_IDLE=0`（`evict_idle0-20261218-005405`，车库 0 淘汰、与对照无显著差异，约 `48.9–51.3 ms/帧`）与 `NVN_RB_SBUFQ` pool demand proof（`sbufq_demand-20261218-013154`）两组完整交替 A/B。
- `nvn_pool_sources.m` 与 `nvn_mtl.m` 已实现 `NVN_RB_SBUFQ`/`NVN_RB_DRV2` 证明与 `OOT_POOL_MEMO_CHECK=1` 验证；v2 修复（512 4 路 `g_pool_inputs`、`256×4KB` 小捕获环、`pool_memo_lookup` 缓存、GPU 在写源不等待回退）消除 +9.8 ms NVN 退化，但稳态 `sbuf_push` 多带 GPU 挂起写入导致回退无净收益，故 `CP77_POOL_DEMAND_SBUFQ` 默认 `0`。
- `gpu-breakdown-20261218-014609` 定位 `F6000..F6004` GPU 均值 `46.150 ms/f`，前五大热区为 `e9bdbb48` (`8.845 ms/f`)、`28ded6bc`/`2e7ab0ed` (`7.920 ms/f`)、`229b2b09` (`3.980 ms/f`)、`b1f949f3` (`3.348 ms/f`)、`3f7b0417`/`e4f47128` (`3.214 ms/f`) 及 `0cf4d97c` `enc=7` 内 `~2.32 ms` blit。`DM_NVN_DISPATCH_BARRIER=game` 因全部派发含无范围绑定（40700 条全走 full order）无收益。

### 阶段 2 后续性能执行队列

1. **Render/Compute 主热区深入**：按 `gpu-breakdown-20261218-014609` 排查 `0cf4d97c` `enc=7` 内部 `~2.32 ms` blit、`e9bdbb48`（377.6 draws 1920×1080）、`2e7ab0ed`（`14384×2×1` indirect）与 `e4f47128`（`2.021 ms/f`），不以牺牲画质或同步换取帧率。
2. **异步 GPU 写入后的 `SBUFQ` 重评**：仅当区分出静态只读 `sbuf_push` 范围后，再评估默认开启 `CP77_POOL_DEMAND_SBUFQ`。
3. **画质门**：继续保持原生 1920×1080、完整 mip 与原始 shader 数学。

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

## P0–P2 已落地基线更新（2026-12-20）

- **P0（仓库洁净化与键规则对齐）**：移除误跟踪的 `.NET` 构建产物与临时补丁并更新 `.gitignore`；统一 `dmsh_chain.h` / `nvn_ctl.h` / `ns2_shader_corpus.py` / `shader_list.py` / `prepare_ns2_seed.py` 的键规则与深度模式（`totk-native-v9-unverified`、`nvn2-ctl48-zero-08-20-30`、`zero`）。
- **P1（离线全量着色器、预编库与运行时红字/性能）**：完成 REDengine `.cache` 语料提取（`6,737` 去重着色器，离线种子 `6,731` 默认 + `738` 列表变体 + 跳过 `6` 个不支持的 `0x370`/`0x80d`）与 `6,727` 个 `.metallib` 预编（`cp77-fm2-fold1-strip1`，预编译加载 0 现编）及 `1,143` 条管线归档（`803` 渲染 + `340` 计算，0 失败）；实测 `CP77_POOL_DEMAND_SBUFQ=1` 在当前 GPU 受限场景存在 `+10.66 ms` 退化，保持默认关闭（opt-in）；合并 `totk_vpool.c` `alias_note` 区间并扩容；适配 `dm_mem_cap_default_gb()`（16 GiB → 13 GB）与 `mfx_stats` CP77 标签；收口 `img_pool_gpu`/`tex_make` `mem=0`、compute `cb0` 未绑定哑缓冲、与 `NVN_LOGIC_OP_XOR`（`6`）Metal  programmable blending 模拟，消除了 `RED_ONCE(37)`、`RED_ONCE(70)`、`阶段 5 cb0` 与 `src=0` 拷贝报错（`step6-verify-20261220-183712`：整帧 p50 `45.91 ms` / NVN `40.69 ms` / GPU `45.68 ms`，0 waits）。
- **P2（上游对齐、清理与测试完善）**：移植写文件/重命名错误详情（`dm_file_why` / `pool_sources_list.m`）、`TOTK_NO_RAISE=1`、`seal_problem`，清理 `build.py`/`frontend.m`/`settings_game.h` 内遗留 OoT 字符串与构建步骤，修正并扩展测试集（80 项 CP77 测试 + `test_vpool_alias_ranges` 3 项 + `test_ns2_key_rule` 14 项全通过）。
