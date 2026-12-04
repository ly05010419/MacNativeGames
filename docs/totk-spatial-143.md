# Optional positioned audio for TOTK 1.4.3 (macOS)

This experimental path passes decoded mono PCM and listener-relative positions to `AVAudioEnvironmentNode`. Only the macOS 1.4.3 target compiles it. It is off by default; the Launcher game settings and the in-game display settings share `spatial-audio.txt` beside `controls.txt`. Restart the game after changing it. `TOTK_SPATIAL_OUTPUT=0/1` overrides the saved choice for a launch. A rebuild preserves the user setting; it does not create a separate enabled/disabled executable or embed that user preference into an exported App.

When disabled, no source hooks or diagnostic recording are enabled, including when `TOTK_SPATIAL_TRACE` is supplied. The scalar game mix and original Core Audio output selection remain in use. An eight-channel device still receives six channels with `AudioUnit_5_1`. The old Apple Matrix Mixer replacement is not included.

## Associations and coordinate evidence

All five ExeFS hashes matched `games/totk/assets/expected-v1.4.3.json`. Four original instruction words are verified before installation:

| Role | Module offset | Original instruction |
| --- | --- | --- |
| Executor XYZ diagnostic | main + 0x9640a4 | 0xb40000a8 |
| Voice acquisition | sdk + 0x220870 | 0x92b00008 |
| Gain diagnostic | main + 0x14c294 | 0x94a9b3c7 |
| AAL player / renderer slot association | main + 0x3850ec | 0xb4000768 |

Normal enabled playback installs acquisition and player hooks only. The other two are diagnostic hooks, installed only with a trace destination and the master switch enabled.

At acquisition, `VoiceInfo` is in x19. Its id/node at +0x10/+0x14 are independently confirmed by sdk+0x2253e4 copying them into AudrenVoiceIn[0:8], and GetVoiceNodeId at sdk+0x2213b0 reading +0x14. The caller return main+0xabcbe0 identifies the game slot, preserved in saved x19 at frame+0x58. Its handle at +0x124 binds the slot to the submitted id/node pair.

The player hook reads the sound's emitter matrix through +0x168 and publishes its translation (matrix indices 3, 7 and 11) against that handle. Matching node/handle generations and a 250 ms position-age limit prevent stale slot reuse from supplying a position.

The listener is read through `main+0x395ebb8 -> *root -> manager+0x2c8 -> listener+0x78 -> 3x4 pose`. main+0x55c6c0 independently follows the chain and reads translations at +0x0c/+0x1c/+0x2c. The code subtracts listener translation from emitter translation, then multiplies by the transpose of the listener rotation. The resulting listener-local XYZ is passed to Apple with the listener at the origin.

In one local loaded-save run:

- 95 distinct submitted voice/node pairs were captured. All 65 positioned render events joined to acquired slots, emitter handles and submitted voices.
- 1,084 sampled listener poses had a maximum squared-axis-norm error of 4.72e-7 and maximum cross-dot error of 1.05e-7.
- Controlled yaw right/left changed the listener axis by 66.7/62.6 degrees; look up/down by 34.8/26.7 degrees. Forward movement changed listener translation by 6.16 game units.
- Recomputed local coordinates using sampled poses had median error 3.41e-6 units and maximum error 2.05 units during movement. These comparison poses can be 50 ms older than rendering; this is not a simultaneous-sample exactness claim.
- The current 5.1.2 device received nonzero output on both height channels, with zero reported Apple render failures in that run.

This is scene-level evidence, not exhaustive emitter validation. Follow-up [performance measurements](totk-spatial-performance.md) count all recognized trap hits and sample handler CPU with coordinate/PCM tracing disabled. Trace-record counts alone would undercount traps rejected by the channel/filter checks.

## Reproducible checks

`python3 -m unittest tests.test_spatial_switch tests.test_audio_routing tests.test_builder_start_options tests.test_builder_start_drift` runs the switch, PCM baseline, routing and Launcher-setting checks. The disabled spatial-capable mixer matches 224 channel samples (896 bytes) from official main 6feba54e across four stereo splitter/submix graphs and one 5.1 graph. The golden SHA-256 is recorded in the test. This does not claim exhaustive sample equivalence for every possible renderer state.

`make check-c` passes. The production `tests/audio_effects/mixer_probe.c` also compiles and links without `loader.c`; its .NET-reference comparisons were not rerun. The matching local 1.4.3 runtime was built and passed 49,475 `probe-audio` checks, and its packaged App passed signature and version checks. Both 1.0.0 and 1.4.3 runtimes were compiled to check that only 1.4.3 contains the Apple spatial implementation.

Seven exact layout tags are accepted: stereo, 5.1, 7.1, 5.1.2, 5.1.4, 7.1.2 and 7.1.4. Offline layout renders produced finite nonzero samples, but there is not yet an automated 7.1.4 channel-order assertion. Only 5.1.2 hardware was exercised.

## Known limitations and remaining work

- On a renderOffline failure, the result frame remains cleared and replaces every physical output channel in pull: the entire 5 ms block is silent, including the game bed. Same-block original-mix fallback and a failure-injection test are still needed.
- The VR tap and diagnostic capture currently consume the bed before the object result. Object-inclusive capture/taps are not fixed. The temporary workaround is to turn spatial audio off and restart before recording or VR streaming.
- Object voices bypass original game submix effects, so reverb and balance can differ.
- Source-coordinate and 7.1.4 channel-order checks need automated coverage beyond the current local evidence.
- Wider scene/stress performance validation remains beyond the initial [local measurements](totk-spatial-performance.md).
- #2315 and this PR overlap in audio_mixer.c, audio_renderer.c and audio_routing/probe.c. Merge order is the maintainer's decision; whichever lands second needs a rebase. Opting in currently selects external-speaker rendering even for stereo, so headphone/AirPods handling or a multichannel-only restriction remains needed.
- iOS excludes `spatial_output.m`; no iOS App build or physical iOS test was performed in this revision.

This work should remain a draft until those blockers are addressed.
