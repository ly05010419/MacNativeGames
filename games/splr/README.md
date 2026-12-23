# Splatoon Raiders (Mac, early)

A native Mac build of Splatoon Raiders (title screen `ver. 1.1.0`, update `v65536`, title `0400380020056000`) on Apple silicon, from the
player's own Switch 2 `.nup` file or dump folder. The game's ARM64 code runs natively after this repository's offline
rewrite; the Tears of the Kingdom runtime answers Horizon and the Switch 2 SDK 21.4.4 services, and rebuilds the game's
NVN2 graphics on Metal. There is no CPU emulator and no game data in this repository.

Switch 2 game, SDK 21.4.4, NVN2 API 231.39, modules `main`, `subsdk0` (movie) and `sdk`. Nintendo EPD's engine
(sead / agl / gsys), like Donkey Kong Bananza and Pokopia, which share this runtime.

## Current Mac status

The first four islands have been used for testing. On an M3, dynamic 2K
targets 60 FPS at 2560×1440 output with a 1260p to 1440p scene. Native
2K is the default. The island-four measurements below include dips below
60 FPS at native 2K. The simulation targets 60 Hz independently of the
render rate. The experimental MetalFX path is limited to 1080p SDR with
TAA. High-resolution 120 FPS and a complete playthrough remain unverified.

## Build

**MNG Launcher** builds it: drop the `.nup` package (or the dump folder) on its window. By hand, from the player’s own
`.nup` package and an external work folder:

```sh
python3 build_app.py "/path/to/Splatoon Raiders [0400380020056000][v65536].nup" \
    --work "/path/to/splr-work" \
    -o "$HOME/Applications/Splatoon Raiders.app"
```

A dump folder (`base/`, `updates/65536/`) is accepted too. No keys file and no firmware are needed: a `.nup` holds the
decrypted ExeFS and RomFS. A full Xcode installation is optional.

`build_app.py` reads the title from the package table (`tools/nup_title.py`), then:

1. imports `updates/65536/exefs` and `updates/65536/romfs` with `games/totk/scripts/import_dump.py` (13.0 GiB, 46,354
   files; every file checked against the `.nup` table) and checks them against
   [`assets/expected-v65536.json`](assets/expected-v65536.json);
2. rewrites `main`, `sdk` and `subsdk0` for Apple silicon (`third_party/d2r/patch_nso.py`) and checks the rewrite hashes;
3. builds the runtime with `GAME_SPLR` and `GAME_NS2`, translates the shader seed using the game's
   depth mode and recorded bindings, resolves the warm-up lists and builds the Mac pipeline archive.
   With Xcode's Metal toolchain installed, the app also includes compiled startup libraries.
   The runtime translates new bindings on demand and caches them locally.

Saves, the runtime shader cache and the log go to `~/Library/Application Support/MacNativeGames/SplatoonRaiders` and
`~/Library/Logs/MacNativeGames/` (the runtime log file appears once the game starts).

### Shader translator

This port uses its own Mac translator and the Switch 2 patch set used by
Bananza. Patch 0022 keeps the sampled texture type when merging LOD and
size queries. Patch 0023 reduces large angles in turns before converting
to radians. Rebuild the service with the .NET 10 SDK if these patches
change.

```sh
games/totk/tools/totk_xlate/publish_native.sh dotnet games/splr/prebuilt/macos-arm64
```

### Shader seed and pipeline archive

On M3, the 1.1.0 seed served all 3,963 recorded bindings. The number of MSL sources differing from the
existing device cache fell from 1,979 with `zero` to seven with `minus-w`. Five involve vertex input or
fragment output types handled by the pipeline, and two matched when translated with the installed app's
older translator. All 8,415 recorded warm-up rows resolved. Outside this set, ten geometry shaders need
draw-time topology and one mesh shader is unsupported by the translator.

The two deep compute shaders reach nesting level 259. Offline builds use
`-fbracket-depth=1024`. With Command Line Tools alone, the runtime retries only those two
sources when Metal reports its 256-level limit. The retry replaces eight nested tail
conditions in each walk with early exits from a single scope. Each rewrite requires an
exact match to the recorded source digest.
An M3 archive build from source completed all 4,409 render and 301 compute pipelines
without any compilation or write failures.

### Grass disappearing for a frame (2026-12-15)

The v65536 foliage compute shader clears the indirect draw's instance count in
invocation zero and appends visible instances from multiple threadgroups. If a
second group appends before the clear, the draw loses its instances. A barrier
within one threadgroup cannot order these operations.

For this exact shader and a multi-group 1D grid, Metal first dispatches a
one-thread reset, then issues a device memory barrier and dispatches the
original computation with the reset removed. Both use the same argument
buffer. The two derived pipelines have separate archive keys. An unexpected
shader layout or build failure retains the original pair of operations.
Single-group grids and other games are untouched. The diagnostic input
`flag splr_grass 0` restores the old path and `flag splr_grass 1` enables the fix.

At the grass beside the water past the high wall in `tuto_third`, two fixed
1080p views on an Apple M3 reproduced the problem on every switch back to
the old path. Five 60-frame bursts had 73 frames with a large change that
reverted on the following frame. Seven bursts with the fix had none in 418
captured frames (two readbacks missed). The comparison excludes moving
combat views. This checks whole clumps blinking, not all temporal aliasing.
The synthetic Metal test checks the count and adjacent draw arguments for
2, 4, 8, 16, 32 and 64 threadgroups.

### Gameplay clock on macOS (v65536, 2026-12-15)

