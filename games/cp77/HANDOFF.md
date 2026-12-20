# Cyberpunk 2077 (`cp77`) 新会话交接

> 更新时间：2026-12-20（Asia/Shanghai）
> 目标版本：Switch 2 Title `0400DDB020648000` · Update `v262144`
> 详细路线见同目录 [`PORT_PLAN.md`](PORT_PLAN.md)。已完成 P0–P2 优化与验证。

---

## 1. 新会话先读什么

1. 本文第 2–4 节：环境、当前未提交改动、已修复项和仍存在的问题。
2. 本文第 5 节：下一轮按优先级执行的步骤和验收门。
3. `PORT_PLAN.md` 的“阶段 2：原生 1080p、HUD 与闪烁诊断”“阶段 2 后续性能执行队列”。
4. 需要复核原始数据时，从本文第 7 节的证据目录进入。

### 不可违反的工作约束

- 仓库：分支 `cp77`。
- 外部工作区：`WORK=/path/to/cp77_work`。
- 本地开发环境跳过 RomFS 全量资源校验；不要设置 `TOTK_ROMFS_VERIFY=full`。
- **同一时间只能运行一个 `cp77-native`。** 启动前先确认没有旧进程。
- 纯性能样本不得启用截图、`passdump` 或 GPU 逐 pass/派发诊断，否则长帧数据会失真。
- “原生 1080p 且不改变画质”是本轮性能工作的硬约束。不得通过降分辨率、减 mip、近似 shader 数学或跳过同步来换帧率。

---

## 2. 当前源码与构建状态

### 2.1 未提交改动

```text
M games/cp77/PORT_PLAN.md
M games/cp77/runtime/fs_host.c
M games/cp77/runtime/game_patches_ns2.c
M games/cp77/runtime/input.c
M games/cp77/runtime/services.c
M games/cp77/tests/pool_sources.m
M games/cp77/third_party/d2r_gfx/gfx/nvn/cp77_nvn_dlss.c
M games/cp77/third_party/d2r_gfx/gfx/nvn/cp77_nvn_dlss.h
M games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m
M games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_obj.h
M games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.m
?? games/cp77/HANDOFF.md
?? games/cp77/runtime/cp77_mfx_probe.m
```

除上表外，不应假定工作区干净。

### 2.2 最新构建与探针

```sh
make -C games/cp77 WORK="$WORK" -j8
```

最新产物：

```text
$WORK/build/cp77-native
size=8432552
mtime=2026-12-18 02:01:18
```

2026-12-18 重新运行了保存系统与池源证明探针：

```sh
cd "$WORK/cp77"
../build/cp77-native rewritten/cp77 probe-save
make -C "$REPO/games/cp77" WORK="$WORK" probe-pool-sources
```

结果：

```json
{"status":"pass","probe":"probe-save","checks":42,"scope":"save-in-progress state (runtime_fs_save_busy) through open / write / close / create / rename / delete / commit on a save mount; reads and temporary storage do not count; stale uncommitted changes do not hold a close; CP77 PostProcessingReduction default and preservation"}
```

```text
[cp77] applied PostProcessingReduction port default; later in-game changes are preserved
pool-sources: PASS 1040 proof and rejection checks, 31 proofs written as a row and read back
$WORK/build/pool_sources.tsv: 380 lines (379 proven shaders)
```

### 2.3 本轮关键实现位置

