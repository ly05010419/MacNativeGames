# Cyberpunk 2077

## 2026-12-20（P0–P2 优化）离线全量着色器与预编 Metal 库、`totk_vpool` 区间合并、红字清零与上游修复对齐

- **P0 仓库清理与键规则对齐**：清理 15 个误跟踪 `.NET` 构建/临时文件并补全 `.gitignore`；对齐 `dmsh_chain.h` / `nvn_ctl.h` / 脚本与测试的键规则和深度模式（`totk-native-v9-unverified`、`nvn2-ctl48-zero-08-20-30`、`zero`）。
- **P1 离线语料、预编库与运行时**：
  - [ns2_shader_corpus.py](scripts/ns2_shader_corpus.py) 提取 `6,737` 个去重着色器，[prepare_ns2_seed.py](scripts/prepare_ns2_seed.py) 生成 `6,731` 默认 + `738` 列表变体离线种子（跳过 `6` 个不支持的 `0x370`/`0x80d`）；[build_shader_libs.py](scripts/build_shader_libs.py) 启用 `cp77-fm2-fold1-strip1`（`fix_depth_gather` / `fold_support_buffer` / `-fbracket-depth=1024` 回退）编完 `6,727` 个 `.metallib`（0 失败），[nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `parse_prebuilt_lib_opts()` 精准匹配选项并在 `pipeline-archive` 中实现预编译加载 0 现编、`803` 渲染 + `340` 计算管线 0 失败。
  - 针对 86 个仅原子递增 `_m0[0]` 的 `sbuf_push rw` 绑定，[nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) 将读写范围收敛为 `4` 字节并补全 `pool_sbufq_lit` / 2-pass `eval_reader`；经 A/B（`step3-v2-20261220-181306`）实测默认开启会因 `slot->partial` 与 >4 KB 拷贝带来 `+10.66 ms` 退化，维持 `CP77_POOL_DEMAND_SBUFQ=0`（opt-in）。
  - [totk_vpool.c](../../shared/third_party/d2r_gfx/gfx/nvn/totk_vpool.c) 修复 `alias_note` 区间重叠未合并及 `1,024` 上限溢出；[totk_mfx.m](third_party/d2r_gfx/gfx/nvn/totk_mfx.m) 修正 `mfx_stats` CP77 标签（`"DLSS"` / `"交换链"`）；[hle_nvn.c](third_party/d2r_gfx/gfx/nvn/hle_nvn.c) 新增按物理内存分档的 `dm_mem_cap_default_gb()`（16 GiB → 13 GB）。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) 与 [nvn_pso_skey.h](third_party/d2r_gfx/gfx/nvn/nvn_pso_skey.h) 修复 `img_pool_gpu`/`tex_make` `mem=0`、`阶段 5 cb0` 未绑定回退全零哑缓冲、`mtl_sub_copy` `src=0` 软跳过，以及通过 Metal programmable blending 模拟 `NVN_LOGIC_OP_XOR`（`6`）。
- **P2 上游对齐与测试更新**：移植 `dm_write_file` / `dm_make_folder` / `dm_file_why`（[dm_file_why.h](third_party/d2r_gfx/gfx/nvn/dm_file_why.h)、[totk_shader_rt.m](third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m)、[pool_sources_list.m](tools/pool_sources_list.m)）、`TOTK_NO_RAISE=1`（[frontend.m](runtime/frontend.m)）与 `seal_problem`（[build.py](build.py)）；清理 [build.py](build.py) / [frontend.m](runtime/frontend.m) / [settings_game.h](runtime/settings_game.h) 的 OoT 残留；修正并新增测试（`games/cp77/tests` 80 项、`test_vpool_alias_ranges.py` 3 项、`test_ns2_key_rule.py` 14 项全通过）。
- **实机验证（`step6-verify-20261220-183712`，`ManualSave-6` 5 窗口 75s 车库稳态）**：`rc=0`，整帧 p50/p95 `45.91 / 49.41 ms`（F7200 末窗 `44.80 / 48.77 ms`），NVN `40.69 / 44.57 ms`，GPU `45.68 / 49.27 ms`，`waits=0`，Metal 驻留 `11.5–11.6 GB`，预编译加载 0 现编，`logic op 6:0u4` 正常模拟，原 4 类目标红字与 `src=0` 报错均清零。

## 2026-12-14（人物模型渲染错误根治）修复 `totk_vpool_sync` 镜像脏页时间戳竞态与 GMEM 骨骼池观察期误解线

- **现象**：角色体型页与捏脸页随机出现男女 V 面部/下巴/胸部顶点垂直拉伸、面部/胸口块状暗斑、腿部洋红块，以及难度页/左侧 UI 垂直黑条；同一资源一旦损坏即跨帧永久冻结。
- **根因**：
  1. [totk_vpool.c](third_party/d2r_gfx/gfx/nvn/totk_vpool.c) `totk_vpool_sync` 在 `nvn_dirty_runs_since()` **之后**才调用 `m->stamp = nvn_dirty_now()`（`totk_vpool_init` 也先记 `stamp` 再 `nvn_dirty_protect`）。CP77 后台流式线程在 `mirror_copy_run` 拷贝窗口内继续写入 2.75 GB 镜像物理池时，缺页处理打上的 `gen[p]` 小于 `nvn_dirty_now()`，导致该 16 KiB 页不仅本次并发写入被吞掉，且页权限停留在可写（未再 `PROT_READ` 保护），后续写入永久不再同步到 GPU 镜像，冻结出半零/半旧的顶点缓冲与 BC 压缩贴图块。
  2. [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `pool_probation_sec`：第 2 轮为 16 GB 机型默认开启的 `TOTK_POOL_PROBATION_SEC=15` 会将仅通过 GMEM 原始 64 位 GPU 指针读取的骨骼矩阵池（如 `0x7f5e039000`，40 MB）移出驻留集（`res=0, prob=1`）；Apple Silicon Metal 原始指针读非驻留缓冲不报 GPU fault 而是静默返回 0，导致蒙皮骨骼矩阵归零、顶点拉向原点。
- **修复**：
  - [totk_vpool.c](third_party/d2r_gfx/gfx/nvn/totk_vpool.c) `totk_vpool_sync` / `totk_vpool_init`：先读取 `next_stamp = nvn_dirty_now()` 再执行 `nvn_dirty_runs_since()`，结束后更新 `m->stamp = next_stamp - 1`（彻底闭合 `unprotect_page` 两步递增 `g_now` 的中间窗口）；初始化时先 `nvn_dirty_protect` 再记录 `init_stamp - 1`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `pool_probation_sec`：将 `TOTK_POOL_PROBATION_SEC` 默认值恢复为 `0`（仍可通过环境变量手动覆盖；保留 `TOTK_POOL_UNWIRE_STALE=1`、`TOTK_MIP_DROP=1`、`TOTK_TEX_EVICT_IDLE=6000`、`CP77_EVICT_OWNED=1`）。
- **验证**（默认配置运行 `logs/s3_perf/body_vpool_fix.sh`，实测截图直接核验）：
  - `vfix_diff.png`（选择难度）：背景与 UI 完整清晰，零黑色矩形/黑条。
  - `vfix_body.png`（选择体型）：男女 V 头部、面部、身体、内衣、腿部与背景全部正常，零顶点拉伸、零洋红块、零阴影割裂、零 UI 黑条。
  - `vfix_face.png`（设置 V 的外观，女 V 捏脸近景）：皮肤、雀斑、眼睛、嘴唇、锁骨与左侧 UI 全部干净无瑕，零几何暗斑、零黑条。

## 2026-12-14（阶段 3 帧间时间与帧率优化 第四轮）16 GB 物理贴图淘汰（含 `owned`）与 `SIGUSR2` 4 ms 真实限频

- **根因**：
  1. 16 GB 机型上 `TOTK_TEX_EVICT_IDLE` 对 CP77 默认关闭（仅 OOT 开启），`TOTK_TEX_PROBATION_SUBS` 仅解线驻留而未释放闲置贴图及菜单/过场遗留 `owned` 渲染目标的物理内存页。
  2. [threads.c](runtime/threads.c) `totk_preempt_signal` 入口会立刻清零 `ap_sig_ns`，导致高优先级线程每次进入 `core_take` 都会重新触发 `SIGUSR2` 信号风暴（`_sigtramp` `161` 采样、全局锁 `G` `76` 采样、`core_take` `137` 采样）。
- **修复**：
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `pkg_evict_sweep` / `cp77_evict_owned`：`GAME_CP77` 且物理内存 `<= 16 GiB` 时默认开启 `TOTK_TEX_EVICT_IDLE=6000` 与 `CP77_EVICT_OWNED=1`（均可用环境变量覆盖）。
  - [threads.c](runtime/threads.c) `totk_preempt_signal` / `core_take`：`GAME_CP77` 下不于信号入口清零 `ap_sig_ns`，并将 `AP_RESIGNAL_NS` 与 `core_take` 唤醒周期设为 `4 ms`，对同一核持有人真正限频至最多每 4 ms 一次 `SIGUSR2`（零死锁风险）。
- **验证**（`logs/s3_perf/perf9.log`、`perf9.sample.txt`，零崩溃、零 GPU fault）：
  - `totk_preempt_signal` 退出前 25 热点；`_sigtramp` `161` → **`57`**（`-65%`）；全局锁 `G` 争用 `76` → **`33`**（`-57%`）；`core_take` `137` → **`67`**（`-51%`）。
  - 3D 序章稳态（帧 12900，300 帧）：整帧 **p50 `42.52 ms`（~23.5 FPS）** / **p95 `110.67 ms`**（对比初始基线 `142.23 / 329.94 ms` 提速 **3.34x / 3.0x**）；NVN 提交+出图 `p50 30.86 ms / p95 68.82 ms`；翻译 CPU `26.98 ms` / 墙钟 `29.81 ms`（零抢核饥饿）；命令分配器 `20 个 / 等 GPU 0 次`；常驻内存从 `14,678 MB` 降至 `13,123 MB`（`-1.55 GB`）。

## 2026-12-14（阶段 3 帧间时间与帧率优化 第二轮）16 GB 机型驻留减压、描述符池 `hash_mask` 分离与 `sigprocmask` 消除

- **根因**：
  1. `perf4.sample.txt` 显示 `com.Metal4.SubmissionQueue`（`IOGPUCommandQueueSubmitCommandBuffers`）占墙钟 **63.5%**；本机物理内存 `16 GB`，车库期 Metal 分配达 `16.74 GB`、驻留集锁住 `11.38 GB`（含 `5.76 GB` 内存池），触发 `4.2 GB` SSD Swap 抖动，导致偶发 `1.3–4.4 s` 换页卡顿。
  2. `descriptor_pool_gpu_need_c` 占剩余 NVN 回放纯 CPU **60%**：每帧 15–25 次提交均因 `slot->sub != g_sub_serial` 全量重扫 `cpu_mask`（~2000 张镜像贴图），且小贴图 `pkg_hash_guarded` 每次调用 `sigsetjmp(jb, 1)` 都会陷入 `sigprocmask` 内核系统调用。
  3. 观察期清扫原先挂在每 300 帧统计里，低帧率下需 ~128 秒才触发一次解线。
- **修复**：
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) 16 GB 自动驻留减压：`GAME_CP77` 下检测 `NSProcessInfo.processInfo.physicalMemory <= 16 GiB` 时默认启用 `TOTK_POOL_UNWIRE_STALE=1`、`TOTK_POOL_PROBATION_SEC=15`、`TOTK_TEX_PROBATION_SUBS=3000`、`TOTK_MIP_DROP=1`（均可用环境变量覆盖）；`g_table_buffers.byte_limit` 调至 `64 MB`；并在 `mtl_present` 内按 5 秒墙钟节拍触发观察期清扫。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `descriptor_pool_gpu_need_c`：拆分 `hash_mask`（仅 `≤4 KB` 哈希校验小贴图）与 `cpu_mask`，同帧内无客体页写（`dirty` 未变）时后续提交仅校验 `hash_mask`。
  - [loader.c](runtime/loader.c) + [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)：`SIGSEGV`/`SIGBUS` 信号处理加 `SA_NODEFER`，`pkg_hash_guarded` 改用 `sigsetjmp(jb, 0)` 消除 `sigprocmask` 系统调用。
- **验证**（`logs/s3_perf/perf5.log`、`perf6_real.log`、`perf6_real.sample.txt`、`perf6_real_garage2.png`）：
  - `com.Metal4.SubmissionQueue` 阻塞采样：`657/657`（`perf5`）→ **`0`（`perf6_real` 完全消失）**；`prepare_shader_pools` / `descriptor_pool_gpu_need_c` / `pkg_hash_guarded` 全部退出前 25 热点。
  - 翻译线程纯 CPU 耗时（稳态）：`35.30 ms` → **`5.82–11.10 ms`**（`-69%`）。
  - 车库驻留内存池：`5,757 MB` → **`4,074 MB`**（观察期累计自动解线 `1.78–2.74 GB`，零 GPU fault）；解线生效后 `首段提交-开始` 从 `11.82 ms` 降至 **`2.74 ms`**（`-77%`），画面清晰无退化（`perf6_real_garage2.png`）。

## 2026-12-14（阶段 3 帧间时间与帧率优化 第一轮）消除 GMEM 驻留提交风暴、描述符表池驱逐、每帧 52 条失败管线重编与静态小贴图哈希热点

- **根因**：
  1. `soak.sample.txt` 采样显示回放线程 **80.6%**（`581/721`）耗在 `gmem_map_gpu` 内的同步 `res_commit()`（`IOGPUResourceGroupUpdateResources` 内核态调用）：临时 `NVNbuffer` 建/毁频繁触发 `mtl_pool_addressed` / `mtl_pool_forget_address` 递增 `g_pool_gen` / `g_pool_drop_gen`，反复重建 1.8 MB GMEM 表并在编码期同步提交驻留集。
  2. `g_table_buffers.byte_limit` 仅 `16 MB`（仅能容纳 5–6 个 ~2 MB 描述符表缓冲），导致 `made=23368 / evicted=23272`，每帧大量 `res_remove`/`res_add` 迫使 `mtl_sub_split_done` 的 `res_commit()` 每次提交耗时 `5–10.4 ms`（占回放线程 **66.4%**）。
  3. 车库场景单 RT 绘制绑定了 `SRC1_*` 双源混合因子，但片元 MSL（`d6d74b53...`）未声明 `[[color(0), index(1)]]`，Metal 拒绝编译，且 `pso_get_p` 未缓存失败项，导致**每帧重复编译失败 52 条管线**（`6–67 ms/帧` + 52 次 `pso_predict_rest` 扫描 + 丢弃 52 个绘制）；同时 `clear_quad_core` / `clear_ds_core` 将动态 `rgba`/`depth` 编入 `function_constant(0)` 导致清屏值变化时每帧建新管线。
  4. `TOTK_GPU_KEEPALIVE` 在 CP77 高负载下仍占满 1 个完整 CPU 核并插入自旋核；`tex_mtl_p` 未跟踪池回退对静态小贴图每次提交全量 `pkg_hash_guarded`。
- **修复**（均位于 [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)）：
  - `mtl_pool_addressed` / `mtl_pool_forget_address`：增加 `pool_addressed_changes()`，仅当某物理池的 `g_addressed` 覆盖状态真正变化时才递增 `g_pool_gen` / `g_pool_drop_gen`；移除 `gmem_map_gpu` 与 `pool_res` 编码期冗余同步 `res_commit()`（由提交前统一提交）。
  - `g_table_buffers`：`GAME_CP77` 下 `byte_limit` 从 `16 MB` 提至 `128 MB`（表缓冲复用率升至 `98.9%–99.2%`，驻留提交从 `10.4 ms` 降至 `0.010–0.033 ms`）。
  - `pso_desc` / `pso_get_p`：新增 `NvShader.dual_src` 检测，单 RT 下若片元着色器未声明 `index(1)` 则将 `0x10..0x13` 降级为 `SRC_*`；新增 `g_pso_failed` 缓存避免永久失败管线反复重编；`clear_quad_core` / `clear_ds_core` 改为经 `arena_alloc` + `enc_r_args` 传清屏色/深度值。
  - `dm_gfx_keepalive`：`GAME_CP77` 下默认关闭 GPU 保活自旋核（可用 `TOTK_GPU_KEEPALIVE=1` 开启）。
  - `tex_mtl_p`：静态未跟踪池贴图内容哈希校验增加 `hstreak` 指数退避（`1x → 64x`，变更立即重置）。
- **验证**（`logs/s3_perf/soak.log` vs `perf4.log`）：
  - 整帧 p50：`142.23 ms` → **`80.88–88.47 ms`**（**-38% ~ -43%**）
  - NVN 提交+出图 p50：`90.69 ms` → **`46.31 ms`**（**-48.9%**）
  - 翻译线程 CPU 耗时：`96.27 ms` → **`35.30 ms`**（**-63.3%**）
  - 驻留提交耗时：`10.42 ms` → **`0.010–0.033 ms`**
  - 车库每帧新建管线：`52 条/帧`（累计 18,000 次） → **`0 条/帧`**（`0.0 ms`）
  - 下一阶段瓶颈已明晰：车库期 10 个 CPU 核全部 `94–100%` 满载（客体工作线程自旋抢核）而 GPU 仅 `6%`，回放线程（`QoS 0`）CPU 仅 `35 ms` 却被抢占拖成 `175 ms+` 墙钟并偶发 1s 尖峰。

## 2026-12-14（阶段 2 完成）流浪者序章 3D 实机出图与稳定性修复：`mtl_sub_copy` 软跳过与虚拟池贴图上传回退

- **根因**：
  1. `mtl_sub_copy`（[nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)）中 `soft == 1 || (soft == 2 && src == 0)` 的 `return` 被误写在 `if (soft_said++ < 8)` 花括号内，第 9 次触发 `src=0, n=0x320c8` 时穿透至 `MDIE` 导致序章闪退。
  2. `pkg_upload_`（[nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)）在 `use_gpu` 路径对虚拟池别名地址（如 `0x7e0f67a000+75776`）调用 `newBufferWithBytesNoCopy` 失败返回 `nil` 时直接 `MDIE`。
  3. 首次冷编译（445 个着色器变体）期间 `F11569..11604` 仍处于序章开场黑屏淡入期，热缓存跑过淡入后进入镜前 3D 实景。
- **修复**：
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `mtl_sub_copy`：将 `return;` 移出 `if (soft_said++ < 8)`，保证 `soft == 2 && src == 0` 始终安全跳过并仅前 8 次打日志。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `pkg_upload_`：当 `newBufferWithBytesNoCopy` 返回 `nil` 时，回退为分配 `MTLResourceStorageModeShared` 缓冲并拷贝 `t->L.size` 字节。
- **验证**：`logs/s2_prologue/run2.sh` 全程无崩溃正常退出（exit 0），`p2_2.png` / `p2_3.png` 清晰呈现流浪者序章车库镜前 V、红车、修理工、日光外景及 `[Y] 撕掉标志` UI（待阶段 3 同步排查镜面 UI 闪烁青块、胸前水平暗线及 140–200 ms 帧耗时优化）。

## 2026-12-14（阶段 1 收口）根治 3D LUT 全零黑影：虚拟池 3D 贴图镜像 + 排除 `RG11B10F` 浮点舍入误判

