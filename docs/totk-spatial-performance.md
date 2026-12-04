# TOTK 1.4.3 spatial audio: local performance measurements

This supplements the source/coordinate evidence in [totk-spatial-143.md](totk-spatial-143.md). These are scene-level measurements, not a worst-case performance guarantee.

## Recording / VR workaround

Select **Off** in the game's Launcher settings (or launch with `TOTK_SPATIAL_OUTPUT=0`) and restart before recording or VR streaming. Voices then remain in the original mix consumed by the existing taps. This is a workaround, not object-inclusive recording or simultaneous VR + Apple object audio. No physical VR-streaming test was performed here.

## Conditions and method

- Apple M4, 10 CPU cores, 24 GiB RAM, macOS 27.2.1; eight-channel 5.1.2 output.
- 1920×1080, interpolation off, 60 Hz cap. The same profile was copied afresh for each run. Only test child processes were launched/stopped; the installed App was not instrumented.
- Coordinate tracing and PCM capture were unset. Normal playback had two hooks: SDK voice acquisition and AAL player update. The two diagnostic-only sites counted zero calls.
- Initial ABBA order: Off, On, On, Off. Wait 25 seconds after save loading, then measure about 20 seconds stationary and 20 seconds of the same yaw-right/yaw-left/look-up/look-down/walk-forward sequence. A separate On follow-up used hash-distributed sampling to check periodic-sampling bias.
- Every recognized hit was counted, including player updates rejected by the channel/emitter checks. Timing uses `CLOCK_THREAD_CPUTIME_ID` and `mach_absolute_time`. Every acquisition call is timed; player-update timing samples approximately 1/16 of hits. The follow-up hashes the hit number to avoid correlation with the channel loop.
- Thread CPU timing subtracts the mean empty clock-pair calibration. CPU and wall intervals have slightly different boundaries; these are instrumentation estimates, not cycle-exact attribution. The timed function body excludes kernel exception entry/return, the outer signal dispatcher and some counter/timer overhead.
- Whole-process CPU is the `getrusage(RUSAGE_SELF)` user + system delta. **100% means one CPU core**, not the whole ten-core machine. FPS is presented game-frame-count delta / elapsed time. Checkpoint/report overhead is present; Metal compiler XPC CPU is not included.

## Whole-process observations

| Run | Spatial | Phase | Process CPU, % of one core | Average FPS |
| --- | --- | --- | ---: | ---: |
| 0 | Off | Stationary | 130.56 | 53.36 |
| 0 | Off | Motion | 136.34 | 56.11 |
| 1 | On | Stationary | 129.08 | 60.01 |
| 1 | On | Motion | 123.84 | 59.71 |
| 2 | On | Stationary | 128.74 | 59.99 |
| 2 | On | Motion | 127.09 | 59.99 |
| 3 | Off | Stationary | 126.60 | 60.00 |
| 3 | Off | Motion | 126.24 | 60.01 |
| 4, hash-sampled follow-up | On | Stationary | 130.18 | 59.99 |
| 4, hash-sampled follow-up | On | Motion | 128.22 | 59.98 |

Run 0 demonstrates that warm-up did not fully eliminate cold-cache effects. Its lower FPS does not establish that spatial audio improves performance. Warm On/Off runs remain close to 60 FPS, but the CPU variation and small sample count do not establish a precise causal CPU delta for the complete feature. No frame-time-percentile/stutter claim is made. The initial ABBA runs and hash-sampled follow-up were performed in separate sessions.

## Hook frequency and sampled handler CPU

Hash-sampled follow-up, run 4:

| Phase / hook | Calls/s | Timed samples | Corrected mean thread CPU, µs/call | Corrected p95, µs/call |
| --- | ---: | ---: | ---: | ---: |
| Stationary / player update | 899.83 | 1,145 | 1.285 | 3.696 |
| Stationary / acquisition | 0 | 0 | — | — |
| Motion / player update | 895.58 | 1,156 | 1.360 | 3.907 |
| Motion / acquisition | 1.34 | 27 | 3.474 | 4.866 |

Total live rates were 899.83/s stationary and 896.92/s in motion. Weighted handler-body estimates were 1.157 and 1.223 ms thread CPU per elapsed second (about 0.12% of one core). Earlier regularly sampled On runs measured 891.9–899.9 hits/s and 1.116–1.221 ms/s of handler-body CPU, consistent at this scale. Off runs counted zero hooks.

A separate bare BRK/SIGTRAP microbenchmark uses the same `SA_SIGINFO | SA_ONSTACK` flags, advances PC by one instruction and compares 50,000 traps with a NOP-loop baseline. Five batches measured 1.957, 1.850, 1.865, 1.844 and 1.843 µs thread CPU per round trip; median **1.850 µs**. It is not the game's exact exception path.

Combining that bare-trip median with the sampled handler body gives a **rough budget** of 2.82–2.88 ms CPU per elapsed second at the observed rate, approximately **0.28–0.29% of one core**. This extrapolates two measurements; it is not direct attribution of every kernel cycle and is **not the full Apple spatial mixer/output cost**. More emitters, other scenes or hardware can change it.

## Reproduce

The scripts build a separate instrumented executable from an existing matching verified 1.4.3 work tree, copy the supplied profile, write local JSON checkpoints, and terminate only their own child processes. They do not modify the installed App or enable normal coordinate/PCM trace files. Use a fresh private output directory and do not run another game concurrently.

```sh
python3 games/totk/scripts/spatial_perf/build.py --work "/path/to/work/totk" --out "/path/to/perf"
python3 games/totk/scripts/spatial_perf/run.py --work "/path/to/work/totk" --profile "/path/to/profile" --out "/path/to/perf"
python3 games/totk/scripts/spatial_perf/analyze.py "/path/to/perf/raw-results.json" --out "/path/to/perf/summary.json"
xcrun clang -O2 -Wall -Wextra -Werror games/totk/scripts/spatial_perf/bare_trap.c -o /tmp/totk-bare-trap
/tmp/totk-bare-trap
```

The published build script uses hash-distributed sampling. Keep raw checkpoints/profile data local. A report that reaches its sample capacity or has too few timed calls requires another run/capacity; do not treat absent samples as measured zero cost. Rendering-failure fallback and #2315 integration remain separate unresolved issues.