The game advanced one physics step per rendered frame. Changing only the
engine's time multiplier changed the height of a jump. Keep the original
step duration and accumulate elapsed time at present instead. At the next
GameFramework calc call the task tree runs once or three times. The UI
layout phase (selector -2) only runs on the final tick. Two calls per
render caused intermittent overlapping text even with GPU completion
forced. Paired catch-up keeps the phase error within one 60 Hz tick for
steady rates from 20 through 60 FPS. After a catch-up, short frames can
put the simulation ahead of wall time. Preserve up to two ticks of this
lead so subsequent slow frames consume it before requesting another pair.
The one-or-three cadence can still produce uneven motion.

The cap is 60 real frames per second, including higher frame lock requests.
Below 20 FPS the game can slow down. A pause over 100 ms discards elapsed
time to prevent a burst of catch-up. `TOTK_REALTIME=0` retains one step per
render. The patch checks the two instruction sequences and unused text
padding before installation. It is excluded from iOS and iOS exports.

During loading, extra ticks before the first full ink-map draw can leave
an entire stage without paint. The clock stays at one tick per render
until Metal has seen the full-map fragment shader in two successive frames.
A missing draw resets the count and discards the accumulated time. Cold
starts into island four on an M3 retained ground paint after firing stopped
at 1080p, 1440p and 2160p. Keep this check when changing the clock.

On an M3 at the same ship spawn, holding forward for 1.10 seconds covered
similar distances in 60 / 46 / 24 rendered frames at 1080p / 1440p / 2160p.
A jump crossed the same screen-space marker in about 0.52 / 0.52 / 0.55–0.58
seconds. These are capture estimates, with coarser sampling at 4K. A 4K
ship trace measured 22.1–25.0 ms for the opaque pass alone.

### Native rendering and MetalFX on Mac (2026-12-16)

The optional `TOTK_MFX=interp60` path (`flag mfx_interp 5`, off with
`flag mfx_interp 0`) targets native 1920×1080 SDR with TAA enabled.
The forward pass supplies the GSYS camera and depth. The TAA composition
identifies the RGB10A2 canvas, copied just before the HUD. A new UI pass
is required for each pair. Missing inputs skip interpolation. The option
defaults to off. The first activation can stall while MetalFX initializes.

Only game presents advance the clock. The frame lock caps the game at 60
even on a 120 Hz display. Compare `[splr-step]` elapsed seconds and tick
counts with 300 paint frames per window. Exclude pinned steps, loading,
diagnostic captures and mode changes. Use presented drawable times to
check display cadence separately from MetalFX's generated frame count.

At the same 1080p spawn facing the horizon, three warmed windows per mode
gave 1,036 ticks in 17.273 s with interpolation off and 1,314 in 21.884 s
with it on (59.98 and 60.04 Hz). The real render rates were 52.1 and
41.1 FPS. A 120 Hz display showed about 82 frames per second with MetalFX
including the generated ones. Turning the camera down gave 84–85 FPS.
This did not reach 120 FPS. Three jumps per mode crossed a fixed screen
marker for a median of about 0.45 and 0.48 s respectively, estimated from
readbacks. A half-second turn varied slightly in its final heading.

On an M3 at the fourth island spawn, the following 300-frame samples
used native rendering with interpolation off. Each row shows the new
depth mask, the original, then the new one again, with a separate window
for each switch. All times are milliseconds.

| Render size | Frame p50 | Frame p95 | GPU p50 |
| --- | --- | --- | --- |
| 2560×1440 | 29.17 / 29.52 / 28.98 | 30.43 / 30.85 / 32.49 | 27.12 / 27.53 / 27.07 |
| 3840×2160 | 53.17 / 53.93 / 53.40 | 54.77 / 55.78 / 62.90 | 51.30 / 51.86 / 51.42 |

The mask takes the minimum absolute depth error before dividing once by
the common positive denominator. The FP32 comparison probe checks both
kernels. `flag taa_mask_min 0` selects the original. The modest median
gain did not consistently improve the slowest frames.

Separate GPU traces at 1440p measured 16.7–18.4 ms for the main forward
pass beginning with `9b046520510f6fc3`. On the same Mac a Tears of the
Kingdom 1.4.3 outdoor save at native 1440p with interpolation off took
about 14.8 ms GPU time for the whole frame. Its five-colour G-buffer pass
and later lighting work have different costs. These two scenes illustrate
where to profile. They cannot isolate the cost of a single shader.

### Single-frame white blocks on macOS (2026-12-16)

The first opaque scene pass already contained RGB (1000, 1000, 1000)
before bloom, TAA or frame interpolation. Invalid local light attenuation
can produce a NaN that the shader clamps to 1000. In v65536 the game can
refill the light list while Metal still needs the previous contents.
Multiple simulation updates per rendered frame make this easier to see.

Keep a submission-local copy of the 81,984-byte fragment storage binding
at slot 1. Slot 0 holds GPU-generated cluster indices and stays live.
`probe-gpu-ubo-snapshot` checks the GPU sees the original data after a CPU
rewrite and rejects other slots, stages and sizes for this copy.

To stress the fix, face the companion beside the palm at the fourth island
spawn, with painted ground visible. Use `framestep 50` for three updates per
render and capture 12 bursts of 60 raw frames with `pshotn`. Restore
`framestep 0` for normal play. On an M3 at 1080p the same view gave 0, 4
and 0 white frames in successive 720-frame runs with the light copy on,
off and on. For diagnosis only, launch with `OOT_SBUF_SNAPSHOT=0` to
disable both light and glyph copies. Inspect adjacent frames around any
seven by seven grid of samples eight pixels apart with all RGB channels
at least 251. This check can miss smaller patches.