| 主题 | 文件 | 当前实现 |
| --- | --- | --- |
| 蓝框 HUD 默认迁移 | `games/cp77/runtime/fs_host.c` | 打开 `save:/Settings/settings.json` 读取前做一次性迁移，原子替换并写标记 |
| 原生 1080p 启动补丁 | `runtime/game_patches_ns2.c`、`cp77_nvn_dlss.h` | `CP77_NATIVE_1080P=1` 保留显示尺寸并强制 DLSS 输入为 1:1 |
| MetalFX 队列诊断 | `third_party/d2r_gfx/gfx/nvn/nvn_mtl.m` | 默认图形队列；`DM_NVN_DLSS_QUEUE=1` 仅作诊断 |
| `OP_CLEAR_DS` 多层深度清除 | `nvn_mtl.m` | 默认对 `2DArray` 深度附件清除 `l0+1..l0+nl-1` 层（`CP77_FIX_ARRAY_CLEARDS=0` 可退回） |
| `SBUFQ`/`DRV2` 池源证明 | `nvn_pool_sources.m`、`tests/pool_sources.m` | 支持 `NVN_RB_SBUFQ` 与 `NVN_RB_DRV2` 的按位 OR 证明及语料库导出 |
| `SBUFQ` 按需证明实验开关 | `nvn_mtl.m` | 默认关闭（`CP77_POOL_DEMAND_SBUFQ=1` 开启）；含 `g_pool_inputs[512]` 4 路表、`256×4KB` 小捕获环与无等待回退 |
| 逐帧 DLSS trace | `nvn_mtl.m` | `CP77_DLSS_TRACE=1`，`CP77_DLSS_TRACE_MAX=0` 表示不限条数 |
| GPU pass 计时 | `nvn_mtl.m` | `TOTK_PASS_GPU` 为 render encoder 记录 fragment 结束时间；仅诊断用 |
| MetalFX 运行时视觉开关 | `nvn_mtl.m`、`runtime/cp77_mfx_probe.m` | 双线性/专用队列可在运行中切换做 A/B；不要作为默认发布配置 |

---

## 3. 已经修复并验证的内容

### 3.1 蓝框：HUD 错位与固定重影

**根因结论**：旧存档中的 CDPR 无障碍选项 `PostProcessingReduction` 默认值为 `false`，会启用会导致 HUD 合成错位/重影的后处理路径。默认 1080p 干净 profile 中，该开关为 `true` 时 HUD 稳定；此外曾观察到非法 JSON 值 `truee`，也一并修复。

**实现**：`fs_host.c` 在读取设置前检查 `save:/Settings/settings.json`。

- 若尚无 `<profile>/.cp77-hud-safe-default` 标记且值为 `false`，将其改为 `true`。
- 若值为非法 `truee`，修复为 `true`。
- 使用临时文件、`fsync`、权限复制和原子 `rename`，避免写坏配置。
- 写标记后保留玩家之后在游戏内显式设置的 `false`。
- `CP77_HUD_SAFE_DEFAULT=0` 可完全关闭迁移。
- 探针覆盖默认启用、显式关闭保留、退出开关、标记状态和畸形值修复。

**视觉证据**：干净 profile 下 60 张静帧 + 60 张移动帧，证据目录：

```text
$WORK/logs/cp77-visual.8fhwzV/hud-migration-clean-20261217-221747
```

| 区域 | 平均 ΔY | 最大平均 ΔY | 最大 ΔY≥24 像素占比 |
| --- | ---: | ---: | ---: |
| `hud-tutorial` | 0.405 | 0.446 | 0.00% |
| `hud-objective` | 0.564 | 0.790 | 0.00% |
| `skylight` | 6.758 | 20.280 | 23.93% |
| `floor-by-post` | 2.327 | 3.379 | 2.89% |
| `garage-entrance` | 6.044 | 12.350 | 14.95% |

蓝框 HUD 已基本稳定，没有固定副影或明显周期变化。后续回归优先看 `hud-tutorial` 与 `hud-objective` 两项。

### 3.2 原生 1080p 与 MetalFX 路径

- `CP77_NATIVE_1080P=1 TOTK_MIP_DROP=0` 时，颜色、深度、运动向量、MetalFX 输入与输出均为 `1920×1080`，完整保留 mip。
- 专用 MetalFX 队列曾在车库帧 4771 触发 `MPSGraph`/`ANE` 断言，故默认关闭。默认图形队列已稳定越过帧 5100 并正常退出。
- MetalFX scale 锁定、关闭 jitter 的成对 A/B 无收益或更慢，不要重试。
- 双线性绕过 MetalFX 会使黄色区域闪烁明显恶化，因此保留时域 scaler。

