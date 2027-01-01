# Streamed audio: diagnosis, fix and validation

## Missing dialogue and intermittent background music

The observed failure affected long audio streams: subtitles appeared without
speech, and background music could play a short fragment and then fall silent.
Short effects could still work. These symptoms alone are not sufficient to
identify the cause; device routing and other runtime faults can also cause
audio problems.

In the reproduced case, the game constructed requests such as:

```text
content://Sound/Resource/Stream/Dm_OP_0001.bwav
```

The old RomFS parser removed exactly one separator after the mount name. Its
relative-path validator then rejected the remaining leading slash, returning
file-not-found even though the resource was present. Prefetched audio could
play while the remaining stream buffers contained zeros.

Paths are now read as the console's own file library reads them, in every game and
for save data as well (`shared/runtime/fs_path.h`): repeated separators count once,
`\` is `/`, `.` is dropped and `..` climbs a folder, never above the mount. Mount
names still have to match. Resource bytes, shader code and save formats are
unchanged.

## Rebuild and verify

1. Rebuild with the normal `build_app.py` command and your own original inputs.
   The same work directory can be reused. A rebuild to the same app path replaces
   the runtime; the profile and shader cache are stored outside the app.
2. Run the game-data-free parser regression:

   ```sh
   python3 -m unittest discover -s tests -p test_romfs_paths.py -v
   ```

3. With Python 3.14 and the build requirements installed, run the existing
   container/update tests together with the parser regression:

   ```sh
   python3.14 -m unittest discover -s tests -v
   ```

4. For local integration testing, the rebuilt runtime supports `probe-fs` and
   `probe-audio`. Run from its resource directory, for example:

   ```sh
   cd "/path/to/Tears of the Kingdom.app/Contents/Resources/totk"
   ./build/totk-native rewritten/v0 probe-fs
   ./build/totk-native rewritten/v0 probe-audio
   ```

   `probe-fs` checks that normal, double-slash and triple-slash paths read the
   same opening-audio bytes and still reject traversal. `probe-audio` checks
   constructed mixer/decoder state without opening an audio device; it does not
   prove that in-game streaming or the selected speaker/headphones are audible.
   The added resource integration checks have been exercised locally on 1.0.0.

5. Play the opening scene and confirm both dialogue and background music through
   the intended output device. This listening check confirmed the 1.0.0 fix on
   an Apple M5 Mac running macOS 26.5.2.

## If sound is still missing

- Check the current macOS output device and volume. Test a known system sound;
  if that also fails, inspect the device connection first.
- Turn on the log (`defaults write org.macnativegames.totk TOTK_DEBUG_LOG -bool YES`,
  then start the game again) and check `~/Library/Logs/MacNativeGames/totk.log` for CoreAudio setup failures,
  decode errors and output-level reports. A nonzero mixed level does not by
  itself prove the selected physical output is audible.
- For local file-open diagnostics, quit the game normally and launch with:

  ```sh
  open --env TOTK_FS_LOG=1 "/path/to/Tears of the Kingdom.app"
  ```

  A logged request is not proof of a successful open. Compare it with the
  parser regression and the rebuilt runtime's `probe-fs` results.
- First-use shader compilation can interrupt playback under load. That is a
  separate issue from repeated root separators and is not fixed by this patch.

Do not upload game packages, extracted resources, keys, saves, generated runtime
tables or complete logs when sharing a report. Describe the game version, the
scene, the output device, and relevant redacted error messages instead.

## Audio effects and output buffering (2026-10-18)

The renderer runs every known effect type (1-9): besides the auxiliary send/return, 3D reverb and limiter it already had,
delay, plain reverb (its early reflections chosen by the early mode), compressor, effect-level biquads, buffer mix and
capture. It also fixes the revision decoding, the six-channel mapping, compressor statistics, PCM24 input, the circular
sink and a fast Stop -> Start queue, and keeps the mixing scratch state per renderer instance. Output starts once 20 ms of
audio is queued, also after an underrun; `TOTK_AUDIO_PREFILL_MS=<0..500>` changes that, rounded up to 5 ms render blocks
(0 / 20 / 40 ms ran without underruns in the tests behind the 20 ms default). This work came from the original port and
was merged with this repository's REV15 float biquads for 1.4.3.

After the output device stalls (a Bluetooth headset reconnecting, a CoreAudio hiccup) the mixer keeps at most the prefill
plus 30 ms queued and drops older audio, so the delay does not stay (#64); the `output level` line counts these as
`backlog trims N (M frames)`.

Checks, without game data:

- `./build/totk-native-v143 rewritten/v143 probe-audio`: 46,587 production-mixer checks, REV15 voices and splitters
  included; with `TOTK_AUDIO_STOP_RELEASE=0` or `TOTK_AUDIO_REV15_NEGATIVE=1` it must fail.
- `make test-audio-effects RYUJINX_AUDIO_REF=<folder with Ryujinx.Audio.dll> DOTNET=<dotnet>`: 24 groups, 1,872,000
  samples against an unmodified Ryujinx.Audio (largest difference 4.47e-08), then 1,885,461 checks of the production
  effect graph, routing, capture / circular buffers and output prefill / recovery / stop.

## Audio lost through splitter submix chains (2026-10-22)

The submix ordering previously followed only `dest_mix_id`, even when the mixer
actually routed through `dest_splitter_id`. A receiving submix could therefore
be processed before its source. Samples arriving later were never propagated
to the final mix and were cleared on the next frame.

Ordering now follows every used splitter destination with an active receiving
mix. Depths are memoized per frame, with a recursion guard for malformed cycles.
The game-data-free regression exercises direct routing, one splitter, two
splitters, and a branching path that rejoins a downstream submix:

```sh
python3 -m unittest discover -s tests -p test_audio_routing.py -v
```

It compares production-mixer stereo output against independently calculated
PCM values under UBSan. The two-splitter and branching cases output zeros before
the fix; all four cases pass afterwards. This verifies routing, while an actual
in-game listening check is still needed to establish the cause of a particular
missing-sound report.

## Spatial audio and 5.1 (Mac, Tears of the Kingdom, 2026-11-19)

With spatial audio on (`auto`; off by default, enabled in the settings panel or via `TOTK_SPATIAL_AUDIO=auto`) the game is told it has 6 channels
when its renderer opens, so it renders its 5.1 mix, and the output picks a route for the Mac's default output device,
again whenever that device changes (`games/totk/runtime/audio_route.h` decides, `audio_mixer.c` applies):

| default output device | route | what plays |
|---|---|---|
| 6+ channels with a centre and an LFE channel in its layout (a Studio Display: 8 channels) | `surround` | the 5.1 float mix straight to the device |
| headphones: Bluetooth (AirPods), or a built-in device whose data source is headphones (`hdpn`; not tried yet) | `system-spatial` | the 5.1 float mix with its channel layout through `AVSampleBufferAudioRenderer` (`audio_spatial.m`), so the Sound menu offers Spatial Audio (Off / Fixed / Head Tracked) |
| the built-in speakers (built-in, at most 2 channels, data source `ispk` or none) | `speaker-spatial` | `AUSpatialMixer` rendering the 5.1 mix for the built-in speakers |
| anything else (USB DAC, AirPlay, HDMI stereo), or a route that fails to open | `stereo` | the 5.1 mix folded to stereo with the game's own downmix coefficients (LFE dropped, as the stereo mix always did) |

The mixer is then paced by the device (the render thread waits until the device has taken a frame) instead of a
5 ms wall-clock timer, so the queue stays at the prefill plus one device period; after three timeouts (a Bluetooth
reconnect) it falls back to the wall clock until the device pulls again. One `[audio] route ...` log line per
decision (`TOTK_DEBUG_LOG=1`) names the device, the route, the channel counts and the device period.

Switches:

- The settings panel's **Spatial audio (from the next launch)** row on the Display page: Off (default) / Auto, saved in
  `audio-spatial.txt` only when changed. `TOTK_SPATIAL_AUDIO=auto|0` decides over it. Off (or `0`) is the output as it
  was: the game is told the device's channel count, stereo for a stereo device, wall-clock pacing.
  Breath of the Wild, the Switch 2 titles and iOS keep it off.
- `TOTK_SPATIAL_LEAD_MS` (60..500, default auto: `max(150, ceil(device_latency_ms) + 70)` clamped to 150..500, e.g.
  150 ms for wired headphones and ~230 ms for AirPods): how far the headphone route runs ahead of its clock. Lower is
  less latency; too low stutters or drops audio on high-latency Bluetooth headsets.
- `TOTK_SPATIAL_GAIN_DB` (-12..12, default 0): gain on the headphone and speaker routes.
- `TOTK_AUDIO_PACING=clock`: wall-clock mixing with spatial audio on, for an A/B.
- `TOTK_AUDIO_CHANNELS=2`: tell the game 2 channels even with spatial audio on.

What the game renders: a capture with `TOTK_AUDIO_CHANNELS=6 TOTK_AUDIO_CAPTURE=<new file>
TOTK_AUDIO_CAPTURE_DELAY_S=60` writes 30 s of the mix (raw float32, interleaved, FL FR C LFE RL RR) from the first
sound plus the delay. On Tears of the Kingdom 1.4.3, in the world, 30 s: **FL / FR and RL / RR carry sound (a quad
mix); C and LFE stay silent.** The rears were 12.8 dB (RL) and 18.1 dB (RR) below the fronts on average, varying over
time. So the surround information is real; dialogue and bass sit in the fronts. Per-channel RMS of such a file is
enough to see this (any tool that reads raw float32 with 6 channels).

Checks without game data: `tests/test_audio_route.c` (also in `make check-c`: the route table for the measured devices,
the setting's precedence, the fold, a pacing simulation with stalls) and `tests/test_audio_routing.py` (the probe's
spatial output case: the fold through the ring, the 5.1 copy, pacing with a real semaphore).

## 中文说明

### 空间音频与 5.1（Mac，王国之泪，2026-11-19）

空间音频打开时（`auto`；默认关闭，可在设置面板或通过 `TOTK_SPATIAL_AUDIO=auto` 开启），渲染器打开时告诉游戏有 6 个声道，游戏就输出它的 5.1 混音；输出端按 Mac
的默认输出设备选路线，设备一变就重新选：有中置和低音声道的 6 声道以上设备（Studio Display）直接送 5.1；耳机（AirPods 等蓝牙耳机、
内置耳机孔）经 `AVSampleBufferAudioRenderer` 送带声道布局的 5.1，于是“声音”菜单里可以选空间音频（关 / 固定 / 头部追踪）；内置扬声器
用 `AUSpatialMixer`；其他设备（USB 解码器、AirPlay）用游戏自己的缩混系数折成立体声。混音改为跟着设备的时钟走，设备卡住时退回
原来的计时器。设置面板“画面”页的“空间音频（下次启动生效）”可选关（默认）/ 自动，只在改动时写入 `audio-spatial.txt`；`TOTK_SPATIAL_AUDIO=auto|0`
优先。关就是原来的输出。旷野之息、Switch 2 游戏和 iOS 保持关。调节：`TOTK_SPATIAL_LEAD_MS`（60..500，默认按输出设备延迟自动计算，下限 150 ms、AirPods 约 230 ms）、`TOTK_SPATIAL_GAIN_DB`（默认 0）、
`TOTK_AUDIO_PACING=clock`。用 `TOTK_AUDIO_CHANNELS=6 TOTK_AUDIO_CAPTURE=<新文件>` 录 30 秒混音（1.4.3，野外）：前左右和后左右都有声音
（四声道），中置和低音声道无声，后置平均比前置低 12.8 / 18.1 dB。

### 多级混音分流导致音效丢失（2026-10-22）

`audio_mixer.c` 原先只根据 `dest_mix_id` 排序子混音，忽略了分流器指向的
接收通道。接收通道如果提前输出，后续送入它的声音就无法到达最终输出。
现在排序会遍历所有启用的分流目标，确保源通道先于每个接收通道处理；
每帧缓存依赖深度，循环依赖也有边界保护。

无需游戏资源的回归测试包含直接路由、单级分流、两级分流和分支汇合，
将生产混音器的左右声道与独立计算的 PCM 期望值比较，并启用 UBSan。
修复前，两级分流及分支汇合两组输出为零；修复后四组均通过。
运行下方英文部分中的测试命令即可复现。这确认了路由修复；具体场景中的
缺音症状仍需在游戏内试听，不能仅凭测试通过判定已经解决。

### 流式资源路径

这次确认的问题是：游戏将音频资源拼成了 `content://Sound/...`，旧版
RomFS 解析器只去掉一个根目录斜杠，随后又将剩余斜杠判为非法路径，导致
已有的配乐和对白资源打开失败。短音效或预读片段可能仍能播放，因此表现为
“有音效、对白缺失、背景音乐断续”。