With the installed build and flash guard off, no matching blocks appeared
in 1,680 captures at 1920×1080 or 1,560 at 2560×1440. Both runs included
a fixed camera and turns while firing. The 1440p run included 480 captures
at normal game speed. The other captures used the three-update stress test.

### One-frame text corruption on the results screen (macOS)

Watch the results panel while the save notification is still visible.
The title, score and button labels can exchange glyphs for one frame.
Capturing only after the notification fades misses the issue.

For v65536, vertex shader `fbac6156b763e218` reads one 64-byte record per
glyph from read-only storage slot 0. Keep those records with their draw
for the submission. The GPU snapshot probe rewrites the source of four
glyphs before the GPU reads them and checks the original bytes survive.

To test, use a save that opens on results and start a `pshotn` burst
during the transition from the title. Compare the title and lower labels
against both adjacent frames. The panels themselves move as they enter.

### Right-stick camera on macOS

Press **1**, select **Input** and use **Hybrid aiming (gyro + right stick)**
below **Gyro aiming**. It defaults to on. Changes take effect immediately
and persist in `hybrid-aim.txt` alongside the other controls. With motion
controls active, enabling hybrid aiming lets the right stick and arrow
keys look in all directions. Turn it off to use the stick for horizontal
turns only. Y still recenters the camera.

Host gyro input still defaults to off. To use motion, enable the Mac
gyro setting (`gyro.txt` or `TOTK_GYRO=1`) and motion controls in the
game's camera settings for the active play mode. TV/tabletop and
handheld have separate settings. `SPLR_HYBRID_AIM=0` or `1` overrides
the saved choice and locks the switch for that run.

### Alpha test and third-island diagnostics (2026-12-15)

The title screen reports `ver. 1.1.0`. The package revision and lookup key remain `v65536`.
The runtime reuses its device shader cache and pipeline archive alongside the packaged seed.

The command stream records AlphaRef independently of the colour state. The Metal fragment variant
tests the first floating-point RGBA output before blending and discards rejected fragments.
The pipeline key distinguishes the variant, while the reference and comparison function are passed
in fragment buffer 27. Alpha-tested draws cannot prove full coverage for a load-action optimization.
Unsupported fragment layouts log a fallback. `SPLR_ALPHA_TEST=0` disables this path for comparison.
`SPLR_ALPHA_TRACE=1` samples up to eight draws every 30 frames after startup. In the tested route,
GREATER with reference 0.1 appeared on the treasure map before loading `tuto_third`.
The trace did not implicate alpha testing in the reported intermittent ground flicker.

For diagnostics, send `pshotn 40 /tmp/sample` through `TOTK_INPUT_FILE`. This requests up to 60 real
presentations (excluding generated frames), writing tightly packed RGBA8 source images
`/tmp/sample-000.rgba` onwards. Each log row includes dimensions, present ID and current game counter.
Sort by index, check for gaps in present IDs, and exclude capture windows from performance comparisons.
Readback shares the present command buffer. At most five raw copies can be outstanding. Slow disks or
unsupported formats result in logged drops. At 4K, 60 files use about 1.85 GiB. Single `wshot` PNGs
also compress off the Metal feedback thread, with synchronous fallback under pressure.

The Metal alpha test probe checks all eight comparisons at three reference values against colour and
depth. The write-back probe checks staged and ordinary readback of three mips, including a zero-length
invalidate, a request inside the last mip and preservation of neighbouring CPU data on a shared page.
Partial invalidation still selects the containing texture. This test does not establish general coherence
for simultaneous CPU and GPU edits to different regions of one texture.

On the plugged-in M3, four 2K runs and one 4K run reached the third island and closed normally.
An additional 4K run ended on a diagnostic `key` command longer than 5 seconds. The corrected script
used `down` and `up`. Across the five completed runs, 42 bursts contained 2,138 frames. One early
burst had a skipped present ID. In the final build all 830 captures (17 bursts) were consecutive
within each burst. Fixed views of sand, the ramp stickers and ink did not reproduce intermittent
ground-texture loss. Large single-frame differences included moving cyan guidelines, the scanner and
HUD markers during camera motion. Loading transitions still had long frames.

| Native scene | Fixed view, 300-frame window medians | Main opaque pass, separate GPU trace |
| --- | --- | --- |
| 2560×1440 | 23.43–23.57 ms (about 42.5 FPS) | 12.08 ms |
| 3840×2160 | 44.81–44.86 ms (about 22.3 FPS) | 24.45 ms |

These are different third-island viewpoints, with no readback or per-pass tracing in the timing windows.
At 4K the keepalive on/off/on/off medians were 44.86 / 44.63 / 44.81 / 44.67 ms. Each switch discarded
the mixed window. The difference was too small to change defaults. No internal resolution reduction,
relaxed depth test or change to TAA precision was used.

### Backpack tutorial video crash (2026-12-14)

Native 2K could exit at the first backpack-selection preview after the ship's chest dialogue. The captured stack
ended in `movie::detail::InitializeDecoderByTransferMemory` and SDK 21's `InitializeVp9DecoderByTransferMemory`,
then `guest Break` / `original SDK Break`. That renamed initialization entry was missing from the host codec map,
so the guest tried to initialize its unavailable decoder service.