### 3.3 原生 1080p 性能基线（含诊断截图，不是纯性能验收）

证据：

```text
$WORK/logs/cp77-visual.8fhwzV/default-queue-retest-20261217-123927/run.log
```

| 至帧 | 整帧 p50 / p95 / max (ms) | NVN 提交+出图 p50 / p95 / max (ms) | GPU p50 / p95 / max (ms) |
| ---: | --- | --- | --- |
| 6600 | 49.63 / 52.46 / 128.60 | 43.51 / 46.19 / 86.54 | 49.53 / 52.03 / 53.17 |
| 6900 | 50.66 / 53.64 / 118.01 | 44.45 / 47.20 / 93.19 | 50.43 / 53.04 / 54.03 |
| 7200 | 50.75 / 52.97 / 107.06 | 44.33 / 46.78 / 127.96 | 50.57 / 52.85 / 53.90 |

注意：`ashot` 会同步等待 GPU。日志中的 88–94 ms 尖峰与截图一一对应，不能计入正常性能。当前原生 1080p 稳态 GPU 约 `50.5 ms`，CPU/NVN 提交约 `44 ms`。

5 个稳定帧的 GPU 热区（仅用于定位）：

| Encoder 类型 | 每帧平均 |
| --- | ---: |
| Blit/Copy | 13.50 ms |
| Render | 30.02 ms |
| Compute | 6.99 ms |

其中单个 Copy/Compute 条目可能包含多个 dispatch、copy 和调度间隙，不能当成单 shader 成本。

---

## 4. 已定位与部分修复：黄框闪烁

### 4.1 根因拆分与默认修复

黄框 8 帧闪烁经本轮逐阶段与着色器常数隔离，拆分为两项独立成因：

1. **宿主 `OP_CLEAR_DS` 漏清 `2DArray` 深度缓冲次层（已默认修复，`CP77_FIX_ARRAY_CLEARDS=0` 可退回）**：
   - `OP_CLEAR_DS` 原实现仅将第 0 层挂入 render pass 清零（`R.clear_d = 1`），对 3 层级的联阴影 `2DArray` 深度目标（`1500×1500 Depth16Unorm`，`d.target == 4, d.depth == 3`），后续通道以 `MTLLoadActionLoad` 复用未清零的 slice `1/2`，造成 `garage-entrance`、`floor-by-post` 剧烈闪烁与整体变暗。
   - 在 `nvn_mtl.m` 的 `OP_CLEAR_DS` 对 `l0+1 .. l0+nl-1` 补齐清空后，`flicker-488-none-20261218-011550`（23 帧对，默认开启该修复）：
     - `hud-tutorial`: avg ΔY `0.062`, max mean `0.076`, ΔY≥24 `0.00%`
     - `hud-objective`: avg ΔY `0.251`, max mean `0.386`, ΔY≥24 `0.00%`
     - `floor-by-post`: avg ΔY `0.453`, max mean `0.769`, ΔY≥24 `0.00%`（此前 `2.123 / 3.46%`）
     - `garage-entrance`: avg ΔY `1.132`, max mean `2.143`, ΔY≥24 `0.00%`（此前 `5.583 / 13.88%`）
     - `skylight`: avg ΔY `3.537`, max mean `8.708`, ΔY≥24 `12.15%`（此前 `6.649 / 24.53%`）