修复仅规范化挂载根目录后的重复斜杠，并保留挂载名称、路径穿越、反斜杠和
非法内部路径的校验。使用原始游戏输入重新构建即可，存档和着色器缓存无需
删除。已有游戏资源本身不会因这项修复而被改写。

验证分三层：27 个无需游戏数据的解析器用例；`probe-fs` 对真实开场音频进行
单/双/三斜杠路径读取比对；最后实际播放开场，确认对白和配乐。音频混音自检
单独通过并不代表真实游戏流式播放正常。已实测 1.0.0 开场，不将结果外推为
所有场景或其他游戏均已验证。

如果仍然无声，先确认 macOS 输出设备与系统提示音，再检查日志中的
CoreAudio/解码错误及音频电平。着色器首次编译造成的卡顿属于另一类问题。

### 音效与输出缓冲（2026-10-18）

已知的音效类型 1–9 都能执行：原有的辅助收发、3D 混响、限幅器之外，补上了延迟、普通混响（早期反射按 EarlyMode 选表）、压缩器、
效果级双二阶滤波、BufferMix 和 Capture；修正了 revision 解码、六声道映射、压缩器统计、PCM24、环形输出和快速 Stop → Start 的旧队列，
混音用的临时状态改成每个实例各一份。输出在攒够 20 ms 声音后开始（欠载之后也一样），`TOTK_AUDIO_PREFILL_MS=<0..500>` 可以改，
按 5 ms 的渲染块向上取整（定 20 ms 之前，0 / 20 / 40 ms 的测试局都没有欠载）。这些来自原移植项目，合并时保留了本仓库为 1.4.3 加的
REV15 浮点双二阶滤波。

不用游戏数据的检查：`./build/totk-native-v143 rewritten/v143 probe-audio`（生产混音器 46,587 项，含 REV15；加
`TOTK_AUDIO_STOP_RELEASE=0` 或 `TOTK_AUDIO_REV15_NEGATIVE=1` 时必须失败）；`make test-audio-effects RYUJINX_AUDIO_REF=<Ryujinx.Audio.dll 所在目录> DOTNET=<dotnet>`
（对未修改的 Ryujinx.Audio 共 24 组、1,872,000 个样本，最大误差 4.47e-08；再加效果图、路由、环形缓冲、预填充 / 欠载恢复 / 停止 1,885,461 项）。