The NS2 VP8/VP9 host decoder now accepts both SDK 20 and SDK 21 initialization signatures. SDK 21's 64-byte image
preference, image-pool initializer without `CodecMode`, and submission-ready event returned directly as a pointer
have separate ABI adapters. Existing SDK 20 entries remain supported. Rendering resolution and temporal smoothing
are unchanged.

On Apple M3, a copy of the player's save reproduced the old exit, then completed about ten minutes at native
2560x1440 with the fix: all three backpack previews, repeated video loops, backpack confirmation and the following
ship dialogue, followed by a normal close. The original profile hashes remained unchanged and cloud sync was off.
The AddressSanitizer codec probe passes eight SDK 20/21 × VP8/VP9 × transfer/remote-memory lifecycles using synthetic
encoded pictures; it checks output pixels, timestamps, readiness, end of stream and event destruction. The seven
Splatoon/NS2 resolution and TAA regression tests also pass. This verifies the reproduced tutorial crash, not a full
play-through.

## State (2026-12-08)

Verified on this Mac (Apple M3, 10-core GPU, macOS 27.2.1), from the `.nup`:

- the `.nup` imports and checks (ExeFS, 13.7 GB RomFS, 46,354 files);
- `main`, `sdk` and `subsdk0` rewrite deterministically, and the runtime boots the game past `nn::init`, the account,
  time, audio and filesystem services;
- the game advances cleanly through Difficulty Selection -> Opening Cutscenes -> Character Creation (`PlayerMake`) ->
  auto-save (`save.dat`) -> Ship Hub with Deep Cut (Shiver, Frye, Big Man) -> First Playable Island/Combat Level
  (`tuto_first`);
- audio output is clean (0 underruns / overruns), save loading takes ~25 s, and gameplay runs at a locked **60+ FPS**
  (8.4–9.9 ms GPU time on Apple M3 10-core GPU in the beach level, 13.4–14.5 ms on the ship hub) with zero crashes,
  the lighting and visibility fixes described below. This is not full-game validation; distant foliage flicker was
  subsequently reported; the temporal edge-smoothing work below was verified in the first island.

### Integration checkpoint (2026-12-11)

The Splatoon commits were rebased onto the branch carrying the completed DAVE port and upstream updates. The depth
snapshot conflict preserves both upstream's snapshot reuse and Splatoon's read-before-write pass boundary. The current
settings frontend also needs the NS2 host to explicitly report that window-sized canvases are unsupported; without those
entry points the new runtime did not link.

Mac verification used a copy of the player's profile: title, ship hub, first island, static foliage and camera pans.
The original profile's SHA-256 hashes remained unchanged. A separate Preview app was packaged and passed its startup
check. This does not establish that the reported distant foliage flicker is fixed.
The shared Mac layer also compiled for Tears of the Kingdom 1.4.3 and Breath of the Wild 1.9.0; 49 NS2 tests passed.
The iOS build could not be checked because this machine has no iPhoneOS SDK.
Full test discovery ran 3,412 tests; the initial run had 25 failures and one error. Five integration failures were
addressed (Splatoon game-slot names, source archives, stale profile/rule expectations and an Odyssey unused account
helper); their focused reruns passed 46 tests. The full suite is not green: remaining results include existing DAVE
fork expectations, unrelated prebuilt checksum checks and missing Metal/iOS SDK tools.

### Distant foliage stability (2026-12-11)

The main forward scene is single-sample HDR (`RG11B10Float`) with D32F depth; no temporal anti-aliasing pass was found
before its final tone-map/bloom/LUT composition. The existing fast TAA now recognizes that scene and its GSYS camera
block, and runs before the composition and HUD. Depth and color geometry receive the same sub-pixel jitter, including
indirect draws; colorless/depthless occlusion proxies stay unjittered. Fast edge smoothing defaults on for this game
only. Saved choices and `TOTK_TAA=0` still override it; **Effects → Edge smoothing → Off** restores the original picture.
Reset to defaults restores Fast. Other games keep their defaults.

The game frequently changes internal resolution. Discarding history at each change made the first TAA trial worse.
The Splatoon fast path now reprojects the preceding color/depth at their own texture dimensions across those changes;
camera cuts, toggles and frames without a valid scene still reset history. A 24-frame real Metal 4 probe alternates
sizes and checks both history retention and camera-cut resets; the depth-mask probe also covers different resolutions.

On Apple M3, first-island fixed-view native window recordings (8 seconds each, on/off/on, no readback screenshots during
recording) showed repeatable reductions in foliage's mean absolute consecutive-frame luma difference: palm leaves
**0.476 → 0.270 / 0.260**, ground plants **0.796 → 0.414 / 0.389** on the 0–255 scale. These are roughly 44% / 50%
less temporal variation in those regions, including wind animation; they are not a percentage of defects removed.
Pan, forward/back movement and camera cuts were checked too. Camera reprojection reduced a static-background pan
residual from 16–19 to 3–4 luma levels. The tradeoff is softer sub-pixel detail; this is temporal filtering, not a change
to geometry or the game's depth test. No full-game or iPhone/iPad validation is claimed.
The three Mac runtime builds (Splatoon, TotK 1.4.3, BotW 1.9.0), 20 TAA tests and 49 NS2 tests passed.

### Distant-object surface feedback (2026-12-12)

A player recording from build `4484101` showed an orange group over the water alternating between horizontal and
vertical silhouettes. This was reproduced with a stationary camera, including with temporal smoothing disabled.
Depth and color draws agreed; hardware watchpoints traced the changing matrices back to the actor's surface alignment.