2. **残余 `skylight` 8 帧阴影脉冲（游戏侧着色器自身行为，不改默认数学）**：
   - `flicker-488-nocontact-20261218-004635` 仍保留 `skylight` `3.986 / 10.814 / 15.33%`。
   - 对照实验 `flicker-488-constc4-20261218-005016` 将着色器 `48821d77` 的 `fp_c4._m0[51].z` + `fp_c3._m0[30].y` 锁零后，`skylight` 降至 avg ΔY `1.977`、max mean `3.533`、ΔY≥24 `0.19%`，同时保留级联阴影（`floor-by-post 0.447 / 0.00%`，`garage-entrance 1.183 / 0.00%`）。
   - 结论：残余波动来自 CP77 自身 `48821d77` 的模 16 时间阴影旋转计数器在天窗椽条边缘产生的正常时间采样抖动；遵守第 1 节“不篡改原始 shader 数学”约束，未合入默认构建，临时 `CP77_488_*`/`CP77_2E7_*` 诊断代码已清理还原。

---

## 5. 性能优化：本轮实测与当前结论

### 5.1 纯性能 A/B 基础设施

已在 `$WORK/tools/cp77-pure-ab/` 落盘并运行 `run_ab.sh`、`run_one.sh`、`summarize.py`：固定 profile 拷贝、禁截图/trace、`ctrl-1 -> exp-1 -> ctrl-2 -> exp-2` 交替运行 75s 车库稳态测试并采集 RSS/footprint。

### 5.2 零代码 A/B：`TOTK_TEX_EVICT_IDLE=0`（不采用，维持默认）

证据批次：`$WORK/logs/cp77-perf/evict_idle0-20261218-005405/summary.txt`（全 4 组 `rc=0`，均于 `garage_start_frame=5400` 进入车库）：

| 组别 | Frame p50 / p95 / max (ms) | NVN p50 / p95 / max (ms) | GPU p50 / p95 / max (ms) | Long total / garage | RSS median (MiB) | Footprint 末窗 (MiB) |
| --- | --- | --- | --- | --- | --- | --- |
| `01-ctrl` (`F5400..F6900`) | 51.31 / 52.92 / 89.74 | 45.33 / 47.00 / 66.13 | 51.15 / 52.61 / 55.88 | 116 / 1 (89.7) | 3299.5 | 11734 |
| `02-exp` (`F5400..F6900`) | 50.87 / 52.51 / 74.70 | 44.93 / 46.41 / 54.48 | 50.87 / 52.05 / 55.69 | 105 / 1 (74.7) | 3113.0 | 11702 |
| `03-ctrl` (`F5400..F7200`) | 48.91 / 50.38 / 71.99 | 43.08 / 44.55 / 53.30 | 48.69 / 50.05 / 52.54 | 107 / 1 (72.0) | 3493.2 | 11718 |
| `04-exp` (`F5400..F7200`) | 48.86 / 50.23 / 72.83 | 42.86 / 44.41 / 52.79 | 48.72 / 50.01 / 52.86 | 104 / 1 (72.8) | 3442.7 | 11714 |

结论：在 `DM_MEM_CAP_GB=40`（约 11.7 GiB footprint）下，车库稳态本就只有 `0` 次淘汰与 `0 MB` 重传恢复；`TOTK_TEX_EVICT_IDLE=0` 差值（~0.05–0.4 ms）处于运行波动内，无净收益，维持默认配置。

### 5.3 `NVN_RB_SBUFQ` + `NVN_RB_DRV2` pool demand proof（保留为 `CP77_POOL_DEMAND_SBUFQ=1` 实验开关，默认关闭）