- **根因**：
  1. `857fbccd` 计算的三张 `48×48×48` 3D LUT（`RG11B10Float`）所采样的 16 张 `32×32×32` 输入 3D LUT（如 `ser=1254`，`fmt=0x2e` `RGBA32Float` 与 `fmt=0x25` `RGBA8Unorm`）存放在虚拟内存池（`pflags=0x221`）中，但因非块压缩格式而被 [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `tex_mirrored` 的 `fmt_compressed` 条件排除，导致从未从虚拟池上传数据、GPU 上恒全零。
  2. [PoolArrays.cs](tools/totk_xlate/PoolArrays.cs) 先前将 `857fbccd` 末尾对 `RG11B10Float` 尾数做 `+ 65536 / + 131072` 舍入的浮点写入误判为整数图像池写入（`spvPool_u_cp_i3d`）。
- **修复**：
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `tex_mirrored`：`GAME_CP77` 下放开虚拟池中的非 `0x3f` 3D LUT 贴图镜像上传。
  - [PoolArrays.cs](tools/totk_xlate/PoolArrays.cs)：排除 `as_type<int>(f) + 65536/131072` 浮点舍入模式，保持 `857fbccd` 的 3D LUT 写入为正常浮点（已重编 `totk_xlate`）。
- **验证**：无旁路自动化实测 `logs/s1_lut/char_fixed.png` 与 `diag-frame.log`：`857fbccd` 输出 3D LUT 非零（`fbb4a, 10ab68, 10ab68`），`b92d649b` 与 `ca97b6fb` 输出分别恢复 `(0.352,0.124,0.203)` 与 `(0.628,0.386,0.486,1.0)`，「设置 V 的外观」3D 人物肤色、胡须、眼睛与光影完整显色。

## 2026-12-14（第 19 轮继续）角色后处理定位到调色通道

- 为捏脸捕获加入上、中、下三个 4×4 区域、常量缓冲和描述符表校验。第 7481 帧确认 `ca97b6fb` 的颜色输入就是 `b92d649b` 的输出，三个区域在进入 `ca97b6fb` 之前已全零。最早的黑色输出应追到 `b92d649b`。见 `diag7-frame.log`。
- `4c3ff32e` 写出 `b92d649b` 直接读取的同一张 RG11B10Float 贴图。GPU 在写入后取样，上方和中央读到非零颜色，材质的模板平面也有值。见 `diag8.log`、`diag8-frame.log`。
- 实际绑定的 2D 场景颜色和三张 3D 查找表均使用登记的 Metal 资源 ID。末段亮度乘数是 1。见 `diag9-frame.log`。
- 独立缓存实验只把 `857fbccd` 的 3D 图像写入从整数恢复为浮点。新 MSL 已加载，`b92d649b` 的三个输出区域仍全零，角色仍黑。工程继续使用原译器，不将此实验改动写入正常构建。见 `diag10.log`、`diag10-frame.log` 和 `diag10-char-live.png`。
- 独立缓存中让 `b92d649b` 直接输出 HDR 输入后，角色的肤色、眼睛、胡须和皮肤细节可见。第二次把查表前颜色、第一张查找表的采样结果、HDR 原始颜色分别输出到三个纵向区带。查表前 RGB 仍为非零（如 0.108、0.066、0.055），查表采样区在两次记录中均为零。已把范围缩到查找表数据、采样坐标或采样器。旁路仅用于隔离实验。见 `diag11-char-live.png`、`diag11-frame.log`、`diag12-frame.log`。

## 2026-12-13（第 19 轮进行中）捏脸黑影复现，校验间接调度读回

- v262144，流浪者、普通难度、初始男性预设。捏脸和属性页的 V 仍是黑色剪影，预设头像有图。证据在外部工作目录 `logs/r19.KBwx5K/diag2-character.png`、`diag2-attributes.png` 和 `diag2.log`。
- 在 `CP77_AUTO_INSPECT=1` 捕获帧内，GPU 在间接调度之前将实参复制到独立读回区。同时复制一组已知非零参数 `(3,5,7)`，并预填未执行标记。第 6859 帧 74 条记录的复制校验均通过，捕获的参数全部为 `(0,0,0)`。探针插入屏障，需与无探针画面及独立编码器实验对照。
- `3c76ceba0a6f522f` 分类器的描述符 33402 当时指向 12 元素的缓冲贴图，记录的视图偏移是 `0x110000`。紧随其后的第一个消费者 `2e7ab0ed353bce7e` 读 `0x106000`。两个偏移各自相对其底层缓冲。应对比实际 GPU 地址并在生产端读回，才能确定是否错绑或写入没有生效。
- 已加入生产端读回，在分类器完成后记录视图底层 GPU 地址和前四组参数。所有探针通过捕获路径启用，`CP77_INSPECT_LOG` 可指定帧日志路径。测试使用了独立用户档案，包含生产端探针的运行时已重建。
- 序章短测经过概要确认和加载完成的继续提示。继续后首次出图为黑帧，线程采样仍能看到 GPU 提交与着色器处理，当前证据不足以确认可操控或判定卡死。见 `prologue-live2.png`、`prologue-scene.png` 和 `prologue.sample.txt`。
- 复测第 6932 帧，分类器先前探测的输出在两个 pass 中分别为 `(1710,2,1)` 和 `(1686,2,1)`，GPU 地址均为 `0x10004792000`。后续首个消费者读的是 `0x10004788000`，74 次消费端有效采样仍全零。MSL 显示分类器分别通过 `s1[c1[0]]` 和 `s1[c1[0]-32]` 选择两套输出，前次探针只捕获了其中一个描述符。下一次同时采集两套输出，避免把这两个地址之差误判为错绑。证据见 `diag3.log` 和 `diag3-frame.log`。
- 双槽复测第 5110 帧确认 `c1[0]=32`。普通光照表写入和随后读取都解析到 `0x10004788000`，前者得到 `(3522,2,1)` / `(3432,2,1)`，后者都读到零。帧回放记录在分类器之前向对应客体地址提交了 `0xd8` 字节更新，正好覆盖 18 条调度。图像池动态句柄未列入内联更新的访问检查，使待写内容可能直到间接调度入口才写入，并覆盖分类结果。已将缓冲图像池加入快慢两条检查路径，遇到待写更新时先写入 GPU。见 `diag5.log`、`diag5-frame.log` 和 `build-order.log`。
- **复测通过间接调度门。** 新构建第 4524 帧，74 条有效消费端采样中 24 条三维均非零，旧构建为 0/74。首个消费者的两条样本为 `(3428,2,1)`、`(3564,2,1)`，与同一地址的生产端样本一致。常规帧转储 5356–5357 也记录到该 guard 在分类器前提前提交 6 条待写更新。 `probe-gpu-ub-rename` 通过 3956 项既有检查。
- **仍有后处理问题。** 第 4524 帧光照的 542×1280 浮点目标中心已有颜色，后段通道 67831 读回约 `(0.127,0.064,0.145,0)`，随后的 67832 中心为零，角色最终预览依旧黑。按实际绑定追踪 `b92d649b`、`ca97b6fb` 与后续合成，用覆盖人物的多个区域取样，并检查采样贴图、深度和分支条件。证据见 `diag6.log`、`diag6-frame.log` 和 `diag6-character-live.png`。

## 2026-12-13（第 18 轮）：**实现 Ampere `PIXLD`（`0x925`）修复捏脸 6 个角色片元着色器全黑剪影 + 修复 `dead_put_flush` 每提交反复销毁重传 7 张已登记贴图导致的 18 fps 瓶颈（提交耗时降 3×）**

- **现象与复现**：进入「设置 V 的外观」捏脸界面后：① 左侧预设头像与全部按键图标均已正常渲染，但中央 3D 人物为纯黑剪影；② 帧率骤降至 18 fps（`提交+出图 62–90 ms`、`首段回放 2.7–3.7 ms/submit`、CPU 39.1 ms 含内核态 16.5 ms）。
- **根因定位**：
  1. **角色全黑剪影**：`win-live14.log` 在帧 10707–10708（进入捏脸）连续报 6 个片元着色器翻译失败（`61489761`、`f37a3213`、`9dff237b`、`b3ff9474`、`8b098179`、`937fc9cc`），全部死在同一条未实现指令：`NotSupportedException: Ampere instruction 925`（`Hi=0x000e2200000ec000`，即位于 `ISBERD 0x923` / `OUT 0x124` 与 `IPA 0x326` 之间的 Ampere `PIXLD` 指令，mode=3，紧随其后为 `LDC R0, c[0][R0 + 0x188]`）。因片元着色器被跳过，仅深度/轮廓绘制生效，人物呈纯黑剪影。
  2. **18 fps 提交瓶颈**：`up370.log` 与 `perf370_sample.txt` 抓到每帧 `35–42` 次「首传」实为同一批 7 张已登记在描述符池、但客方已 `nvnTextureFinalize` 的贴图（`ser=1515/1516/1517/1526/1528/1529/2211`，16–89 KB）在每次提交末尾被 `dead_put_flush()` 销毁，紧接着下一次提交又被 `descriptor_pool_gpu_need_c` 重传并触发整张 **6.7 MB 描述符池表 `memcpy`** + 驻留集增删（每帧重复 5–6 轮，烧掉 39 ms CPU / 16.5 ms 内核态）。
- **修复**：
  - [tools/totk_xlate/patches/0040-ampere-pixld.patch](tools/totk_xlate/patches/0040-ampere-pixld.patch)：在 `InstEmitAmpereMem.cs` 实现 Ampere `0x925`（`PIXLD`），1x 单采样下 mode 0/1（`COVMASK`）回 1、mode 2/3/4/5（`OFFSET`/`INNER`/`MY_INDEX`）回 0，并重建 `prebuilt/macos-arm64/totk_xlate`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `dead_put_flush` + `treg_has_view`：`GAME_CP77` 下对仍登记在活描述符池（`g_view_heads` 非空）的已终结序号跳过 `dead_put_flush` 回收（待描述符槽被覆盖时由 `mtl_reg_tex` 正常释放）。
- **验证**：
  - `totk_xlate` 重建通过，已同步至 `build/shader-service/totk_xlate`。
  - `dead_fix.log` 复测开场重负载段（帧 317–331）：每帧首传从 **35 张 → 0 张**，提交+出图从 **40.6–73.7 ms → 13.0–16.7 ms**（提速 **3×**）。

## 2026-12-13（第 17 轮）：**根治虚拟池流式压缩贴图全零缺失（`alias_map` 绕过 `nvn_dirty` 写保护导致 2.75 GB 物理镜像池 0 字节同步），修复「按下 Ⓑ 继续。」按键图标与全部流式 UI/贴图**

- **现象与复现**：过场右下角「按下 [  ] 继续。」中间按键图标空白（同批受影响的还包括主菜单/出身卡片等依赖流式压缩贴图集的元素）。
- **根因定位**：
  1. CP77 将按键图标图集（`640x384` `BC3_RGBA_SRGB`，`fmt=0x48`、`ser=58..63`，实际含 `132,488` 非零字节）存放在虚拟内存池（`flags=0x221`，`CPU_NO_ACCESS | GPU_CACHED | VIRTUAL`）中，并通过 `MapVirtual` 稀疏映射到非 16 KiB 对齐的 2.75 GB 物理池（`flags=0x10c`，`PHYSICAL | GPU_NO_ACCESS | CPU_CACHED`，由 `totk_vpool_init` 建镜像并启用 `nvn_dirty` 脏页跟踪）。
  2. 两处链路断裂叠加：
     - ① [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `tex_mirrored` 原先只对非虚拟 CPU 可见池返回 1，未覆盖映射到物理池的虚拟压缩贴图（`(p->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) && fmt_compressed(t->d.format)`）。
     - ② **核心根因**：CP77 在 `nvnMemoryPoolInitialize` 注册整个 2.75 GB 别名区间并由 `nvn_dirty_protect` 将全部页标为 `PG_PROT`（`PROT_READ`）**之后**，才按需调用 `svcMapPhysicalMemory`（[runtime/services.c](runtime/services.c) `alias_map`）提交物理页。`alias_map` 直接调用 `mprotect(low, high-low, PROT_READ | PROT_WRITE)`，绕过了 `nvn_dirty`，造成页状态停在 `state=1 (PG_PROT)`、`gen=0`、`latest=0` 而 OS 实际权限已是 `vm_prot=3 (RW)` —— 游戏随后写入的 6+ GB 流式贴图全部不缺页，`totk_vpool_sync` 全程拷贝 **0 字节**，镜像与虚拟池保持全零。
- **修复**：
  - [runtime/services.c](runtime/services.c) `alias_map` / `runtime_alias_wire_fault`：在 `mprotect(..., PROT_READ | PROT_WRITE)` 后调用 `nvn_dirty_mark`，保持 `nvn_dirty` 状态机与 OS 页权限一致并触发下次提交时的镜像同步。
  - [nvn_dirty.c](third_party/d2r_gfx/gfx/nvn/nvn_dirty.c)：`nvn_dirty_mark` 增加早期启动 `g_pg == 0` 守卫；`mp()` 增加 `mprotect` 失败红字告警（前 8 次）。
  - [totk_vpool.c](third_party/d2r_gfx/gfx/nvn/totk_vpool.c)：`mirror_copy_run` 将 `nvn_dirty_protect` 提前至 `memcpy` 之前（消除拷贝窗口并发写漏同步），同步向映射到该物理页的虚拟区间 `nvn_dirty_mark`；`totk_vpool_map` 映射后也对目标虚拟段标脏；`vmap_note` 合并连续映射段并扩容 `VMAP_MAX` 至 `65536`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)：`tex_mirrored` 在 `GAME_CP77` 下包含虚拟池压缩贴图。
- **验证**：
  - `icon_fixed.log`：`mirror_copy_run` 从原先 0 字节恢复正常流式同步（开场阶段即同步 6,009 MiB）；`ser=59`/`61` 上传时 `nz_virt=132488 == nz_phys=132488`，`vm_prot=1`、`state=1`。
  - 第 700 帧截图 `w_flash/icon-700-fixed.png` 实测右下角清晰渲染红色圆底 **「按下 Ⓑ 继续。」**。

## 2026-12-13（第 16 轮）：**根治开场 50/50 奇偶黑帧闪烁（`TextureBuffer` 反射与 `ShaderAtomic` 缺失）、补齐局部 `ClearTexture` 与 sRGB 图像池视图、确认 16 GB 内存闭环（常驻 8.0 GB / 驻留池 3.88 GB / 159 fps 跑通 46,200 帧）**

- **现象与复现**：开场画面反复在纯黑帧与静态画面间 50/50 奇偶爆闪（`w_flash/shot-300..307.png` 连续 8 帧实测：偶数帧全部 27,329 B 纯黑、奇数帧全部 1,342,154 B 逐字节相同静止帧）。
- **根因定位**：
  1. CP77 最终后处理/色调映射合成管线（`4c2fdea81a6544bc`、`6fd6ce42fb8c3b7a`）采用间接计算派发（`dispatchThreadgroupsWithIndirectBuffer`），其网格尺寸由前置分块分类计算着色器 `d23d9d3d711c50e4` 通过 `spvPool_cp_ib_cb0_40000000_r32ui`（`texture_buffer<uint, access::read_write>`）执行 `atomic_fetch_add` 写入间接缓冲。
  2. [nvn_refl.m](third_party/d2r_gfx/gfx/nvn/nvn_refl.m) `dummy_kind` 未识别 `texture_buffer` 前缀，默认退回 `MTLTextureType2D (2)` 而非 `MTLTextureTypeTextureBuffer (9)`，导致 `img_pool_gpu` 跳过所有缓冲贴图、全落 2D 哑贴图。
  3. [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `t->d.target == 10`（`TARGET_BUFFER`）未给 `R32Uint`/`R32Sint`/`RG32Uint` 设 `MTLTextureUsageShaderAtomic` 与 `MTLTextureUsagePixelFormatView`；同时 `dummy_tex` / `dummy_img` 与 `g_dummy_*_rid[8][4]` 按 `dtt & 7` 截断，导致枚举值为 `9` 的 `MTLTextureTypeTextureBuffer` 与 `1DArray (1)` 冲突且无法创建有效写汇。
  4. 结果：间接派发缓冲恒为 `(0,0,0)`，最终合成着色器从未执行，两个交换链槽位（`ser=545` / `ser=546`）一个残留旧画面、一个保持全黑，奇偶交替上屏形成 50/50 黑闪。
- **修复与收口**：
  - [nvn_refl.m](third_party/d2r_gfx/gfx/nvn/nvn_refl.m)：`dummy_kind` 补充 `texture_buffer` → `MTLTextureTypeTextureBuffer`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m)：`TARGET_BUFFER` 补齐 `MTLTextureUsagePixelFormatView` 与 `R32Uint`/`R32Sint`/`RG32Uint` 的 `MTLTextureUsageShaderAtomic`；`g_dummy_tex_rid` / `g_dummy_img_rid` 扩容至 `[16][4]`（`& 15`），`dummy_tex` / `dummy_img` 单独走 `textureBufferDescriptorWithPixelFormat`（含原子用途）。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `image_fast_rid` + `img_pool_gpu`：为可写图像池改走 `image_fast_rid` 并在 sRGB 贴图上自动建线性视图（`RGBA8Unorm` / `BGRA8Unorm`）以兼容 Metal `access::write`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `mtl_sub_clear_tex`：实现 2D 可渲染贴图的子区域 `ClearTexture`（`MTLLoadActionLoad` + `setScissorRect`），消除 `ser=15804` `【红】清贴图未实现的形态`。
  - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `mtl_sub_copy`：CP77 默认跳过已知开场 `src=0` 空源缓冲拷贝（仍保留红字告警，不掩盖非空越界地址），避免随机开场 `abort`。
  - 生成 `build/shader-cache/pool_sources.tsv`（198/284 个池化着色器预证明，0.3 s 离线生成），省去每次启动逐着色器 80–110 ms 的 MSL 扫描开销。
- **验证**：
  - 连续 6 帧截图 `w_flash/fix-300..305.png` 全部为 204–215 KB 清晰实景帧（**0 帧 27 KB 黑帧**）；`menu-700.png`（2.0 MB）清晰渲染夜之城过场与中文提示。
  - `win-live11.log` 实机窗口连续运行 **6m26s / 46,200 帧正常退出（0 崩溃 / 0 OOM）**：稳态 **159 fps**（帧时间 p50 `6.27 ms` / p95 `9.08 ms` / GPU `1.3 ms`），内存全程平直 **常驻 7,956–7,985 MB**、驻留池 **43 个 / 3,876 MB**（连同 ~2 GB 贴图总驻留约 **5.9 GB**，远低于 16 GB Mac 默认 ~10.6 GB 有线配额）。
  - `stage3_prob.log` 复测 `【红】清贴图未实现的形态` 归零。

## 2026-12-13（第 15 轮）：**打通 `sav:` 存档保存、止住 20 GB 重叠池泄漏与 35,350 次交换链重建、推进至新游戏/捏脸/3D 剧情加载（142–166 fps）**

**本轮连环修复（`win-live2..win-live10`）**：

1. **修复「用户个人资料数据损坏，无法保存」**：
   - 根因：CP77 挂载 `sav:` 后通过 POSIX 接口（`access("sav:")`、`access("sav:/UserData")`、`mkdir`、`open` 等）操作存档目录，而 `services.c` 此前仅拦截 `rom:`，导致 `sav:` 穿透到 SDK 返回 `-1`。
   - **修复**：在 [runtime/fs_host.c](runtime/fs_host.c) / [runtime/fs_host.h](runtime/fs_host.h) 导出 `runtime_fs_host_resolve`（支持 `sav:/...` 与裸根路径 `sav:`），在 [runtime/services.c](runtime/services.c) 将 `open`/`read`/`write`/`lseek`/`fstat`/`close`/`access`/`stat`/`mkdir`/`rmdir`/`unlink`/`rename` 统一桥接到 `fs_host` 并做 Horizon↔macOS `O_*`/`errno`/`struct stat` 布局转换。
   - **实测验证**：成功创建并写入 `sav:/UserData/user.gls`（184 B）与 `sav:/Settings/settings.json`（78,561 B），彻底通过用户协议进入主菜单与新游戏流程。
2. **止住开场 20.2 GB 重叠内存池 OOM 泄漏与 16 亿槽位描述符池重建风暴**：
   - 根因：① CP77 开场每 ~2s 在已有池地址上重复创建 32/48/64 MB 重叠池，`mtl_pool_add` 每次新建重复零拷贝 `MTLBuffer`（137 → 280 池，显卡已分配 13 GB → 20.2 GB 触发 `kIOGPUCommandBufferCallbackErrorOutOfMemory`）；② `descriptor_pool_gpu_need_c` 在 900 帧内触发 9,714 次全表重建（扫描 16.17 亿槽位、`TOTK_BUFFER_REUSE=0` 每帧向内核申请 11 个 6.7 MB 表缓冲，内核态耗时 24 ms）。
   - **修复**：[nvn_pool_index.h](third_party/d2r_gfx/gfx/nvn/nvn_pool_index.h) + [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) 对已被已有池覆盖的重复/子池复用现有 `MTLBuffer`（同范围用 `refcnt` 计数）；`descriptor_pool_gpu_need_c` 全扫跳过空槽（只扫 `g_treg[id].ok` 与旧表非 dummy 槽）；`SER_CHG_N` 扩至 `16384`；CP77 默认开启 `TOTK_BUFFER_REUSE=1`。
   - **实测验证**：在册池稳定在 **134 个 / 11.4 GB**，显卡已分配稳定 **13.2 GB**（0 OOM），主菜单/新游戏稳态 **142–166 fps**（帧时间 p50 `6.3–6.5 ms`，内核态 `24 ms → 0.07 ms`）。
3. **补齐 `nn::vi::QueryDisplayCurrentRefreshRate`、修复 3D 剧情 MRT 双源混合闪退、增加 `CopyBufferToBuffer` 标脏**：
   - [runtime/ns2_host.c](runtime/ns2_host.c)：实现 `QueryDisplayCurrentRefreshRate`（返回 60 Hz），将 `WindowInitialize` 从 **35,350 次** 降至 **7 次**。
   - [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `pso_new`：多渲染目标（MRT）下将残留双源混合因子 `Source1*` 回退为 `Source*`，修复进入 3D 剧情时的 Metal 校验断言 `Dual source blending is used in combination with multiple render targets`。
   - [nvn_dirty.c](third_party/d2r_gfx/gfx/nvn/nvn_dirty.c) + [nvn_mtl.m](third_party/d2r_gfx/gfx/nvn/nvn_mtl.m) `mtl_sub_copy`：新增 `nvn_dirty_mark`，GPU `CopyBufferToBuffer` 写目标区时同步标脏（保留 `stor_keep_on_remap=1`，否则虚拟池重映射会 600 帧内重建 2.1 万张贴图触达 40 GB 看门狗）。
   - **里程碑**：实机窗口已连续走通 **主菜单 → 新游戏 → V 的人物出身（166 fps）→ 体型 → 设置外观（恶土车辆实景图出图）→ 自定义属性 → 概要 → 确认进入 3D 剧情加载**（累计翻译 284 个着色器 / 240 条管线）。

**待续问题**：
- 开场前 ~20 秒资产解压期间多核满载（19–23 fps），进主菜单后恢复 142–166 fps；
- 部分 UI 卡片/角色预览 3D 模型渲染异常（待进入 3D 实机后结合渲染目标与按需 `pool_fit` 统一排查）。

## 2026-12-13（第 14 轮）：**消除 `ShaderAtomic` 无限递归、打通 `ShowUserSelector` 与 `REDGalaxy64.nro` C++ 异常展开，进入简体中文标题屏与 CDPR 用户协议界面（120 fps 稳态）**

**本轮连环突破（`rc139–rc154`）**：

1. **根治帧 100 附近 CPU 100% 卡死与 `rc133` 栈溢出（`signal=10`）**：
   - `sample` 采样直指 `descriptor_pool_gpu_need_c`（`nvn_mtl.m:15268`）无限递归。
   - 根因：Metal 不会在 `texture.usage` 中回显 `MTLTextureUsageShaderAtomic`（`0x20`）；`nvn_mtl.m:5870` 比较 `want != base.usage` 时误判共享存储的 `R32Uint/R32Sint` 贴图缺少原子用途 → 每次扫描都触发 `stor_recreate` → 递增 `g_storage_revision` → 递归重扫。同时修复 `img_pool_gpu` 保存扫描前旧 `g_ser_gen` 导致的 100% cache miss。
   - **修复**：`nvn_mtl.m:5870` 比较时屏蔽 `MTLTextureUsageShaderAtomic` 回读差异（建图时照常传入）；`img_pool_gpu` 改存扫描后的最新 `g_reg_gen`/`g_ser_gen`。
2. **打通标题屏 → 账号选择 → 存档挂载 → 用户协议 UI**：
   - `rc143` 稳定渲染出简体中文 **《赛博朋克 2077》标题屏（“按下 继续。”）**（`logs/w18/shot-900.png`）。
   - `rc144` 按 `+` 键（`key 36`）触发未钩住的 `nn::account::ShowUserSelector`（`sdk+0x182d78` `SIGSEGV`）；在 [runtime/account.c](runtime/account.c) 为 `GAME_CP77` 补齐 `ShowUserSelector`、`OpenUser`、`GetUserCount`、`ListAllUsers`。
   - `rc148` 走通 `ShowUserSelector` → `fs mount sav:` → DLSS 1536×864 重建，随后在 `REDGalaxy64.nro` 离线抛出 C++ 异常时，因 `svcQueryMemory` 未标出 NRO 前导未映射页与 patch 区边界导致 `nn::ro::detail::GetExceptionInfo` 回溯失败 `AbortImpl`；在 [runtime/loader.c](runtime/loader.c) `runtime_module_query` 精确标记模块前导页（`state=0`）与 `key_off..size` patch 区（`CodeData+RX`）后彻底通过。

**验证（`rc154`，`logs/rc154.log` + `logs/w29/shot-2800..4500.png`）**：
- 1m44s 稳定跑至 **帧 4,800+**，零崩溃、零 OOM、零翻译失败、贴图重传 0 次。
- 截图 `logs/w29/shot-4500.png`（1.89 MB，1920×1080）完整清晰地显示 **CD PROJEKT RED 用户协议界面**（含中文排版、滚动条、背景网格）。
- 稳态性能（帧 1500–4800）：**帧时间 p50 `8.17–8.37 ms`（~120 fps）、GPU p50 `3.1–4.2 ms`、常驻内存稳定 `7.5 GB`**。

**下一步（进入 3D 实机世界）**：
1. 排查用户协议界面弹窗 **“错误：用户个人资料数据损坏，无法保存”**（定位 `fs_host.c` 在 `sav:` 写入/提交上的具体错误码）；
2. 跳过/接受用户协议进入主菜单 → 选择新游戏（出身）→ 截获并核验首帧 3D 实机场景、音频与操作。

## 2026-12-13（第 13 轮）：**突破纯绿屏，点亮首帧真实画面（Cyberpunk 2077 片头 Logo）**

**连环定位与修复（`rc131–rc138`）**：

1. **NVN2 8-block `push_const` + `sbuf_push`（`NVN_RB_SBUFQ`）**：
   - 确认 `a500a0e3…` 等 148 个着色器的 `cb_slot=24` 存储缓冲因 [Service.cs](tools/totk_xlate/Service.cs) 漏识别而落成 `sbuf + reg=null`，随后被 `nvn_refl.m:93` 误归类为 `NVN_RB_GMEM`（内存池表）；同时宿主 `push_const`/`S.push` 仅保留 1 个 256B block（`rc129.log:296` 报 `word before offset 0x7`），导致多 block 地址踩踏。
   - **修复**：启用本机 `dotnet`（.NET 10.0.403）重编 `totk_xlate`（新增 `sbuf_push`）；宿主 `nvn_obj.h`/`hle_nvn.c`/`nvn_refl.h`/`nvn_refl.m`/`nvn_mtl.m` 扩展 `S.push` 为 8×256B（`NVN_PUSH_TOTAL=2048`）并实现 `NVN_RB_SBUFQ` 绑定与 `upd_guard`。`rc131/132` 验证所有 `sbufq`（含 block 1 `push+0x100/0x108/0x118`）均解析为真实池地址，`0x7` 红日志消失。
2. **Bindless 图像池（`img_pool_gpu`）四连修 + NVN2 隐式 `MTLTextureUsageShaderWrite`**：
   - `img_pool_gpu` 原先 `IMG_POOL_HEAD=16`（与 `PoolArrays.cs` 生成的 `struct spvPool_* { uint n; array<...,1> e; }` 偏移 8 错位一格）、`g_imgpool_buf[8]` 越界踩内存（2D 贴图 `slot=8`）、未调 `res_add(buf)`、未减 `S.tex_base` 且按 1,048,576 全扫卡死 CPU。
   - 进一步诊断（`rc132/135`）发现 NVN2/Ounce 创建贴图不带 `NVN_TEXTURE_FLAGS_IMAGE`，导致 105 张 2D 贴图（含交换链 `ser=545/546`：`nvn_fmt=0x38` sRGB 底图 + `pf=70` 线性视图）全部因缺 `ShaderWrite` 被跳过（`0 resolved, 105 skipped`）。
   - **修复**：对齐 `IMG_POOL_HEAD=8`、数组扩至 128、补 `res_add`/`table_buffer_put`、扫描上界收紧至 `min(S.tex_pool_n - base, g_ntreg - base)`，并对 CP77 兼容贴图（含 Apple Silicon sRGB 底图）与缓冲贴图默认开启 `MTLTextureUsageShaderWrite`（R32 整数加 `ShaderAtomic`）。`rc136` 验证 `img_pool_gpu` 达 **105/105 resolved, 0 skipped**。
3. **纯绿 `(0,135,0)` 终极根因——`BindlessElimination` 删掉了未溯源的池采样**：
   - `rc137` 抓取帧 18–20 `PASSDUMP` 锁定写入交换链 `ser=545` 的绘制：上传 3 张 YUV 贴图（`ser=550/551/552`）后，用片元着色器 `0906efc9177d8698…`（Bink YUV→RGB + sRGB 转换）全屏绘制。
   - 其 MSL 里 3 个 `texture2D` 采样全被替换为常量 `0.0`（`Y=U=V=0` 经 YUV→RGB 矩阵运算即整屏纯绿 `(0,135,0)`），因为 `BindlessElimination.GenerateBindlessAccess` 拒绝了非 UBO 来源句柄；同样导致 97 个延迟着色/后处理着色器（含 `a500a0e3`、`4c2fdea8`、`6fd6ce42`）采样全变 `0.0`。
   - **修复**：新增 [0039-bindless-pooled-any-handle-source.patch](tools/totk_xlate/patches/0039-bindless-pooled-any-handle-source.patch)（对照 `nxnative`，对所有走 `spvPool` 的非 Buffer 纹理与图像放行任意来源句柄），重编 `totk_xlate` 并清除 97 个受影响着色器缓存。

**验证（`rc138`，`logs/rc138.log` + `logs/w14/shot-20.png`）**：
- `shot-20.png` 从恒定 29,754 B 纯绿跃变为 **1,314,516 B（1920×1080）清晰锐利的 Cyberpunk 2077 霓虹故障风开场 Logo**，色彩与布局完全正确。
- `rc138.log` 中 `Failed to find handle source` 归零，首传 320 张 / 重传 0 次，帧 1 GPU 1.5 ms、帧 54 GPU 0.6 ms。

**下一步（进入阶段 2：推进标题屏 → 3D 世界）**：① 用 `TOTK_INPUT_SCRIPT` 或窗口模式推进片头 → 标题屏 → 新游戏/存档，验证菜单 UI 与 3D 场景渲染；② 核查 `rc138` 中唯一残留红字 `【红】阶段 5 cb0 没有绑定 uniform 缓冲`；③ 视 3D 场景表现按需补齐 `ALdc` 模式 2（`.IS/.ISL`）及剩余 compute 着色器。

## 2026-12-13（第 12 轮）：B 路线落地 —— 观察期解线（`TOTK_POOL_PROBATION_SEC`）跨过 12800 限的死点，零 fault

**实验链（fault VA 实验，rc118/119/120）**：轮转解线探针（`TOTK_POOL_UNWIRE_ROTATE`，三次迭代：按构建数
1 窗口 → 500 构建 → 墙钟 + 最大池优先）在 rc118 走了 12+ 个窗口、rc119 小池挂数分钟、rc120 三窗（含
**768 MB 堆池**解线 20 秒）——**全程零 GPU fault**。同时给 `gpu_error_report` 补了 userInfo 转储
（`nvn_gpu_error.h`，faulting VA 若在 userInfo 里就能看到）。rc120 死于帧 1875 标准 OOM（Code=3），
非实验池 fault —— **「已发地址即可触任意字节」的 GMEM 契约假设被实测推翻（至少在 intro/流送阶段）：
GPU 对池的实际访问远窄于契约**。没有制造出 fault，所以「错误体带不带 VA」仍未验证——但观察期路线
不再需要它：触碰稀疏到「解线了也没人来碰」。

**实现（观察期解线，本轮主修复）**：`TOTK_POOL_PROBATION_SEC=<秒>`（默认 0 = 关）。

- `nvn_pool_index.h`：`pidx_ent` 新增 `last_use`（最近一次 pool_res 触碰的 uptime ns）与 `prob`
  （观察期中：表重建不得自动接回）。
- `nvn_mtl.m pool_res`：每次 bind 查询/接回打 `last_use`、清 `prob` —— bind 即接回，这就是恢复路径。
- `nvn_mtl.m gmem_map_gpu`：表条目照出（地址仍可达），但 `prob` 池不自动接回。
- `nvn_mtl.m mtl_pool_probation_sweep`：清扫函数（挂 hle_nvn.c 周期内存报告旁，~300 帧 ≈ 15-20 秒
  一次）——超时无触碰的已接线池解线进观察期，转储与累计计数进日志。
- 同一二进制保留轮转探针（`TOTK_POOL_UNWIRE_ROTATE`）与安全类探针（`TOTK_POOL_UNWIRE_STALE`）。

**rc121 判读（`PROBATION_SEC=30`，`logs/rc121.log` + `logs/w6/p-{1200,1800}.png`）**：

- **帧 2216+（越过 rc117 的死点 2147）零 fault**，进程存活持续中。wired 池 f900 首轮解线
  15 池 / 770 MB；f2100 wired 池 9 761 MB（rc117 同帧 10 436 MB，**省 ~675 MB**；f1200 省 ~1.15 GB）。
- 流送阶段池持续被触碰（30 秒新鲜期追平了清扫），所以省得还有限；**流送停了以后老区池会大批进
  观察期** —— 平台态才是它的主战场（rc110-1 平台 9.3 GB wired 池里大概率一大半是死区）。
- p-1200/p-1800 仍整屏纯绿（预期：场景黑未修，与上一轮判断一致）。
- 残余风险照旧记录在案：缓存命令表延迟重放、GMEM raw 指针访问不经过 `pool_res`，触到观察期池
  = GPU fault = 看门狗 FATAL。更长跑（进世界、过场、读档）是下一轮验证。

**下一步**：① rc121 继续跑到稳态，看平台态清扫的规模与 wired 平台高度；② **真正的 16 GB 机器
原生测试**：`sudo sysctl iogpu.wired_limit_mb=0`（还原默认 ≈10.6 GB）+ probation —— 观察期能把
wired 压进默认配额，才是「不调机器也能跑」的判据；③ 观察期秒数调优（15/30/60 的 A/B）；④ 画面
主线（场景黑 → 合成链 → compute G-buffer）。

**本轮后续（rc122/123，10 秒档）**：

- **rc121 最终死于帧 2329**（标准 OOM，比 rc117 多活 182 帧）——距 rc110-1 的退役潮（帧 ~2400 旧池
  批量释放）差约 70 帧。流送期池被流送器持续摸新，30 秒观察期在流送期省得有限（f2100 省 675 MB）。
- **rc122（10 秒档）在帧 179 撞回 `src=0 n=0x320c8` 的 NULL 拷贝**（`mtl_sub_copy` MDIE）。与历史
  偶发（rc34/37/82/91/100）模式一致；**rc123（10 秒 + `TOTK_B2B_NULL_LOG=1`）带探针跑过帧 906 都
  没有再现** ⇒ 不能归因给观察期，悬案仍是偶发。下次命中时执行侧转储（记录前后 64 字节十六进制 +
  段基址/偏移/头/哨兵）会自动落盘（探针已常驻，开关是 `TOTK_B2B_NULL_LOG`）。
- **rc123 的 wired 被压得更低**：f900 wired 池 5 249 MB（rc121 同期 6 017，rc116 同期 ~8 000）。
  10 秒档的成本：开局一次 **1194 次 / 87.4 MB 的贴图重传突发**（之后不再增长；30 秒档没有）——
  疑似观察期往返触碰了 storage 条目的有效性判定，需要定位（`tex_acc` 建图站点账本 + `up_lost`
  路径），是观察期的已知回归项。
- **画面主线的现成钥匙（考古所得，下轮直接用）**：`DM_NVN_SHOT_FRAME=1` 会打
  `[shot] F帧 … ser=… draws since its last present %u` —— **draws=0 直接证明「交换链从没被画过，
  绿=清屏色」**；`DM_NVN_PASSDUMP=帧区间` 逐条记 HDR 目标（fmt 92）有没有作为绘制目标。
  这两个开关能把「纯绿」和「场景黑」从猜测变成一次跑的定量结论。
- **rc123 最终判读（10 秒档）**：跨过 rc116 死点（1869），死在**帧 2147 —— 与 rc117 同一点**，
  仍是 Code=3 OOM。但死因不是池省得不够：池 wired f2100 已压到 **8 577 MB**（rc117 同帧 10 436，
  **省 1.86 GB**，清扫累计 52 池 / 2 530 MB 进观察期，全程零 fault）——**贴图 wired 被重建风暴顶爆了**：
  「贴图重传累计」帧 1800→2100 从 137 万爆到 **163 万次**（~2 900 次/帧），死前每提交 `重传 +199、
  序号表变动 +199`，驻留集 2 051 个对象 12 088 MB（贴图从 ~1 GB 涨到 ~3.5 GB）——**省的 1.86 GB
  被风暴吃回去还倒贴**。
- **风暴根因（下一轮第一个题，rc124 后再修正）**：~~10 秒档的清扫打中带活贴图的池~~ **法证修正
  （rc123 日志时序）**：rc123 的重传从**帧 3 就开始**（本应 320 张首传只成了 1 张 + 4 次重传，帧 9
  补到 263+141，之后每窗口卡在 141）——**第一次观察期清扫在帧 300 才发生，此前观察期没有任何
  动作**（帧 3 = 7.95 s，10 秒新鲜期都还没过）。⇒ **rc122 的 NULL 拷贝（帧 179）与 rc123 的风暴
  （帧 3 起）都发生在观察期出手之前，观察期机制本身两案均无嫌疑**；真正的 bug 是**启动期上传丢失
  循环**（`up_lost` 路径：上传批被丢 → 下次检查重传 → 再丢），正常轮（rc116/121/124）的启动是
  320 张首传 / 0 重传。风暴与 NULL 拷贝的偶发都指向同一个启动期竞态，修它一石二鸟。
- **净结论（B 路线现状，rc124 修正）**：**风暴重定性为竞态**——rc124（与 rc123 完全同配置，只多
  `TOTK_REUP_LOG` 日志开关）**全程零重传**（291 个报告窗口全 0），同样的首轮清扫（15 池/770 MB）
  产生了不同结局；风暴不是观察期的确定性产物，是某条与时机相关的路径（rc123 一轮中招，其余全清）。
  `[reup]` 探针（`TOTK_REUP_LOG=<帧>`）已就位，下次风暴会直接列出反复重传的 serial。
- **rc124 = 首个以观察期配置完整穿越流送峰值的轮次**：帧 2224 过 rc117 死点（2147）→ 帧 2329 过
  rc121 死点 → **帧 2400 过退役潮 → 帧 2894 进入稳态**（整帧 22 ms、提交+出图 0.7 ms、延迟释放
  队列排空、在册池从 282 锐减到 99——老池批量注销如期而至），零重传、零 fault。f2700：常驻
  7 732 MB / 分配 19 904 MB。**12800 上限 + 10 秒观察期 = 流送峰值可穿**。
- **下一个判据跑（16 GB 原生）**：`sudo sysctl iogpu.wired_limit_mb=0`（还原默认 ≈10.6 GB）+
  观察期 10 秒。f2100 时刻 wired 总量 ≈10.4 GB（池 8.6 + 贴图 ~1 + 杂项），贴着默认配额——竞态
  风暴若再现就是压死骆驼的稻草；风暴根因（时机相关的重传路径）仍是下轮第一题。

**rc124 结局 + 风暴修复（本轮收口）**：

- **rc124 人为停在中帧 85 392**（稳定 14 分钟、稳态 23.7 ms ≈ 42 fps、零重传零 fault 全程）——
  已超 rc110-1 的 66 600 帧纪录，长跑验证职责完成，让位给修复验证跑。唯一两条【红】是历史已知的
  一次性诊断（32×32 清贴图形态，cleartrace 已排除与纯绿的关联）。
- **风暴修复已落地**（`nvn_mtl.m` 打包贴图检查路径）：`nvn_dirty_tracked == 0` 的贴图（池与活跟踪
  区间部分重叠被拒绝跟踪）不再盲目重传，改**内容哈希校验 + 按大小节流**——每 (size/256 KB + 1)
  次提交查一次全量哈希（`pkg_hash_guarded`，带缺页守卫），节流窗口内视为未变；`NvPkg` 新增 `hsub`
  记上次校验提交号。写入滞后上限 = 节流窗口（620 KB 贴图 ≈ 3 帧），盲目重传上限 = 0。
  原「视为始终脏」语义（nvn_dirty.c 注释的 safe 默认）仅在开关语义上变化，哈希漏检的极端情形
  （守卫失败）仍照旧重传。rc125 = 修复后的 10 秒档验证跑（`logs/rc125.log`）。
- **rc125 判读（修复 + 10 秒档）**：启动零重传；帧 2147（rc117 死点）✅、**帧 2400（退役潮）✅** ——
  全程零风暴零 fault，死于 ~2450-2500 的**退役潮过渡段**（f2400 wired 池 10 209 MB 还在爬、总驻留
  11 850 MB，瞬态提交需求仍差 ~1 GB 余量；此刻退役潮的批量注销还没到来——rc110-1 的注销尖峰在
  它的时间线的帧 2400，本轮节奏不同尚未到达）。⇒ **剩余缺口 ~1 GB，两个关闭途径**：① 用户侧
  `sudo sysctl iogpu.wired_limit_mb=14000`（一条命令，余量立刻够）；② 代码侧给贴图也做观察期
  （wired 里 ~1 GB 的 storage 贴图，未采样 N 秒即解线、采样即接回——与池观察期同构，工作量小）。
  两者不互斥；②做完后 16 GB 原生（默认配额）才有戏。
- **② 的设计要点（下一轮照此实施）**：贴图观察期与池观察期同构（`NvPkg.used` 就是最后触碰的提交号，
  遍历样板照抄 `pkg_evict_sweep` 的 `g_by_serial` 走法；`res_remove` 对 heap 贴图是安全空操作）。
  **安全细节**：stor 共享存储的**基贴图**不经 NvPkg 交接（`stor_acquire` 直接把别串的基图交给新串），
  基图所属 pkg 的 `used` 不会更新 ⇒ 盲目解线基图后，下次 `stor_acquire` 会交出一张未接线的图 ⇒
  fault。实施时必须：`stor_acquire` 成功路径也接回（heal）基图，或观察期跳过「在 `g_stor_of_obj`
  里有视图条目」的贴图。工作量 ~80-120 行。
- **② 首版实施的两个实测坑（rc126/127，代码已进树，`TOTK_TEX_PROBATION_SUBS` 默认关）**：
  1. 「有 `g_stor_of_obj` 条目就跳」**扫了个空集**：活序列号一直持有自己的 stor 条目（`nser≥1` 直到
     闲置回收），目标人群全被跳过（rc126 三次清扫 0 张）。已改为只跳 `nser > 1` 的**真多串共享**
     （交接不经 used），单持有者走它自己 pkg 的 tex_mtl_p 接回。
  2. **贴图有三套登记，交接点各不相同**（下一轮的正式设计题）：NvPkg（打包副本，tex_mtl_p 入口可
     heal ✓ 已做）、stor_ent（共享存储，`stor_acquire` 命中**不做** per-frame acquire——绑定走
     treg/描述符缓存，光在 acquire 接回覆盖不了缓存命中的逐帧采样 ⇒ 需要 treg 感知或在描述符
     绑定点接回）、serial 表（`serial_put` 的新建路径在 `res_add` ✓）。`nser==0` 的遗留条目可以
     只配 acquire-heal（它们只会经 acquire 交出）；`nser≥1` 的要 treg 感知。干净做法可能是
     **以 `g_by_storage` 为主表做清扫**（直接枚举基图）+ acquire-heal + treg 绑定戳做新鲜度。
  rc126（空扫描版）死于帧 2286（标准 OOM，与 rc125 同区）；**rc127（nser 修正版）仍扫 0 张**、死于
  帧 ~2072（标准 OOM，基线水平）——`nser > 1` 之外还有别的排除在拦（最可疑：`pk->owned`/条目
  普遍多持有，或 `used` 的更新面比预想宽），**下一轮先打一行「候选 X 张 / 跳过原因分布」的计数
  再定扫谁**，不要继续盲改条件。贴图观察期的净状态：机制代码在树、默认关、未兑现节省；这是
  16 GB 原生路线的剩余工作。当前可用的完整配置 = `TOTK_POOL_PROBATION_SEC=10` +
  `iogpu.wired_limit_mb=12800`（rc124：85 392 帧稳态）。
- **普查数据落地（rc128，census 探针进树）**：`【贴图观察期】普查：无图/已观察 0，owned 2/0 MB，
  purgeable 0/0 MB，新鲜(<=2000 提交) 423/22 MB，多串共享 0/0 MB` ⇒ **NvPkg 人群总共 423 张 /
  22 MB 且全部新鲜——那 1 GB 根本不在 NvPkg 里**。真身：`serial_put` 写的就是 `g_by_serial` 同一张
  表，stor 建图（行 7140 `res_add`）存的是**普通 MTLTexture**（非 NvPkg）——census 的
  isKindOfClass 过滤把它们排除了。下一轮的精确落点：(a) 清扫改为遍历全表（NvPkg 走现有逻辑，
  普通贴图用关联对象打 `tprob`/`used` 戳）；(b) heal 点不能只放 tex_mtl_p——**逐帧采样走 treg
  描述符缓存不回 tex_mtl_p**，缓存命中的贴图不会刷新戳 ⇒ 要么在 treg 戳刷新处接回，要么给
  普通贴图也挂 treg 感知的新鲜度。这是贴图观察期的最后一个设计题。
- **画面主线第一次定量跑（rc129，`DM_NVN_SHOT_FRAME=1` + `DM_NVN_SHOT=400` + `DM_NVN_PASSDUMP=400`，
  `logs/rc129.log` + `logs/w6/shot-400.png`）**：帧 400 截图仍整屏纯绿（与历代一致）。PASSDUMP 800 条
  判读：**交换链（ser=11813 fmt71，nvn 0x38 的 Metal 形态）确实被 5 个 pass 画过** ⇒ 合成链在跑、
  写进交换链的就是绿——不是「从没画过交换链」；fmt=92 HDR 目标各被 1 个 pass 画（rc97 的全屏三角形
  合成模式复现：34 个 draws=1 的 pass）。⇒ 绿色是**合成的输出**，上游（fmt92 目标内容/compute
  G-buffer）的输入是绿/黑的源头。下一个判据（下一轮）：① 转储合成片元着色器（st1 key
  `a500a0e3…` 的 MSL 已在 shader-cache：`…a500a0e3….metal`）读它采样什么、输出什么；② 用
  `TOTK_INPUT_FILE` 合成输入把游戏**推过标题屏**——历代 headless 跑全部停在同一个纯绿帧，游戏可能
  在等输入，真实场景渲染从未开始。另外 `[shot]` 行在 headless 下没打（present 纹理未解析，行
  23347 的门），下次跑要查它的门条件或改用 PASSDUMP 的 draws 计数（`g_rt_draws`）直接读。
- **合成片元着色器已读（`…a500a0e3….metal`，shader-cache 里现成）——场景黑/绿的机制链完整了**：
  这是一个**延迟着色 G-buffer 读取器**——从存储缓冲 `fp_s0._m0[0]` 读一个句柄（GMEM raw 指针路径！），
  低 20 位解码出**贴图池索引**、采样 `spvPool_fp_t2d_cb0` 池贴图的 `.x`（深度/几何，`!=0`/`isnan`/
  `>=-0.2` 一族判定），用 `fp_c15[21..24]`（逆视图投影）+`[27]`（分辨率）重建世界位置后分支着色。
  ⇒ **句柄缓冲（GMEM）里没有有效句柄 ⇒ 走平坦分支 ⇒ 纯色输出**。与「场景目标黑」「交换链绿」
  自洽：上游 GMEM 句柄没写（场景绘制没真正开始，或写进去了但 GMEM 表/数据没对上）。下一轮两个
  精确动作：① PASSDUMP 里找合成 draw 的 `sbufp` 绑定（fp_s0），转储其内容头部——句柄是否为 0
  一眼可判；② 疑似翻译 bug 候选顺手核一下：池索引钳位 `min(_97, n)` 越界（合法 0..n-1，应为
  `min(_97, n-1)`——spv-cross 生成或翻译器丢的 off-by-one）。
- **反射记录判读（shader-cache 的 `…a500a0e3….res.json`）——根因级线索**：翻译器 9 条警告
  **`Failed to find handle source for bindless access`（texture2D ×1 + texture3D ×8）**——bindless
  句柄的来源没被追溯到，池索引只能退化成钳位读法。反射里结构齐全：`sbufs` 3 个（binding 3/4/5，
  **`cb_slot 24 + cb_offset`** ——地址从 cbuf24 动态取的 GMEM 式段）、`textures` 两个池（binding 6
  array 1048576 = 百万级 bindless 池；1048582 array 4096）。⇒ 合成着色器的句柄链 = **bindless
  池 + cbuf24 段寻址**，宿主侧对应物就是 GMEM 机制（`NVN_RB_GMEM` → gmem_map_gpu）。下一轮的
  决定性探针：draw 时转储**参数缓冲里 fp_s0 槽位实际写进的值**（TOTK_GPU_TRACE=1 的管线 trace 或
  参数块诊断），判「没填 / 填了 0 / 填错段」。nxnative gameplay 提交的「pool type bridge」
  （+1228 行：pool type bridge、sparse placement、MetalFX queue）大概率就是这一层的既有解，
  移植前先读 `nvn_mtl.m` 的 nxnative 参照。
- **rc130（过标题屏尝试，`TOTK_INPUT_SCRIPT` 14 次 A 键）**：按键全部发出（`script: key 38 down` ×14），
  t-100…t-700 截图**全部同字节数（仍纯绿）**——输入没有可见效果。结合 rc129 的 134,568 帧稳定运行
  （游戏主循环活着、内存稳态），最可能的解释是：**状态机可能在推进，但一切渲染都经坏掉的 bindless
  合成链输出成纯色——进度不可见**。⇒ **fp_s0 的修复是两条线（可见性 + 16 GB）的共同关键路径**，
  输入驱动在它修好之前没有意义。
- **fp_s0 的精确边界（下一轮第一动作）**：参数缓冲填充里 GMEM 机制存在（`NVN_RB_GMEM` →
  gmem_map_gpu、`NVN_RB_GMEML` → 写日志，`nvn_mtl.m:16270` 附近），合成 draw 的 B 记录里没有
  sbufp/GMEM 条目 ⇒ 问题收敛为**宿主反射（`sh->rf.b[]`，nvn_refl.m）有没有把 a500a0e3 的句柄槽
  归类成 GMEM**。第一动作：编码该着色器时把 `sh->rf.b[]` 的 kind/绑定一次性 MLOG 出来，对照
  res.json 的 sbufs/textures（3 个带 cb_slot 24 的段 + 两个池），看缺的是哪个槽、为什么没归类
  （翻译器的 9 条 "Failed to find handle source" 警告大概率同源）。修好它 → 合成链出真实内容 →
  标题屏可见 → 输入驱动才有意义。

## 2026-12-13（第 11 轮）：rc113-115 判读 —— 窗口 guard 修复站住了，新的阻断是 **GPU wired 配额**在流送爆发期被踩穿

**判读（rc113/114/115，均为 09:51 的 NULL 保护版二进制，`logs/rc113.log`、`rc114-{base,fix}.log`、`rc115-{base,fix}.log`）**：

1. **rc112 的启动崩溃已修复**：rc113 启动正常跑到尾（2283 行，无 `fault=0x78`）。
2. **A/B 结构**：base = `TOTK_WIN_REBUILD_ALWAYS=1`（每见必重建，即旧行为，`重复（同贴图` 0 行）；
   fix = 默认 serial guard（保持路径命中，3 条采样行）。两组各两轮。
3. **第 10 轮的死法签名没有回来**：fix 两轮都没有在帧 1421/1500/1800 出现 GPU 挂起（rc105-1/108/109 的老模式）。
   第 10 轮的主修复（重复 WindowInitialize 不清出图状态 + 逐贴图 serial 判据 + 保持路径照常登记 serial）
   到目前**没有反例**。
4. **四轮里三轮死于同一新阻断**：`MTL4CommandQueueErrorDomain Code=3 Insufficient Memory
   (kIOGPUCommandBufferCallbackErrorOutOfMemory)` → GPU 超时×2 → `FATAL GPU 连续超时` 保护中止
   （abort 栈 `stor_alias_texture.cold.1` 沿用 rc28 的结论：`.cold` 克隆错位归因，真因是驱动在 submit 时
   内存耗尽；`MTLResidencySet.commit` 是 void，本 SDK 无 status/requiredQuota 可查）。rc115-base 帧 1528、
   rc115-fix 帧 1665、rc114-base 同栈。rc114-fix 例外：帧 863（3.2 s 长帧）后日志静默结束、无 FATAL 无
   kIOGPU —— 被看门狗/外部终止，不是 GPU OOM。

**wired 配额算术（本轮主结论）**：本机 16 GB（Mac17,2），`iogpu.wired_limit_mb=0`（自动 ≈66% ≈ **10.6 GB**）。
帧 1500 的驻留集账本 10 879 MB（wired 池 9 284 MB + 贴图 ~1 GB + 杂项）——**已在限边**。流送爆发期
（帧 1200→1500）新池接线快于旧池退役：wired 池 8 036→9 284 MB（+26 池），一次性踩穿配额 ⇒ 新接线失败
⇒ submit 引用未驻留池 ⇒ 驱动 OOM。对照 rc110-1：同一爆发期（帧 2400 wired 池 9 956 MB）侥幸活过，
随后旧池批量退役（延迟释放队列尖峰 1714）落回 9.3 GB 平台，贴线跑了 66 600 帧。⇒ **rc110-1 的长跑
是平台态贴线 + 爆发期运气；rc114/115 死于爆发期是必然**，与窗口 guard 无关（base/fix 同死法）。

**物理内存的本质**：池是 `newBufferWithBytesNoCopy` 零拷贝（不复制），真正的开销是**驻留把从未被触碰的
页也物化**（wiring 对 NoCopy 缓冲 = mlock 语义，未触碰页按零填实化）。GMEM 是 raw 指针访问，绕过编码器
的自动驻留追踪 ⇒ **在册 GMEM 池必须驻留，不能偷着解线**（重叠池同址重注册如 `0x163d50000+0x2000000`
在旧池 Finalize 前是合法双持有，GMEM 按 NVN 地址区分 owner，同样不能解）。

**下一步（按代价排序）——rc116 量测已回填（2026-12-13 13:41 探针版二进制）**：

rc116（`TOTK_POOL_UNWIRE_STALE=1`，同 rc115-fix 环境，`logs/rc116.log` + `logs/w6/s-1200.png`）：

1. **「无地址覆盖」类实测为 0**：帧 300/1200/1500/1800 四次报告都是 `无地址覆盖 0 个 / 0 MB` ——
   游戏对每个已接线池都保持着 NVN 发出的地址，「可证明安全解线」这条免费路**不存在**
   （探针留在代码里：`TOTK_POOL_UNWIRE_STALE`，`hle_nvn.c` 内存池报告行新增两个计数）。
2. **增长不止一次爆发**：wired 池 帧 1200→1500→1800 = 7940→8612→9764 MB（仍在爬），帧 1869 OOM
   （比 rc115-fix 的 1665 多活 200 帧——同代码同环境，纯配额竞速）。死时驻留集 1858 个对象
   11 614 MB、分配 19 101 MB。⇒ 这条内容路径的 wired 峰值需求 ≈ **12 GB**；rc110-1 在帧 2400 硬扛过
   9 956 MB 池驻留（≈11.2 GB 总）是配额上限本身在 10.6–11.6 GB 间随系统状态浮动——**所有长跑都
   是贴线竞速，没有稳态可言**。
3. **纯绿判读（重要否证）**：帧 1200 截图**仍是整屏纯绿** ——第 10 轮「保持路径漏登记 serial ⇒ 纯绿」
   的假设被否证：`hle_nvn.c:3259` 的照常登记已生效（本版 serial 全登记），绿还在。纯绿的成因回到
   第 10 轮的另两个候选：P2 平坦窗口通路让那批着色器真跑了出来（跑出均匀色），与场景目标
   （fmt=92）全黑是同一个更深的渲染问题。

**路线定论**：

1. **本机解锁（5 分钟，唯一快捷项）**：`sudo sysctl iogpu.wired_limit_mb=12800` ——+2.2 GB 覆盖
   ≈12 GB 峰值。不跑它，任何 >帧 1800 的验证在本机都是竞速轮盘。
2. **可移植代码修（下一轮工程，~300–500 行）**：池按 slab（16 MB）建 NoCopy 子缓冲做**稀疏接线**
   ——GMEM 表按 slab 多条目、`pool_lookup` 按地址解析到 slab、bind 跨 slab 边界要拆分（这是主要
   设计点）、只 wire「已触碰」slab（alias 已提交页 + `nvn_dirty_tracked` CPU 写追踪；GPU 直写未
   wire slab 会 fault，需 A/B 或 fault 陷阱重放）。收益量级：alias 区 6.2 GB 已提交只触碰 2.4 GB
   （61818 页），折到池驻留可省约一半（~4–5 GB），16 GB 机器原生贴稳。
3. **画面主线（解锁后）**：场景目标全黑（fmt=92 RG11B10Float）→ 纯绿（P2 平坦窗口通路）。

**rc117（`iogpu.wired_limit_mb=12800` 生效后的首个长跑，`logs/rc117.log`）**：帧 1910+（越过旧死点
1869）一度零 OOM，s-1800 截图仍纯绿（预期：场景黑未修，内容状态未变）。**但帧 2147 仍死于同一
OOM**：wired 需求没有在 11 GB 附近停 —— 帧 2100 wired 池已 10 436 MB（还在爬），死时驻留集
12 107 MB **超过 12800 上限**。⇒ 这条内容路径（城市流送）的 wired 峰值 ≥12.8 GB 且未到平台；
`iogpu.wired_limit_mb=12800` 只是往后推了 280 帧。**结论：机器级配额怎么调都只是续命，解法必须
是降低宿主的 wired 需求** —— 即下面的 slab 稀疏接线。

本轮新增的场景链证据：场景 pass 的那次 draw 是 **`prim=4 vc=3 inst=1` 的全屏三角形**（viewport/scissor
全屏，st0/st1 两级着色器都有绑定，片元只有 3 个 cb 绑定、没有贴图绑定记录，cb reg12 的 1584 字节
正来自一次 `copy_b2b` 0x80ad3d2000→0x7fc1651000）——这是延迟渲染的**合成 pass**；上游是 compute
（G-buffer 填充），上游黑 ⇒ 合成黑。下一步：读合成着色器（st1 key `a500a0e3…`，nb=7 只记到 3 个
cb）的翻译产物与它的 4 个未显示绑定，再顺着 compute 链找第一个产黑的环节。

**slab 稀疏接线的可行性量测（本轮完成，下一轮据此开工）**：

- **bind 跨界 = 0**：rc97 全帧 259 个 B 绑定（cb 245 个最大 7.1 KB、sbufp 14 个最大 48 B）
  **没有一个跨 16 MB 边界** —— 按地址解析到 slab 不需要拆 bind（跨界打红并回退即可，量测上不发生）。
- **池上贴图不引用池缓冲**：贴图是独立 Metal 分配 + 内容拷贝同步（"separate Metal textures"，
  `nvn_mtl.m:1449` 注释），slab 化不碰 stor 路径。
- 消费者只剩三处：GMEM 表构建（按 slab 出多条目 {lo,hi,base}，格式天然支持）、`pool_lookup`
  （按地址返回所在 slab + TLS 缓存改 slab 感知）、`mtl_pool_add/del`（slab 数组生命周期 + `g_keep`）。
- **残余风险 = GMEM 契约**：游戏对「已发地址」池的任意字节都可能 GMEM 访问，池内只 wire 已触碰
  slab 需要 **GPU fault 陷阱**兜底（Metal 4 驻留是强制的；OOM 错误体不带 faulting VA，page-fault
  路径是否报 VA 未验证）。开工顺序建议：先做 slab + 全部已提交 slab 默认 wire（保 GMEM 契约，
  省「已注册未寻址」的 7.4 GB 无从省起——它们本来就没 wire）——注意这一步**不省 wired**，真正的
  省法必须引入「未触碰 slab 不 wire + fault 陷阱」，或者先验证 **page-fault 的 NSError 是否带 VA**
  （一行实验：手动解线一个已知冷池看错误体）。

## 2026-12-13（第 10 轮）：窗口反复重建把出图状态清零 —— 疑似 GPU 挂起的真因

**长跑里程碑**：rc110-1 跑到**帧 51600 / 提交 226800** 仍活着，`内存 至帧 51600：常驻 7183 MB，
显卡已分配 18715 MB，延迟释放队列 0` —— P1 的内存修复稳态成立（队列能排空、常驻回落）。
同一轮里 **21 个未实现 NVN 入口只剩 1 次命中**（P0/P3 生效），且 `n=0x320c8` 的 NULL 拷贝
**一次都没出现**（HLE 侧与执行侧两个按 `n` 抓的探针都是 0 命中）。

**新发现（本轮主结论）**：`WindowInitialize` 在 rc110-1 里共 **12157 次**（约每 4 帧一次），
且连续 6 次的参数**完全相同**：
```
（旧对象 presents=2 未落地票 2 张）交换链 2 张 间隔 1：[0]1920x1080 fmt0x38 ser545 [1]1920x1080 fmt0x38 ser546
```
`nvnWindowInitialize`（`hle_nvn.c:3239`）原来无条件 `memset(o, 0, sizeof *o)`，而 `win_t` 存的正是
**出图状态**：`presents, avail[4], pace, ticket[4], follow`（`nvn_obj.h:78`）。于是每 4 帧就：
- `AcquireSync` 里 `tk = o->ticket[idx]` 恒为 0 ⇒ **不再等待自己上一次出图**（`hle_nvn.c:3419-3420`）；
- `avail[]/pace` 归零 ⇒ 节拍器认为贴图随时可取，游戏一路超帧；
- `g_xp_win == o` 的判定（`hle_nvn.c:3417/4004`）也随之失配，`x_wait_job` 那条等待路径失效。
⇒ 与反复出现的 `FATAL GPU 连续超时 / 挂起`（rc105-1 帧 1421、rc108-1 帧 1500、rc108-3 帧 1800、
rc109 帧 1800）时间上吻合：**不是 GPU 慢，是宿主自己把出图同步状态清了。**

**验证（rc111，帧 1200）**：`WindowInitialize` 从「每 4 帧一次」降到**全程 26 行**（重复保持命中 3 次），
帧 1200 的截图 `logs/w1/s-1200.png` 是**整屏纯绿** —— 与 b113 记录的「P2 平坦窗口通路注入的纯绿回归」同形。
⇒ 判据不够严：`memcmp(o->tex, s->tex)` 只比**指针**，而游戏可以 finalize 后在**同一指针上重建贴图**
（指针同、serial 不同）；此时 guard 跳过了 `mtl_xv_window_tex(CTX(o->tex[i])->serial)`
（`nvn_mtl.m:7564` 登记的是 **serial** 不是指针）⇒ 新 serial 没进「跨提交有效性账本」⇒ 被回收 ⇒ 纯绿。
**已收紧**：判据加上逐张贴图的 `serial` 相同（`same_ser`），并留 `TOTK_WIN_REBUILD_ALWAYS=1` 做 A/B。
（rc112 首版收紧**启动即崩**：`fault=0x0000000000000078`，`CTX(o->tex[i])->serial` 在 `o->tex[i]==NULL` 时空指针；已加 NULL 保护，rc113 验证中。）

**修复**：`hle_nvn.c:3239` 之前加同窗口判据 —— `magic` 有效 且 `native` 相同 且 `ntex/active` 相同
且 `tex[]` 指针集合相同 ⇒ **直接 `return 1` 不清状态**；只有真换贴图才走 memset 重建。已重编，rc111 验证中。

**顺带纠正上一轮的读法漏洞**：「哨兵 14000/14000 完好 ⇒ 记录没被覆盖」不成立 —— 所有命中
`src=0` 的运行都在**记录还是 32 字节**的时期，40 字节哨兵是本轮才生效的；rc107/108/109/110
根本没命中 `src=0`，那 14000 条只证明「正常记录没问题」。

## 2026-12-13 (latest) — **rc100：`TOTK_SYNC_LAG=0` 下 NULL 源拷贝变成 FATAL** ⇒ 同步滞后一直在掩盖它

```
rc100  TOTK_SYNC_LAG=0 + DM_NVN_TEXDUMP=300  → 帧 300 之后：
  FATAL 缓冲拷贝地址不在任何内存池内 src=0 dst=0x7d5a871000 n=0x320c8
  栈: h_nvnQueueSubmitCommands+1340 ← runtime_hle_switch+100
  td6/ 里 0 个文件（没跑到转储）
```
⇒ **这条 `src=0` 的 buffer→buffer 拷贝是真实存在的**，`TOTK_SYNC_LAG=1`（默认）只是让它变成「跳过」而不是致命；
`n` 恒为 **0x320c8 = 204 520 字节**、`dst` 固定 ⇒ 是游戏某一处固定调用，不是随机野值。
读 HLE 得证（`hle_nvn.c:1850-1855`）：
```c
NVN(nvnCommandBufferCopyBufferToBuffer, void, NVNcommandBuffer *c, NVNbufferAddress src, NVNbufferAddress dst, size_t n, int flags) {
    vr_ublog("copy", dst, n, src, NULL); (void)flags;
    uint8_t *p = cmd_alloc(CB(c), 32); put_hdr(p, OP_COPY_B2B, 32); uint64_t nn = n;
    memcpy(p + 8, &src, 8); memcpy(p + 16, &dst, 8); memcpy(p + 24, &nn, 8);
}
```
⇒ 宿主**原样记录客方传进来的 `src`**，所以 0 来自客方参数本身。两种可能：
① 游戏某资源没建成、它自己传了空地址；② **`NVNbufferAddress` 是按值传的结构体**，若其真实布局不是裸 uint64，
HLE 的形参读法就会错位（dst/n 看起来合理但 src 读了别的槽位）。
**rc101 把这条推翻了一半（重要纠正）**：
```
rc101  TOTK_B2B_NULL_LOG=1 + TOTK_SYNC_LAG=0  → b2b-null 命中 0 次、也没有 FATAL，
        跑到最后死于 GPU 挂起（Code=1）；rc100 同配置却在帧 300 后 FATAL
```
⇒ ①**游戏从没给过 src=0**：HLE 侧的 `!src` 探针全程没响；
⇒ ②`nvnCommandBufferCopyBufferToBuffer` 的真实调用量是**每帧 3–4 次**（帧统计 `CopyBufferToBuffer=4`），
   而执行侧的 NULL 拷贝是**偶发**（rc100 有、rc95 无、rc101 无）⇒ 不是确定性的那处调用的固定行为；
⇒ ③顺带纠正我自己上一条的读法：`soft_said++ < 8` 是**每进程一次性上限**（`nvn_mtl.m:3271`），
   所以 rc92 的「跳过 8 次」只能读成「**至少** 8 次」，而 rc95/rc101 的 0 次才是真 0 次。

**由此得到的最可信假设**：`OP_COPY_B2B` 的记录体写在**客方可写的命令缓冲内存**里
（`cmd_alloc(CB(c), 32)` + `memcpy(p+8,&src,8)`），执行时才读回（`nvn_mtl.m:22889`）。
若这段记录被后续写覆盖/错位，就会出现「HLE 没收到空源、执行时却读到 src=0」的**间歇性**现象 —— 与观测吻合。
**金丝雀第一轮（rc103，`TOTK_B2B_NULL_LOG=1 TOTK_SYNC_LAG=0`，三连跑：run1 命中 1 次）**：
```
[b2b-canary] 执行时 src=0 dst=0x7ea3e79000 n=0x320c8 载荷 0x7b18e2e970
             | 头 op=6 size=32（应为 6/32） | HLE 累计写 B2B 1078 条（表容量 64） | 表里查不到该记录地址
```
⇒ **记录头合法**（`op=6=OP_COPY_B2B`、`size=32`）⇒ **遍历器没有错位**，这是一条真记录；
⇒ 「表里查不到」**不能**当作「HLE 没写过」的证据 —— 环形表只有 64 槽而累计 1078 条，必然溢出。
⇒ 已把表扩到 **4096**（`g_b2b_rec[4096][4]`，`hle_nvn.c` 定义 / `nvn_mtl.m` 查表同步改），rc104 定论。
**找到两处探针自身的 bug（`hle_nvn.c:1861-1874`）**：
1. 金丝雀表 `g_b2b_rec[i][3]` 被赋值两次 —— 先段基址、后 `n`，**段基址被 n 覆盖**，执行侧拿 n 当基址算偏移，读数无意义；已改为 `[5]=n`、`[3]=段基址`、`[4]=段内游标`。
2. 注释写「记录体落在**客方可写**的命令缓冲内存里」，但 `hle_nvn.c:1177` 与 `nvn_obj.h:93` 都明确「records are written into a growable **host** buffer, never into game command memory」⇒ **前提错了**，「游戏覆盖段首」这个假设站不住。
⇒ 换成**决定性哨兵**判据（不再靠查表）：B2B 记录从 32 字节扩到 **40 字节**，末尾 8 字节写 `0x4232424A`；
执行侧读到 `src==0` 时先看哨兵：**哨兵完好 ⇒ 记录从未被改写，src 真是 0（游戏侧）；哨兵没了 ⇒ 记录体被覆盖（宿主侧）**。
改动点：`hle_nvn.c:1861-1866`（`cmd_alloc(...,40)` / `put_hdr(...,40)` / 写哨兵）、
`nvn_mtl.m:22897-22910`（读 `a+24` 处哨兵并打印）。遍历器按 `h.size` 前进，扩记录不影响其它算子。
**哨兵读数（rc107，`TOTK_B2B_NULL_LOG=1 TOTK_SYNC_LAG=0`，全量体检）**：
```
[b2b-sentinel] 体检 10000 条：完好 10000，被覆盖 0
[b2b-sentinel] 体检 12000 条：完好 12000，被覆盖 0
[b2b-sentinel] 体检 14000 条：完好 14000，被覆盖 0
```
⇒ **记录体没有被覆盖**（14000/14000 哨兵完好，跨帧 600→1200+ 全程）。
⇒ 于是「游戏覆盖段首」这条假设**被否证**；同时 HLE 侧 `!src` 探针仍 0 命中 ——
两条探针合起来在**同一份二进制**里互相矛盾（一个说游戏从没传 0，一个说记录没被改），
说明 NULL 拷贝的成因在**这两个探针之外**：只剩「执行侧读到的记录不是 HLE 写的那一条」这一类，
即**遍历器/记录尺寸不一致**（本轮把 B2B 从 32 扩到 40 字节，若还有按 32 硬编码前进的地方就会错开；
`nvn_mtl.m:17219/19630/21889` 的 `== 32` 都不是记录尺寸，暂未找到硬编码点）。
**自我纠正（重要）**：上面「哨兵 14000/14000 完好 ⇒ 记录没被覆盖」这条**读法有漏洞** ——
所有命中过 `src=0` 的运行（rc99/rc100/rc103/rc108-2）都发生在**记录还是 32 字节**的时期，
40 字节 + 哨兵是本轮才生效的；rc107/rc108-1/3/rc109 压根没命中 `src=0`，所以那 14000 条
只证明「正常记录没问题」，**不证明**故障记录不是被覆盖。
**真正的决定性证据在别处**：rc109 在 HLE 记录侧按 `n == 0x320c8` 抓（同一函数、同一线程、0 命中），
而执行侧 FATAL 一直报 `n=0x320c8` ⇒ **执行侧读到的那三个 8 字节字段，根本不是 HLE 写的那三个**。
⇒ 已把探针改成执行侧按 `n==0x320c8` 抓，并转储「段基址 / 记录偏移 / 头 op,size / 哨兵 / 记录前 16 字节」，
rc110 三连跑取证。

**又找到「表里查不到」的真因（`hle_nvn.c:1180-1186`）**：`cmd_reserve` 用 **`realloc(o->seg, cap)`** 扩容命令段 —— 段基址会变，
所以 HLE 存的**绝对记录地址**在执行时早已失效 ⇒ rc103 的「表里查不到该记录地址」**是查表方式错了，不是记录没写过**。
已改为存**段内偏移**（`p + 8 - o_->seg`），执行侧用 `mtl_exec_list` 入口记录的**本段基址** `g_b2b_exec_seg` 还原比对
（`nvn_mtl.m:22795` 设基址、`:22905` 还原）。⇒ 下一轮命中即可直接读出「HLE 当时写的 src」。
**下一步**：等 rc107 后续轮次命中一次 `src=0`，读那条记录的「头 size + 哨兵」——
若 `size==40 且哨兵完好` ⇒ 记录合法、src 真是 0，回到「游戏传 0 但探针没抓到」（探针位置问题）；
若 `size!=40 或哨兵坏` ⇒ 遍历器错位，去查按固定步长前进的代码。

（历史）**当前最可信假设**：记录体在 `cmd_alloc` 分配的宿主命令段里，而该段地址对客方可写；
`src` 恰是载荷第一个 8 字节（`p+8`），若客方按自己的命令缓冲布局覆盖段首，**只有 src 会被清成 0、
dst/n 幸存** —— 与观测（src=0、dst/n 合法、n 恒定）完全吻合。`n=0x320c8` 就是游戏真实的拷贝长度。

## 2026-12-13 — **A/B 定论：纯绿由我的 P2 平坦窗口通路注入（回归）**；场景目标两轮都全黑

**A/B（同二进制，只差 `TOTK_DRV_C0FLAT`）**：
```
rc97  C0FLAT=1（默认，建平坦窗口）  DM_NVN_TEXDUMP=300 → 24 张贴图目标
      ser=3985 fmt=90(RGB10A2Unorm) 1920x1080  均匀 (128,128,255)
      ser=4054 fmt=30 960x1080                均匀 (255,255,0)
      ser=4006 fmt=92(RG11B10Float) 1920x1080 均匀 (0,0,0)   ← HDR 场景目标
      ser=545  交换链                          均匀 (0,62,0)  ← 绿
      截图 s-300.png（present_encode 之后）     均匀 (0,135,0)
rc98  C0FLAT=0 + DRV_UNFILLABLE_WARN=1 → 只有 5 张贴图目标（ser=1384 + 4 个 mip）
      lv0 1920x1080 与 lv1-4 全部均匀 (0,0,0)；本轮 反射转换失败 = 0 行
```
⇒ **绿只在平坦窗口开着时出现**：我的 P2 修法让那批着色器**真的开始跑**，跑出来的是**均匀色**
（rc98 里这些通道干脆不存在 ⇒ 旧行为下它们根本没建/没画）。这是**回归**，不是进展。

**但场景目标（fmt=92 RG11B10Float，rc97 ser=4006）两轮都是纯黑** ⇒ 「游戏没渲染场景」这一点与平坦窗口无关，是独立的更深问题。

**机制线索**：`drv_c0_flat_scan`（`nvn_mtl.m:9194-9209`）只认 `= _NN + <lit>`，`lit ∈ [0x10000,0x30000)`，
**命中即 return 1，不记录 lit**；`drv_c0_win_make`（`:9210`）固定把 c1 拷到窗口 `+0x10000`、上界 0x1000 字节。
若 `lit` 不是库大小整倍数（现场 65600 = 0x10040，低位 0x40），着色器读的是 `c1 的 +0x40` 起 **8 字节（64 位读）**，
即两个相邻 32 位常数 —— 窗口若只填了 c1 的前若干字节、或 c1 本身没覆盖到 +0x48，读到的就是 0 ⇒ 退化 UV ⇒ 均匀色。
**rc99 已跑完（`TOTK_DRV_WINHEX=1`）——窗口内容语义正确，我上面那条「窗口没填够」的猜测被否**：
```
c288f3817eafb1d02f7b55ef  窗口 +0x10040 起 32 字节:
  00 00 80 3f | 00 00 00 00 | 00 00 80 3f | 00 00 80 3f | 00 00 00 00 | 00 00 00 00 | 00 00 00 00 | 00 00 80 3f
  = float 1.0, 0.0, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0     ← 正是 SPIR-V 里读到的角点常数 (1,0,1,1)/(0,0,0,1)
857fbccd3ae4dedde8034fa9  窗口 +0x10040 起 32 字节:
  b0 3d 00 00 | 70 3d 00 00 | 50 46 00 00 | 20 45 00 00 | e0 44 00 00 | b0 56 00 00 | 80 55 00 00 | 40 55 00 00
  = u16 15840, 15728, 18000, 17700, 17632, 22200, 21888, 21568（像偏移/索引表）
```
⇒ 平坦窗口把 c1 的 +0x40 起内容**原样供到了**着色器读的地址；`MSL 命中行` 没打是因为 `o->src` 这条路径为空（不影响结论）。
⇒ 所以「绿」不是窗口填错造成的数值退化，而是**这条通路让原本整条不画的通道开始画，画出来的就是均匀色**
（很可能是游戏自己的过场/调试填充）。真正的主阻断是**场景目标（fmt=92 RG11B10Float）两轮都全黑**
⇒ 游戏的场景绘制没有产出，需查它卡在哪（rc97 里 等待 31 行 / 调度 5 / 加载 5 / 失败 2，纤体无记录）。

**其它已确认**：`[sync-ahead]` 到帧 300 共 **12 次扫描 / 120 个变体 / 0 个库**（翻译 53.4 ms）⇒ 变体在持续增长，不是「只有 3 个变体」的老问题；
rc96 稳态「新建管线 0 条 + 着色器库 0 个」只是该统计窗口的增量，不是总量。

**顺带确认 P0 生效**（rc97 第 752 行）：
`[cp77-ns2] DLSS 网络 0x7fbe848c10：输出 1920x1080 方法 0 预设 0 标志 0x4a 条目 2（宿主按 1:1 拷贝回放，没有放大器）`
⇒ 13 个 DLSS 入口的桩已被游戏正常调用并读出参数，无 SIGSEGV。

**另一条待查**：rc97 有 `c1_full.tsv 不在或不是本翻译链的` / `c1 清单：没有 …/build/c1_bounded.tsv，c1 是否共享只按加载时扫描 MSL 决定`
⇒ c1 共享清单缺失，可能正是 `c1_len`/`c1off` 供不满的原因。

## 2026-12-13 — **TEXDUMP 能用**（rc96）：帧 300 交换链 = 均匀 (0,62,0)，场景目标 = 全黑

**先纠正我上一条**：我说「TEXDUMP 这条路当前不可用于取证」是**误判** —— rc82 那次崩溃是在 TEXDUMP 之外
还叠了 `DM_NVN_PASSDUMP` + `DM_NVN_SHOT` + `TOTK_DRV_UNFILLABLE_WARN` 的组合下发生的；
**干净二进制 + 只开 `DM_NVN_TEXDUMP` 完全正常**（rc96，帧 300，5 个文件，无崩溃）。

**rc96 读数**（`DM_NVN_TEXDUMP="300:…/td3/t-%d.png"`，文件名 = serial*100+mip）：
```
[texdump] 帧 300 共 5 张颜色目标
t-54500.png  ser=545 lv0  1920x1080  格式 71(RGBA8Unorm_sRGB)  → 全图唯一颜色 (0,62,0)（42625/42625 采样点）
t-55601.png  ser=556 lv1   960x540   → 平均 (0,0,0)
t-55602.png  ser=556 lv2   480x270   → 平均 (0,0,0)
t-55603.png  ser=556 lv3   240x135   → 平均 (0,0,0)
t-55604.png  ser=556 lv4   120x67    → 平均 (0,0,0)
```
⇒ ①**纯绿是游戏自己画进交换链的内容**（均匀 (0,62,0)，不是窗口背景、不是没画、不是格式错读：
宿主给交换链建的就是 `RGBA8Unorm_sRGB`，与 `[t2t-storage]` 的 guest/Metal 尺寸一致）；
②**场景目标 ser=556 全黑**（连 lv1-4 的 mip 都是 0）⇒ 帧 300 游戏**没有渲染任何场景内容**，
只有「把 556（黑）blit 到 545」+ 某处填了一层均匀绿；
③窗口重建 361 次但 serial 恒为 545/546，说明游戏是**按对象指针**在操作，不是每轮换对象。

**下一步（明确）**：查「谁把 (0,62,0) 填进 545」与「为什么 556 是黑的」。
`545` 在帧 300 确实作为颜色目标开了通道（rc94：`P 1075 c0 ser=546 … clear=0,0,0,0`），
所以绿是**绘制**出来的；要拿到绘制本身需要 `DM_NVN_PASSDUMP` 与 `DM_NVN_TEXDUMP` **同帧**跑
（rc94 只有通道、rc96 只有像素），并看 `g_rt_draw_ser` 的「draws since its last present」计数。
已排除了：`cp77_site()`（是建图站点普查，非颜色覆盖）、着色器回退（rc96 里「新建管线 0 条 + 着色器库 0 个」）。

## 2026-12-13 — 推翻「交换链从没被画」：**纯绿就是交换链贴图的内容**；顺带解出 passdump 的格式编号

**（1）截图截的到底是什么**（读代码得证，之前一直含糊）：`DM_NVN_SHOT` 的两条路径
（`nvn_mtl.m:23093` / `:23102`）都是 `shot(tex_mtl(t), path, screen=1, NULL)`，`t` 是**出图那张交换链贴图对象**；
`shot_body`（`:23110`）里 `screen=1` 只在设了 `DM_NVN_SHOT_OUT` 时才走 `present_encode` 到屏幕分辨率，
**没设时 `read = src` 直接读那张贴图**。⇒ rc80/rc81 的纯绿 PNG = **宿主交换链贴图自己的内容**，
不是窗口背景（窗口背景是 `NSColor.blackColor`，`runtime/frontend.m:407`）。

**（2）所以「游戏从没画交换链」是错的**：rc94（`DM_NVN_PASSDUMP=300-301`）里
```
[pass] F300 E0 P 1075 c0 ser=546 fmt=71 1920x1080 ms1 lv0 sl0 load clear=0,0,0,0 mem=0x7cd9fab000 bytes=8847360
[pass] F301 E0 P 1080 c0 ser=545 fmt=71 1920x1080 ms1 lv0 sl0 load clear=0,0,0,0 mem=0x7cd973b000 bytes=8847360
```
⇒ **交换链贴图确实作为颜色目标被开通道**（清成 (0,0,0,0)），游戏确实往里画。
rc85 之所以没看到，是因为**两轮窗口重建次数不同导致交换链 serial 不同**（rc85 是别的号），我当时拿 rc85 的
serial 去 rc86 的地址比对，方法本身就不稳。
`TOTK_SWAP_WATCH` 的零命中仍然成立，但只覆盖 CPU 侧 `mtl_sub_copy/update`，与「渲染通道画进去」不矛盾。

**（3）`[t2t]` 全量读数**（`TOTK_T2T_LOG=1`，rc94）：游戏每帧在两个交换链槽之间做一次整幅 blit，
`src ser=546 mem=0x7cd9fab000 → dst ser=545 mem=0x7cd973b000`（1920×1080，flags 0），
`[t2t-storage]` 显示 guest 与 Metal 的**尺寸/mips 完全一致**（1920x1080/1）⇒ 宿主映射没错。
偶有 `src==dst`（f11/f16/f33）是游戏自己重复录同一次拷贝，不是宿主 bug。

**（4）解出 passdump 的 `fmt=` 是 Metal 枚举**（用 SDK 头反查，之前一直不知道）：
`71 = RGBA8Unorm_sRGB`（交换链）、`92 = RG11B10Float`（HDR 场景目标）、`90 = RGB10A2Unorm`、
`250 / 260` 不在 MTLPixelFormat 枚举里（应是宿主内部编号，深度 260 那张 1920x1080 bytes=17694720 ≈ 每像素 8.5 字节，待查）。

**（5）当前最可信的结论**：绿是**画进去的内容**，即游戏渲进交换链的东西本身是纯绿
（或它渲进去的 HDR 目标经 `[t2t]` blit 后仍是纯绿）。下一步必须**直接看游戏自己的渲染目标**，
而唯一能看内部目标的通路 TEXDUMP 被那条 NULL 拷贝挡住 ⇒ 已加 `[b2b-null]` 参数转储
（`nvn_mtl.m:22870` 之后，`TOTK_XFER_SOFT` 开时打前 128 字节），rc95 正在跑。
另：`cp77_site()` 已核实是「建图站点普查」（62 个 `newTextureWithDescriptor:` 计数，`CP77_SITE` 开关），
**不是**颜色覆盖，排除一个疑犯。

## 2026-12-13 — 纯绿方向定到「GPU 贴图拷贝」：抓到 `T src=545 dst=545`（自拷贝）

**（a）rc92 长跑定论**（`TOTK_SWAP_WATCH=auto`，跑到帧 2400+）：交换链写入**真实命中 0**、自测命中 1 ⇒
游戏从没经过 `mtl_sub_copy` / `mtl_sub_update`（**CPU 侧**写显存的两个入口）写过交换链两张贴图。
NULL 源拷贝在 rc92 里**跳过 8 次（日志上限，实际更多）**，且 `dst` 与 `n=0x320c8` 每次都相同 ⇒ 是一个反复发生的固定操作。

**（b）但我上一条「`TextureCopy`=0 次」的读法是错的** —— 那只数了**客方 API 名**。GPU 侧的贴图拷贝是宿主操作码
`OP_COPY_T2T` → `copy_t2t`（`nvn_mtl.m:22374`），它走的是**贴图对象**、不经过 `mtl_sub_copy`，
所以 swap-watch 天然看不见它。rc85 的通道转储里其实有：
```
[pass] F300 E0 T src=545 dst=545 1920x1080x1→1920x1080x1 flags=0
[pass] F300 E0 t src=545 lv0 sl0 xyz=0,0,0 dst=545 lv0 sl0 xyz=0,0,0 size=1920,1080,1
[pass] F301 E0 X ser=545        ← 帧 301 又对 546 做一次 X
[pass] F301 E0 X ser=546
```
⇒ **游戏每帧对交换链贴图做一次 GPU 操作，但 `src` 与 `dst` 都是 545（自拷贝）**。
若游戏的意图是「把画面拷进 545」，那源应当是别的 serial；`src==dst` 说明**游戏眼里的目标贴图，在宿主这边
被解析成了它自己** —— 与 `texture id 32066: registration followed its storage from finalised serial 2416 to
live serial 2932（redirect 链）`、以及 `mtl_xv_window_tex()`（`hle_nvn.c:3204`，每次 WindowInitialize 把交换链
serial 交给跨视图层）是同一族问题。窗口对象地址 361 次 `WindowInitialize` 全程不变、serial 恒为 545/546
⇒ 不是重建导致，而是**serial↔存储 的映射**导致。

**（c）现成开关**：`TOTK_T2T_LOG=<帧>`（`nvn_mtl.m:22375`）打 `[t2t] … src ser/mem -> dst ser/mem region …`，
`TOTK_T2T_LOG` 存在时再打 `[t2t-storage]`（`:22395`，含 guest 尺寸 vs **Metal 实际尺寸/mips**）——
正是判定「545 的宿主贴图到底是不是那块 1920×1080、拷贝是否变成 no-op」所需。
rc94 正在跑：`TOTK_T2T_LOG=1 DM_NVN_PASSDUMP=300-301 TOTK_SWAP_WATCH=auto TOTK_PRESENT_SER=1 TOTK_XFER_SOFT=1`。

## 2026-12-13 — rc91：探针自测通过；另抓到一种新崩溃形态（`src=0` 缓冲拷贝，紧跟 serial 重定向）

**自测通过**（`TOTK_SWAP_WATCH=auto`）：
```
[swap-watch] 自测开始
[swap-watch] selftest 写入交换链 dst=0x7ea65dc000 n=0x1（盯 0x7ea65dc000）
[swap-watch] 本轮登记 2 个交换链显存地址（自证：探针已生效）
真实命中（非 selftest）= 0（至崩溃）
```
⇒ 匹配器是好的，「零命中」不是探针坏。

**rc91 死法与 rc82 同类**（不是 rc80 的 GPU OOM）：
```
3498: [totk] nvnTextureGetStorageSize of a 205000x1x1 t=10 texture answers 0 (past this device's texture limits)
3501: [dm] texture id 32003: registration followed its storage from finalised serial 2432 to live serial 2933 (2 redirects so far)
3502: [dm] texture id 32012: … finalised serial 2374 to live serial 2876 (3 redirects so far)
3503: [dm] texture id 32066: … finalised serial 2416 to live serial 2932 (4 redirects so far)
3504: [dm] FATAL 缓冲拷贝地址不在任何内存池内 src=0 dst=0x7d183ee000 n=0x320c8
```
- `n=0x320c8 = 204999 字节`，与 rc82 的 `n=0x320c8` **完全相同** ⇒ 同一个操作复发，非偶发。
- 抛出点 `mtl_sub_copy`（`nvn_mtl.m:3265`）：`src` 是**客方地址**且为 **0** ⇒ 游戏给了一次「源指针为 NULL 的缓冲拷贝」，
  `mtl_addr(0,…)` 自然失败。它**不在** ub-rename / ubo-snapshot 自检里（那两处调用点 `:26170` / `:26360` 的 src 都非 0）。
- 崩溃前 3 行都是「贴图登记的存储被 serial 重定向」⇒ 疑与重定向链上的旧引用有关，但 `src=0` 更像**客方直接传了 0**，
  所以先按「游戏确实会发一次 NULL 源拷贝」处理。
- **现成开关**：`TOTK_XFER_SOFT=1`（`nvn_mtl.m:3269-3272`）把这次硬失败降级为「跳过该拷贝并计数（最多打 8 行）」，
  代码注释记录它在 cp77 里「偶发（rc34/rc37 各 1 次、rc27/28/33/41 无）」。rc92 正用它长跑，同时收 `swap-watch` 全程读数。

## 2026-12-13 — 两条硬教训：**帧时间读数在本机不可用作回归信号**；探针必须自带自测

**（1）`TOTK_SWAP_WATCH=auto` 已生效并给出关键读数（rc90，跑到帧 900+）**
```
[present-ser] #1 idx=0 win=0x7cae8024a0 ntex=2 槽 serial 545 546 0 0 mem 0x7db705a000 0x7db78ca000 0x0 0x0
[swap-watch] 本轮登记 2 个交换链显存地址（自证：探针已生效）
写入交换链命中 = 0（至帧 900+）
```
⇒ 游戏**从没有经过 `mtl_sub_copy` / `mtl_sub_update` 写过交换链两张贴图的显存**。
（rc88 的「0 命中」作废：那轮盯的是上一轮随机出来的地址 —— 客方 alias 基址每轮不同，
现在改成出图侧按本轮 `mem` 自动登记 `mtl_swap_watch_add()`，不再手填。）

**（2）帧时间 p50 在不同轮之间不可比，别再拿它判断回归。** 同一二进制族、同一命令，仅环境变量不同：
`rc80 50.25 / rc81 605.51 / rc84 50.04 / rc85 47.73 / rc86 632.99 / rc89 6.90 / rc90 460.63`（均为「至帧 900」的 p50，ms）。
我一开始把 rc89/rc90 的 460–633 ms 归因于新探针，**归因错了**：rc89 只有 1 行探针日志、rc90 只有 1 行，
且 rc81/rc86 同样慢却没开任何新探针 ⇒ 是本机负载/换页噪声（常驻 ~8 GB、驱动账 ~16 GB）。
**判据要换成确定性读数**（命中计数、serial、显存地址、截图 md5），不要用 p50。

**（3）零命中必须配自测**，否则「探针坏」与「真没人写」分不开。已在 `nvn_mtl.m:3243` 的
`mtl_swap_watch_add` 里加一次性自测（登记满 2 个后拿被盯地址自己打一次，期望出现
`[swap-watch] selftest 写入交换链 dst=… （盯 …）`）。另踩一次编译坑：`swap_watch_hit` 定义在
`mtl_swap_watch_add` 之后，需要前置声明（`static declaration follows non-static declaration`）。

rc91 正在跑（同参数 + 自测）：自测命中 + 真实命中 0 ⇒ **定论「游戏没往交换链写东西」**，
下一步查「游戏实际用哪条出图通路」（已排除 `TextureCopy`=0 次、`WindowAcquireTexture` 全程 1 次、
本仓无 `nvnDisplay*`/默认帧缓冲入口）。

## 2026-12-13 — rc88 的「零命中」**无效**（探针地址是上一轮的）；改成 `TOTK_SWAP_WATCH=auto`

rc88 用 rc86 的地址 `0x7d618a1000,0x7d62111000` 盯，结果 `swap-watch 命中: 0` —— 但同一行日志显示
本轮实际是 `[present-ser] #1 … 槽 serial 545 546 0 0 mem **0x7eeb145000 0x7eeb9b5000**`：
**客方 alias 基址每轮随机，手填地址下一轮必然零命中，这个 0 不能当结论**（正是我上一条提醒的坑，自己还是先踩了一次）。

**改法**：登记表改成可在运行时追加 —— `nvn_mtl.m` 新增 `void mtl_swap_watch_add(uint64_t a)`
（去重、上限 8），`hle_nvn.c` 的 `[present-ser]` 分支在 `TOTK_SWAP_WATCH=auto` 时把**本轮**四个槽的 `mem`
逐个登记。rc89 正在跑（`TOTK_PRESENT_SER=1 TOTK_SWAP_WATCH=auto`，二进制 05:08）。
判读：`swap-watch 命中 = 0` ⇒ 定论「游戏从没往交换链写过任何东西」，方向改为查游戏实际用的出图通路
（已排除：`TextureCopy` 全日志 0 次、`WindowAcquireTexture` 全程仅 1 次、本仓无 `nvnDisplay*` / 默认帧缓冲入口）；
命中 > 0 ⇒ 写进去了但出图取错对象/时机。

## 2026-12-13 — 工具坑（真实损坏过一次源码，已修回）：edit 的 old_string 是**子串**匹配

给 `mtl_sub_update` 加 `TOTK_SWAP_WATCH` 探针时，我用 `sed -n` / `awk` 看到的锚点是
`… MDIE("uniform update target not in any memory pool dst=%#llx n=%#llx", (unsigned long long)dst, (unsigned long l`
——**这是显示层截断**，文件里那一行其实长 150+ 字符且以 `(unsigned long long)n);` 结尾。
edit 按子串匹配，把 `swap_watch_hit("update", dst, n);` **插进了那条 MDIE 调用的中间**，
编译报 `error: expected ')'` / `use of undeclared identifier 'ong'`（3 处）。
已按「原行 = 前缀 + 尾巴」重建（`nvn_mtl.m:3516` 恢复为完整 MDIE，探针另起一行）。
**教训**：在这个仓库里给长行加东西，先用 `python3 -c "print(repr(lines[i]))"` 看**未截断**的原文，
或者干脆锚定整行的短前缀 + 手工换行；`sed -n 'Xp'` 的输出长度不可信。

`TOTK_SWAP_WATCH` 探针最终形态：`nvn_mtl.m:3230-3243`（`swap_watch_init` / `swap_watch_hit`），
挂在 `mtl_sub_copy`（`:3247`）与 `mtl_sub_update`（MDIE 之后）两个写显存入口。
rc88 正在跑（`TOTK_PRESENT_SER=1 TOTK_SWAP_WATCH=0x7d618a1000,0x7d62111000`，地址取自 rc86 的
`[present-ser] … mem=`；注意客方 alias 基址每轮随机，**探针地址必须同轮或先跑一轮取**）。

## 2026-12-13 — rc86 显存地址对照：**交换链与绘制目标不在同一块显存**；新增 `TOTK_SWAP_WATCH`

`TOTK_PRESENT_SER=1` 已扩到同时打 `mem=`（`hle_nvn.c:3874` 的 present_exec）：
```
[present-ser] #1 idx=0 win=0x7c590024a0 ntex=2 槽 serial 545 546 0 0 mem 0x7d618a1000 0x7d62111000 0x0 0x0
```
同轮 `DM_NVN_PASSDUMP=300-301` 的绘制目标（`P … c0 ser=… mem=`）：
`ser=3145 fmt=71 1920x1080 mem=0x7b3e000000`、`ser=3154 fmt=92 1920x1080 mem=0x8b7e2a0000`、
`ser=3177 fmt=92 1920x1080 mem=0x7b3e000000`、`ser=3204 fmt=92 1024x640 mem=0x7b42000000`、
`ser=3232 fmt=92 512x320 mem=0x7b3e000000`、`ser=3253 fmt=92 128x80 mem=0x8b4b000000`、
`ser=3261 fmt=92 64x40 mem=0x8b4d000000`、`ser=3273 fmt=92 16x10 mem=0x8b7e2a0000`。
⇒ **交换链两张贴图的显存（0x7d618a1000 / 0x7d62111000）与所有绘制目标显存（0x7b3e… / 0x7b42… / 0x8b4b… / 0x8b7e…）
完全不相交** ⇒ 「游戏把画面画进与交换链共享存储的另一张贴图」这条假说**排除**。
（注意：客方 alias 基址每轮随机，serial 545/546 稳定但 mem 地址每轮不同，探针地址要每轮重取。）

**推翻一条自己上一条的读数**：rc84 的「帧 300/301 只有 5 个通道、全是 ser=1400 的 mip 链」是**日志被截断**造成的
假象 —— rc85 同参数有 54 条 P 行、通道号已到 2777（≈9 通道/帧）。真实目标集见上（含 fmt=92 的 HDR 场景目标）。

**新增探针**：`TOTK_SWAP_WATCH=<guest 地址,…>`（`nvn_mtl.m:3225` 起，`swap_watch_init` / `swap_watch_hit`），
挂在 `mtl_sub_copy`（`:3228` 调用点）与 `mtl_sub_update`（`:3498` 之后）两个「写入显存」的入口，
目标区间命中盯的地址就打 `[swap-watch] … 写入交换链 dst=… n=…（盯 …）`。
rc87 正在跑（`TOTK_PRESENT_SER=1 TOTK_SWAP_WATCH=0x7d618a1000,0x7d62111000`）：
**零命中即定论「游戏从没往交换链写过任何东西」**，届时查的方向改为「游戏用哪条出图通路」
（已排除：`TextureCopy` 全日志 0 次；`WindowAcquireTexture` 全程只 1 次；`nvnDisplay*` / 默认帧缓冲入口在本仓 **不存在**）。

## 2026-12-13 — rc84 通道转储定论：**出图取的交换链贴图从没被画过**（纯绿的直接机制）

`DM_NVN_PASSDUMP=300-301`（rc84，跑到帧 1839 死于 GPU 挂起，比 rc80 的 1800 更远）：

- 帧 300/301 共 10 个渲染通道，**颜色目标全是同一张** `ser=1400 fmt=71 1920x1080`，
  逐通道走 `lv0 → lv1 → lv2 → lv3 → lv4`（`sc=0,0,1920,1080 / 960,540 / 480,270 / 240,135 / 120,67`，
  `prim=5 vc=3`）⇒ 这是**mip 链降采样**，不是场景渲染。
- 交换链是 `WindowInitialize` 里的 `ser537/541`（第 0 次）→ `ser545/546`（第 2 次起），
  全日志 `grep "c0 ser=537 |c0 ser=541 |c0 ser=545 "` **命中 0 次** ⇒ **交换链贴图从没被开成渲染目标**。
- `TextureCopy` 全日志 **0 次**；帧 300 的 72 个函数 608 次调用里没有拷贝类入口。
- 通道行型字母：`I`(barrier) 23、`K`(dispatch cs) 21、`B` 8、`Q` 7、`Z`(pass_end) 5、`Y`(copy_b2b/signal) 5、
  `X`(清贴图) 5、`P` 5、`D`(draw) 5、`C` 3、`J` 5 ⇒ 稳态帧以**计算着色器 + 屏障**为主。
- 帧 900 的画像回到 `18 个函数 20 次调用`（与帧 2 同）⇒ 游戏在跑**静态片头循环**，不是实时场景。

⇒ 纯绿的直接机制是「**宿主出图取的贴图（交换链）里，游戏从没画过东西**」，而不是「游戏画了但画错颜色」。
但要注意本仓已知事实：**CP77 稳态每 ~4 帧重建一次窗口**（`hle_nvn.c:3182` 注释：`WindowInitialize 共 360 次，
初始化只 3 次`），重建会换交换链 serial —— 所以「交换链没被画」也可能是**窗口重建与出图取帧的 serial 错位**。

**新增探针（已编译）**：`TOTK_PRESENT_SER=1` 在 `present_exec`（`hle_nvn.c:3874`）打
`[present-ser] #n idx=… win=… ntex=… 槽 serial a b c d`（前 8 次 + 每 512 次）。
rc85 正在跑（`TOTK_PRESENT_SER=1 DM_NVN_PASSDUMP=300-301`）：把出图 serial 与 `P … c0 ser=` 目标集对照，
即可一次定论是「serial 错位」还是「游戏真的没画进交换链」。

**顺带纠正**：上一条里我怀疑 `td_note` 时序少 `+1` —— 已核实**不成立**并回退误改（布置时
`g_td_frame = 当前帧+1 = 目标帧`，`f > g_td_frame` 即「目标帧之后」）。rc82 的死因是转储快照贴图
在渲染通道内被要求重建且被拒（`storage-shared texture recreate refused (inside a render pass)`）。
另：`TOTK_PASSDUMP` 这个开关名**不存在**，仓库里是 `DM_NVN_PASSDUMP` / `DM_NVN_PASSDUMP_ALL`。

## 2026-12-13 — 纠正上一条对 rc82 崩溃的归因；TEXDUMP 的真实死因是「贴图重建被拒」

**纠正**：我先前判断 `td_note` 的 `if (f > g_td_frame)` 比 `DM_NVN_PASSDUMP` 的 `f >= g_pd_frame + 1` 少一个
加号、于是「在目标帧下一帧就 dump」——**这条不成立**：布置时 `g_td_frame = 当前帧 + 1 = 目标帧`，
`f > g_td_frame` 等价于「目标帧之后」，时序是对的（代码里那段注释已删）。
**rc82 的真实现场**（`logs/rc82.log:3512` 前四行）：
```
[totk] [长帧] 帧 305（52.33 s）整帧 146.5 ms，提交+出图 77.5 ms，GPU 11.2 ms；新建管线 0 条…
[dm] [nvn-mtl] storage-shared texture recreate refused (inside a render pass): the serial keeps a texture of its own
[dm] [nvn-mtl] FATAL 缓冲拷贝地址不在任何内存池内 src=0 dst=0x7d626bb000 n=0x320c8
```
⇒ 转储确实开跑了（帧 305 那 52 s 就是它），死因是**转储用的快照贴图在渲染通道内被要求重建且被拒**
（`recreate refused`），随后某次缓冲拷贝拿到 `src=0`。这是 TEXDUMP 自身与 `stor_recreate` 的相互作用，
不是时序问题。**（此判断已被 rc96 推翻，见最新一条）**：当时那次崩溃与探针同开，不能算 TEXDUMP 本身坏了。

**换用零新代码的两条现成证据**（rc84，`DM_NVN_PASSDUMP=300-301` + `DM_NVN_SHOT_FRAME=1`）：
1. `DM_NVN_PASSDUMP`（`:7207`，逐条记通道附件/采样/出图，按 serial）⇒ 看 serial 是否**只被清、从不作为绘制目标**，
   以及 HDR 色目标（`0x3f/metal92 1920x1080`）到底画没画东西。
2. `mtl_shot_at_present` 自带一行现成判据（`:23054`）：
   `[shot] F%ld %s ser=%llu draws since its last present %u`（`g_rt_draw_ser[]`）
   ⇒ **`draws … = 0` 就直接证明「交换链贴图从没被画过，绿 = 它的清屏色」**，即游戏没把画面拷进交换链；
   非 0 则是内容本身为绿。此前 rc80/rc81 没带 `DM_NVN_SHOT_FRAME=1`，所以日志里没有 `[shot]` 行。

**顺带否证**（同一轮）：`TOTK_PASSDUMP` 这个开关名**不存在**，仓库里是 `DM_NVN_PASSDUMP` / `DM_NVN_PASSDUMP_ALL`。

## 2026-12-13 — cleartrace 定量：**丢弃的清除只有 1 次，不是纯绿主因**；纯绿另有来源

`TOTK_CLEARTRACE=1`（新探针，`nvn_mtl.m:22437` 之后，登记每次 `ClearTexture` 的对象/区域/值）跑 rc83：
**9348 次清贴图**，其中被 `RED_ONCE(44)` 丢弃的 **1 次**：

```
【红】清贴图未实现的形态：区域 0,0 16x20（本级 32x32）掩码 0xf 可作渲染目标 1 | ser=35501 nvn格式 0x38 metal格式 71 类型 2 mips=1 数组长度=1
```

⇒ 上一轮把「丢弃清除」当作纯绿候选**被自己的定量数据否证**：1/9348 且是张 32×32 小图，撑不起整屏纯色。
清除画像（次数最多的几类，全部是整级清除，走正常路径）：
`0x8/metal23 256x256 ×894`、`0x3d/metal90 1920x1080 ×892`、`0x3/metal13 1920x1080 ×892`、
`0x3/metal13 120x68 ×892`、`0x1/metal10 1920x1080 ×892`、`0x38/metal71 1920x1080 ×749`、
`0x3f/metal92 1920x1080 ×535`、`0xa/metal55 960x540 ×446`、`0x25/metal70 1x1 ×447`。
（`0x3f/metal92 1920x1080` 与 DLSS 输入/输出同格式同尺寸，即 1920×1080 的 HDR 色目标在被正常清除。）

**同时排除**：`focus policy stored: 3 (window lifecycle pending)` 不是卡点 —— `TOTK_ASSUME_FOCUS=1` 下
`runtime_front_focus()` 已为前台，游戏在跑（帧画像交替、9348 次清除、每帧 50 次绘制）。

**结论**：纯绿 = 游戏自己渲进交换链的内容（三条替代解释都已否证：着色器回退、DLSS 1:1 拷贝、出图取帧错），
且画面停在静态片头（`帧 600/1200：18 个函数 20 次调用` 与帧 2 同画像）。
**旁证（未追）**：`[pool-query-cache] enabled=1 hits=7689 misses=27956 checked=0`（至帧 1800）——
池查询命中率仅 22%，是性能而非正确性问题，本轮不追。
**遮挡查询不是原因**：rc80 全日志无任何 `occl` 行（`TOTK_OCCL_AUTODUMP` 的触发条件是「一帧所有遮挡查询都报 0
⇒ 游戏把被查询物体全裁掉」，见 `nvn_mtl.m:4106-4113` 的注释），本轮没有该征兆。

**下一步**：不再猜，直接看内容 —— 先修 `DM_NVN_TEXDUMP` 的 `src=0` 崩溃（缺陷 1），
把某一帧的全部颜色目标转储出来，判定「绿」出现在哪一层（HDR 场景目标 / 合成目标 / 交换链）。

## 2026-12-13 — 纯绿**不是**着色器回退、也不是 DLSS：抓到两处真实缺陷（texdump 崩溃 + 清贴图未实现）、也不是 DLSS：抓到两处真实缺陷（texdump 崩溃 + 清贴图未实现）

**先排除三条**（都是 rc80 日志实测）：
- **不是着色器/管线回退**：全日志只有 5 条含「回退」，且都是 `uniform 换副本 … 表满回退 133.70 次`
  （只出现在「至帧 600」这一窗口，稳态 900–1800 全为 0）；无 `newLibrary/newRenderPipelineState 失败`、无 dummy 占位。
- **不是 DLSS 的 1:1 拷贝**：`EvaluateDlss …` 只在开机阶段出现 4 次（`rc80.log:3658/3759/3904/3928`），
  稳态不再调用，与帧 60–800 的绿无关。
- **不是出图/取帧错**：`DM_NVN_SHOT` 截的就是 present 时那张交换链贴图，绿即交换链内容。

**游戏状态**：`帧 600：18 个函数 20 次调用` 与 `帧 2` 完全同画像（`QueueSubmitCommands=1 QueuePresentTexture=1 …`），
`帧 900/1500：111/112 个函数 8154/8691 次` ⇒ 交替「一帧干活 / 一帧只出图」，**停在静态画面**（片头），
与截图四帧不变一致。

**缺陷 1（新，阻断诊断工具）**：`DM_NVN_TEXDUMP=400:…` 一开就崩，rc82 约帧 300 出头
`FATAL 缓冲拷贝地址不在任何内存池内 src=0 dst=0x7d626bb000 n=0x320c8`（`Abort trap: 6`），
且 rc80/rc81 里这条 FATAL **一次都没有** ⇒ 是转储机制自己引入的：布置请求时
`g_tp_only = f1`、`g_td_frame = f1`（`nvn_mtl.m:23158`）改变了绘制/回放路径，把一条 `src=0` 的缓冲拷贝放了出来。
**结论：`DM_NVN_TEXDUMP` / `DM_NVN_TEXRAW` / `DM_NVN_TEXPNG*` 这条诊断路当前不可用**，
要用它必须先修 `src=0`；`TOTK_TD_AT_PRESENT` 之类的新探针同理。

**缺陷 2（真实功能缺口，唯一命中的「红」）**：`【红】清贴图未实现的形态：区域 0,0 16x20（本级 32x32）掩码 0xf 可作渲染目标 1`
（`nvn_mtl.m:22434`，`RED_ONCE(44,…)`，全运行仅 1 次）。守卫只接受「整级 + 四通道全写 + 可作渲染目标」：

```c
if (c->r.xoffset || c->r.yoffset || (NSUInteger)c->r.width != w || (NSUInteger)c->r.height != h
    || (c->mask & 0xf) != 0xf || !(t.usage & MTLTextureUsageRenderTarget)) { RED_ONCE(44, …); return; }
```

现场是 **16×20 的部分区域（本级 32×32）** ⇒ 直接 `return`，**这次清除被丢弃**。
被丢的是张 32×32 的小贴图（UI/图标级），若它是某个全屏 quad 的采样源，「丢弃清除」正好能造出「整屏纯色且不随时间变化」。
**下一步（已定，优先级高于 GPU OOM）**：给这条分支补真实实现 —— 部分区域清除用
「blit `fillDestination` 到 `bytesPerRow=width*bpp` 的缓冲 + 按行 `copyFromBuffer→texture`（`origin=(x,y,0)`）」，
清除值→字节的编码按 `c->is_uint` 与 `pf` 走（该分支上方 `:22421` 已有「视图换格式按视图格式解释清除值」的先例）；
先确认这张 32×32 的 NVN 格式（`PD("X ser=… 视图格式 %#x …")` 需 `TOTK_PD`，或按 `c->tex->d.format` 打一条日志）。

## 2026-12-13 — P2 修复**已生效**（rc80 跑到帧 1800）；A/B 证明画面纯绿**早于**本修复

**落地形态**（默认开，`TOTK_DRV_C0FLAT=0` 关）：反射里的 `drv_unfillable: ["c0 dynamic index"]` 不再判失败，
改为登记 `rf.drv_c0_flat`，并给该着色器单独建一张 `0x11000` 的**平坦常量窗口**（`[0,0xA00)` 由
`driver_bank_fill` 填 NVN 驱动段表，`[0x10000,0x11000)` 装它自己的 c1 内容），绑定时用窗口顶替 c0。
四条踩坑（都真实挡过路）：
- **阻断点是 `nvn_refl.m:94`**（`nvn_refl_from_json` → `nvn_mtl.m:9321` 直接 `return nil`），**不是**运行时的
  `drv_scan`；只改 `drv_scan` 无效，前两轮因此白跑。
- 判据 `drv_c0_flat_scan` 必须容忍现场写法 `int _48 = _46 + 65600;`：`_46` 与 `+` 之间**无空格**，
  且 65600=0x10040 **不是 0x10000 的整倍数**（低 0x40 是库内偏移）——两个收紧版本都漏判。
- `nvn_refl_drv_c0_flat_on()` 的定义**只能放 `nvn_refl.m`**：`tools/pool_sources_list.m` 这条构建链只编
  `nvn_refl.m + nvn_pool_sources.m`，放宿主文件会 `Undefined symbols: _nvn_refl_drv_c0_flat_on`。
- `drv_c0_win_refresh()` 要定义在 `driver_bank_gpu` 之前（`driver_bank_fill` 在 `:14658`），插早了是
  `static declaration follows non-static declaration`。

**rc80 取证（不带任何放行开关）**：`[cp77-drv] … 建 68 KB 平坦窗口（c1 256 字节 @ +0x10000）` 两条
（`c288f3817eafb1d02f7b55ef`、`857fbccd3ae4dedde8034fa9`），无 `反射转换失败`、无 `FATAL shader translation`，
出图后跑到**帧 1800**；`内存 至帧 1800：常驻 7650 / 驱动 18498 / 驻留集 1793 / 池 97`
（**驱动 ≈5 MB/帧** ⇒ P1 的 `stor_keep_on_remap` 保持有效）。
**新阻断**：帧 ~1800 `FATAL GPU 连续超时 / 挂起`，
`MTL4CommandQueueErrorDomain Code=3 "Insufficient Memory (kIOGPUCommandBufferCallbackErrorOutOfMemory)"`
（栈 `abort_report ← stor_alias_texture.cold.1 ← __mtl_sub_commit_block_invoke.146 ← addFeedbackHandler`）。

**画面 A/B（关键）**：`DM_NVN_SHOT="60,200,400,800:…"` 下 `flat-*.png`（rc80，平坦窗口）与
`old-*.png`（rc81，`TOTK_DRV_C0FLAT=0 + TOTK_DRV_UNFILLABLE_WARN=1` 旧行为）**md5 完全相同**
（`f63171196c50ff3a90e471fd8c61baa6`），都是**整屏纯绿**、四帧不变。
⇒ 纯绿不是本修复引入的回归；但也说明修复尚未改变画面 —— 而这个着色器读 c1 的 UV 做**全屏贴图**，
正是出图链路上的那一个。游戏确实在渲染：`渲染通道 至帧 1800：每帧 32.5 个`、`每帧绘制 50 次 / 258.49 M 条指令`。
**内存曲线对照（同机同参数，rc80=平坦窗口 / rc81=旧行为）**：

| 帧 | rc80 驱动账 | rc81 驱动账 | rc80 常驻 | rc81 常驻 |
|---|---|---|---|---|
| 600 | — | 14261 MB | — | 8227 MB |
| 900 | 15206 MB | 14483 MB | 7520 MB | 7845 MB |
| 1200 | 16174 MB | 15216 MB | 7554 MB | 7720 MB |
| 1500 | 17201 MB | 16170 MB | 7597 MB | 7811 MB |
| 1800 | 18498 MB | （已终止） | 7650 MB | （已终止） |

⇒ 两轮增长斜率一致（**≈3.3 MB/帧**）、常驻都平稳在 7.6–7.8 GB ⇒ **平坦窗口不带来任何额外分配**，
驱动账上涨与 P2 无关，是独立的 P1 残余问题（rc81 的「延迟释放队列 1222–1719」与 rc80 的 0 差异来自
rc80 另带了淘汰档位环境变量，不影响本结论）。
**下一步（已定）**：在 `present_exec` 直接回读 `o->tex[idx]` 中心像素 + 打 `R.cc[]` 清屏色，
区分「游戏渲进交换链的就是绿」与「交换链内容对、出图/取帧错」。
（`nvn_mtl.m` 里**没有** `getBytes:` 用法、也没有现成单像素回读函数，需按 `readback_buffer_take`（`:997`）
+ blit 自己搭一条；`drawTexture` 这个符号在本文件不存在。）

## 2026-12-13 — **P2 定论：`c0 dynamic index` 不是驱动段表，是「跨常量库」的 LDC 地址模式位被翻译器丢了**

`agent-6` 只读复核（结论 + 我逐条落地）：

- **MSL 现场在磁盘上**：`cp77_work/build/shader-cache/rt-totk-native-v9-unverified-nvn-default-depth-v1-predicated-writes/c288f3817eafb1d02f7b55ef6067163e6313e97d2a256fff7db6ecd2a8f7ecb0-cf7f66b934a8_b.metal`（100 行，同目录有 `.code` / `.spv` / `.res.json` / `_b.json`）。两处动态读：
  ```metal
  float _43 = as_type<float>(int(gl_VertexIndex));
  int _46 = as_type<int>(_43) << 3;                          // 变部 = gl_VertexIndex*8
  int _48 = _46 + 65600;                                     // 65600 = 0x10040，静态基址（烧进 LEA 立即数）
  uint _53 = as_type<int>(_43) << 2 ... ；float _59 = (*spvDescriptorSet0.vp_c0)._m0[_55][_57];   // 动态读①
  float _67 = (*spvDescriptorSet0.vp_c0)._m0[_63][_65];      // 动态读②（c0 + 0x10044 + vi*8）
  ```
  反汇编 `.code` 才是决定性的：`+0x90 LEA R1, R0, 0x10040, shift=3` → `R1 = (gl_VertexIndex<<3) + 0x10040`；`+0xb0 LDC R8, c[bank=0][R1+0]`，其中 **`Bits(78,80)=2`（地址模式≠0）、`size=5`（64 位 = 2 个 float）**。对照 `+0xa0 LEA R0, R0, 0x4, shift=4` → `LDC c[bank=1][R0+0]`（模式位 0，被正确归到 `vp_c1`）。
- **语义**：Ampere 常量地址 = `bank<<16 | 库内偏移`，所以 `0x10040` 是 **库 1 的 +0x40**，不是「c0 存储缓冲表的第 4100 项」。数据一一对上：`_b.json` 的 `c1` 解出 `+0x00..0x30 = (1,1,0,1)(1,-1,0,1)(-1,1,0,1)(-1,-1,0,1)`（四角裁剪坐标，`gl_Position` 走 `vp_c1[vi*16]`）、`+0x40 = (1,0,1,1)`、`+0x50 = (0,0,0,1)` ⇒ 按 stride 8 取即 **与四角对应的 UV**。这个 VS `sbufs: []`、`vertex_inputs: []`，是纯常数驱动的屏四边形（vertex pull 自常量段）。
- **排除项**（都验过）：不是句柄表二次解引用（两个 float 直接进 FFMA 当坐标，无派生访存）；不是「运行期决定第 N 个 SSBO 基址」（`(0x10040-0x110)/16 = 4100.5` 不整除）；不是「游戏 UBO 撞进槽 0」（它的 UBO 是 `vp_c9` reg6，`drv_reads` 里 c0 **没有任何静态偏移读**）。
- **翻译器缺陷的确切位置**：`games/cp77/tools/totk_xlate/patches/0038-ampere-bindless-constant-buffers-and-txd-register-handle.patch` 把守卫从 `x.Bits(78,80) != 0` 放宽成 `== 1` ⇒ **模式 2 被当普通 `c[bank][Ra+imm]` 吞掉**，跨库位留在下标里。C# 源码在库内（`tools/totk_xlate/*.cs` + `tools/build_shader_service.py`），但本机 **没有 dotnet**（`which dotnet` 空）⇒ 根治 patch 暂时编不了。
- **一个必须记住的纠正**：这条「读到 0」的说法**不成立**。c0 绑的是帧竞技场 `arena_alloc_u(0xA00)` 的切片（`nvn_mtl.m:14687/14717`），下标 4100 = +65600 **越出分配约 64 KB、落在同一块竞技场的其它分配上** ⇒ 现在拿到的是**垃圾不是 0**，所以「带 `TOTK_DRV_UNFILLABLE_WARN` 能跑到 1900 帧」不能当作该着色器已被满足的证据。
- **同一条 LDC 还卡着第二个变体**：`…-abb97385a983` 在直译路线上报 `NotSupportedException: Ampere b82 at 0x30: LDC with a bindless bank or an address mode (000e300000008a00000000000001087b82)`，日志 **148 行**，伴随 `[RED] … translation failed: its draws are skipped`。宿主方案只救已译出的那个变体。

**已落地的宿主修复（默认开，`TOTK_DRV_C0FLAT=0` 可关）**：不重编翻译器，改成给这类着色器供**平坦常量窗口**：
- `nvn_refl.h:40` 新增 `uint8_t drv_c0_flat;`（在 `c1_len` 之前）。
- `nvn_mtl.m` `drv_scan()` 里动态读 bank0 时置位该标记；新增 `drv_c0_flat_scan(const char *s)`（只认 SPIRV-Cross 形如 `= _NN + <lit>;` 且 `lit ∈ [0x10000, 0x20000)` 且 `lit & 0xffff == 0` 的基址 —— 保守，避免误伤 oot/totk/dkb）。
- 新字段 `NvShader.drvwin / drvwin_gpu`（`:8488` 行内声明处）；`drv_c0_win_make()` 在 `shader_load_mode` 的 `c1_store` 之后（`:9367` 附近）为命中的着色器分配 `0x11000` 共享缓冲，`[0,0xA00)` 由 `driver_bank_fill()` 每帧重取、`[0x10000,0x11000)` 装入该着色器自己的 c1（最多 4 KB），并打印 `[cp77-drv] …建 68 KB 平坦窗口`。
- 绑定处（`:15994` 的 `NVN_RB_DRV0` 分支）插在零段回退与 `driver_bank_gpu()` 之间：`else if (bank == 0 && sh->drvwin) { drv_c0_win_refresh(...); slots[aid] = sh->drvwin_gpu; USE(...); }`。**没有窗口时行为逐字节不变**（oot/totk/dkb 仍走构建期拒绝）。
- 验证方法（已排好的一轮 `logs/rc77.log`）：① `grep -a "c0+dynamic"` 应为 0；② 不带头也不该再 FATAL；③ `[cp77-drv]` 出现 1 次；④ `TOTK_C0_UBO_LOG=30` 的 `[c0] ... drv v 1/0` 现场确认槽 0 无游戏缓冲；⑤ 截图 `DM_NVN_SHOT="60,200,400,800:.../flat-%d.png"` 看这个屏四边形元素是否从无/花变正常；⑥ 回归 `TOTK_DRV_CACHE_CHECK=1` 不许报 `driver bank cache mismatch`。

## 2026-12-13 — P1 根因确认并落地为默认修复（`stor_keep_on_remap`）；P3 十入口补齐

**修复已翻转为默认开启**（`nvn_mtl.m:1641` `stor_keep_on_remap()` 现返回 true，`CP77_STOR_DROP_ON_REMAP=1` 可切回旧行为做回归）。
`rc75`（默认构建，不带任何新开关，帧 1800 实测）：
```
随内存池释放：38482 → **0**；共享存储条目稳定在 1898（不再无限增殖）
站点 6961 兜底建图累计：2624 次（修复前同一帧位是 47784 次）
重建 137 次 / 闲置回收 1454 次（回收通道正常工作）
帧 600 驱动账 15.1 GB → 帧 1800 18.2 GB（**+3.1 GB / 1200 帧 ≈ 2.6 MB/帧**，此前是 260 MB/帧）
常驻稳定 7.8–8.1 GB（此前帧 900 就 89.9 GB 触发内存墙）；进程已越过此前必死的帧 1294
```
⇒ 指数级爆炸已消除，只剩每帧 2.6 MB 的残余增长（怀疑是 `wb_drop_range` 丢弃的 MTLBuffer 与视图；下一步用 `res_audit_make` 的 `newBufferWithLength:` 真值对账）。

**P3（十个 NS2 缺失入口）已补齐**（`cp77_nvn_dlss.c` + `nvn_obj.h` + `hle_nvn.c`）：
- `queue_t` 原只占 24 字节（`NVNqueue` 保留 0x40），尾部扩到 88 字节：新增 `rt_cmd/rt_ctl/rt_comp/rt_rt/rt_reset_fence` 与 `use_cmd/use_ctl/use_comp/use_rt`、`dbg_hashes_*`。
- `nvnQueueGetTotal{Command,Control,Compute,RayTracing}MemoryUsed` 返回客体累计值；**宿主从不从 NVNqueue 的池分配任何东西**（命令缓冲区是自建环形缓冲、纹理/缓冲直接来自 MTLDevice），所以答 0 是语义正确而非占位，注释已写明。
- `nvnQueueResetMemoryUsageCounts` 清零并把 `rt_reset_fence=submits` 记进客体。
- `nvnQueueBuilderSetRayTracingMemorySize`：`queue_builder_t` 正好 0x40 放不下新字段 ⇒ 尺寸带魔数 `0x52543077` 暂存进 `flush`（该字段只由 `QueueBuilderSetCommandFlushThreshold` 写、宿主无人读），`nvnQueueInitialize`（`hle_nvn.c:1088`）识别魔数搬到 `queue_t.rt_rt`；补 `nvnQueueBuilderGetRayTracingMemorySize`（names.txt:721）。
- `nvnProgramBuilderSetDebugDataHashes` 参数实为 `(builder, uint64_t n, const uint64_t *hashes)`（names.txt:706）；只给调试工具读，构建器无空间 ⇒ 不存储，补 `Get` 答空（names.txt:694）。
- `nvnSamplerPoolRegisterSamplerBuilder` 早先已按 `nvnSamplerPoolRegisterSampler` 同形实现（登记 `mtl_reg_samp`）。

**P0 复核**：DLSS 十三入口按客体布局直写（`cp77_nvn_dlss.h` 偏移来自 `S2Arm/graphics/nvn/gfx/nvn/nvn2_cmd.h:43-94`），`GetOptimalSettings` 六个出参全部写回，`nvnDlssNetworkInitialize` 答会话可用 —— 且**没有任何 `NVN 未实现被调用` 日志**，`signal=` 计数为 0。

## 2026-12-13 — ~~P1 根因定论并修复（默认开启）~~（见上，已翻转为默认并复测）

**决定性对账（`CP77_SITE=1`，硬计数器 `nvn_count_texinit/texfin`，帧 2100）**：
```
客方 nvnTextureInitialize 累计 117505 次 / nvnTextureFinalize 累计 116135 次（差值 ~1400，稳定）
站点 6961（tex_mtl_p 兜底建图）：修复前 29019 次 / ~78 GB；修复后 2893 次 / ~4.5 GB
共享存储贴图：随内存池释放 38482 次 → **0 次**；闲置回收 1517（回收通道本来就在工作）
帧 600 驱动账：修复前 70200–82000 MB → 修复后 **约 14000–16000 MB**
进程寿命：修复前帧 600–900 触发内存墙 abort → 修复后跑到帧 2100（exit=134 仍是 c0 未填 FATAL）
```
**因果链（全部实测）**：
1. 游戏在稳态**每帧初始化 ~56 张贴图对象、并终结 ~56 张**（`hle_nvn.c:668` / `:733`），净存活稳定在 ~1400 —— 这是它自己的贴图环形池，语义完全正常。
2. 但它**循环使用内存池**：rc67 的 `[pool-count]` 显示同一 `mem=0x7938ffb000 size=0x33000 flags=0x24` 被「终结 #301 → 初始化 #437 → 终结 #302 → 初始化 #438 …」无限交替，**物理页没变，只是虚拟基址换了**。
3. `mtl_pool_del()`（`nvn_mtl.m:1660`）在池注销时执行 `stor_drop_range(lo, hi)` —— 而 `g_by_storage` 的键是**物理地址**（`stor_key_of` 走 `t->mem` 即 vaddr→paddr 翻译）。按虚拟区间删除会把**仍然有效的物理页上的条目**一起删掉。
4. 条目被删 ⇒ 该物理存储的基图失去引用 ⇒ 下一次建图（新 serial、同一物理内存）只能重建。**这就是每帧 ~48 张一次性 Metal 贴图的真正来源**，而不是此前怀疑的「Format 视图升级循环」「死序号跟随」「池重映射洪流（rc66 已证其非每帧事件）」「淘汰档位失效（rc59–61 证其只影响副本）」「块压缩不参与共享」（rc62 证其对增长无影响）。
5. `serial_del`→`stor_unref_locked`（`nvn_mtl.m:4543` / `:~4090`）**不会**删条目（只摘 `g_stor_of_obj` 映射并把 `idle_fence` 置位）⇒ 终结路径本来就是干净的，元凶只有 `stor_drop_range`。

**修复**：`stor_keep_on_remap()` 默认改为 **true**（保留条目，池注销只丢 buffer/写回缓存），用 `CP77_STOR_DROP_ON_REMAP=1` 可切回旧行为做回归。附带收益：`[copy-restore]`/淘汰通道的数据现在才有意义。

**尚未解决（下一步）**：帧 2100 驱动账仍在涨（约 **+2.2 GB / 300 帧**），且驻留登记 ~7.8 GB ≪ 驱动 19 GB ⇒ 剩余增长来自 `wb_drop_range` 丢弃的 MTLBuffer / 视图 / 未回收的 `NvPkg` 副本，需要继续用设备钩子（`res_audit_make` 的 `newBufferWithLength:` 计数）对账。

## 2026-12-13 — 淘汰档位实测：通道打开了，但**斜率没塌**，因为这批贴图「每帧都被碰到」

**三轮 A/B（全部 `OOT_RESIDENT_AUDIT=1 TOTK_XFER_SOFT=1 TOTK_RES_AUDIT=1`，帧 600 口径，设备钩子真值）**：

| 轮次 | 淘汰配置 | 唯一建图 | 驱动账 | 常驻 | 延迟释放队列 |
|---|---|---|---|---|---|
| rc58 | 基线（macOS 默认 `mode=0`，即淘汰关闭） | 34186 次 / 92.8 GB | **82.2 GB** | 75.5 GB | 0 |
| rc59 | `TOTK_TEX_EVICT_IDLE=3000`（mode 3） | 31798 次 / 88.0 GB | **78.1 GB** | 71.6 GB | 0 |
| rc60 | `+CP77_EVICT_OWNED=1` | 30151 次 / 82.5 GB | **61.0 GB** | 54.7 GB | **857** |
| rc61 | `IDLE=300`（极激进，闲置 300 提交即淘汰） | 36371 次 / 99.8 GB | **72.6 GB** | 66.2 GB | 0 |

**三条结论**：
1. **`pkg_evict_sweep` 的默认档位对 cp77 完全不生效**：`nvn_mtl.m:9885–9899` 里非 `GAME_OOT` 的 macOS 构建 `idle_age` 默认 **0 ⇒ mode=0（关闭）**。所以此前所有轮次的贴图副本**永不淘汰**。
2. **`owned` 位是第二道墙**：`nvn_mtl.m:9905` 原句 `if (!pk->tex || pk->owned || pk->hashed) continue;` —— 注释「only copies the GPU never rendered into are dropped」。3A 的渲染目标几乎全被 GPU 渲过 ⇒ 全部不灭。新增 `CP77_EVICT_OWNED=1` 后驱动账 82→61 GB（**−26 %**）、延迟释放队列首次出现 857，说明通道确实打开。
3. **但门槛型淘汰对这类负载天然失效**：rc61 把 `idle_age` 降到 300（0.1 s）后 `[copy-restore]` 统计**仍是全 0**（没有一张被淘汰过、也没有重传）⇒ 这些 `NvPkg` 的 `pk->used` **每帧都被刷新**（渲染目标每帧被绑定/绘制），任何「闲置 N 次提交」判据永远不成立。同时建图数**不降反升**（34186→36371），因为一旦淘汰就重建。
   ⇒ 正确方向不是「按闲置」，而是**按内存水位强制淘汰**：`nvn_mtl.m` 里现成的 `mode 1`（`evict_available()` + `res_over_working_set()`，`TOTK_TEX_EVICT=1` 触发、按 `low/high/crit` 阈值）或 `TOTK_GPU_BUDGET_MB`（`gpu_budget_check`，超线先 `defer_drain()` 再丢退役对象）才是 3A 该用的档位；`mode 1` 的候选筛选同样带 `pk->owned` 排除，需要与新开关配合。
4. 另：`res_remove_body` 的探针配对缺陷**已修**（重复 `res_remove` 会把净持有减成负数；改为关联对象标记只出账一次）；`tex_acc_print` 排序不交换 `g_tex_site_name[]` 的名字错位缺陷**仍未修**，那张表只能看数不能看名。

**下一步（两条并行）**：
- `CP77_MAKE_BT=12`（`cp77_make_bt_capture` / `cp77_make_bt`，`nvn_mtl.m:530–560`）抓稳态建图的**原始返回地址栈**（`dladdr` 在本工程拿不到本地 static 函数名，前两版因此打出空串，已改为原样打地址、离线 `atos`）。
- `agent-5` 静态穷举 58 个 `newTextureWithDescriptor:` 调用点，找出**绕过 `g_by_serial`/`g_by_storage` 查表、每帧无条件新建**的那一条，并给出修复位置。

## 2026-12-13 — P1 定论：驱动账 ≈ **宿主唯一建图量**，不是回收失效，是**每帧 55 张贴图 × 600 帧都在新建**

**决定性探针（设备级分配钩子）**：`nvn_mtl.m` 里用 `method_setImplementation` 换掉设备的
`newTextureWithDescriptor:` / `newBufferWithLength:options:`（原实现存 `g_dev_tex_old` / `g_dev_buf_old`），
装点位 `res_audit_make` 内（`if (!g_dev_tex_old) dev_alloc_hook_install();` —— **注意 1218 行时装钩子会失败**，
那会儿 `g_res_audit` 还是 0，rc57 就是因此打印全 0）。为什么必须在设备层数：`[g_dev newTextureWithDescriptor:]`
在 `nvn_mtl.m` 里有 **58 个调用点**（1100/5449/5560/6484/6719/6889/7581/13659/13673/17041/17070/17504/…），
早先只在 3 个点插桩，导致 rc54/55 出现「建 3320 个 / dealloc 15124 个」这种荒谬组合。

**rc58（帧 600，基线）**：
```
设备真值：newTextureWithDescriptor: 共 34186 次 / 92807 MB，newBufferWithLength: 共 3299 次 / 18123 MB
真死对账：宿主建图累计 34187 个 / 92815 MB ⇒（驱动账 82218 MB）
内存 至帧 600：常驻 75539 MB，显卡已分配 82210 MB，驻留集 1636 个，内存池 99 个
```
⇒ **驱动账 82.2 GB ≈ 宿主唯一建图 92.8 GB 的 89 %**（差额即已回收部分）。**「90 GB 不在登记链上」的疑问到此关闭**：
它就在登记链上，只是**登记的对象数（驻留集 1636 个 / 6.9 GB）只是存活的一小部分快照**，绝大多数建出来的图
在生命周期内**既在 serial 表里、又已摘出驻留集**，所以前几轮拿驻留集大小去对驱动账一直对不上。
（`dealloc` 侧字节数 324 GB ≫ 建图 92 GB，是 `NvAllocTrack` 在重复 `res_add` 时 `alive/alive_bytes` 被二次扣减的下溢产物；
**只信个数，不信 dealloc 字节**。已把建图侧改为按对象身份去重 `g_make_counted_key`。）

**真正的根因（代码级，`nvn_mtl.m`）**：
1. `stor_key_of`（`:4045` 附近）对**块压缩格式**（BC1/BC7：`nvn_fmt_bpb` 返回 `bw/bh != 1`）**直接返回 0** ⇒
   这类贴图**不进 `g_by_storage`、没有存储条目**，于是 `stor_release_holders_locked`（`:5536`）这条
   「存储条目被丢 ⇒ 把它名下所有 serial 一并摘掉」的回收通道**对它们永不触发**。
2. serial 表里这些对象由 `NvPkg.tex` 强持有；客方 `TextureFinalize` 全程只有 8 次 ⇒ **serial 不会被 `serial_del` 清掉**。
3. `pkg_evict_sweep`（`:9882` 起）是唯一的主动回收，但：
   - macOS 非 OOT 构建默认 `mode = 0`（**淘汰整个关着**：`idle_age` 默认 0 ⇒ 只有 `TARGET_OS_IPHONE` 才 mode 1）；
   - 即便打开（`TOTK_TEX_EVICT_IDLE=3000`，rc59），候选过滤是 `if (!pk->tex || pk->owned || pk->hashed) continue;`
     —— **`owned`（GPU 渲过的镜像副本）永久豁免**。3A 的渲染目标全是 `owned` ⇒ 一张都淘汰不掉（rc59 与 rc58 同量级 78 GB）。
4. 于是每帧新建的贴图（rc58：600 帧 34186 张 ≈ **57 张/帧**、155 MB/帧）**只增不减**，直到驱动 OOM。

**已落地的改动（都带开关，默认行为不变）**：
- `CP77_EVICT_OWNED=1`：让闲置同样久的 `owned` 副本也进淘汰候选（见第 3 点的行号）。
  **实测 rc60（帧 600）**：驱动账 `82210 → 60968 MB`、常驻 `75539 → 54670 MB`（**−26 %**），唯一建图 `92.8 → 82.5 GB`，
  延迟释放队列首次出现 857 ⇒ 通道确实打开；但**每帧增长斜率没塌**，仍在 ~100 MB/帧。
- `TOTK_XFER_SOFT=1`：`FATAL 缓冲拷贝地址不在任何内存池内 src=0`（`:3101`，客方传空源地址）改为跳过该次拷贝 + 限打 8 行。
- 修：`res_audit_make` 按对象身份去重；净持有改为只打 dealloc 口径；驻留集按类清点在本 SDK 不可用
  （`MTLResidencySet` 无 `enumerateAllocationsUsingBlock:`，`memorySize` 恒 0，rc54/55 实测）。

**正在跑（rc61）**：`CP77_EVICT_OWNED=1` + `TOTK_TEX_EVICT_IDLE=300`（极激进，闲置约 5 帧即淘汰）。
判据：若驱动账随帧数走平 ⇒ P1 关闭为「淘汰档位问题」，可开始追画面；若仍线性涨 ⇒
剩下一类**既不进存储表又每帧新建且不闲置**的对象（很可能是每帧不同的新 serial 立即被用到），
下一步就从 `serial` 分配器侧看客方是否每帧新建 NVNtexture（`TextureInitialize` 全运行仅 749 次，已排除）。




## 2026-12-13 (later) — 驻留四本账对齐：宿主自己的贴图**该摘的摘了、该死的也死了**，79 GB 不在登记链上

**先纠正两处引用错误**：源码目录是仓库内 `games/cp77`（不是外部 `cp77_work`，后者只放构建输出与日志；写成短路径时 `cd` 会静默失败导致「以为重编了其实没有」——本时段 rc45/rc48 两轮就是拿旧二进制跑的）。行号均为当前文件实测。

**新探针（`OOT_RESIDENT_AUDIT=1`，全部在 `nvn_mtl.m`）**：
- 建图侧 `res_audit_make`：`:5482`（`stor_recreate`）、`:6405`（主建图）、`:6801`（缓冲别名贴图）
- 退役侧 `res_audit_free`：`defer_drain` 两出口 `:812`（仍被引用而丢弃）/`:816`（真退役）
- 注册净持有：`res_add_at` 内按类累加 `:600` 附近、`res_remove_body` 内按类扣减
- 真死：`NvAllocTrack dealloc` `:503`
- 打印点：`held_park_report` `:4211`（每 5 秒/每次 mem-stat 都会打）

**rc52（帧 600，基线）**：
```
驻留对账：宿主建图 3673 个 / 16580 MB，退役侧释放 41358 个 / 131852 MB，仍被引用而丢弃 1076 个 / 8146 MB
注册对账：驻留集当前持有 贴图 72 个 / 111 MB + 缓冲 24 个 / 1276 MB = 1387 MB（驱动账 77926 MB、allocationCount 1654）
         累计 建 贴图 36946 个 / 99433 MB、挂 缓冲 4645 个 / 280371 MB
         累计摘 缓冲 4621 个 / 279095 MB、贴图 36874 个 / 99322 MB
内存 至帧 600：常驻 71445 MB，显卡已分配 77918 MB，延迟释放队列 0，驻留集 1653 个，内存池 98 个
```
**四条被推翻的假设（都是硬数字推翻的）**：
1. **「贴图从不摘除」错**：`res_remove_body` 对贴图累计摘了 **36874 个 / 99.3 GB**，与挂载侧 36946 个 / 99.4 GB **几乎逐项配对**。
2. **「缓冲漏」错**：缓冲挂 280.4 GB / 摘 279.1 GB ⇒ 净持有仅 **1276 MB（24 个）**，池的零拷贝映射与上传块都在正常回收。
3. **「驱动回收滞后」错**：缓冲能即刻回收（净 1.2 GB），说明 `currentAllocatedSize` 反应灵敏。
4. **「滞留池」不是落点**：仍被引用而丢弃的贴图 1076 个 / 8.1 GB，引用数**全部 ≥3**（1 和 2 的桶都是 0），但相对 79 GB 只是 10 %。
⇒ **驻留集此刻只钉住 1387 MB，而驱动账 77.9 GB**：增长既不在「活着的登记对象」里，也不在「驱动没回收」里。

**同轮 A/B（详见上一条目）**：
- `CP77_PFV_EAGER=1`（rc43）**不是解药**：`重建 4053→39866` 归零不成立，改为**贴图重传暴涨**（帧 600 达 **172683 次**、常驻 76 GB），比基线更差 —— 关掉就地升级后每个 serial 走独立重传。
- `TOTK_PRESENT_SKIP=1`（rc44）帧 600 驱动账 53 GB vs 基线 67 GB ⇒ 出图侧只占约 1/5，大头在渲染流水线本体，不是 present ring。
- `TOTK_GPU_NOCOMMIT=1`（rc42）不可用：客方不退出（跑到帧 63000），驱动账冻结 454 GB 而 RSS 7.3 GB，只说明「无提交时无退役」，不能当判据。
- 新发现并降级：`FATAL 缓冲拷贝地址不在任何内存池内 src=0 dst=… n=0x320c8`（`:3101`）在 rc34/37/46/48 复现，**src 恒为 0**（客方传了空源地址）；新增 `TOTK_XFER_SOFT=1` 跳过该次拷贝并限打 8 行，默认仍 MDIE。
- 探针缺陷修复：本 SDK 的 `MTLTexture` 协议**不暴露 `parent`**，「只数基图」做不到 ⇒ make/free 改为同口径（含视图，绝对值是上界，差值仍可用）；`tex_acc_print` 排序不交换 `g_tex_site_name[]` 的名字错位缺陷**仍未修**（那张表只能看数不能看名）。

**rc53–rc55 追加**：
- rc53 编译失败（探针与既有 `g_dead_bytes[4]` 同名冲突、且净持有被重复 `res_remove` 减成负数），那轮打印的数字来自**旧二进制**，不作数。
- rc54（帧 900，exit=86 内存墙）：驻留集当前 6263 MB（贴图 670/1073 + 缓冲 67/5190）vs 驱动账 **93098 MB**；`集合内存足迹 memorySize = 0`（本 SDK 不填）；`enumerateAllocationsUsingBlock:` **不存在** ⇒ 无法按类枚举驻留集（rc55 实测）。
- rc55：共享存储表「条目 37913 / 随内存池释放 37490 / 闲置回收 48」⇒ **`g_by_storage` 不泄漏**；驻留集明细里最大两项 行 6900（主建图，登记 38646/撤销 37604）与 行 5555（`stor_recreate`，4193/4156）。
- **计量本身被查出有缺陷**（这是我前几轮数字互相矛盾的原因，先记账再下结论）：
  1. `res_audit_make` 用 `allocatedSize` **对视图也累加**，而视图报的是父图字节 ⇒ 同一块被数多次（「建 131 GB / dealloc 432 GB」这种不可能组合即此产物）。已改为按对象身份去重（`g_make_counted_key` 关联对象）。
  2. `res_add_at` 的 `g_live_tex_*` 在「已登记」分支内，但同一对象被反复 `res_add`（rc53 的 36946 次 vs 建图 3673 个）时**不会**重复累加，而打印处用「累计 − 当前」做减法时把视图/父图混算 ⇒ 出现 `4294967288 个` 这种下溢。已改为只打印 dealloc 口径。
- 结论仍成立的三条（不依赖被推翻的计数）：① 增长是**固有**的，与 PFV 就地升级、remap 作废、停放表、死序号跟随、present 都无关（rc37/39/43/49/44 五种配置帧 600 驱动账同阶 67/70/72/74/53 GB）；② 缓冲侧账目自洽（挂 259 GB/摘 258 GB），**只有贴图侧**净增长；③ 宿主登记链（驻留集 6.3 GB + 停放 + 共享存储）远小于驱动账 ⇒ 差额是**仍存活但已摘出驻留集的宿主贴图**。
- 新跑 rc56：用修好的去重计数器给出「唯一建图 / 唯一 dealloc / 净存活字节」三元组，直接与驱动账对比。若净存活 ≈ 驱动账 ⇒ 定论为「摘出驻留集 ≠ 释放」，修法是退役时把 serial/存储条目一并摘掉（而不是只 `res_remove`）；若净存活 ≪ 驱动账 ⇒ 分配不经这些点，需换 `MTLHeap`/`allocation` 口径重查。

**原计划下一步（rc53 在跑）**：`真死对账`（NvAllocTrack dealloc 累加 `g_dead_*` vs `g_make_*`）。判据：若「已建 − 已 dealloc」≈ 驱动账 ⇒ 79 GB 是**从未挂探针/未登记的对象**（`res_add_at` 有 `res_on_heap` 早退、`prompt_upload` 等旁路）；若仍 ≪ 驱动账 ⇒ 分配根本不经这些建图点，需要按 `MTLResource` 全量枚举（注意 `CFCopyLiveObjects` 在本 SDK 不可用，rc17 已验证会 SEGV）。

# Cyberpunk 2077

## 2026-12-13 — the growth is double-counted, and the real duplication source is the **virtual** storage key

Agent-2 closed the residency question with exact numbers and pointed at the one table that is *not* balanced.

**Residency accounting is clean (the "who pins it" thread is dead).** `res_remove` (`nvn_mtl.m:585-597`) does the bookkeeping
that `g_res_objects` cannot: the table is weak (`weakObjectsHashTable` at `:569`), so its `objectForKey:` does **not** retain —
a freed allocation leaves a nil slot that only `countByEnumeratingWithObject:` (`:4619-4626`, inside the `TOTK_RES_AUDIT`
branch) counts as garbage. That is why `项 N == 弱引用表 N` in every sample while the creation-site `驻留` column was 1063:
`g_res_site[0]` counts **heap-backed** allocations (`res_on_heap()` → `t.heap != nil` at `:506-510`, 12041 × 8 MB
`g_stor_of_obj`/`g_alias_map` entries) which deliberately skip the residency set (`g_res_skip_heap`, `:492/:564`).
The full identity holds:
```
g_res_live_bytes(10999) ≈ Σ site[i].alive_bytes(10241) + heap bytes(768)   and   driver 18486 ≫ RSS 7593
```
⇒ `currentAllocatedSize` is **reserved**, not resident: ~10.9 GB pinned + ~7.6 GB untouched reservation. My earlier
"40541 MB un-freed" figure was inflated by the tracker-replacement defect (fixed: attach `NvAllocTrack` once,
`nvn_mtl.m:574-581`) — do not read the old numbers.

**The duplication source (this is the P1 answer):** `stor_key_of` (`nvn_mtl.m:4091`) keys on `t->mem`, and `o->mem` is a
**guest virtual** address (`hle_nvn.c:663 o->mem = s->pool->mem + s->off`; `nvn_obj.h:43 uint8_t *mem`). The pool table
`g_pools` stores the same object as `ent.lo = (uintptr_t)mem` (`nvn_mtl.m:1365`) and `:1387` already keeps the
`guest base -> host base` pair, but the storage key never uses it. So when the guest re-registers the same physical memory
under a different virtual address, every `stor_acquire` misses → new `MTLTexture` (~110 MB/frame). That is the *same* root as
the `alloc-2.tsv` churn (11654 new textures per 100 frames, dead 12550 vs live 1498) and it also explains why
`CP77_STOR_KEEP_ON_REMAP=1` flattened memory: it stops the drop, not the virtual-key miss, so it papers over the same thing.
The correct fix: key on `pool->buf` + offset, or re-home the entries when `pidx` moves a range to a new host pointer
(`wb_invalidate:4994` shows the pattern).
Corollary (agent-3's point, confirmed): at `mtl_pool_del` (`:1424`) skipping `wb_drop_range` (`:4978-4986`) or
`BOTW_LATE_DROP` would be wrong — `wb_drop_range` flushes write-backs through the zero-copy buffer; its own comment
`:4973-4977` records a 2026-10-24 sead free-list corruption (pixel data `0x7a7a7a7b7b7a7774` landing in `next/free_list[]`)
from exactly such a skip. `BOTW_LATE_DROP` is a no-op for cp77 (`nvn_obj.h:280/:348`).
Also corrected: `nvnMemoryPoolFinalize`/`MemoryPoolFinalize` **does** reach the host path (`memorypool.cpp:8 → :43` is the
live caller), so the pool churn is real guest traffic, not a host artifact.

**Measured refinement of the mechanism (alloc-6.tsv + rc33, both this hour):** the per-frame flood is **not** primarily the
virtual-address key. Aggregating the 36081 traced creations of frames 0–599 by `(mem, L.size, w, h, levels, format)`:
27 pool addresses each get **122 identical re-creations** (≈ every 5th frame), and 675 such groups contribute **34597 of the
36081 events**; separately 127 layouts appear at several addresses (mostly legitimate: 24 back-buffer addresses for
1920x1080). So the loop is "same pool address + same layout, recreated every few frames", and `stor_acquire`
(`nvn_mtl.m:444023-444028`) says `g_stor_miss_reason = 2` with `holders == -1`, i.e. the **entry is gone from
`g_by_storage`** — nothing ever assigns `e->tex = nil`, so it is a delete, not a clear. The deletion candidates are
`stor_sweep` (`:5547-5550`, predicate `!e->nser && fence > e->idle_fence + STOR_IDLE_SUBMITS`) and
`stor_drop_range` via `mtl_pool_del` (`:1424` / `:5618-5621`).
`res_self_audit` (rc33) added the last host-side number and it says the residency set is **not** the hidden pool either:
```
驻留集自枚举：唯一分配 1733 个，集合内存足迹 0 MB      ← allocationCount == 弱表项数，逐帧相等
驻留集自身账：项 1733 / 9353 MB、add 16301 / remove 14568 / 未登记摘除 0   驱动账 16840 MB / RSS 7523 MB
```
(`memorySize` reads 0 because that selector does not exist in this SDK — recorded so nobody trusts it; `status`/`requiredQuota`
do not exist here either, that is Metal-4-newer-SDK API. The crash in `held_park_report` at rc31 was `for (x in g_res)`
forwarding to an unimplemented `countByEnumeratingWithState:` — keep the enumeration off.)
⇒ remaining question: who holds the ≈ 9 GB of storage-owned textures if not the residency set and not the serial table?
The authoritative instrument is the opt-in census `OOT_STORAGE_MEMORY_FILE` (`stor_memory_report:5595-5620`, prints
`held / no-holders / detached` bytes and writes per-entry rows) — running as `logs/rc34.log` + `logs/stor-1.tsv`.

**Two more measurements this hour, both negative for the tidy story:**
1. `OOT_UNMAP_FLUSH_EVERY=1` (flush `g_pidx` whenever the pool table changes, i.e. make remapping destroy rather than
   silently miss) made it **worse**: frame 600 → `resident 75152 MB / driver 82037 MB` (default at the same frame:
   61103 / 67493), with a *smaller* storage census (`held=189/691 MiB + no-holders=189/362 MiB` vs 352+47 rows) and
   `detached=0 MiB` in both. Recorded as `logs/rc38.log` + `logs/stor-2.tsv`. So virtual-key invalidation is not the
   source, and forcing it destroys legitimate reuse.
2. **The census contradicts the driver ledger by two orders of magnitude**: at frame 600 the host's *whole* tracked GPU
   world is ≈1 GB (storage entries 1053 MB, serial table 9353 MB at frame 1200 in rc33, parked entries 0–797 MB),
   yet `currentAllocatedSize` says 67 GB and RSS 61 GB. `mapping_census` (new probe in `res_self_audit`) shows the
   address space is ~554 GB in 26k regions (mostly `rw-`), essentially constant across frames — so this is not VA
   fragmentation, and the driver is backing ~60+ GB of memory that **no host table accounts for** (buffers are not
   covered by either the storage census or the residency weak table — agent-2 notes `res_add_at` returns early for
   heap-backed objects and never tracks `MTLBuffer` at all).
   ⇒ next instrument: a per-kind byte census at every `newBufferWithLength:` / `newTextureWithDescriptor:` call site
   (131 = texture sites, 132 = buffer sites) to test "the leak is buffers, not textures".
   Caveat for whoever continues: the intermittent `FATAL buffer copy address not in any pool src=0 dst=… n=0x320c8`
   (rc34/rc37, never in rc33/rc35) was **not** caused by the new census probe — it appeared in rc34 which predates it.
   It looks like guest-side nondeterminism (a copy issued against an unregistered pool), worth one A/B without probes.

**Open (next):** (0) read the census to name the holder of the storage entries, then fix the sweep/drop that deletes them
(the 122× same-key loop is the target); (1) implement the physical-key storage fix behind `CP77_STORAGE_PHYS_KEY=1` and A/B it against
`rc27/rc28/rc32`; (2) `OOT_UNMAP_FLUSH_EVERY=1` (`services.c:602-604`) as the cheap alias-safety control; (3) a scene
capture to judge whether the flattened run renders correctly — with the knob, RSS holds ~7.5–8 GB past frame 1800, so the game
is now long enough to look at.

# Cyberpunk 2077

## 2026-12-12 (latest) — BREAKTHROUGH on P1: `CP77_STOR_KEEP_ON_REMAP=1` makes memory flat for 1800 frames (7.5 GB vs 70 GB), but the alias path then hits GPU OOM at frame ~1985

Knob added at `mtl_pool_del` (`third_party/d2r_gfx/gfx/nvn/nvn_mtl.m:1424`): skip `stor_drop_range(lo,hi)` when a memory
pool is unregistered. The A/B (both with `TOTK_WAIT_DRAIN=1`, `DM_MEM_CAP_GB=60`, `TOTK_DRV_UNFILLABLE_WARN=1`,
`TOTK_GPU_ALLOW_SUBMIT=1`, headless; logs `games/cp77_work/logs/rc27.log` / `rc28.log`):
```
rc27 default : 帧 300 RSS 8579 MB / gpu 14127 MB  →  帧 600 RSS 70018 MB / gpu 76063 MB   (exit 86, RSS cap)
rc28 knob ON : 帧 1500 RSS 7591 MB / gpu 17665 MB → 帧 1800 RSS 7489 MB / gpu 18486 MB    (exit 134, see below)
               base-texture creations 53005 → 2269 次（创建点账本）
               驻留集自身账 1757 项 / 10999 MB，延迟释放队列 0，未登记摘除 0
```
⇒ **Root cause of the growth confirmed**: guest repeatedly unregisters/re-registers its memory pools (124 ×
`nvnMemoryPoolInitialize`, and 51749 of 52275 storage entries died via `mtl_pool_del → stor_drop_range`); because
`stor_ent.k.mem` is keyed on the pool range, every re-registration forced a full rebuild of Metal textures on the *same*
backing memory (~660 new textures per frame, ≈ 2 MB each) — and those objects are never deallocated because the guest never
calls `TextureFinalize` (`749 Initialize` vs `8 Finalize`; `nvnTexturePoolFinalize` is `(void)tp;` at `hle_nvn.c:511`).
This is P1's answer and also kills the earlier "1377x32304 bogus texture" theory's priority: the huge single allocation is a
*symptom* of the same pool churn (`oomHandlerBreak`), not the leak.

**New blocker (P1 follow-up, must fix to ship the knob):** at frame 1985 a 163.68 s frame appears, then two
`Error Domain=MTL4CommandQueueErrorDomain Code=3 "Insufficient Memory (00000008:kIOGPUCommandBufferCallbackErrorOutOfMemory)"`
and the host aborts with `FATAL GPU 连续超时 / 挂起，停止游戏以保护系统`; the abort stack is
`__mtl_sub_commit_block_invoke.144 → stor_alias_texture.cold.1` (`nvn_stor_alias.h:240`). Working interpretation: keeping
stale storage entries lets an alias/heap be reused after the guest re-maps the *same* virtual range onto different physical
pages, so `stor_alias_texture` stacks incompatible layouts on one heap and the driver refuses more memory. Verification in
progress (agent-3, read-only): (1) is `tex_t.mem` / `stor_ent.k.mem` a guest virtual or physical address, and where do guest
physical pages actually get released (`FreePhysicalMemory`/`UnmapPhysicalMemory` service path) — the correct place to drop
storage entries instead of pool-unregister; (2) alias heap sizing/limits per `(mem, pixelFormat, sampleCount)` key; (3) whether
`wb_drop_range` / `BOTW_LATE_DROP` on the same line may also be skipped without correctness loss.

Probe inventory added this round (all default-off / read-only unless noted): `TOTK_WAIT_DRAIN=1` (drain + 3×1 s commit-wait +
residency self-account), `CP77_STOR_KEEP_ON_REMAP=1` (behavioural, under test), creation-site ledger `tex_acc`,
`驻留集自身账` counters (`g_res_adds/g_res_removes`), and the reworked `CFGetRetainCount` tri-state walk over
`g_by_serial` (1804 live / 604 dead / 26013 tokens — proves the driver does not retain dead-serial textures).
The `CFCopyLiveObjects` whole-VM census was abandoned: the symbol is not exported, and after `dlsym` the returned dictionary
contains non-ObjC elements so `CFDictionaryGetKeysAndValues` faults (SIGBUS, then SIGSEGV with heap buffers) — measured
"1.1 EB of un-freed allocations" from the alias sites was a metering artifact (views report the parent's `allocatedSize`) and
was removed; only creation-side metering remains.

# Cyberpunk 2077

## 2026-12-12 (later) — the 76 GB is **not in any host container**: residency set measured balanced, so Metal itself is holding the pages

> **CORRECTION (added later the same day, after agent-3's read-only review):** two claims in the two entries below were
> wrong. (1) "The only lever that works is creation volume" is right as an observation, but the safety argument written into
> the `CP77_STOR_KEEP_ON_REMAP` comment was **false**: `stor_ent.k.mem` is the **guest virtual** address (`hle_nvn.c:671` →
> `nvn_obj.h:43` → `nvn_mtl.m:4091`), and the host *does* punch and zero those pages on `UnmapPhysicalMemory`
> (`runtime/services.c:572-574` `mmap(PROT_NONE, MAP_FIXED …)` and `:581 gf_alias_zero(...)`) — so keeping entries across a
> pool re-registration can serve stale pixels after the range is handed to a new owner. The drop belongs at the page-reclaim
> point (`services.c:570/:581`, reachable from the gfx side via the `runtime_gfx_override` pattern in `runtime/gfx_bridge.c:70`),
> not at pool-unregister; `wb_drop_range` on the same line must **never** be skipped (its own comment at `nvn_mtl.m:4973-4977`
> records a real sead free-list corruption crash from exactly that). (2) The "20158 objects not deallocated" reading was a
> **metering artifact**: `res_add_at` replaced an already-attached `NvAllocTrack`, so re-registering a live allocation made the
> old tracker swallow the new one and `alive` could never come back down. Fixed by only attaching once (`nvn_mtl.m:574-581`).
> `g_res_objects` is a **weak** table, so it can never be the thing pinning bytes — the add/remove balance argument in the
> entry below stands, but as a statement about the residency *set* only, not about who retains the textures.
> Also: `stor_alias_texture` is **not** in play on cp77 (`Makefile:21` has no `GAME_OOT` → `STOR_ALIAS_DEFAULT=0`,
> `nvn_stor_alias.h:70-72`, first line of `:240` returns nil) — the `stor_alias_texture.cold.1` frame is a `.cold` clone
> misattribution, and the real failure site is `res_commit:703 [g_res commit]`, whose status/requiredQuota nobody checks.

The "growth is not the four tables" entry below is now closed with a fifth and sixth measurement.

**Residency-set hypothesis (the one left standing) is measured out.** `res_add_at` (`nvn_mtl.m:567`) and `res_remove_body`
(`:585`) were suspected of never pairing, because the only caller of `res_remove` is the normal branch of `defer_drain`
(`:786`) — the park branch (`:773-777`) drops the object without un-registering it. New readout (`驻留集自身账`):
```
帧 300：项 1731 / 5983 MB、弱引用表 1731、add 3284 / remove 1553 / 未登记摘除 0     驱动账 14127 MB
帧 600：项 1647 / 6203 MB、弱引用表 1647、add 45598 / remove 43951 / 未登记摘除 0    驱动账 76063 MB
```
The set holds 1647 allocations ≈ 6 GB and tracks the weak table exactly — **it does not hold the 70 GB**.

**Creation-site ledger** (new, `tex_acc()`, `nvn_mtl.m:152`; names print empty because of a `%hs`/`%s` quirk — indices are right):
frame 600 shows site 0 = base `newTextureWithDescriptor` (`:6700` region) and site 1 = NvPkg-packed (`:5369`), with
`行 6700：驻留 1063 个 1173 MB（登记 31201 次，撤销 30138 次）；对象未释放 20158 个 40541 MB` and
`行 5369：驻留 34 个 169 MB；对象未释放 3241 个 14923 MB` — i.e. **20158 base textures whose dealloc token has not run**,
while the weak table only shows 1647 alive. The `NvAllocTrack` dealloc probe (`:497-499`, attached at `:576`) is the
authority here: the objects are **not being deallocated at all**.

**Async-release-lag hypothesis killed properly.** First version of the probe only committed + `waitUntilCompleted` on an
empty buffer and reported "回落 0 MB" — a weak result, since driver-side reclamation can be later than the wait. Now it
sleeps 1 s, commits and waits again, three times, with an `@autoreleasepool` around each: `再等 1/2/3 秒后驱动账 76063 MB`
(identical). So the pages are genuinely pinned, not awaiting a lazy reaper.

**Where the host is right and where it is wrong:** RSS (`常驻 62 GB`) tracks `currentAllocatedSize` (`76 GB`), so this is
plain unified-memory pages held by **Metal's own references** (driver deferred-release handler), not by our tables, and not
by the residency set — with the guest never calling `TextureFinalize` (`749 Initialize` vs `8 Finalize`, and
`nvnDeviceApplyDeferredFinalizes` unimplemented, `nvnTexturePoolFinalize` is `(void)tp;` at `hle_nvn.c:511`).
Practical consequence: **the only lever that works is creation volume** (~660 base textures per frame in steady state,
≈ 2 MB each). Reducing churn therefore *is* the memory fix, which re-opens the rebuild-flood question: agent-2 measured
that 51749 of 52275 storage entries die via `mtl_pool_del → stor_drop_range` (`nvn_mtl.m:1388`) — the guest re-registers
overlapping pools (9 × `memory pool ... overlaps a registered pool` warnings) and every re-map invalidates shared storage,
forcing fresh Metal textures. Also corrected in this round: block-compressed formats are **not** the reason for the
per-serial creations — `0x3f/0x32/0x29/0x34` are uncompressed 1×1 blocks (`nvn_tex.c:20-38`); only ASTC `0x79-0x94` and
DXT/RGTC/BPTC `0x41-0x50` are compressed, and the reason-1 samples were ASTC (≈ 2 %).

**Next probe (queued).** There is no existing switch for the remap path — the storage drop on pool re-registration is
plain code (`mtl_pool_del` → `stor_drop_range`, `nvn_mtl.m:1388`), so a new `CP77_STOR_KEEP_ON_REMAP=1` knob is needed.
Plan: (a) take `CFGetRetainCount` of a texture that is out of every host table but whose `NvAllocTrack` has not fired, to
prove the extra reference is Metal's own; (b) A/B the creation flood with `CP77_PFV_EAGER=1` (kills the whole-texture
rebuild loop, −3533 rebuilds, costs +2.4 GB of residency) **plus** that new keep-on-remap knob — if `对象未释放` flattens,
the flood is the creation source and the fix belongs in the `pidx`/`stor_drop_range` invalidation, not in release plumbing.

# Cyberpunk 2077

## 2026-12-12 (late) — the growth is **not** the four host tables: allocators, pools and the serial table are each measured out

**Ruled out with the host's own readouts** (no new code needed, `logs/rc6–rc12.log`):
- **Command-allocator arenas** (`nvn_mtl.m:1863-1869`, the `:1771` "keeps its largest submission until released" note):
  `gpu_budget_check` dumps them before it dies — `命令分配器：主提交 3 个 0 MB，上传 3 个 0 MB，出图 3 个 0 MB` (`:604`). Three allocators,
  zero megabytes. Not it. The trim at `:1859` (`g_alloc_n > 3` **and** `subs-used > 4000`, checked only for the last slot) can
  never fire in a 600-frame boot, but there is nothing to reclaim anyway.
- **Guest memory pools registered as zero-copy buffers** (`mtl_pool_add :1341/:1347`, `newBufferWithBytesNoCopy`, no length cap):
  the stable readout `内存池 至帧 300：在册 144 个 / 11938 MB` vs `至帧 600：在册 160 个 / 12706 MB` (`hle_nvn.c:3559`) — ~12 GB, flat,
  while the driver climbs 20 → 59 → 97 GB. It explains a floor, not the slope. Nine `overlaps a registered pool` warnings
  (`nvn_mtl.m:1354-1355` warns but does not refuse) show the game does re-register ranges.
- **`g_retired_held` (the park queue)**: 0–5 entries / 0–39 MB over eight samples.
- **`g_by_serial`**: my first walk (`valueForKey:@"tex"`) was wrong — the map holds **MTLTexture / NvPkg / NvProg** mixed
  (`:3940`, consumers branch on `isKindOfClass:[NvPkg class] ? ->tex : o`, e.g. `:4889/:5014`), so bare-texture entries threw.
  Fixed walk reads 793 entries / 286 MB at frame 91, 1594 / 1628 MB at frame 900. A tenth of the driver's number at best.
- **In-flight / driver reclaim lag**: `TOTK_GPU_BUDGET_MB=8192` drains and waits, then reports the *identical* byte count
  (`等在途提交完成、放掉退役对象 20.2 ms 前是 10158 MB`) — 20 ms, nothing was in flight.
- **Dead-serial texture following**: `OOT_DEAD_DUMMY=7` removes all 46966 dead-serial creations yet growth only drops 18 %
  (frame 600: 72764 → 59111 MB) and total creations *rise* (source 2: 15168 → 36555). The follow path was saving work.

**Confirmed still true:** `CP77_PFV_EAGER=1` kills the whole-texture rebuild loop (3533 → 0) for 2.4 GB of extra residency,
and the guest barely finalizes: `TextureInitialize=749` vs `TextureFinalize=8`, `MemoryPoolInitialize=124`, and
`nvnDeviceApplyDeferredFinalizes` has **no implementation** in this host (only the typedef, `nvn_protots.h:28`) while
`nvnTexturePoolFinalize` is `(void)tp;` (`hle_nvn.c:511`).

**Accounting caveat recorded:** `res_add_at :543` starts with `if (res_on_heap(r)) return` (`:488-492`) and `g_res_objects :550`
is a weak table — so "residency 5 MB" was always a narrow scope, never proof that nothing was allocated. Same for
`mtl_mem_classes` (storage tables only). And `graphics ledger 262 MB` vs `driver 10 GB` is *consistent*, not a contradiction:
every texture is forced to `MTLStorageModePrivate` (`:5136`), which the graphics ledger does not count. `g_dev` is created once
(`:1121`), so `currentAllocatedSize` is per-process — WindowServer is not in it.

**Live-object census** is now in the tree: `held_park_report()` (`nvn_mtl.m:4081`, called from `services.c` `mc_report` every 5 s)
also enumerates `CFCopyLiveObjects("Metal")` and sums `allocatedSize` by class, printing buffers / textures / others plus every
object ≥256 MB. That census is the next data point for where 500 MB per frame lives.


## 2026-12-12 — DLSS answers, and the boot walks 600 frames: the OOM break is behind us, the host's own memory watchdog is in front

**Found.** With the thirteen DLSS entries answered properly, the boot no longer dies on the game's `oomHandlerBreak` nor on the id-0 property-table race — it runs to **frame 600** and stops in the *host's* resident-memory watchdog (`nvn_mtl.m`, `【红】内存看门狗：常驻 66625 MB 超过上限 40 GB（帧 600），自行退出`, `DM_MEM_CAP_GB=40`). Zero `signal=` lines in the whole run (`logs/dlss-3.log`, 4384 lines) against two faults in the previous run: the 248-byte-table id-0 read crash that capped the last boot at frame 129 was reached *because* DLSS answered garbage, not independently of it. Two specific causes, both measured:
- `nvnDlssNetworkBuilderGetOptimalSettings` has **six** out-params (best/optimal w,h — max w,h — min w,h), and cp77 passes them as **descending** 4-byte stack slots (`0x…5b168 … 0x…5b17c`). Writing only the first two left the game with stale values for max/min.
- The DLSS input colour read back as `1x8392` last round was a *consequence* of that same partial write, not a wrong object offset: with all six out-params written, `EvaluateDlss` reports a sane `输入色 1920x1080 fmt 0x3f → 输出色 1920x1080 fmt 0x3f，拷 1920x1080` on every evaluation. `NVNdlssParameters` (0xC8) / `NVNdlssNetworkBuilder` (0xC0) / `NVNdlssNetwork` (0x218) layouts are otherwise confirmed correct end to end.
- The game asks DLSS for **DLAA**: builder `SetFlags(0x4a)` + `SetOutputResolution(1920,1080)` with input colour already 1920×1080, and `SetMethod(0)` whose NGX ratio (0.5) the game overrides by binding its own input size — so no temporal upscale is needed for this title at this setting; the host only needs the evaluate to pass through.

**Did.** New `third_party/d2r_gfx/gfx/nvn/cp77_nvn_dlss.c` (picked up automatically by the `GFX_SRC` wildcard in `games/cp77/Makefile:18`): all 21 `nvnDlssNetworkBuilder*`, 3 `nvnDlssNetwork*`, 33 `nvnDlssParameters*` and a recording `nvnCommandBufferEvaluateDlss`, offsets measured from kartnative SDK 19.3.3 disassembly + FEFW field measurement and never guessed; every entry logs its first 8 calls (`CP77_NS2_LOG_MAX`). Plus the eight P3 entries (`nvnQueueGetTotal{Command,Control,Compute,RayTracing}MemoryUsed`, `nvnQueueResetMemoryUsageCounts`, `nvnProgramBuilderSetDebugDataHashes`, `nvnSamplerPoolRegisterSamplerBuilder`, `nvnQueueBuilderSetRayTracingMemorySize` — the last one dropped because `queue_builder_t` is exactly the 0x40 bytes the SDK reserves, there is no field to put it in). `GetOptimalSettings` now writes all six only when the six pointers are guest pointers clustered within 256 bytes (either order), and writes none otherwise.
**Trap recorded:** `nvn_init_slots()` (`hle_nvn.c:90-111`) `die`s on any implemented entry whose name is not in `names.txt` — DLSS setter/getter names are `nvnDlssParameters{Set,Get}<Field>`, **not** `<Field>{Set,Get}`; a macro building the latter exits the boot with a one-line log. All 58 names now verified against `names.txt` (739 lines).

**Found — P2, the c0 driver bank is safe to occupy.** New draw probe (`TOTK_C0_UBO_LOG=<n>`, logs `[c0]` in the `nvn_mtl.m` draw path): over 200 draws spanning frames F0–F44, the game **never binds its own uniform buffer in NVN slot 0** (`v0 0/0 f0 0/0` on every line) — its own per-pass buffer sits in **slot 1** (`0x7dffe4f000/848`), and the vertex/fragment shaders report no driver-segment reads at all (`drv v 0/0 f 0/0`), with the single exception of program `vs c288f3817eafb1d0` which declares one driver-segment read (`drv v 1/0`). No slot collision; the synthetic bank at slot 0 stays viable. **The lift is already visible on the other side**: the driver's own unfillable-segment warning names exactly that program — `【红】着色器 c288f3817eafb1d02f7b55ef6067163e6313e97d2a256fff7db6ecd2a8f7ecb0-cf7f66b934a8_b（阶段 0）读驱动段的这些位置回放层不填，读到 0： c0+dynamic c0+dynamic` (`TOTK_DRV_UNFILLABLE_WARN=1`, `logs/dlss-4.log`) — i.e. that vertex shader reads c0 at two **dynamic-offset** positions the replay layer leaves zeroed, which is a candidate contributor to the black picture. Two more reds from the same run: `【红】阶段 5 cb0 没有绑定 uniform 缓冲` (a compute stage runs with an empty cb0) and `【红】清贴图未实现的形态：区域 0,0 16x20（本级 32x32）掩码 0xf 可作渲染目标 1` (a sub-block clear region the block-clear path does not express).

**Checked — P3 entries are all genuinely called** (init stats, `logs/dlss-3.log:1754`, 202 functions / 27294 calls): `ProgramBuilderSetDebugDataHashes=467`, `SamplerPoolRegisterSamplerBuilder=82`, `QueueBuilderSetRayTracingMemorySize=2`, `QueueGetTotalRayTracingMemoryUsed=2`, `QueueGetTotal{Command,Control,Compute}MemoryUsed=2` each, `QueueResetMemoryUsageCounts=2`, and the DLSS family `DlssNetworkBuilder*=11 DlssNetworkInitialize=1 DlssNetworkBuilderGetOptimalSettings=1`. **Not one "NVN 未实现被调用" line in the run.**

**Checked — the growth is host-side texture re-creation, not guest object churn.** Third run for the number (`logs/dlss-7.log`, cap 60 GB, no extra probes): exit 86 at frame 600 with `常驻 71715 MB / 显卡已分配 77072 MB / 驻留集 1646 / 内存池 100` — the same shape as dlss-5/6, so the probes are not causing it. What the `TOTK_STORAGE_ALLOCATION_FILE` trace actually counts is now pinned: `storage_allocation_trace` has **exactly one call site**, `nvn_mtl.m:6522`, right after the general `mt = [g_dev newTextureWithDescriptor:d]` in `tex_mtl_p()` (`:6519-6522`, followed by `res_add(mt)` at `:6520`, `stor_publish` `:6521`, `serial_put(t->serial, mt)` `:6528`) — so those 107/frame are real `[g_dev newTextureWithDescriptor:]` calls on the **non-packaged** branch (`packaged = tex_mirrored(t)` false; `tex_mirrored` at `:6369-6381` returns true whenever `t->has_layout`). The Breath of the Wild follow-up machinery is compiled out for this build (`BOTW_TEX_FOLLOW`/`BOTW_SERIAL_NOTE`/`BOTW_PKG_RENDER_ALIAS` are gated on `#ifdef GAME_BOTW` in `nvn_obj.h:173-200` with empty fallbacks at `:326-331`), so `tex_mtl_p()` runs plain: `if (!t || !t->serial) return NULL` → `serial_ptr/serial_get(t->serial)` → miss → create → `serial_put`.
**Found — the driver-segment path is a translator gap, not a binding gap.** The host already has the runtime answer for a shader that reads `c0`: `nvn_mtl.m:15485` binds `zero_bank()` (64 KiB of zeros, `:13881`) when `!sh->rf.drv_read[bank] || (sh->drv_scanned[bank] && !drvfill_on())`, with `drv_scan()` (`:8642-8652`) marking reads found in the MSL but missing from the reflection json. The abort is upstream of that: the *translator*'s reflection output carries a `drv_unfillable` list, and `nvn_refl.m:94-102` turns a non-empty list into `FAIL("运行时读驱动段的回放层填不了的位置：%s")` — the offending kind is `c0 dynamic index` (an indexed read inside the driver segment), which cannot be expressed as a fixed-offset fill. `TOTK_DRV_UNFILLABLE_WARN=1` demotes that FAIL to a warning and the boot runs normally on the zero bank, which is why every run above needs the knob; the real fix is in `totk_xlate`'s driver-segment lowering. (init stats, `logs/dlss-3.log:1754`, 202 functions / 27294 calls): `ProgramBuilderSetDebugDataHashes=467`, `SamplerPoolRegisterSamplerBuilder=82`, `QueueBuilderSetRayTracingMemorySize=2`, `QueueGetTotalRayTracingMemoryUsed=2`, `QueueGetTotal{Command,Control,Compute}MemoryUsed=2` each, `QueueResetMemoryUsageCounts=2`, and the DLSS family `DlssNetworkBuilder*=11 DlssNetworkInitialize=1 DlssNetworkBuilderGetOptimalSettings=1`. **Not one "NVN 未实现被调用" line in the run.**

**Open — the new blocker is host memory growth, not the game's allocator.**
- The watchdog's per-site tally is partly phantom: `行 6520 对象未释放 22202 个 43139 MB` (`nvn_mtl.m:6520` `res_add(mt)`) is the **`alive_bytes` counter, which only ever increases** (`res_add_at`, `nvn_mtl.m:541-562`: `live_bytes` is added/subtracted, `alive_bytes` is added and relies on the `NvAllocTrack` release hook) — 43 GB there against 1113 MB live at the same line. `行 13366 39 个 3970 MB` is `totk_vpool` mirror pools counted as their whole `p->hi - p->lo` span. Trust `live_bytes` and `g_dev.currentAllocatedSize`, not the `对象未释放` column.
- The real growth is linear and per-frame. With the watchdog lifted (`DM_MEM_CAP_GB=256`, `logs/dlss-4.log`, 4652 lines) the boot ran to **frame 1294 (111.18 s)** and died of `SIGKILL` (exit 137) from the kernel, not of anything in the game: 常驻 11625 MB @300 → 67901 MB @600 → **118331 MB @900**, with `currentAllocatedSize` moving in lockstep (17067 → 73271 → 123533 MB), i.e. **~170 MB/frame of real Metal allocation**, while the residency *object count* stays flat (1506 → 1680 → 1643) — objects get bigger/accumulate in Metal, they are not being created unboundedly. Frame cost is stable (240–280 ms, 提交+出图 137–184 ms, GPU 13–17 ms, 新建管线 0 条) so this is not shader/pipeline churn, and `TOTK_HEAP_REUSE` is off (heap-reuse counters all 0, `nvn_heap_cache.h:13-18`), so it is not heap accumulation either.
- Suspect list, now narrowed by measurement. `TOTK_HEAP_REUSE` is off (heap-reuse counters all 0, `nvn_heap_cache.h:13-18`) and alias demand-wiring (`runtime/services.c:534-549`, `alias_bytes` 6376 MiB) accounts for only ~6 GB of the footprint, so the growth is the **texture path**. A second instrumented run (`logs/alloc-2.tsv` + `logs/dlss-6.log`, 600 frames, 34613 rows, cap 60 GB → exit 86 at frame 600) says the host **re-makes the same textures every frame** instead of creating new ones: in frames 400–599 there are 21465 new `MTLTexture`s / 52922 MB (264 MB, 107 per frame) spread over only **134 distinct pool addresses** (the busiest re-made **792 times = 4/frame**) and **8099 distinct serials**, with individual serials re-made up to **72 times** (serials 1318/1319/1322, ~once every 2.8 frames). Top descriptors are again plain render targets (`1920x1080 fmt 0x3f` 5957 MB, `1500x1500 fmt 0x32` 4107, `140x80 d56 lv2 fmt 0x29` 2650, `960x540 lv3 fmt 0x3f` 1708). Only 1/3 of those bytes (17728/52922) carry `dead=1`, so the dead-serial recycling path is not the recovery route either.
- So the question is now precisely: **why does `tex_mtl_p()` miss its own cache for a (serial, layout) it made last frame** — the lookup key vs. the store key (`serial_get(t->serial)` at `nvn_mtl.m:6375` / `serial_put` at `:6528` / `g_tex_key[tex_key(t)]` at `:6399`), or a per-frame/per-submit purge of those tables. The `live_put` overwrite path (`hle_nvn.c:695`) is real but a minority: the new `TOTK_LIVE_FOLLOW=1` probe fired only 13 times in the run (`同一池内存 0x7573e98000：新 serial 4442 顶掉旧 serial 4428` 等), i.e. the game does recycle objects onto the same pool memory, but that is not where the 107/frame come from.
- The 1377×32304-class oversized textures from the P1 brief did **not** appear in either run — no `GetStorageSize` OOM request, no `udf #0x8002`, no `oomHandlerBreak` (counts 0 in `dlss-3.log` and `dlss-4.log`), so P1's premise needs re-verification on the current build before any guest-side cache work.
**Checked — why the churn happens (static read of the host, plus the numbers from `logs/alloc-2.tsv`).** The trace line is
`nvn_mtl.m:6536` inside `tex_mtl_p()`, i.e. one row = one *real* `newTextureWithDescriptor:` after a serial-table miss; its
columns are `frame fence dead_src serial mem size w h d levels format flags target poolflags objKey allocSize heap heapSize x y`.
Three facts came out of it (34,613 rows, 80.9 GB of cumulative allocation over frames 0–599 — churn, not residency):
- Only three places can remove a `g_by_serial` entry: `serial_del` (`nvn_mtl.m:4129`), the overwrite inside `serial_put`
  (`:4128`, ruled out by data — serial 13/19/1317/550/1228 rebuild 70–78 times each with byte-identical layout), and
  `stor_release_holders_locked` (`:5188`) which drops **every** serial of a storage entry when the entry is dropped.
- Attribution by (dead, dead_src): `dead=0 & src=2 POOL_WHOLE` = 14,760 rows / **48.10 GB**; `dead=1 & src=0 BIND` =
  17,562 rows / 27.08 GB; `dead=0 & src=3 DIRECT` = 821 / 4.68 GB; `dead=0 & src=0 BIND` = 1,468 / 1.02 GB; and
  `dead=1 & src=2` = **0 rows** — which proves the `g_dead_dummy` guard (`:4176`, default `1<<POOL_WHOLE`, applied at
  `:9689`) works on the whole-pool path and has **no** equivalent on the by-id/BIND path.
- Format `0x3f` alone is 8,711 rows / 19.93 GB (the 512×256×32 / 1024×1024 arrays the game really uses), so this is not junk data.
- Amplifier: every serial insert/delete steps `g_ser_gen` (`ser_bump_locked`, `:4127`); `descriptor_pool_gpu_need_c` treats
  `ser - slot->ser >= 1024` (`SER_CHG_N`, `:3955`) as a whole-table invalidation (`full=1`, `:14405`) → one dropped entry causes
  a batch of rebuilds. The dead-serial loop only starts at ~frame 250–300 (frame ≤150: 2 dead rows; 300–349: 2,709).

**Checked — the screen is not the wrong format, and the host is not "window-blind" in the NVN layer.** Agent report over the
logs: `WindowInitialize` is 6282 lines of exactly one shape (`交换链 2 张 间隔 1 首张 1920x1080 格式 0x38`), no second window
size/format exists in any log (my earlier "1280x720 / 0x59 window" note was me misreading a **texture builder** line — 1280×720
appears as `[texprobe] SetSize2D 1280x720x1 fmt=0x4e` = BC7_SRGB — and 0x59 as a format is `NVN_FORMAT_RG16_UI2F`, which also
collides with `NVN_DEVICE_INFO_MIN_TEXTURES_PER_WINDOW`, an easy misread). Format map check: 0x38 → `MTLPixelFormatRGBA8Unorm_sRGB`
**exact** (`nvn_fmt_mtl.c:57`), so the main swapchain colour is standard, not depth/nonlinear. `nvnQueuePresentTexture` →
`present_exec(o,…)` (`hle_nvn.c:3843`) is per-window — but Metal is a **global singleton**: `front_metal_layer()`
(`runtime/frontend.m:188`) is the only layer, used by `present_now()` (`nvn_mtl.m:23638`), so N windows share one drawable and
whoever presents last owns the screen. Also asymmetric: `nvnWindowFinalize` is in `g_nops` (`hle_nvn.c:3120`, so it clears
nothing) while `nvnWindowInitialize` `memset`s the object — which wipes `presents/next/avail[]/ticket[0..3]`, i.e. already
queued present tickets vanish. In `logs/dlss-4.log` `WindowInitialize` fires 360 times but only 3 during init: the game
**rebuilds windows at runtime** (bursts of 25–48 around log lines 1600–4800). Movie path: nothing ran this round
(`[ns2-codec]`, `[oot-av1]`, `VP9` = 0 hits), and `movie_host.c:325`'s `crop 0,0,w-1,h-1` matches nxnative's closed-interval
`md_set_rect` (`nxnative/dm/host/hle_movie.c:962`) — so the crop suspicion is ruled out; the real movie risk is
`movie_host.c:220-223` which **aborts** when the decoder's `d_w/d_h` differ from the configured size, where nxnative pads/crops.

**Did (probes, this round).** (1) `hle_nvn.c` `nvnWindowInitialize`: before the `memset`, logs `#n`, window pointer, `native`,
old `presents`, count of unlanded tickets, and **all four** swapchain textures (size/format/serial) — first 4 + every 25th.
(2) `nvn_mtl.m`: `CP77_SERIAL_WATCH=N` samples every Nth serial and prints who deletes its table entry (`serial_del` with
return address, and `stor_release_holders_locked` with the reason string + holder count) and, at the rebuild site, the
**stor_acquire miss reason** (`1` no key / `2` entry gone + holders / `3` compressed handover) via new thread-locals
`g_stor_miss_reason/_holders`. (3) `OOT_DEAD_DUMMY=<mask>` constructor knob (`nvn_mtl.m:4178`) so the dead-serial guard can be
A/B'd without a console. Runs: `logs/watch-a.log` (`CP77_SERIAL_WATCH=7`) vs `logs/watch-b.log` (`OOT_DEAD_DUMMY=7`).


**Found — the churn is a *stream of new serials*, not the same objects being rebuilt (A/B, `logs/watch-a.log` +
`logs/alloc-3.tsv` vs `OOT_DEAD_DUMMY=7` → `logs/watch-b.log` + `alloc-4.tsv`; both needed
`TOTK_DRV_UNFILLABLE_WARN=1`, without it both runs abort at the first presented frame on the c0 driver-read FATAL).**
- Sampled `CP77_SERIAL_WATCH=7`: 2,045 of 2,049 sampled serials rebuilt **exactly once** (max 6) → the game is not tearing
  down and re-creating the *same* textures; it hands the host a fresh flow of NVNtexture objects. alloc-3 (default guard,
  frames 0–599, 35,057 real `newTextureWithDescriptor:` = 82.60 GB cumulative): frames 400–499 contain 12,218 rows over
  **4,653 distinct serials**.
- The dominant deletion site is **`serial_del`, not the storage drop**: 13,807 sampled `serial_del` removals vs 1,121
  `原因 drop` (`stor_release_holders_locked`). Its live callers are the dead-serial flush `dead_put_flush` (`:4224`) and
  `nvnTextureFinalize` (`:6665`) — i.e. the guest really does finalize these objects, which is exactly what the dead-serial
  machinery was built for.
- Why reuse fails, per the rebuild probe: `存储未命中原因 2` (storage entry gone) = 4,879 sampled / 97.6 % of misses,
  `原因 1` (`stor_key_of` refuses: `!t->mem || !t->L.size`, or **any block-compressed format** — `nvn_mtl.m:4048` returns 0
  for `bw!=1||bh!=1`, "block-compressed formats keep one texture per serial") = 107. So the by-serial table is wiped by the
  game's own Finalize, and the by-storage sharing path is *designed off* for BC formats and for textures with no pool address.
- Steady-state format mix of the churn (alloc-3, frames ≥300, 32,542 rows): `0x3f` 8,444 rows / 20.39 GB (over only 59
  distinct (format,pool-mem) keys), `0x1` 3,103 / 3.32, `0x25` 2,949 / 6.87, `0x3` 2,534 / 1.83, `0x34` 2,224 / 7.40,
  `0x32` 1,573 / 11.06 GB, `0x29` 1,204 / 7.00. High bytes-per-row formats on few pool addresses = a small working set
  rebuilt ~100×/frame.
- **The A/B "stream of fresh serials" verdict above is wrong** (my print logic only emitted `K<=12 or K%200==0`, and I read
  the top of an unsorted list). Full aggregation of `logs/alloc-6.tsv` (36,080 rows, frames 0–293 of a capped run): the rebuild
  distribution is K=1:1455, 2-9:470, 10-19:347, 20-99:193, **100-199:524, 200+:1** over 1,695 serials — i.e. it *is* the same
  ~40 hot serials rebuilt ~200× each (K top: 553:241, 16758:203, 16702:202, 567:200, 1001:195, then 14 serials at 198). Grouped
  by geometry: `1920x1080 fmt 0x3f` has **1,093 distinct serials**, `1920x1080 0x1` 498, `1920x1080 0x25` 430, `1920x1080 0x34`
  394, `960x540 0x25` 557 — so both a real per-frame transient set *and* repeat rebuilds of the same ones.
- **Cumulative entry counts (the "init 0：202 个函数 27295 次调用" line is the end-of-run total, not init-only):**
  `TextureBuilderSetStorage=749 TextureInitialize=749 TextureFinalize=8 TexturePoolRegisterTexture=808
  MemoryPoolInitialize=124 MemoryPoolFinalize=124 MemoryPoolGetBufferAddress=859 BufferInitialize=63
  ProgramInitializeFromBuilder=467 DlssNetworkInitialize=1 WindowInitialize=3 WindowFinalize=2` — the game never finalizes its
  textures (8) and only tears down 124 pools, yet the host made 36,081 textures. So the churn is **host-side**, not object churn.
- **DECISIVE attribution — the resident number and the object count disagree, and the split names the mechanism.** End of
  `logs/watch-d.log` (frames 300→600, +55.5 GB): `驻留集明细：1703 个对象，按登记时大小合计 5728 MB，显卡已分配 72265 MB` with the
  two top sites
  ```
  行 6563：驻留 1088 个 1243 MB（登记 36081 次，撤销 34993 次）；对象未释放 22929 个 43302 MB
  行 5241：驻留   60 个  268 MB（登记  3924 次，撤销  3864 次）；对象未释放  3923 个 17239 MB
  ```
  `res_site_report` (`nvn_mtl.m:589-607`) counts only objects **still registered**: the 1,703 live objects are 5.7 GB, while
  22,929 + 3,923 dropped references (`res_remove`, `:578`) still hold **60.5 GB** the driver has not taken back.
  Command allocators are excluded (`命令分配器：主提交 15 个 49 MB，上传 3 个 3 MB，出图 3 个 6 MB（不在驻留集里）`, comment
  `:596-597`), GPU texel conversions are ~0 — so the memory is the 26,852 still-referenced textures, not allocators.
- **Site `:5241` is `stor_recreate()`** (`res_add(nt)` inside `static id<MTLTexture> stor_recreate(...)`, defined `:5221`;
  callers `:5130` from `tex_upgrade_usage()` `:5127` and `:5336` from `stor_acquire`). Its log:
  `storage-shared texture recreated with usage 0x15 (1920x1080 format 13 / format 90, …)` → usage `0x15` =
  `ShaderRead|RenderTarget|PixelFormatView`. Mechanism: `tex_desc` deliberately creates bases **without**
  `MTLTextureUsagePixelFormatView` (`:5113-5116`, to keep Apple-GPU lossless compression; the comment at `:5124` records
  "17473 textures needed a different-format view 0 times" in the TOTK/BotW corpus), but cp77's binding paths
  (`:7447`, `:9745`, `:9751`, `:21895`) hit `tex_need_pfv(...) && !(base.usage & PixelFormatView)` → `tex_upgrade_pfv` →
  `stor_recreate`, which **copies the whole texture** (`:5242-5249`) and swaps the storage entry's base (`:5254-5257`) —
  and since a Metal view cannot add *usage*, there is no cheap way back, so any flip-flop pays a full-size copy each time.
- **So P1's fix target is the PFV upgrade loop, not `MemoryPoolFinalize` and not the game's object churn.** Two candidate
  fixes (both in `tex_upgrade_usage`/`tex_desc`): (a) cache the upgraded base per `(obj_key, want-usage)` so repeated
  flips reuse one texture instead of recreating; (b) create `PixelFormatView` up-front for storage-shared/render-target
  sizes (trade: loses lossless compression for those textures, per `:5112-5116`). Note the 43 GB at `:6563`
  (`serial_put`-replaced textures released via `defer_obj_release`) is the *second* half of the same story: replacements pile
  up unreclaimed because each upgrade also orphans the previous base.
**Fix 1 implemented + measured: `CP77_VPOOL_KEEP` (default ON)** — `third_party/d2r_gfx/gfx/nvn/totk_vpool.c:296-306`:
an 8-entry cache remembers each virtual pool's last `totk_mapping_request[]` (keyed by pool pointer + `v->mem` + count) and, when
the guest passes an **identical** layout on a remap, we skip the whole-pool `mtl_pool_del(v->mem)` and only re-map the page table
(`mtl_pool_add` + dirty-range bookkeeping still run every call; the record is written after `apply`). A/B (`logs/vpool-keep.log` vs
baseline `logs/watch-d.log`, both `CP77_SERIAL_WATCH=13 TOTK_DRV_UNFILLABLE_WARN=1`, both stopping at the c0 first draw): entries
24868 vs 35360, share-hits 46691 vs 61823, format views 10898 vs 14525, recreates 2635 vs 3924, pool-released 24397 vs 34878;
allocation trace 25589 rows / 60.7 GB vs 36081 rows / 84.6 GB → **churn down ~27-29 %**, but the identical-layout test fired only
**6 times** (most remaps genuinely change backing store; one remap passes 9-12 segments to different physical pools/offsets) → a
partial win, kept on by default.
- New probe (built): at `nvn_mtl.m:5223` the base texture's `CFGetRetainCount` is logged before `defer_obj_release + CFRelease`
  (only when != 1) — `logs/rc2.log`:
```
mem 0x7526000000 12582912: 1024x1024 base 0x78c6e68500 retain count 3 (1 holder)
mem 0x73e1200000 614400: 960x544 base 0x78c5d0b700 retain count 4 (1 holder)
mem 0x74a1800000 3506176: 960x540 base 0x78c5d0d900 retain count 14 (2 holders)
mem 0x73e1200000 614400: retain count 2 (0 holders)
distribution -1:2691 (older probe line) 3:785 5:562 6:384 7:283 2:246 (max seen 14)
```
  → **a dropped storage entry's Metal texture still carries 3-14 strong references** while `e->nser` is only 0-2: the driver-side
  82 GB is real extra owners, not reclaim lag (that run at frame 600: resident 75132 MB, allocated 82224 MB, residency set 1672,
  pools 99). Ruled out by reading: `g_res_objects` is a **weak** `NSHashTable` (`:550`) with `g_res_site_of` a
  `weakToStrongObjectsMapTable` (residency bookkeeping holds nothing); `defer_drain` (`:728-760`) is sound (`d->object = nil`
  releases its pin; queue length 0-1, never backed up); `g_keep` (`:920`, `:1363/:1380`) retains **pool buffers**, not textures;
  `heap-reuse made 0` and **every row of `alloc-6/7.tsv` has heap == 0** → no heap-backed textures at all.
- Next (handed to the static-analysis delegate, waiting): enumerate every host table that can hold a strong `id<MTLTexture>` —
  the **reup retire/recycle pool** (`reup_forget`; `:751` comment "a retired allocation cannot remain a recyclable spare"),
  `g_serial_resource_refs` (`:4078`), `serial_put`/`hm_put_id_raw` (`:4340-4348`, does it retain?), the format-view cache,
  `g_hoist*`, and whether `retired_resource_wait` (`:745-750`) parks objects in a list cleared only on the drain's success path.

**Did — first fix candidate implemented and measured: `CP77_PFV_EAGER=1`** (a new env gate in `tex_desc`,
`nvn_mtl.m:5091` — bases are created with `MTLTextureUsagePixelFormatView` up front, so `tex_upgrade_pfv` no longer needs
`stor_recreate`). A/B over the same boot (`logs/watch-d.log` vs `logs/pfv-eager.log`, both `DM_MEM_CAP_GB=60`, watchdog exit 86):
```
默认：   内存 至帧 300：常驻 11336 MB，显卡已分配 16905 MB，驻留集 1673 个
         内存 至帧 600：常驻 66888 MB，显卡已分配 72265 MB，驻留集 1703 个
         共享存储贴图：条目 33920，共用 60864，格式视图 14444，重建 3533，闲置回收 36，随内存池释放 33514
EAGER=1：内存 至帧 300：常驻 13714 MB，显卡已分配 19291 MB，驻留集 1642 个
         内存 至帧 600：常驻 68475 MB，显卡已分配 73933 MB，驻留集 1659 个
         共享存储贴图：条目 36432，共用 61910，格式视图 16241，重建 **0**，闲置回收 91，随内存池释放 35942
```
So the gate **does what it claims — the whole-texture recreate loop is gone (3533 → 0 recreates, 17.2 GB of copies saved)**
and it costs ~2.4 GB extra at frame 300 (eager PFV losing lossless compression on some textures). It does **not** fix the
growth: 66.9 → 68.5 GB by frame 600, so the recreate loop was ~20 % of the problem at most.
- Remaining mechanism to pin: the 43 GB is still **live Metal objects** — the deferred-release queue is empty at the report
  (`延迟释放队列 1`), `res_remove` (`:564-576`) is only bookkeeping (`[g_res removeAllocation:]` + set removal), `g_keep`
  (`:920`, `:1363/:1380`) holds *pool buffers* not textures, `heap-reuse made 0` and **`alloc-6/7.tsv` column 17 (heap) is 0
  for every row** → nothing here is heap-backed. New probe: at the rebuild site the old `serial_ptr(t->serial)` texture's
  `CFGetRetainCount` is now printed (`logs/rc.log`) — `>0` means a real extra owner, `==0` means only driver reclaim lag.
**Agent-2 traced the real invalidation source: the whole-pool drop on virtual-pool REMAP** (its report m01443). Chain:
guest `nvnMemoryPoolMapVirtual` → `hle_nvn.c:374` → `gfx/nvn/totk_vpool.c:292 totk_vpool_map` → `:303 mtl_pool_del(v->mem)`
(整池作废) → `nvn_mtl.m:4261-4268 mtl_pool_del` scans by mem range → `:4264 stor_release_holders_locked` → `:5186-5205`
holder-- to zero ⇒ `ser_bump_locked` + `serial_del`, plus `:5194 stor_drop_range` removing the `g_by_storage` entries →
`pool_incremental()` (`:5162-5185`) re-registers only **live** serials, so every finalized serial's storage entry is gone for
good → next `Initialize`/draw of that slot misses storage (probe reason **2**) → `newTexture` of the same (format,size,mem).
Sampled 1797 drops: **55.9 % of `e->mem` fall inside 5 virtual-pool ranges seen in the map lines**, and drops concentrate on
only **45 distinct mem** (≈25 drops each) → a small set of pools is thrashed repeatedly. Agent-2 also corrected me twice:
- my "serial K=1 only / fresh stream" reading was a **probe artifact**: the K counter lives in a static keyed by serial and
  resets when `g_by_serial` drops the row (`:5197`), so it measured "rebuilds between drops". Direct count on `alloc-3.tsv`
  (frames ≥300, 32542 rows / 13177 serials): **90 serials rebuilt >30 times, 13 exactly 132 times**, and hot key
  `6344572928|2097152|1024|1024` has 125 rows all of serial **1225**; aggregating alloc rows by `(mem,size,w,h,d,levels,fmt,target)`
  gives only **504 distinct keys averaging 64.6 repeats** → enormous reuse potential.
- `serial_del` (`:4237-4250`) never touches `g_by_storage` → its 13807 count is irrelevant to GB; the deleter is the pool-drop path.
- My "reason 1 = block-compressed" note: the probe's `格式 0x7c/0x83/0x91` are **ASTC** (`fmt_compressed` `:3981` ranges
  `{0x19,0x21} {0x23,0x27} {0x3b,0x54} {0x56,0x57} {0x79,0x94}`), with `target 8` cubemaps and full mip chains — a separate
  one-texture-per-serial class (`stor_key_of` returns 0 at `:4048` for `bw/bh != 1`), not the 43 GB driver gap. The 43 GB hot
  formats `0x3f/0x32/0x29/0x34` are **not** compressed (bpb table `nvn_fmt_bpb.c:111/113/118` → 4; CP77 maps `0x3f` →
  R8G8B8A8_UINT/R16G16) → they *are* eligible for sharing, so the pool-drop path is the actionable target.
- Also: `mtl_pool_del`'s comment cites `descriptor_pool_gpu_need_c`, which **does not exist anywhere in the repo**; the intended
  effect lands at `:14405-14407` (`pool_gen > g_desc_pool_gen + 1024` → `g_desc_pool.replace`) and `:3954/4179` (`SER_CHG_N=1024`),
  and `:5197` bumps `g_ser_gen` for *every* serial in the range on each remap → generation churn amplified.
Four other whole-pool invalidation sites: `:11336` (pool object destroy), `:7309` (pool unmap), `:8525/:8531` (BufferPool destroy/unmap).

**Implemented + measured (option 1): `CP77_VPOOL_KEEP` (default on)** in `totk_vpool_map` — an 8-slot cache of the last
mapping request set per virtual pool; when a remap is field-for-field identical (physical_pool / physical_offset /
virtual_offset / size, and the pool object+mem match), skip `mtl_pool_del(v->mem)` and just re-apply the page tables
(dirty range and `mtl_pool_add` are kept, so descriptor-cache generation still advances only via `mtl_pool_add`'s real change).
Measured `logs/vpool-keep.log` vs baseline `logs/watch-d.log` (both `CP77_SERIAL_WATCH=13`, `TOTK_DRV_UNFILLABLE_WARN=1`,
both ending at the c0 first-draw warn — so compare *per-progress* counts, not frames):
```
baseline：条目 24868→35360 行，共用 61823，格式视图 14525，重建 3924，随内存池释放 34878；建图 36081 行 / 84.6 GB
keep   ：条目 24868，共用 46691，格式视图 10858，重建 2635，随内存池释放 24397；建图 25589 行 / 60.7 GB
```
≈ **27–29 % less storage churn and allocation volume** at the same progress — the cache does catch a real class of
re-mappings, but only **6 logged hits**, because most remaps genuinely change the layout (9–12 segments pointing at
different physical pools/offsets), which my identity test cannot (and should not) treat as unchanged. So this is a partial
win, not the fix. Next: with the remap blast radius partly contained, pin down why revoked textures stay live — new probe in
`stor_drop_locked` prints `CFGetRetainCount(e->tex)` when it is **not** 1 (`[probe] 丢存储条目 … 引用计数 N`),
which is the only way left to see an unexpected strong owner (`logs/rc2.log`).
- Note also `stor_recreate` self-limits (`:5231-5233`): refused when not on the submit thread or inside a render pass
  (`storage-shared texture recreate refused … the serial keeps a texture of its own`), which is itself a per-serial full
  allocation path — worth counting if the eager gate stays off.

- Also corrected: my "handover never happens" line stands (`takes over storage` = 0 hits) and `g_by_storage` is emptied only
  by `stor_drop_locked` (`:5210`) and the handover swap (`:5318`); all 1,159 drops seen carry caller `mtl_pool_del`
  (`:1388`, ← `nvnMemoryPoolFinalize` at `hle_nvn.c:353`) — real but only 124 pools, hence a minor contributor.
- **Open direction (cheapest next test, not yet run):** give the by-serial table a generation-free reuse for
  *finalize-then-recreate-at-same-storage* textures — i.e. let `serial_del` keep a small (serial→texture) or rather
  (storage key→texture) LRU with an idle-reclaim path that actually fires (`闲置回收 36`), instead of only bumping
  `g_ser_gen`. Measure with `alloc-*.tsv` rows/frame as the metric.
- Also open: whether the 4,653 fresh serials/frame really come from `nvnTextureInitialize` (`hle_nvn.c:679`) — the per-frame
  NVN stats lines only carry function detail for early frames (`帧 3：97 个函数 …`), so steady-state entry counts are not
  observable there; `win-texprobe-1.log` (15,628 lines, 2,016 `SetTarget`) is from an old boot-only run and cannot settle it.

## 2026-12-12 — command-mix attribution: draws are few, so the seconds-long GPU frames need encoder-level timing

**Found.** `TOTK_CMD_LOG=1` over a full windowed run (crashed at frame ~693, the streaming race): 3,842 submits — 3,353 with draws=0 (boot bookkeeping), the drawing ones carrying just 4–8 draws each. The per-frame GPU cost (0.7–2.2 s) is therefore not many draws but something inside a few encoders — long compute dispatches, huge clears, or barrier stalls — which command counts cannot attribute. Both cmd-log runs died at the streaming race (frames ~693), consistent with its timing dependence. The game's own draw phase has not started yet at these frames (menu boot is clears + memory setup only); the black picture at this stage is expected boot behavior, not a render bug.

**Did.** Verification only (`TOTK_CMD_LOG=1 TOTK_CMD_LOG_FRAMES=1000`).

**Open.** Encoder-level GPU attribution (`DM_NVN_PASSGPU` needs counter sampling this machine lacks; the timeline/profiling route from docs/gpu-profiling.md is next). The streaming race remains the stability blocker.

## 2026-12-12 — fullscreen render verified end to end; the picture is black, present costs seconds

**Found.** A fullscreen windowed run (`MNG_FULLSCREEN=1`) renders the real macOS fullscreen window ("Cyberpunk 2077 Mac — Ver. v262144", 1920×1080), presents every frame, and draws the host's FPS board on top — verified by screenshot at frame 1096 (42 s). The game picture itself is black, and the present step costs 1.3–2.3 s per frame (present-steps breakdown: the whole time is in "present", not movie/work-tick/warm-gate) with the GPU counter reading 0.7–2.2 s per frame while the FPS board shows GPU 0% — an enormous encoded workload per frame with a black result. 107 shader translations fail (Ampere 99c/f66/b82); the boot screens draw through passes whose draws are skipped. The streaming race remains the one crash (one run died at frame 13, others reach frame 600; `run-windowed.sh` relaunches).

**Did.** Verification only — fullscreen launch (`MNG_FULLSCREEN=1`), screenshot, present-steps breakdown, shader-failure count.

**Open — the first visible frame.** (1) Attribute the seconds-long GPU frame: a compute dispatch with garbage dimensions (an invalid-descriptor zero path feeding unclamped threadgroup counts) is the leading suspect given the answer-0 family; `TOTK_CMD_LOG` / per-encoder timing can attribute it. (2) Close the Ampere translation gaps so the boot-screen passes stop skipping draws. (3) The streaming race for long-run stability.

## 2026-12-12 — the alias span is demand-wired; window rendering works, frames to 564

**Found.** The `main+0x842934` table-growth crash and the id-0 reader crashes share one root: the game writes and reads its reserved alias span at offsets its MapPhysicalMemory calls never covered — verified with `TOTK_MEM_LOG=1`: 24,014 map calls, all inside the first ~2.7 GiB of the 64 GiB span, while the faulting accesses sit at ~63.5 GiB. The Ounce kernel wires such accesses on demand (charged to the pool); our host kept the span PROT_NONE past the explicitly mapped prefix, and the BRK shims around the property lookups were compensating for exactly this. `DM_NVN_PASSGPU` is unavailable on this machine (no stage-boundary counter sampling); eviction fires once per run and does not correlate with any crash.

**Did.** runtime/services.c `runtime_alias_wire_fault(addr)`: a data abort inside `[ALIAS_START, +alias_size())` wires the 16 KiB host page (mprotect RW, stale pages zeroed like fresh pool pages, `alias_pages`/`alias_bytes` bookkeeping updated, a log line per MiB changed) and the access resumes; addresses outside the span stay real crashes. loader.c's `crash()` calls it for SIGSEGV/SIGBUS under GAME_CP77. The three BRK probe sites from this session (`0x83d290`, `0x3a5de40`, `0x8426a4`) are removed — with demand wiring they compensated for hardware-faithful behavior and each variant made things worse (borrowed ids → table exhaustion at `main+0x842934`; zero records → downstream SIGBUS). The texdesc probe stays. `alias_map`'s LimitReached rejection got a log line too (it never fired in these runs — the over-commit is demand wiring, not refused maps).

**Checked.** `TOTK_HEADLESS=1 TOTK_GPU_ALLOW_SUBMIT=1` (boot-92/93): demand wiring wires 65,185 pages (6.5→6.7 GiB alias_bytes) and the runs reach frames 310–358 (from 166–233 with the shims, 583–600 watchdog-capped before the streaming deepened). **Window rendering works**: a non-headless run presents from frame 2, drew 564 frames over 40 s (~14 fps through streaming, GPU 0.6 ms/frame fast phase) in a real macOS window before dying at `main+0x3a5956c` — the same property-cache race family, now the one remaining crash. The other observed end is a host abort on a buffer copy with `src=0` (`dst` in the alias span, 0x320c8 bytes) — a streaming-source pointer read from a freshly wired zero page: the same game-side sequencing race seen from the copy path.

**Open.** (1) The property-cache streaming race (readers vs record attach, and the src=0 copy) — game-side sequencing our timing exposes; the windowed runner `run-windowed.sh` relaunches through it meanwhile. (2) GPU frame cost in the streaming phase (530–870 ms frames with 235–927 MB uploads). (3) Compute translation gaps (Ampere 99c/f66/b82). (4) Memory: placement sparse / dead-page reclamation for the 24+ GiB resident set.

## 2026-12-12 — shimming the null-record lookup trades the crash for table exhaustion; the window itself is the root

**Found.** The deterministic crash after the borrow shim (`main+0x842934` in `main+0x8428c8`, every run at frames 166–233) is the property table's slot allocator: `0x8428c8` bumps the entry count (`ldaddal` at `0x842914`), initializes the new node slot (`swpal` at `0x842934`), and the write faults — the table ran out of slots. The borrow shim turned "give up building" into "build with a borrowed id", and the derived-resource cascade filled the table sooner (crashes moved from frame 583+ to 166–233). The zero-record variant likewise crashed downstream (0×0 descriptor). So no answer for a null-record lookup is safe: on hardware the null state never survives to a read — the record attach follows the entry creation closely, sequenced by the streaming worker. On our host the attach runs late, which is the actual defect to find.

**Did.** Three shim variants tested this round (full emulation / pointer answer / borrowed-id answer — the last initially built with a compile error fixed by removing the unused zero-record buffer); each changed the failure mode. The eviction-count probe (`0x8426a4`, `TOTK` log line "eviction called from lr=…") proved eviction fires exactly once per run and does not correlate with the crashes — the eviction theory of the id-0 crash is dead; the attach-timing theory stands.

**Open.** Why the record attach runs late on our host: which thread attaches the record to the entry (the streaming worker?), what it waits on, and whether our core/virtual-core scheduling or one of our answered services delays it. Tools in place: the two-site shim can stay (it instruments and stabilizes one variant), `TOTK_REUP_LOG`, `DM_NVN_TSV`, `TOTK_SVC_STATS` for the attach-path timing.

## 2026-12-12 — the eviction path found: property records live in the GPU pool, freed under budget pressure

**Found.** The release function at `main+0x8426a0` closes the mechanism chain: it takes the descriptor (reads the id at `[x0]`), walks to the property entry (`table + (id-1)*248 + 0x2f210`), removes the record from a container (`0x836d14`), frees the record node back through the **GPU pool allocator** (`0x821c10` — the same `PoolGpuAllocatorBacking` pool object at `main+0xf667d0` the get-or-create allocates from) and detaches it (`str xzr` over the entry's record pointer at `+0x2f228`). So property records are pool-allocated, and when the pool's budget (256 MiB blocks / 384 MiB budget, first entry 2026-12-11) runs out under streaming, records are evicted to make room. A descriptor whose id outlives the eviction then reads freed memory — the crash family. On hardware the same eviction runs; it never crashes because either the eviction is pin-aware (a live descriptor holds the record's refcount — the acquire/release `ldaddal` pairs around `main+0x8424xx`) or descriptors never outlive their records there. Why our host trips it is still open: the answer-0 clamps are exonerated (the id-0 crash predates them — first entry 2026-12-11 — and boot-73/75/77-2 ran clean with them), pointing at host timing exposing a sequencing window between eviction and descriptor death.

**Did.** Disassembly only. The windowed runner (`run-windowed.sh`, work tree) relaunches on the crash; window rendering itself is verified (frames presented from frame 2, a run drew to frame 718).

**Open.** (1) Disassemble the eviction's victim selection — what guards `0x8426a0`'s caller, and whether a descriptor-held refcount (`+0x30` acquire/release pair) is checked. (2) If the game is timing-dependent here, the honest host-side options are the restart runner now and removing the pressure later (placement sparse shrinks the pool demand that triggers eviction). (3) The GPU per-frame cost (700–1,230 ms streaming phase) still needs `DM_NVN_TSV` attribution once a clean run reaches the phase.

## 2026-12-12 — window rendering verified; the descriptor-id crash generalized to inline readers, refcount theory

**Found.** The window path renders (frames presented from frame 2; a windowed run drew to frame 718 before the race killed it). The id-0 crash generalizes beyond `0x83d290`: the compiler inlined the `(id-1)*248` record computation into several readers (`main+0x83c310`, `main+0x83cc74`, `main+0x3a5b2d0` — each a different field read), so a reader-side shim cannot cover them. The two-site shim (entry capture + zero-return substitution in `runtime/services.c`, tail-call safe, pointer-bounded after its first version faulted on the uninitialized table inside the handler) changed which site crashes instead of removing the crash. The pattern across all sites — a descriptor carrying an id whose record was detached while content streams — points at the property record's refcount/eviction contract: on hardware a live descriptor pins its record; our host's descriptor builds may skip the pin (the answer-0 clamps abort builds between id assignment and pin) or advance eviction past a pinned record, leaving dangling ids. The lock surface itself audits clean (arbiter, ArbitrateLock/Unlock, condvar with its documented fix and unit tests).

**Did.** runtime/services.c: two-site BRK shim — `0x83d290` entry (emulates the first word `x8 = mainbase+0x59d0000`, captures the first real record, bounded derefs only) and `0x3a5de40` (the get-or-create zero return answers the captured record, `pc=lr` matching the replaced `ret` including for tail calls). A windowed auto-restart runner lives in the work tree (`run-windowed.sh`, not committed): it relaunches on the race and stops on normal or watchdog exit.

**Open.** The refcount/eviction contract is the next root-cause target: disassemble the record's acquire/release (`ldaddal` refcount sites around `main+0x8424xx`), determine what pins a record against eviction, and check whether our answer-0 build aborts skip the pin. If the game is at fault (its own timing dependence), the honest fallback is the restart runner plus eventually the placement-sparse work removing the abort path entirely.

## 2026-12-12 — the lock surface audits clean; the race needs live evidence

**Found.** The address-arbiter and lock SVC surface in runtime/threads.c reads contract-clean at every layer the crash touches: `svcWaitForAddress` (types 0/1/2 per mesosphere, SDK22 type 3 as 64-bit equal for `nn::os` atomic waits; condition-holds→block, fails→`R_INVALID_STATE`), `svcSignalToAddress` (the type-2 "waking all subtracts 2" rule, credited to nxnative d47f899), `svcArbitrateLock`/`Unlock` (user-mode CAS + WAITERS_BIT protocol, direct ownership transfer in `lock_handoff_`, equal-priority FIFO via `wseq`, plus the documented condvar ordering fix with its `t_condvar` negative control). No defect found by inspection. The alternative hypothesis — the game's get-or-create racing between its own threads with the lock correct — would be a game-side timing dependence our host's pacing exposes; distinguishing needs live evidence.

**Did.** Nothing beyond the audit this round; the run budget went to reproducing (5 runs, 2 clean to frame 600, 3 early crashes — consistent with the timing-dependent classification).

**Open — how to catch the race live.** Two probes for the next round: (1) a guest-patch diagnostic on `0x3a59788`/`0x8422d0` that logs every get-or-create's id and the table's generation, so a racing pair shows as two inserts of one key (the BRK-probe framework in services.c already patches guest code); (2) `TOTK_SVC_STATS=1` around the crash window to see whether the crashing lookup's thread held the lock's critical section when the id went 0. The 248-byte table's insert path (the writer side of `0x83d290`'s readers) has not been disassembled yet — that is where a resize/rehash race would live if the game is at fault.

## 2026-12-12 — the early race is one table, read through the host's address-arbiter SVCs

**Found.** Every early-crash offset is a reader of the same 248-byte-stride record table: `main+0x3aa923c` (double `0x83d290` id→record lookups, the second returns an empty record — id 0), `main+0x3a94854` (`0x3a59788` get-or-create → `0x83d290`), `main+0x83cc74`, `main+0x83c310`, `main+0x3a5b2d0` — the texture property cache whose max-merge produced the 1503-layer descriptor (2026-12-12). The game guards this table with `nn::os` critical sections, and on this host those run the SDK's own lock code (`InternalCriticalSectionImplByHorizon`), which arbitrates through the Horizon address-arbiter SVCs — `svcWaitForAddress`/`svcSignalToAddress`, answered by runtime/threads.c. A contention defect there would let two threads into the get-or-create critical section at once (one creating a node while another reads it mid-publish, or racing a table resize), which matches every observation: the crash site varies, hardware never shows it, and it is timing-dependent (5 recent runs: 2 clean to frame 600, 3 died at frames 157–313). `DM_NVN_PASSGPU` produced no data on this machine (stage-boundary counter sampling unavailable); `DM_NVN_TSV` works and on a fast-phase window (frames 150–198) shows GPU 0.2–0.5 ms per frame — the 700–1,230 ms frames are only in the streaming phase — plus per-frame guest write faults up to 28,229 (nxnative measured ~21,000 on hardware for the same transition) and up to 2.65 billion replayed guest instructions per submission.

**Did.** Analysis only; the next round audits threads.c's `svcWaitForAddress`/`svcSignalToAddress` (wake-destination selection, same-address wake ordering, the no-waiter signal path) against the Horizon arbiter contract, then re-runs the profiling with the race fixed.

## 2026-12-12 — the answer-0 rule extended to the device's texture limits; two of two crash families characterized

**Found.** The over-limit family is bigger than the MSAA one: the page-stack atlases the game streams grow past `NVN_DEVICE_INFO_MAX_TEXTURE_SIZE` (32768, this SDK's own table) — observed 1377×39272, 1377×49920 (the height grew across one run as the cache max-merged), 1380×58528, 120×39632 — and the game absorbs their 0 the same way. A second family is legal-but-large: 1380×25792 DEPTH32F_STENCIL8 (286 MiB, under every device limit) whose `PoolGpuAllocatorBacking` block allocation failed once at frame ~287 (`main+0x821204` → `0x3d3508` → oom) — heap pressure at that moment, not a contract gap: boot-73/75/77-2 with the same workloads passed it. `DM_NVN_PASSGPU` produced no data on this machine (the code path needs stage-boundary counter sampling; check `DM_NVN_TSV` per-frame metrics instead).

**Did.** hle_nvn.c `nvnTextureBuilderGetStorageSize`: answers 0 also when width/height exceed 32768 or a non-3D target exceeds 2048 layers (the device limits from this SDK's table), logged the first four times.

**Checked.** boot-77-1/77-2 (`DM_MEM_CAP_GB=40`): 77-2 reached frame 600 at 198 s and exited on the watchdog (the good path, now with the clamp logging `120×39632` catches); 77-1 died at frame ~287 on the legal-size atlas above. So runs now end one of three ways — watchdog by design, the legal-size heap-pressure allocation, or the early resource-id-0 race — all timing-dependent, none a known contract gap. GPU per frame at the heavy phase is 700–1,230 ms; per-pass attribution still open (`DM_NVN_TSV` route next).

## 2026-12-12 — run-to-run shape: the 591-reupload loop is intermittent, and the memory growth is streamed textures without placement sparse

**Found.** Two more runs of the same binary diverge (boot-74, boot-75; `DM_MEM_CAP_GB=40` bounds the watchdog). boot-74 hit the known early second-thread race (`main+0x3aa923c` loading resource id 0, the 1-based lookup underflowing — recorded 2026-12-11); boot-75 ran 352 s to frame 583 and exited on the 40 GiB cap with no crash and **zero** pool re-uploads at the tail (`TOTK_REUP_LOG=340` armed, `[reup]` lines absent, the pkg re-upload path never fired). So the per-frame 591-texture 43.1 MB re-upload loop of boot-73 is intermittent streaming behavior, not a fixed invalidation — and the GPU cost is not the uploads (uploads were 6–11 ms of a 900–1,230 ms GPU frame; frame 583 cost 2,999 ms total). The memory readouts: at frame 300 the largest never-freed group was 654 MiB; at frame 600 it was 28,627 MiB over 8,837 objects, all registered at `nvn_mtl.m` 6520 — `[g_dev newTextureWithDescriptor:]` + `res_add`, i.e. every streamed texture becomes its own full MTLTexture. On hardware these live inside the streamed sparse atlas (the 1503-layer array our host answers 0 for); without placement-sparse textures (nxnative's `sparse_make`, Mario Kart World: 8.7 → 1.36 GiB) the fallback accumulates by design of the fallback, not by a host leak in the retirement path.

**Did.** Nothing further; the round confirmed run-to-run shape and instrumented the two probes the next round starts from (`TOTK_REUP_LOG=<frame>`, `DM_MEM_CAP_GB=<int>`).

**Open, in impact order.** (1) GPU per-frame cost 900–3,000 ms: profile per pass with the C37 encoder-label/timeline tooling (metal_perf_report.py, DM_NVN_TSV) — the upload share is excluded already. (2) Memory: placement-sparse streamed atlases, or at minimum an eviction path for the per-texture fallback. (3) The occasional early `main+0x3aa923c` race. (4) Compute translation gaps (Ampere 99c/f66/b82) — draws skipped.

## 2026-12-12 — the frame loop runs with GPU submission for 190 s; the boot blocker was the invalid MSAA descriptor

**Found.** The game's property cache (2026-12-12 entry) feeds `GetStorageSize` a 1500×1500×1503-layer DXT1 2D array with samples 8. MSAA on a block-compressed format is not a backable descriptor, and the game absorbs the driver's answer through its zero-size `get_block` path (`main+0x821680`'s `cbz w1` returns a zero pair — disassembled and verified). Answering the honest 17.6 GiB walks into `oomHandlerBreak`; answering 0 lets the boot proceed. The game's app heap is 9 GiB (`app_pool 0x240000000` from the npdm) and its allocator (`main+0x3d3508` → `0xa9f8`, oom on 0) cannot hold 17.6 GiB on hardware either, so hardware's driver must also refuse this descriptor.

**Did.** hle_nvn.c `nvnTextureBuilderGetStorageSize` (GAME_CP77's local copy): `samples > 1` on a block-compressed format (`nvn_fmt_bpb` with `bw > 1 || bh > 1`) answers 0, logged the first four times. Other descriptors compute as before.

**Checked.** `TOTK_HEADLESS=1 TOTK_GPU_ALLOW_SUBMIT=1` (boot-73): no crash. The frame loop runs with GPU submission for 190 s to frame 600 — 9,079 render passes, 132,934 render-stream packets, 40,770 texture registrations, 28,269 reupload reuses, 25,428 argument binds — presenting from frame 2. The run ends by the host's own memory watchdog at 24 GiB resident (frame 600, exit 86), with the residency report showing 46.5 GiB of GPU-allocated objects, 28.6 GiB of them not-yet-freed at the largest pool. From frame ~352 every frame re-uploads the same 591 textures (43.1 MB, the intro stream invalidating every frame) and each frame costs ~900 ms of GPU — the next round's work is the retirement/leak side (the reupload-retention cache holds 28,530 entries while 256 textures exist) and per-frame cost, not boot.

## 2026-12-12 — the 1503-layer descriptor is the game's property cache, not the resource record

**Found.** The texdesc probe (extended: dumps the source record when any dimension, the depth halfword `+0x1a`, or a `1500×1500` width/height pair is out of the ordinary — boot-71's SEGV was the known second-thread race, boot-72 reached the break) shows the record the game packs for the crashing texture is a plain 1500×1500 texture: `+0x10..+0x17` all 1500, `+0x18`=1, `+0x1a`=3, `+0x1e`=0x11, and both packer variants (ne=1 and ne=0 at `main+0x3a5920c`) produce a pair with depth 3. The 1503-layer, 8-sample descriptor that reaches `GetStorageSize` is what the game's property cache answers: `main+0x3a5a7b4` compares the freshly packed pair against the cache slot's stored pair (`cmp w0, w22; csel x9, x0, x22, hi`) and keeps the larger — depth occupies bits 32..47 of the pair, so a cached `depth=1503, samples=8` entry beats every fresh depth-3 pack. The slot is seeded from the .archive's resource metadata: the archive describes the full virtual texture (1500×1500×1503 layers, 8 samples, DXT1) and the game keeps the maximal description per resource id. On hardware this must be created through a page-backed (sparse) path; our host receives the full description and computes the honest 17.6 GiB, which then walks the game's `PoolGpuAllocatorBacking` new-block path into `oomHandlerBreak`.

**Did.** runtime/services.c: the texdesc probe dumps 12 quadwords and now also fires on the dual-depth signature (`+0x1a` > 512) and on width/height 1500×1500 (the first 24 only); a `hits<=12` line logs the trap registers so the site's register roles are on record (x27/x13 = the width pair, x28/x19 = the height pair, x22/x23 = the depth pair).

**Open — the decision that avoids the whole allocation on hardware.** Candidates in order of evidence: (1) DLSS: the game inits the `nvnDlssNetworkBuilder*` pipeline at boot and every call is a red stub here; nxnative implements DLSS with temporal MetalFX (its `t_dlss_mfx` test and the `1a54371cf` commit) — a failed DLSS init may steer the game into a non-sparse texture path. (2) The class bit-3 branch: `main+0x3a5920c`'s caller turns `GetStorageClass & 8` into allocator flags 0xa4 (new-block first) vs 0x24 (sub-pool first); real NVN storage classes for compressible textures may set bit 3, changing which sub-allocator — and which failure order — the game hits. (3) The property cache itself: whether hardware's driver answers a clamped `GetStorageSize` for an 8-sample block-compressed descriptor (samples are meaningless on compressed formats), which would shrink the allocation the game requests.

## 2026-12-12 — DeviceGetInteger answers this title's own SDK table exactly

**Found.** The first decode of the SDK's `nvnDeviceGetInteger` jump table (`sdk+0x5c0000`, case bytes at `sdk+0xb98e48`) was wrong for every case block whose constant needs `MOVN` (`mov w8, #0x7fffffff` is `movn w8, #0x8000, lsl #16`): those items read as the function's default register value 14. Re-decoded instruction-exact (MOVZ/MOVN/MOVK walk), the table matches every anchor the earlier measurements had right (`0x5f`=32, `0x68`=1, `0x76`=512 MiB, `0x79`=1 GiB, `0x82`=4194303, `0x7f`=2147483647). `TOTK_DEVINFO_LOG=1` (new) shows the game queries exactly 22 items per boot: `0xf 0x10 0x11 0x12 0x24 0x25 0x4e(×2) 0x50 0x51 0x52 0x53 0x54 0x55 0x5b 0x5c 0x5d 0x68 0x69 0x6a 0x7e 0x85 0x95`. `0x4e` (`SHADER_CODE_MEMORY_POOL_PADDING_SIZE`, asked twice at shader-cache setup) was answered 1024, the SDK says 2048 — the only queried item the old table had wrong. No sparse-capability item is queried at all (`0x44` `SUPPORTS_SPARSE_TILED_PACKAGED_TEXTURES` is not asked), so the whole-block allocation decision does not run through `DeviceGetInteger`.

**Did.** hle_nvn.c `nvnDeviceGetInteger` (GAME_CP77): one 175-entry table (`items 2..0xb0`) copied from this title's own SDK replaces both the `0x5f` special case and the old 65-entry `0x60..` array (which read past its end for `0xa1..0xb0` — a latent out-of-bounds read). Items 0/1 (the NVN version) stay `231.30` from g_devinfo (GAME_NS2); items past `0xb0` still die loudly.

**Checked.** `TOTK_HEADLESS=1 TOTK_GPU_ALLOW_SUBMIT=1 TOTK_DEVINFO_LOG=1` (boot-67): the queried items all answer SDK-exact values, and the boot still ends at the same `udf #0x8002` over the 1500×1500×1503 DXT1 ×8-samples descriptor — the query table is not the decision input either. The decision is upstream in the game's resource system; the next round needs the descriptor record at `main+0x3a590ec`'s source object (its two width pairs at `+0x10/+0x14`, `+0x12/+0x16` and two depth halfwords at `+0x18`=3 and `+0x1a`=1503 — a physical and a virtual layer count?) and the nxnative placement-sparse machinery (`sparse_make`, `nvn_sparse_tile_state`, the `1a54371cf` commit) that gives huge streamed arrays a no-whole-backing path.

## 2026-12-11 — the sparse virtual pools map, and the storage classes answer like the reference host

**Found.** Every `nvnMemoryPoolMapVirtual` failed with "not on 0x4000 byte host pages": the game's 2.75 GiB CPU-visible streaming pool (`PHYSICAL | GPU_NO_ACCESS | CPU_CACHED`, flags `0x10c`) sits on 4 KiB-aligned game memory (`+0x4a000`), and darwin remaps whole 16 KiB pages only. With every mapping refused, the game fell back to allocating each streamed texture whole, which is what walks into its own `PoolGpuAllocatorBacking_Singles` 256 MiB cap and `oomHandlerBreak`. The same issue ("Misaligned physical mappings into a sparse virtual pool") requires a two-tier mirror (`vshadow_map` / `totk_vpool`). The boot also answered `nvnTextureBuilderGetStorageClass` with 1 and left `nvnTextureBuilderGetRawStorageClass` a red stub, where the hardware/reference behavior answers 0 and 1 on both the builder and the texture. The layout math (`nvn_tex_layout`) is already identical in size formula, so the oversized sizes are not a layout mismatch.

**Did.** `totk_vpool.c` (shared, `GAME_CP77`-gated so no other game's behavior changes): a CPU-visible physical pool whose storage is not on host pages gets an aligned mirror at Initialize (`o->host`), keeps the game's view in `o->game_mem`, and dirty-run tracking (armed with `nvn_dirty_add_range` + `nvn_dirty_protect`) copies what the game wrote into the mirror at each queue submission (`totk_vpool_sync`, called from `nvnQueueSubmitCommands` and `nvnQueueFlush`; remaps alias the mirror so the copy reaches the GPU view). `nvnMemoryPoolMap` answers `game_mem` for a mirrored pool (Horizon answers the storage pointer the game gave) and `nvnBufferGetAddress`/`nvnBufferMap` split GPU view (mirror) from CPU view (`game_mem + off`). Both storage-class getters now answer 0, and `nvnTextureBuilderGetRawStorageClass` answers 1, matching the reference host. A `TOTK_TEX_PROBE=1` diagnostic logs every texture builder setter with its fields and the pointer on an oversized `GetStorageSize` (hle_nvn.c).

**Checked.** `TOTK_HEADLESS=1 TOTK_GPU_ALLOW_SUBMIT=1` (boot-65/66): the 259 remap failures are gone; real sparse mappings succeed (327/98/172/268 requests per virtual pool, logged once per pool), the mirror line reads "mirrored at 0x7270000000, the game keeps 0x7c7724a000", and the boot reaches frame 276 (from 134). The boot still ends in the same `udf #0x8002`: `GetStorageSize` for a 1500×1500×1503-layer DXT1 2D array with samples 8 answers `0x467400000`, and the game still allocates it whole through `0x821204` (its `PoolGpuAllocatorBacking` block maker: 4 KiB-rounds one 32-bit size, makes a `0x108`-byte block node, and aborts in `oomHandlerBreak.cpp:36`). `TOTK_TEX_PROBE=1` shows a fresh builder (`SetDefaults` → `SetTarget(2D_ARRAY)` → `SetSize2D(1500,1500)` → `SetDepth(1503)` → `SetLevels(7)` → `SetFormat(DXT1)` → `SetSamples(8)`) — the descriptor is the game's own, not a host mix-up. Even without the samples term the size (~1.9 GiB) is past the cap, so on hardware the game must not ask for this texture whole: the decision input is upstream of the allocator, not in the size math.

**Open.** Why the game picks the whole-block path here at all. Leads recorded for the next round: the get-or-create at `main+0x8422d0` caches `(GetStorageClass, GetStorageSize)` pairs per description and keeps the larger of two descriptors' pairs (`main+0x842a30`, GOT slots `0x5f8/0x5d0/0x5a8/0x688`); the allocator's flags argument (`w4` bit0 → pool `+0x48`, bit2 → `+0x1a8`, bit1 → new block) chooses the sub-allocator, and `w4` comes from the descriptor word at `[sp+8]` of the caller. The game SDK's own `nvnDeviceGetInteger` (`sdk+0x5c0000`, jump table at `sdk+0xb98e48`) decodes to a full constant table for items `2..0xb0`; our cp77 extension table covers `0x60..0xb0` with 65 entries (indexes past `0xa0` read past it) and differs from the SDK's constants at `0x70/0x76/0x77/0x78/0x79/0x7d/0x7f/0x82/0x87/0x89/0x8a/0x8e/0x91/0x96/0x98/0x99/0x9a/0x9b` (SDK: 14/14/14/14/14/8/14/14/1/14/14/14/14/14/14/2/1/14). The nxnative gameplay commit is `1a54371cf` ("bring Cyberpunk 2077 to Mac gameplay", `nvn_mtl.m` +1228 lines: pool type bridge, sparse placement textures, MetalFX queue) — the largest single reference for what the host still owes this title.

## 2026-12-11 — the out-of-memory break is one oversized texture

**Found.** `udf #0x8002` at `main+0x13b7c` is the game's own `oomHandlerBreak`. The handler's allocator pointer is set; the break runs because `PoolGpuAllocatorBacking_Singles` was asked for one block larger than that allocator's 256 MiB cap (the pool's own budget is 384 MiB). The size is `nvnTextureBuilderGetStorageSize` for a texture the game described. One headless run asked for `0x19eee000` bytes: 1377×39272, format `0x36` (`DEPTH32F_STENCIL8`), flags `COMPRESSIBLE`. Another asked for about `0x1374c000` bytes: 1380×58528, format `0x25`. A second thread can fault first: `main+0x3aa923c` loads a resource whose id is 0, and the 1-based lookup at `main+0x83d290` underflows. That id is what a hash miss returns. Not playable.

## 2026-12-11 — the frame loop runs, then the game's own out-of-memory break

**Found.** After the display is up, engine init still calls SDK hid and audio entry points that open services this host does not provide, and each public wrapper aborts on a non-zero result. The ones on this path are `GetNpadJoyAssignment`, `GetKeyboardStates`, `GetMouseStates` (the handle overload), `GetTouchScreenState<16>` and `GetGestureStates`. With those answered, init opens the virtual output, fills it, and enters the frame loop. The first shader starts `build/shader-service/totk_xlate`, which `make runtime` had not installed. Once it is installed, a headless run reaches frame 98 with GPU submission still off. It then executes `udf #0x8002` at `main+0x13b7c`. That site is `oomHandlerBreak.cpp`: the pool object at the call has a null allocator (`[pool+0x18]`), and the request is `0x13f74000` bytes, alignment `0x1000`, through `DefaultAllocator`.

**Did.** Those hid calls are answered here: joy assignment returns the full-key style, the keyboard and mouse report one empty sample, the 16-point touch state and the gesture list report nothing. `runtime` also copies the checked `prebuilt/macos-arm64/totk_xlate` into the work tree's `build/shader-service`.

**Checked.** `TOTK_HEADLESS=1`: touch and gesture log `1920 x 1080`, the output stream starts, the translator logs a pid, frame 98 is recorded (about 21 s), then SIGILL at `main+0x13b7c`. No picture (GPU submission is off). Many compute shaders log `NotSupported` and their draws are skipped. Not playable.

## 2026-12-11 — REDGalaxy64.nro loads, then the engine faults in an SDK lock

**Found.** `LoadModule` was still refusing the NRO after the rewrite existed on disk. `nn::ro::Initialize` in the SDK writes through a null rtld slot and then connects to `ldr:ro`, so the host answers Initialize, RegisterModuleInfo, GetBufferSize and LoadModule itself. The rewritten image has one `cntvct` gate and four TLS descriptors. After `DT_INIT`, REDGalaxy's HTTP client asserts unless `nn::ssl::Context::Create` returns success, and scripts init uses C `access` on `rom:/r6/cache/final.redscripts`, which the SDK `access` cannot see. With those two answered, init opens that 16,148,892-byte file and `engine/staticshaderemporium_final.cache`, creates the Metal device, and asks `nn::vi` for a display. `TOTK_HEADLESS` had no layer, so VI stopped. An offscreen 1920×1080 layer gets past that. The next fault is a read of address 0 in `nn::os::detail::InternalCriticalSectionImplByHorizon::IsLockedByCurrentThread` (`sdk+0x151eb0`), reached from engine init after the display is up.

**Did.** `games/cp77/runtime/ro_nro.c` maps `rewritten/cp77/nro/<sha256>.patched.bin`, checks the non-text bytes against the game's NRO, relocates RELA, JMPREL and RELR, installs the TLS descriptors, seals the image, and runs `DT_INIT` at `0x1020`. The eight empty `redgalaxy::api::*` slots in `main` are filled from that image. `Context::Create` returns success with an empty context. `access` of a `rom:` path uses the RomFS. Headless VI uses a layer that is not in a window.

**Checked.** `TOTK_HEADLESS=1`: LoadModule logs the image at a guest base, `rebound 8`, `DT_INIT 0x1020`, RELRO on `nro+0x9d5000`. Galaxy logs `Initializing GalaxyPeer: platform=Emporium` and OpenSSL 1.1.1w. `access ok` and `open` of `rom:/r6/cache/final.redscripts`. Metal device Apple M5, then `native VI display initialized`, then SIGSEGV at `sdk+0x151eb0` (fault address 0). No frame.

## 2026-12-11 — launcher reads the base ini files, then stops on REDGalaxy64.nro

**Found.** `quick_exit(0)` was `0x36ded4` returning 0. That function parses `General` / `ConfigVersion` from the ini search, and the documents start empty. The search lists `engine/config/base` and `engine/config/platform/emporium` and skips a name only when it equals `rom:\r6\config\user.ini` (that file is not in the RomFS). Each other ini is opened with POSIX `open`. The SDK `open` only resolves devices in its own table, so `rom:/...` returned -1 and `nn::fs::OpenFile` was never called. After the version parses, `nn::ro::Initialize` writes `LookupGlobalManual` through `g_pLookupGlobalManualFunctionPointer`. rtld normally fills that pointer; here it is null. The SDK body then connects to `ldr:ro`.

**Did.** `open` / `read` / `write` / `lseek` / `fstat` / `close` on a `rom:` path use the mounted RomFS and a file descriptor at `0x100000` or above. Backslashes are still turned into slashes. `nn::ro::Initialize`, `RegisterModuleInfo` and `GetBufferSize` are answered here and do not call `ldr:ro`. `LoadModule` stops, because the NRO has not been rewritten.

**Checked.** `TOTK_HEADLESS=1 TOTK_FS_LOG=1`: `engine/config/base/general.ini` is 80 bytes and contains `ConfigVersion = 2`. The launcher check at virtual `+0x18` is 1, then `+0x28` and the mode check are 1. The process opens `rom:\.nrr\cpLauncher.nrr` (`NRR0`) and `rom:\nro\REDGalaxy64.nro` (`NRO0`, image `0xa39000`, bss `0x1000`) and stops in `LoadModule`. No frame.

## 2026-12-11 — headless boot reaches nnMain, then quick_exit

**Found.** `prepare_runtime.py` rejected main's `DT_RELR`: 67 of 733,349 slots sit at 4-mod-8 addresses (24-byte records, pointer at +12). The bytes match the retail NSO, and each addend is still a module offset. The fixed 64 GiB alias at `0x7000000000` does not fit on this Mac; the fallback that stays under 2^39 only found 16 GiB, and the game's own regions reach +38.66 GiB. Eight strong imports are `redgalaxy::api::*` from `REDGalaxy64.nrs`, which is not loaded with `main`. `nnMain` (`main+0x2210`) calls `nn::fs::DisableGlobalFileDataCache` before it touches a file; that SDK body opens `fsp-srv`.

**Did.** `relr.py` accepts a 4-byte-aligned 8-byte slot and still rejects an odd address. The alias search for this game may cross 2^39, up to 2^40, and will not keep a region under 40 GiB; the heap and stack stay below 2^39. Unresolved strong imports are logged and left empty. `DisableGlobalFileDataCache` and `IsEnabledAccessLog(unsigned)` jump to host stubs (the cache is unused; the log answer is false). Update v262144 was imported outside the checkout: 150 files, 59.83 GiB, image SHA-256 `85465fcf84cf2b818526042a9f05dd114b2a0434aaefa02772153eca6ee64868`.

**Checked.** `TOTK_HEADLESS=1` on `cp77-native`: `nnosInitialize` returns, guest layout `alias 0x7d5a800000+0x1000000000` (64 GiB) `heap 0x7030000000` cap `0x240000000`, RomFS mounts (150 files; the second run reuses the SHA-256 record), `main` `DT_INIT` state 2 with 5886 constructors, `sdk` `DT_INIT` state 2 with 91, then `ENTER nnMain`. Focus policy 3 is stored. `nnMain` then calls `quick_exit`. With `argv[0]="game"` set before `nninitStartup`, that call's status is 0. `nn::ro::Initialize` and `LoadModule` are not called, and no RomFS file is opened. SVC `0x7` is `nnosExitProcess`; the host now ends the process there. No frame.

## 2026-12-11 — identity and the first rewrite

**Found.** The `.nup` holds title `0400DDB020648000`. Package 0 is base v0, package 1 is update v262144. The update RomFS is a superset of the base (no path exists only in the base; shared paths differ), so the import takes v262144 only. ExeFS of that update, SHA-256 of the compressed NSO containers: main `e95f8bfdd632021a53f2e72b41bfa9dcaa5ed0c254314b0188049465fe4f992b` (build id `afd670b6ba27b9e68d268e601bf91acd`, trailing `d2617e58`), sdk `fb7aeedbf69ee068dd9eaefaac9483178ee25ade844f2da1dd1664b8ae0e1dba` (`9991a23dba542324e4c5473e4fb07f15`). `main.npdm` is 64-bit (`META+0x0C` bit 0) and `META+0x14` system resource is `0x4000000` (64 MB). SDK strings: `NintendoSDK_NVN-20_5_3-Release`, `spec: Ounce`. Main strings: `nvnBootstrapLoader`, Wwise, Bink. RomFS archives are `RDAR` (REDengine 4). 150 RomFS files; the pin is the NUP table of contents (path, size, SHA-256 prefix), not the file bytes.

**Did.** Copied `games/oot` to `games/cp77` and gave it its own identity (`GAME_CP77`, `-DGAME_NS2=1`, folder `Cyberpunk2077`, title `0400DDB020648000`, version `v262144`). The binary does not define `GAME_OOT`. Application pool default is `0x240000000` (9 GiB). Depth mode for the seed is `zero`. `subsdk0` and `subsdk1` are hashed and not rewritten or loaded. The shader-cache patch from the same title's nxnative profile is a late cut in `third_party/d2r/patch_nso.py`, gated on main build `afd670b6ba27b9e68d268e601bf91acd`, original bytes asserted. `build_app.py` dispatches this title to `games/cp77/build.py`. The game is not in `repo.GAMES` (the launcher catalog contract).

**Why.** The runtime has to be this repository's host. The rewrite can follow the profile that already boots this build, instead of rediscovering the one code change. Publishing a shader-cache entry before the program is initialized is that change.

**Checked.** NSO build ids and the four patch sites (`0x84DD30` `swpal`, `0x84DED8` `cbnz`, `0x84DFE4` `b`, `0x84E154` `b`) match the update's decompressed main. `insn_census` on main: 18,476,217 instructions, 24,202 x18 uses, 683 `mrs tpidr_el0`, no `svc`. On sdk: 16,602 x18, 57 `svc` (the usual set, plus one `#0x80`), 43 `mrs cntpct_el0`. The RomFS pin has 150 files. `DM_RULESET=native DM_PRIVATE_GATES=0` rewrite, twice, byte-identical: main `075a419f90375781d1e74a7a239f4e8d29f0c3e32fda13760d3340f2fc2f96e2`, sdk `c632fafb2bf613771005571c3627f51d7dc84720b9ae61e95e35f4a180b4d726`. `structck` main OK (4 code cuts, 24,885 sites, 0 failures) and sdk OK (0 cuts, 17,137 sites, 0 failures). `equiv` sdk OK (seed 1: 17,037 sites, 0 differences, 300/300 mutations). `equiv` main OK (seed 3: 24,885 sites, 0 differences, 300/300 mutations). Seed 1 of main had no semantic differences and one mutation miss (`csel x15, x15, x18, ne`, a nop when the condition is true). Seed 2's single difference was the random base `0x7fffec` landing on the rewriter's stack spill, not a wrong store. The shader stub disassembles to `mov w8, #1; stlr w8, [x27]; b` the original epilogue, and the typed path's `cbnz` falls through to the original mode-0 instruction. `make -C games/cp77 WORK=<outside> runtime` links `cp77-native` with `GAME_CP77` (the Ocarina model, warp and ocarina pages stay compiled out). The headless boot is the next entry.

**Pitfalls.** Do not load `subsdk0` / `subsdk1`. Do not merge the base RomFS. The copied Ocarina shader list was deleted so this tree cannot "verify" the wrong game. iOS is out of scope. The Mac alias reservation is 64 GiB; whether the game's own maps fit is a boot check, not a guess.