The game copies a GPU-generated 64x64 RGBA16F surface-direction texture into two CPU-visible download textures.
`copy_t2t` marked the private Metal destination as GPU-owned but omitted its mapped-pool write-back record. The CPU
therefore sampled old mesh indices as half floats: one captured interpolated direction was roughly
`(-12912.6, 0, -14968.6)`. Those values rotated the actor sharply. Disabling surface alignment temporarily stopped the
jump, and restoring it reproduced the jump; that diagnostic is not part of the fix.

Successful texture copies now register mirrored destinations with the existing fence/invalidate write-back path,
including scaled, format-changing and ASTC conversion copies. Existing protection for later CPU writes and retired
memory pools remains in effect. No game-code patch, shader override or disabled animation is needed.

On Apple M3, both download buffers contained finite directions with lengths **0.9995–1.0000** after the fix.
At the recorded first-island view, native window recordings showed **392/392 frames without the silhouette jump with
smoothing off**, and **418/418 with it on**. Camera pans, movement and firing were checked too. This verifies the
reproduced surface-feedback defect, not every possible source of sub-pixel foliage shimmer or a full play-through.
Validation uses copied profiles/configuration and `TOTK_CLOUD_SAVE_DIR=0`.

The real Metal write-back probe covers direct copies, scaling, format conversion, later CPU overwrite protection
and pool padding (131,086 checks including the existing cases). The Splatoon, TotK 1.4.3 and BotW 1.9.0 Mac runtimes
build; 54 focused TAA/NS2/content checks and the write-back wait test passed. The iPhoneOS SDK remains unavailable.

### Native scene resolution (2026-12-12)

On Mac, **Display → Render resolution (restart required)** now offers native 720p, 1080p, **2K (2560x1440)** and
**4K (3840x2160)**, dynamic 1080p and **dynamic 2K (1260p–1440p)**. The default is native 2K. Restart after changing the choice;
the selection is saved in `graphics-output-size.txt` beside `controls.txt`. `TOTK_OUTPUT_RES=2560x1440` or
`3840x2160` overrides that saved choice for a launch; `TOTK_OUTPUT_RES=0` restores the previous dynamic mode.

The native modes set the application framebuffer capacity and the gsys display controller, disable the game's NDSR
selection, hold both ModelScene slots' final per-frame scales at 1:1, and neutralize the GSYS DRS factor
that activates later in the first island. Changing only the output or operation mode
left the 3D scene near 1080p or below. These patches apply to verified v65536 instruction sites, preserve the display
mode tags and unrelated controller state, and stop on a mismatched game revision. Menus and prerecorded video retain
their own source resolution.

**Dynamic 2K** (`TOTK_OUTPUT_RES=dynamic-2k`) keeps the output at 2560×1440. The primary ModelScene
can render at 2240×1260, 2400×1350 or 2560×1440. Both axes use one scale read. The secondary slot
stays at 1:1. The controller samples completed GPU work and present intervals during gameplay.
It can step down after 30 valid frames and needs 300 frames of headroom to step up. It ignores
loading gaps and waits for GPU timestamps to catch up after each change. The game still uses
the existing 60 Hz simulation clock. `DM_NVN_TSV` records `@splr_next_ticks` for the next calc
separately from `@frame_ms`, `@gpu_ms` and `@presented_ms`.

Native 4K also needs a larger dynamic texture allocator: the original 300 MiB pool exhausted during the first-island
load, followed by a null texture-descriptor dereference. The final gsys creation argument now scales that budget by
pixel count over 1080p, rounded up to 64 KiB, without shrinking smaller modes or changing the adjacent budget.
At 4K the physical and virtual pool both report 1200 MiB. The ARM64 veneer test executes the actual generated code at
all four presets and checks calculated extents, budgets and preservation of unrelated state.

Small CPU feedback readbacks (up to 64 KiB, supported uncompressed 2D colour textures) are now copied into shared
staging buffers on the submission that produces them. CPU consumption still waits for the producing fence and checks later CPU writes
and retired pools; unsupported textures or allocation failures use the original path. `TOTK_SPLR_WB_STAGE=0` disables
this scheduling optimization for comparison. It does not reduce scene quality or relax synchronization.

Mac verification on Apple M3 (10-core GPU, 16 GiB) used copied profiles with cloud saves disabled: title, ship, first
island, movement, firing and the distant-water view. Both modes completed and closed normally. Main scene colour,
depth and composition targets matched the selected dimensions; from frame 7200 through 8400 and a further ten seconds,
no internal-resolution change occurred. Default 2K, selection of 4K in the settings panel and the saved choice on the
next launch were checked. In both modes a 64x64 RGBA16F feedback texture sampled finite directions, with lengths 0.9995–1.0000.
A six-second 4K window recording (269 frames) retained horizontal silhouettes for both distant orange groups.
The original profile's hashes remained unchanged. This covers the first island, not a full play-through.

**Mac forward lighting and texture uploads (v65536).** The RG11B10Float fragment variant groups the
216 scalar lighting-probe loads into 56 packed loads. The last load of each record has three lanes.
Each light's 16 adjoining values can also use four packed loads. The variant keeps FP32 arithmetic,
grass passes, ink feedback and the per-submit light snapshot intact. Unrecognized source and Metal
compile failures fall back to the original function. Existing pipeline recipes warm the new variant
on startup. `flag splr_probes 0` selects the original for comparison, and `flag splr_probes 1` restores
the default. On the same M3 island view, switching the probe loads reduced median GPU time from
roughly 16.4 to 11.7 ms at native 1080p and from 24.6 to 17.3 ms at native 1440p.