- `nvn_pool_sources.m` 与 `tests/pool_sources.m` 已打通 `NVN_RB_SBUFQ` 与 `NVN_RB_DRV2`（`379` 个语料着色器可证明，`probe-pool-sources` 1040 项检查全过）。
- `OOT_POOL_MEMO_CHECK=1` 验证一致：v1（`flicker-488-sbufq_ok-20261218-012955`）`same=328950 different=0; table coverage memo hits=329179 wrong=0`；v2（`sbufq-v2-check-20261218-020611`）`same=69 different=0; table coverage memo hits=79 wrong=0`。
- 初版交替 A/B（`$WORK/logs/cp77-perf/sbufq_demand-20261218-013154/summary.txt`）：
  - `01-ctrl` (`F5400..F6900`): Frame `50.24 / 52.22 / 81.45`, NVN `44.12 / 46.17 / 59.80`, GPU `49.96 / 51.80 / 55.70`, `proved=0`.
  - `02-exp` (`F8100..F9600`): Frame `59.81 / 62.76 / 129.93`, NVN `54.20 / 56.62 / 118.63`, GPU `47.79 / 49.29 / 51.74`, `proved=1785129 waits=38350`, Metal resident `11237 MiB`.
  - `03-ctrl` (`F5400..F6900`): Frame `49.59 / 51.41 / 68.23`, NVN `43.78 / 45.31 / 53.30`, GPU `49.44 / 51.11 / 52.26`, `proved=0`.
  - `04-exp` (`F8100..F9600`): Frame `58.46 / 61.14 / 102.87`, NVN `53.31 / 55.67 / 88.67`, GPU `47.66 / 49.66 / 52.04`, `proved=1665705 waits=37970`, Metal resident `11215 MiB`.
  - 退化根因：`g_pool_inputs[64]` 与 `POOL_CAP_BUFS=8` 在大量小 `sbuf_push` 表下严重颠簸（`capture-new=452813`, `evict=157759`, `arena=295046`, `words-differ=7784807`），且等待 GPU 写入触发 `38350` 次 CPU-GPU 阻塞等待（约 +9.8 ms NVN）。
- v2 优化探测（`sbufq-v2-probe-20261218-020127`：4 路组相联 `g_pool_inputs[512]`、独立 `256×4KB` 小表共享缓冲 `g_pool_sc_buf`、`pool_memo_lookup` 链外缓存 `in[t]`、`NVN_RB_SBUFQ` 遇 GPU 在写源直接回退不等待）：
  - 成功把 `waits` 降到 `0`、`arena` 降到 `0`、`NVN p50` 拉回 `45.80 ms`（`Frame p50/p95/max = 51.98 / 54.58 / 69.08 ms`, `GPU p50 = 51.89 ms`, `RSS median = 2853.8 MiB`）。
  - 但由于 CP77 车库稳态大部分 `NVN_RB_SBUFQ` 缓冲带有 GPU 挂起写入（`pool_range_write_fence != 0`），不阻塞即回退（`proved=65895`, `fallback=8181674`），未形成稳态净收益，故默认保持关闭。

### 5.4 GPU 逐 pass / 逐派发拆解与 `DM_NVN_DISPATCH_BARRIER=game` 验证

- 逐派发诊断（`$WORK/logs/cp77-perf/gpu-breakdown-20261218-014609/`，`TOTK_PASS_GPU=6000:5:1`）：
  - F6000..F6004 每帧 pass 均值 `46.150 ms/f`（F6000 合计 `47.033 ms`：`R 27.736 ms`, `B 11.836 ms`, `C 7.461 ms`）。
  - 主要热区：`e9bdbb48`（R `1920×1080`, 377.6 draws, `8.845 ms/f`）、`enc=81`/`28ded6bc`（`7.920 ms/f`，内含 `2e7ab0ed` `4.836 ms/f` `14384×2×1` ind + `28ded6bc` `1.690 ms/f` + `13de0bda` `0.969 ms/f`）、`229b2b09`（R `960×1080`, `3.980 ms/f`）、`b1f949f3`（R `1920×1080`, `3.348 ms/f`）、`3f7b0417`/`e4f47128`（C `3.214 ms/f`，`e4f47128` `2.021 ms/f`）、`0cf4d97c`（B `enc=7` `2.381 ms/f`，派发本身仅 `0.057 ms`，余约 `2.32 ms` 为同编码器内 blit 工作）、`3587e583`（R `1920×1080`, `2.351 ms/f`）、`e8b556c0`（`1.790 ms/f`）、`fb57e139`（`1.202 ms/f`）。
- `DM_NVN_DISPATCH_BARRIER=game` 单次排查（`$WORK/logs/cp77-perf/dbar-game-20261218-015612/`）：
  - 日志证实 CP77 所有 compute 派发均含无范围绑定（`40700 in the full order (a binding with no range), 0 with no barrier`），跳过 `0` 个屏障；稳态 `Frame p50 51.20 ms` / `GPU p50 51.21 ms`，故保持默认 `full`。

### 5.5 已否决，不要重试

- 全局 safe math：无闪烁收益，慢约 3.6 ms。
- 默认专用 MetalFX 队列：触发 MPS/ANE 断言。
- 锁定 MetalFX scale、关闭 jitter：无收益或更慢。
- 全局删除 dispatch barrier：破坏同步语义。
- 双线性 bypass：黄色闪烁显著恶化。
- 用降分辨率、减 mip、近似 shader 数学换取帧率：违反画质要求。

### 5.6 2026-12-20 P0–P2 收口与基线（`step6-verify-20261220-183712`，`ManualSave-6`）

- 离线语料 `cp77.bin`（`6,737` 去重着色器）、种子（`6,731` 默认 + `738` 变体，跳过 `6` 个不支持的 `0x370`/`0x80d`）与 `build/shader-libs`（`6,727` `.metallib`，`cp77-fm2-fold1-strip1`）以及 `build/pipelines`（`803` 渲染 + `340` 计算，0 失败）全部建成并通过 `verify_shader_resources`。
- A/B 实测（`step3-v2-20261220-181306`）确认 `CP77_POOL_DEMAND_SBUFQ=1` 虽省 `369 MB` 驻留，但 `slot->partial` 与 >4 KB 全拷导致 Frame `+10.66 ms` / `waits=6,781`，继续保持默认关闭（`opt-in`）。
- 修复 `totk_vpool.c` `alias_note` 区间合并与动态扩容（避免 1,024 上限溢出）、`totk_mfx.m` `"DLSS"`/`"交换链"` 日志标签、`hle_nvn.c` 按物理内存自适应上限（`16 GiB -> 13 GB`）；清理 `nvn_mtl.m` 的 `img_pool_gpu`/`tex_make` `mem=0`、`阶段 5 cb0` 哑缓冲回退、`NVN_LOGIC_OP_XOR`（`6`）tile read 模拟。
- `step6-verify-20261220-183712`（5 窗口 300 帧）：整帧 p50/p95 `45.91 / 49.41 ms`（末窗 `44.80 / 48.77 ms`），NVN `40.69 / 44.57 ms`，GPU `45.68 / 49.27 ms`，`waits=0`，Metal 驻留 `11.5–11.6 GB`，预编译加载 `0` 现编，`[logic-op] fragment shader 6d037d44... emulated logic op 6:0u4, via tile read`，`RED_ONCE(37)`/`RED_ONCE(70)`/`阶段 5 cb0`/`src=0` 报错均已清零（`ManualSave-6` 仍偶见 1 次 `阶段 1 cb1` 未绑定，已安全挂接 `dummy_buf_gpu()`）。
- 注：`$WORK/cp77/user-data` 现含较新的 `ManualSave-6`，`tools/cp77-pure-ab/run_one.sh` 默认等待 `AutoSave-0/sav.dat`，跑 `ManualSave-6` 需指定对应存档标记。

---

## 6. 环境与常用命令

### 6.1 路径

```text
仓库       $REPO (MacNativeGames)
工作区     $WORK (cp77_work)
重写游戏   $WORK/cp77/rewritten/cp77
原资源     $WORK/cp77/extracted/cp77/romfs
构建产物   $WORK/build/cp77-native
日志       $WORK/logs/
```

### 6.2 构建

```sh
make -C games/cp77 WORK="$WORK" -j8
```

### 6.3 探针

```sh
cd "$WORK/cp77"
../build/cp77-native rewritten/cp77 probe-save
```