Small non-overlapping 16-byte writes to large tiled 2D texture levels now update the mirrored pool
directly. On the same route this reduced GPU texture-region writes from 72,682 to 3,011 with 2,958
reads in both runs. `probe-gpu-texels-region` checks both GOB orders, padded rows, array layers,
mips and dirty tracking. `tests/test_splr_probe_loads.py` checks the scalar results on Metal.

**Mac native 1440p follow-up.** Probe and light records use word offsets from a common base.
The fast resolve can compute camera motion and the reactive mask in the same dispatch as
the colour resolve. It still writes the full depth history and reproduces the M3's RG16Float
and R16Float store rounding. A matching depth at the centre gives a zero mask, so only
other pixels need the remaining neighbourhood. Layer masking and texture dumps keep the
separate passes. `flag taa_fuse 0` selects those passes for comparison. The Metal 4 test
compares colour and depth bytes over 24 frames including subpixel motion, resizes and a cut.

During replay the CPU skips superseded inline writes to the exact same byte range and
fence. The snapshot helper still reads the original log. `flag splr_compact 0` disables this
optimization at the next submission. Both flags default to 1. A four-way page cache limits
repeated scans of the texture pools. Every hit still checks the live flag and address bounds.

**M3 retest (2026-12-16).** A copied island-four profile, warm local cache, 120 Hz display,
no frame generation. Reset the camera after painting the ground, hold the distant view, then alternate
camera turns while firing and jumping. Sample 15 seconds of the view and 20 seconds of motion using
`@call_ms`. Count the next-calc requests in the same windows. Loading and screenshot bursts are excluded.

| Output | Scene | View / motion FPS | View GPU p50 / p95 (ms) | Motion GPU p50 / p95 (ms) | View / motion ticks |
| --- | --- | --- | --- | --- | --- |
| Native 1080p | 1920×1080 | 60.00 / 60.05 | 11.85 / 13.26 | 10.37 / 12.35 | 900 / 1201 |
| Dynamic 2K | 2240×1260 | 59.47 / 59.45 | 14.14 / 15.11 | 12.67 / 15.59 | 900 / 1201 |
| Native 2K | 2560×1440 | 53.67 / 57.35 | 16.60 / 17.26 | 13.96 / 17.35 | 901 / 1201 |

The native 2K row was measured after the follow-up above. In the same distant view, the
preceding build rendered 51.33 FPS. The median and p95 frame times improved from 19.29 / 24.85 ms
to 18.53 / 22.51 ms. During motion these were 17.50 / 20.30 ms. The p95 display interval was
25 ms in both native 2K windows, so 60 FPS is still out of reach on this route. Both the scene
and the swapchain stayed at 2560×1440. A separate capture of 720 frames (180 jumping,
360 turning and painting, 180 stationary) showed persistent ground ink and no large white
patches or visible foliage flicker in this view. These samples cover one island.

Ticks count requests for the next simulation step, including the last request inside each window.
The cap stayed at 60 Hz. The 95th percentile display interval for the earlier native 1080p and
dynamic 2K runs was 16.67 ms. Two native 1080p view intervals
reached 33.33 and 41.67 ms. Dynamic 2K stayed at its floor on this route and had occasional 25 ms
intervals. Level transitions still stall. A separate capture checked paint, foliage and large white
patches across 896 saved frames. Four capture requests were dropped when the readback queue filled.

In the earlier native-resolution build, settled island frame-time medians were about **22 ms at 2K (~45 FPS)** and **43–44 ms at 4K (~23 FPS)**;
the ship was roughly 31 ms (~32 FPS) / 59 ms (~17 FPS). A repeated fixed-2K feedback-copy comparison reduced frame
medians from about 24 ms to 22 ms while GPU time remained near 20 ms. These are measured scenes on this M3, not minimum
frame-rate guarantees. **120 FPS and unrestricted frame rates are not achieved at native 2K/4K.** The earlier 60+ FPS
figures above used dynamic internal resolution.

Validation: all three Mac runtime builds (Splatoon, TotK 1.4.3, BotW 1.9.0), 56 focused rendering/NS2/content checks,
and the real Metal write-back probe (131,086 checks, validation layer enabled) passed. No iPhoneOS SDK is installed.

### 4K TAA GPU optimization (2026-12-12)

The fast temporal resolve now caches each 16x16 group's tone-mapped current colours and its one-pixel halo in
threadgroup memory. This computes 324 neighbourhood colours instead of 2304. The nine samples, FP32 arithmetic,
accumulation order, five-tap history filter, variance clipping and reactive mask are unchanged. Full threadgroups
also load the halo at partial image edges before any out-of-range lane returns. Splatoon uses this path by default;
other games retain the original resolve. Pipeline compilation failure falls back to the original.

On Apple M3, an isolated 3840x2160 resolve measured roughly **8.0 → 4.8 ms**. In a plugged-in, fixed first-island view,
repeated original/tiled/original/tiled runs produced frame-time medians **43.43 / 40.20 / 43.50 / 40.22 ms**. GPU medians
were **40.66 / 37.48 / 40.69 / 37.47 ms**. These are unmixed 300-frame windows: the first window after each switch was
excluded. The resulting frame rate rose from about **23.0 to 24.9 FPS (8%)**. GPU probes and game measurements ran
separately. This does not establish native 4K 120 FPS: the main opaque pass alone still took about 20 ms, against an
8.33 ms budget for the whole frame at 120 FPS.

The game retained 3840x2160 scene targets throughout the comparison, completed the title/ship/first-island route and
closed normally. Surface-direction feedback stayed finite and unit length. The real Metal resolve probe compares
384 combinations of layout, image edges, texture precision, reset, motion/mask and resized history, including NaN/Inf
inputs, and requires byte-identical output to the original. The three Mac runtime builds and 57 focused tests passed.
For diagnostics, `TOTK_TAA_TILED=0` or `flag taa_tile 0` selects the original; `flag taa_tile 1` restores the cache.

### Earlier foliage diagnostics

Async `ashotn <1..60> <path with %d>` captures consecutive frames without PNG
encoding on the present thread; it still drains the GPU for readback, so compare with normal playback before drawing
conclusions about synchronization. A fixed island view used a 965x543 internal viewport and a 1920x1080 output.
Shader isolation identified palm leaves as color VS `f1146d2595840816` / FS `3be7010c0df6995a`, with depth VS
`4790dd536ec9c805` / FS `1604be5b712770e3`. Their expanded position expressions match. A same-frame pass dump also
matched vertex uniforms, vertex/index bindings and the opacity texture/sampler between the main depth and color draws.
The recorded pipeline uses one sample with alpha-to-coverage off; the main depth format is NVN `0x34` (D32F).
Those observations did not establish a depth-test defect.

Further GPU replay used the captured palm geometry: 25,403 covered pixels, with identical depth bits from both vertex
programs. Ground foliage (`7a36dc5a692947da` depth VS / `048c6f37eb4d5bdc` color VS, FS `c99455bfaf9aa620`) also
matched for eight captured instances and a 64-step wind-time sweep. This covers those inputs only; it is not evidence
that all foliage rendering is correct. Forced-visible queries, shadow disabling and the LEQUAL experiment did not
establish a fix. Docked mode produced a 2560x1440 output but still selected a roughly 898x506 internal viewport.
A temporary real-GPU-counter-timestamp experiment passed an isolated timing test but left the island near 960x540;
that experiment was not retained in the runtime.

Geometry capture now accepts comma-separated VS prefixes in `DM_NVN_GEODUMP_VS`, with optional
`DM_NVN_GEODUMP_COUNT=<index/vertex count>` and `DM_NVN_GEODUMP_MAIN=1` (16:9 viewport) filters. It saves indirect
arguments, index data and directly bound storage buffers as well as uniform-pointer storage buffers. Truncated
buffer captures are marked in the JSON. Game-derived shader/input dumps belong outside the repository.

The restored stash's `SPLR_EQUAL_LEQUAL=1` experiment changes non-writing EQUAL depth tests to LESS_EQUAL. It remains
**off by default**: relaxing the guest depth test is diagnostic, not an accepted rendering fix. For comparisons in one
session, `flag splr_equal_lequal 1` / `0` through `TOTK_INPUT_FILE` takes effect on the next render pass.

### Graphics, stability & performance fixes (2026-12-08)

- **Cutscene alternating lighting/shadow flicker (`QO_DEFAULT`, `nvn_queue_order.inc`)**: Splatoon Raiders uses 5 NVN
  queues and synchronizes async compute clustered light-culling (`94c910a` / `6861b0e6`) with the main opaque forward
  pass via cross-queue `CommandBufferWaitEvent` / `QueueWaitSync`. Enabling guest queue ordering (`QO_DEFAULT 1`) for
  `GAME_SPLR` honours those cross-queue waits and eliminates ~30 Hz alternating lighting/shadow flicker in cutscenes and
  gameplay (ship cutscene inter-frame max diff dropped from `28.67` to `0.08`).
- **Non-power-of-two compressed render target crash (`blk_aux`, `nvn_mtl.m`)**: rendering into high mip levels of
  non-power-of-two compressed targets (e.g. `48x48` level 3 where `ceil(6/4) = 2 > floor(12/8) = 1`) hit
  `MDIE("compressed render target level block size mismatch")`. `blk_aux` now steps `aux_level` down until the
  auxiliary mip is at least `bx x by` blocks.
- **Flickering from visibility slot exhaustion (`VIS_SLOTS`, `nvn_mtl.m`)**: the open island/combat level exceeded
  `VIS_SLOTS = 8192` occlusion query segments per submission (`可见性槽用尽`), dropping subsequent queries and causing
  objects to pop/flicker. Raised `VIS_SLOTS` to `32768` (256 KiB).
- **85.3 MB per-frame texture re-upload (`NVN_DIRTY_SPLIT`, `nvn_dirty.c`)**: enabled `NVN_DIRTY_SPLIT` for
  `GAME_SPLR`. Previously, pools whose 4 KiB-aligned start shared a 16 KiB macOS page with a neighbor were dropped
  from dirty tracking, causing an `8192x8192 BC5` (85.3 MB) texture to re-upload every frame and stall frames to
  160–200 ms.
- **285 ink-map render passes merged into 1 (`att_fb_take`, `nvn_mtl.m`)**: Splatoon Raiders's `880x880` ink-map
  shader (`5a581053`) draws ~285 self-sampling splats per frame across same-target `SetRenderTargets` calls. Allowing
  `att_fb_take()` (tile framebuffer fetch) to run on same-target continued passes (`g_rt_merged && !g_lay.active`)
  before splitting collapsed 285 passes (`23.86 ms`) into 1 pass (`0.59 ms` — 40× faster).
- **Default Switch 2 handheld 1080p mode (`services.c`)**: `GAME_SPLR` defaults to `TOTK_OPERATION_MODE=handheld`
  (`1920x1080` output in the earlier dynamic mode); `TOTK_OPERATION_MODE=docked` selects a `2560x1440` output.
  Native scene resolution is controlled separately by the new render-resolution setting above.