### 6.4 手动启动

```sh
cd "$WORK/cp77"
TOTK_GPU_ALLOW_SUBMIT=1 TOTK_ASSUME_FOCUS=1 \
  ../build/cp77-native rewritten/cp77 boot
```

---

## 7. 证据目录索引

| 用途 | 路径 |
| --- | --- |
| 最新 DLSS trace 运行 | `$WORK/logs/cp77-visual.8fhwzV/dlss-trace-20261217-2226/` |
| 最新 trace 对齐摘要 | `$WORK/logs/cp77-visual.8fhwzV/handoff-20261217/dlss-trace-alignment.json` |
| HUD 干净对照 | `$WORK/logs/cp77-visual.8fhwzV/hud-migration-clean-20261217-221747/` |
| 原生 1080p 性能基线 | `$WORK/logs/cp77-visual.8fhwzV/default-queue-retest-20261217-123927/run.log` |
| 性能审计与 A/B 方案 | `$WORK/logs/cp77-visual.8fhwzV/handoff-20261217/perf-candidates.md` |
| 黄色区域图像分析 | `$WORK/logs/cp77-visual.8fhwzV/handoff-20261217/flicker-image-analysis.md` |
| 黄色区域统计 JSON | `$WORK/logs/cp77-visual.8fhwzV/handoff-20261217/flicker-results.json` |
| 5 帧 GPU pass 采样 | `$WORK/logs/cp77-perf/garage-passgpu-stable-noq-1797509638/passgpu.tsv` |
| 默认队列稳定性验证 | `$WORK/logs/cp77-perf/garage-default-queue-validation-1797510057/` |
| `OP_CLEAR_DS` 默认修复静帧校验 | `$WORK/logs/cp77-visual.8fhwzV/flicker-488-none-20261218-011550/` |
| `constc4` 阴影计数对照 | `$WORK/logs/cp77-visual.8fhwzV/flicker-488-constc4-20261218-005016/` |
| `TOTK_TEX_EVICT_IDLE=0` A/B | `$WORK/logs/cp77-perf/evict_idle0-20261218-005405/summary.txt` |
| `SBUFQ` 初版交替 A/B | `$WORK/logs/cp77-perf/sbufq_demand-20261218-013154/summary.txt` |
| `SBUFQ` v1 一致性检查 | `$WORK/logs/cp77-visual.8fhwzV/flicker-488-sbufq_ok-20261218-012955/` |
| `SBUFQ` v2 纯 1080p 探测 | `$WORK/logs/cp77-perf/sbufq-v2-probe-20261218-020127/` |
| `SBUFQ` v2 最终一致性校验 | `$WORK/logs/cp77-visual.8fhwzV/sbufq-v2-check-20261218-020611/` |
| GPU 逐 pass/派发拆解 | `$WORK/logs/cp77-perf/gpu-breakdown-20261218-014609/` |
| `DM_NVN_DISPATCH_BARRIER=game` 探测 | `$WORK/logs/cp77-perf/dbar-game-20261218-015612/` |

---

## 8. 下一会话的重点推进方向

1. GPU 主瓶颈攻坚：聚焦 `e9bdbb48` (`8.845 ms/f`)、`2e7ab0ed` (`4.836 ms/f`)、`229b2b09` (`3.980 ms/f`)、`b1f949f3` (`3.348 ms/f`)、`e4f47128` (`2.021 ms/f`) 与 `0cf4d97c` `enc=7` 内部 `~2.32 ms` blit 等热区（保留原生 1080p 与完整画质）。
2. `SBUFQ` 按需证明若要转正：仅在异步写追踪允许区分动态/静态子区时再重测，当前保持 opt-in (`CP77_POOL_DEMAND_SBUFQ=0`)。
3. 按 `PORT_PLAN.md` 阶段 3–6 推进离线全量着色器覆盖、上游清理、`settings` 与 `.app` 打包。