- **Magenta 3D scene (`tex_zero_fill`, `nvn_mtl.m`, `nvn_fmt_mtl.c`)**: reverted the earlier `RGB10A2Unorm ->
  RGBA16Float` workaround (`0x3D` stays `RGB10A2Unorm`). The actual cause of the neon magenta wash was Metal leaving
  newly allocated private textures undefined: Splatoon Raiders renders its 6-face `RG11B10Float` environment cubemap
  array with `loadAction = Load` and blending `1*src + 0*dst` on faces 1..5, where IEEE 754 `0 * NaN = NaN` propagated
  stale `NaN` bit patterns across the cubemap array and material shaders clamped `min(NaN, 1000) = 1000` into magenta.
  Newly allocated non-aliased uncompressed single-sample colour textures are now zero-filled on creation.
- **Blocky white/grey ocean water (`g_pass.depth_sampled`, `nvn_mtl.m`)**: the ocean water pass samples the attached
  depth texture (`dw = 0`) to compute shore foam depth difference, then writes depth (`dw = 1`) in the same render pass.
  On Apple Silicon TBDR, out-of-order tile completion let the later depth write overwrite depth tiles before earlier
  tiles finished sampling them, producing solid white tile squares. `draw_inner` now tracks `g_pass.depth_sampled` and
  flushes the render pass (`rp_flush()`) before a subsequent depth-writing draw in the same pass.
- **Missing player character body skin (`tex_mirrored`, `blk_wb.aux_level`, `first_draw_covers`, `nvn_mtl.m`)**: the
  player's body skin mesh discards fragments where its dynamically generated `256x256 BC4_RUnorm` body-cull mask is 0.
  The game places its default-layout (`has_layout == 0`) source BC4 gear/body masks in `CPU_NO_ACCESS | GPU_CACHED`
  pools pre-filled in guest RAM; `tex_mirrored()` previously skipped `CPU_NO_ACCESS` pools when `has_layout == 0`,
  leaving the GPU BC4 textures all-zero and causing the entire player body skin (neck, arms, legs) to be discarded.
  `tex_mirrored()` now mirrors block-compressed textures in non-host-owned pools (marking them clean after initial
  upload since `CPU_NO_ACCESS` pools are not tracked by `nvn_dirty`), `blk_wb` clamps `aux_level` to
  `aux.mipmapLevelCount - 1` for `<4x4` tail mips, and `first_draw_covers` refuses `MTLLoadActionDontCare` when the
  first draw samples its own color attachment.
- **Level load speedup (`prep_write_ex`, `nvn_dirty.c`)**: `prep_write_ex` previously stepped page-by-page (16 KiB)
  scanning all tracked ranges when `find(a)` missed on untracked pools during `write_texels`. Jumping directly to the
  next live tracked range reduced save/level load time from ~130 s to ~25 s.

The launcher leaves GPU widening off for this game. The two deeply nested
`agl_technique_pfx` kernels use the compilation fallback described above.

## What this port needed

Beyond the existing Switch 2 host (`docs/ns2-port.md`), found on this game:

- **SDK 21.4.4 / NVN2 231.39**: the device's NVN version is 231.39 (Donkey Kong Bananza's 231.30 is refused), and the
  `nvnProgramSetShadersExt` extension field is used by NVN 55; the host now ignores it instead of aborting.
- **SDK 21 `pl`**: `GetBuiltInFontData(Set)` and `GetSharedFont` open `pl:u`, which this host does not serve. They are
  answered from the shared-font region (the BFTTF header stays, as the game's `ScalableFontEngineHelper::Decode` path
  expects), and `IsRunningOnOunce` answers as nxnative does.
- **SDK 21 audio**: `AcquireAudioOutputDeviceNotification` (the output never changes; the event is bound, never
  signalled).
- **SDK 21 account and time**: `IsNetworkServiceAccountAvailable` answers offline, and the network clock is never
  accurate; the SDK's own versions faulted or aborted.
- **SDK 21 filesystem**: `EnableGlobalFileDataCache` is a no-op (the RomFS is memory-mapped).
- **SDK 21 HID**: `GetTouchScreenStates<16>` reports no touches and `GetGyroscopeZeroDriftMode` answers standard.
- **Metal texture descriptors**: several of the game's 256x256 (and smaller) textures declare 9 mip levels; the block
  render auxiliary is 64x64 and Metal allows only 7. The descriptors are clamped to `1 + log2(largest dimension)` in
  `tex_desc`, the block auxiliary and the storage-shared upgrade paths. Without this, an uncaught
  `MTLTextureDescriptor` assertion ended the process at the first cutscene.
- **Shader depth mode**. The game sets the near plane to -w. Offline translation needs the same
  `minus-w` mode so the vertex stage converts clip depth to Metal's range with `z = (z + w) / 2`.
  The earlier `zero` seed omitted this conversion. Rebuild the seed when changing the depth mode.
- **GPU widening**: `TOTK_GPU_WIDEN=1` (the launcher's default for the other games) hung the GPU watchdog at the first
  cutscene. The game presents its own 4K canvas and the present path scales the crop without it, so the launcher leaves
  it off for this game.

Credits: the SDK 21 behaviour is from [seedds/nxnative](https://github.com/seedds/nxnative) (MIT), especially its
`dm/games/0400380020056000` note; the shared runtime and rewriter are this repository's.
