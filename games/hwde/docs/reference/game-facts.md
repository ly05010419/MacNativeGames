# Hyrule Warriors: Definitive Edition — game facts (story E0)

Everything here was measured on this Mac from the owner's own cartridge dump on 2026-11-25. Nothing was
taken from nxnative's documentation; where this file compares against it, the comparison is named as such.
No part of the game is in this repository: the extraction lives outside the checkout (see
[Extraction](#extraction)).

## Identity and composition

| | |
|---|---|
| base title ID | `0100AE00096EA000` |
| update title ID | `0100AE00096EA800` (base + 0x800) |
| content metas on the card | 2 (base + update), read from the secure partition's HFS0 tables without keys |
| system update partition | 0 NCAs — a merged "1G+1U" card, so **it carries no system fonts** |
| card image | 12.92 GB (13,868,126,208 bytes) |
| NACP display version | `1.0.0` — the base game's control data; the card's own update does not change it |

**The composition is proved by `main`'s build ID, not by the display version.** `nx_extract` applies the
update only when it is given one, and with a merged card the same image has to be passed in both slots:

- base slot only (`update` = `-`): `main` build ID `0c869f41b8b9175e29b2329f594e0a4f`
- base and update slots both the card: `main` build ID `815a2c19d176789688ff33ea875c26c5`

The second value is the one nxnative's profile pins for `v65536` (1.0.1). The survey run that the script
performs on its own uses the first path, so **a survey of this card measures 1.0.0 unless the card is passed
twice**. That is the one thing S1 must not get wrong.

Measured per module: **only `main` changes with the update** (+148 bytes); `rtld`, `sdk`, `subsdk0` and
`subsdk1` are byte-identical in both extractions.

## Code modules (update applied)

Build ID is the NSO's own identifier; SHA-256 is the digest of the extracted file. They are different
identifiers and both are recorded here on purpose.

**The NSO build-ID field is 32 bytes.** The 32-hex-digit values the tools print — and the ones nxnative's
`game.tsv` pins — are the **first 16 bytes only**. Four of the five modules carry significant bytes beyond
that prefix, so the full field is recorded here and the prefix is labelled as a prefix wherever it is
compared.

| module | what | size (bytes) | build-ID prefix (16 bytes, what the tools print) | file SHA-256 |
|---|---|---|---|---|
| `main` | the game | 6,488,662 | `815a2c19d176789688ff33ea875c26c5` | `6fe1f0581a06d09f8f3dccc75ffcbffb5ea35c79e6a57ed56e9de9734affde62` |
| `rtld` | rtld | 7,099 | `a75512be30bb2a8c880177505d7a0b3e` | `3522d56dda056d4c7ba6f9508d6d1805d9a751b5a189a8700f9714ce06fb6c5a` |
| `sdk` | nnSdk | 4,179,745 | `ae34e75d02925f4417b24499ad80c394` | `3997a78d8c907cab470bd7fd793d1d806c7fec44239b73a456e545597808b81e` |
| `subsdk0` | GLSLC, NVN's run-time shader compiler | 6,072,185 | `8e7d6d12b5980b540e55f0feda56d246` | `17a8bd4c66350ea483f93ca83ac4ad2c991f195de90b8904c1ffcc45f10f8715` |
| `subsdk1` | NintendoSDK_movie | 3,175,954 | `798c30e126697f2222cf843f78f5c140` | `f9f05fa500561893e2133b9de8131776126f78e1d5c2c542e7d594046b844e3e` |

The whole 32-byte field, read at offset `0x40` of each NSO:

```
main     815a2c19d176789688ff33ea875c26c500000000000000000000000000000000
rtld     a75512be30bb2a8c880177505d7a0b3e24e9d642000000000000000000000000
sdk      ae34e75d02925f4417b24499ad80c39412fc76db000000000000000000000000
subsdk0  8e7d6d12b5980b540e55f0feda56d2460dbfadf0000000000000000000000000
subsdk1  798c30e126697f2222cf843f78f5c1406287619a000000000000000000000000
```

Only `main`'s field ends at 16 bytes; the other four carry 20 significant bytes.

Segment sizes (text / ro / data, MB, and bss) from the base extraction: `main` 6.0 / 5.5 / 0.6, bss 0.8;
`sdk` 3.9 / 4.9 / 0.3, bss 0.9; `subsdk0` 7.3 / 4.7 / 1.5, bss 0.0; `subsdk1` 3.0 / 2.4 / 0.2, bss 1.1.

`main.npdm` program ID `0100AE00096EA000`; system resource 0 MB.

## SDK

- **SDK 3.5.1.** Components named in the modules: `NintendoSDK_NVN-3_5_1`, `NintendoSDK_gfx-3_5_1`,
  `NintendoSDK_libz-3_5_1`, `NintendoSDK_movie-3_5_1`, `NintendoSdk_nnSdk-3_5_1`, `NintendoWare_Font-3_5_1`,
  `NintendoWare_Ui2d-3_5_1`.
- Engine and API markers: NVN in `main` and `sdk`.
- The survey states the consequence plainly: NVN object sizes, the API version and the service layouts
  differ by SDK, and the donor host was converted from SDK 12 to **SDK 16** sizes. **SDK 3 is the oldest
  SDK in this repository** — the next oldest port is SDK 4.4.0 — so these have to be checked one at a time.
  This is a larger adaptation than the movie constructor alone.

## RomFS

8,698 files, 12.75 GB (13,055.9 MB as the manifest counts it). A full file manifest with each path's size
and first 32 bytes is written beside the extraction (`romfs_manifest.tsv`, 8,698 rows), and `assets/`
pins that file's own SHA-256; an unpacked tree is then checked row by row against it
(`inspect_inputs.tree_against_manifest`).

**The scope of that check, stated because it is the part that gets lost in the retelling:** per-file path,
size and first 32 bytes, plus the two totals. No per-file digest is in the manifest, so the 12.75 GB of
**content is not verified** — a file whose body differed after its first 32 bytes at the same size would
pass. The tree identity `inspect_inputs` reports
(`8de158f2f0beb03a96f069f324b7a90566bd3dcafb4e10125018d6ac075b472a`) does cover every byte of every file,
but it is computed from the extraction, so it records what was read and is only worth something against a
*later* extraction. It is not a pin and is not treated as one.

| top level | files | GB | | top level | files | GB |
|---|---|---|---|---|---|---|
| `data/ui` | 4,067 | 2.27 | | `data/map` | 108 | 0.11 |
| `data/battle` | 1,704 | 0.14 | | `data/intermission` | 105 | 0.94 |
| `data/action` | 1,558 | 2.17 | | `movie` | 69 | 3.93 |
| `data/event` | 402 | 0.04 | | `data/voice` | 41 | 0.02 |
| `data/effect` | 219 | 0.36 | | `data/adventure` | 20 | 0.00 |
| `data/stage` | 203 | 1.72 | | `data/common` | 10 | 0.01 |
| `data/se` | 178 | 0.08 | | `data/posteffect` | 4 | 0.00 |

Also `data/gallery` 3, `data/challenge`, `data/deferred`, `data/light`, `data/shadow`, `data/sound` 1 each.

Extensions: `.gz` 6,675, `.bin` 1,883, `.mp4` 69, `.arc` 61, `.kps` 3, `.aad` 2, `.g1t` 2, `.exd` 1,
`.g1s` 1, `.g1l` 1. Only 61 files carry a `SARC` header magic (0.09 GB); the `.gz` names hold no zlib
stream. `sound/BGMProduct.g1l` is present, which is the `romfs_marker` nxnative's profile uses.

## Shaders — three sources, not one

E0 found the game's shaders in three places, and **the counts do not line up with nxnative's single figure
of 1,004**. S3 has to resolve this against this extraction, not against the published number:

1. **RomFS**: the G2S containers in the shader tables (`data/action/shader/`, `data/deferred/`,
   `data/stage`, `data/shadow`, `data/effect`, and the `_SPK4100` post-effect packages in
   `data/posteffect/*.kps` — 3 `.kps` files here).
2. **Inside `main`**: 36 GLSLC compiler-output magics (`0x19866891`). `shader_split.py` takes those that
   are whole outputs. nxnative's `game.tsv` does not mention shaders inside `main` at all.
3. **Compiled at boot**: `main` holds the GLSL sources of KTGL's built-in 2D path and calls
   `glslcCompile` (imported from `glslc.nss`), so those shaders exist only as run-time compiles and have
   to be captured by booting the game on the Mac. **Reconciled by measurement, 2026-11-30 (E-BLACK-1):
   there are 7 of them, and all 7 compile at boot.** `#version` appears 12 times in the decompressed
   `main`, and the twelve account for themselves exactly: **7 are `#version 430` GLSL sources** —
   1 vertex (`main+0xa7f35c`, the screen-space quad: `ktglPosition0` × `ktglViewport`) and 6 pixel
   (`+0x7e9204`, `+0xa7f54f`, `+0xa7f5be`, `+0xa7f6f2`, `+0xa7f82c`, `+0xa7f913`, all variants of
   `texture(ktglSampler0, v_texcoord) * v_color`) — while the other five are one bare `"#version"`
   format string (`+0x7e02c5`), two `#version 3.4.0.1` lines inside `!!NVcp5.0` assembly texts
   (`+0x848936`, `+0x8dc2d6`) and two `#version 440 core` strings quoted inside those same texts. E0's
   figure of 11 was the loose `#version` count; the number of sources the engine compiles is 7, which is
   nxnative's 7, and a boot with `DM_GLSLC_CAPTURE` writes exactly **7 outputs, 1 `vs` + 6 `ps`**.

## Fonts

The card is a merged image with an empty system update partition, so it ships **no system fonts**, and
`main` imports 24 `nn::fontll` entry points (the SDK's scalable font engine). A port therefore needs the
repository's open-source route, `tools/deps/open_fonts.py`, which **downloads Noto fonts from
`google/fonts` at a pinned commit** and produces `0-standard.bfttf … 5-nintendo-extension.bfttf`. That
download is a prerequisite to flag before S1, not something to discover during a build.

## Memory layout — the generator's heuristic, not a measurement

**These are not measured values and agreeing with nxnative does not validate them.** They come out of
`dm/games/profile_guess.py`, and three of the five are constants in that file, not properties of this game:
`APP_POOL = 0xCD500000` ("the application memory pool of a 4 GB Switch (3285 MiB), what every profile but
Engage's reports"), `mem_stack` is the literal `0x10000000`, and `mem_alias` comes from the same tuple.
Only `mem_reserve` is derived, by applying that file's rules to the NPDM and the imports:
`heap = max(0x10000000, ceil((APP_POOL − 64 MiB − giant) / 0x10000000) × 0x10000000)`, then
`mem_reserve = 0x30000000 + heap`.

So the agreement with nxnative's pinned profile shows that **the same generator, run on the same game files,
reproduces its own rules**. It is a reproduction check, worth having, and nothing more: it is not an
independent measurement of what the game reserves. No heap check was run — the NPDM declares no virtual
address memory, so `profile_guess` takes that branch and never asks the Mac. The layout stays a guess that
boots upstream, and S1 must carry it marked as such.

The keys as this run produced them:

```
mem_reserve   0x100000000     # main sets a heap of at most the pool − 64 MB: a 3328 MB heap region
mem_alias     0x10000000
mem_stack     0x10000000
app_pool      0xCD500000
sys_resource  0x0             # the NPDM declares 0 MB: IsVirtualAddressMemoryEnabled is false
modules       main subsdk0 subsdk1 sdk   (load order main, subsdk*, sdk)
```

All five match nxnative's pinned profile, which is the reproduction check described above, not corroboration
of the layout itself.

## What `main` imports (406 symbols, all from the new game)

| area | count | | area | count |
|---|---|---|---|---|
| `nn::audio` | 87 | | `nn::hid` | 16 |
| C / libc | 69 | | `nn::nfp` | 14 |
| `nn::os` | 57 | | `nn::mem` | 12 |
| other C++ | 28 | | `nn::vi` | 8 |
| `nn::util` | 27 | | `nn::oe` | 7 |
| `nn::fs` | 26 | | `nn::swkbd`, `nn::diag`, `nn::time` | 5 each |
| `nn::fontll` | 24 | | `nn::nfc` | 4 |

Also `nn::web` 3, `nn::account` 3, `nn::settings` 2, `nn::aoc` 2, `nn::detail` 1, `nvn` 1. The host carries
958 HLE hooks, of which 617 are present in this game's `sdk` exports.

Two areas deserve naming now. **`nn::audio` is the largest single area at 87 imports**, and audio is
precisely what nxnative never listened to — so the sound is not a loose end to leave for last, it is the
biggest unexercised surface in the game. **`nn::nfc` at 4 imports** is the amiibo path: the game calls
`nn::nfc` beside `nn::nfp` when amiibo is opened from the title screen, which is what nxnative's own
`95dc61e2` had to answer.

The survey also prints a comparison of "old game" against "new game" imports that reads 0 shared out of
406. That figure is not trustworthy as printed here: the staged donor tree carried no loaded profile for
its own game, so the "old game" side had nothing to compare with. It is left out of the table above
rather than reported as a finding.

## Extraction

Outside the checkout, in `~/MacNativeGames-work/hwde`:

```
input/      a symlink to the cartridge, named with the title ID measured from its contents
            (the script reads the ID from an NSP ticket or from a [ID] tag in the name, and an
            XCI has neither, so the tag is required)
source/dm   a copy of games/aoc/runtime (the donor)
source/scripts/build_ipa_from_nsp.py   the donor's vendored nxnative script
dependencies/nuget/libhac.0.19.0.nupkg
0100AE00096EA000_survey/   the survey's own extraction, manifest and survey.md
extract-with-update/       the extraction with the update applied
run_e0_survey.sh           the survey of the base, repeatable (it also builds nx_extract)
run_e0_extract_with_update.sh   the extraction WITH the update, repeatable: it verifies the five
                           file SHA-256 above, prints the full 32-byte build-ID fields, and fails
                           unless main carries the 1.0.1 prefix
```

Run them in that order; the second needs the `nx_extract` the first builds. The second is the one that
reproduces the result S1 depends on — the first, on its own, reproduces 1.0.0.

Prerequisites this Mac needed, none of which the repository declares in one place:

- Python **3.10 or newer** with `cryptography`, `lz4`, `capstone` and `numpy`. The system `python3` is 3.9
  and cannot even import `tools/builder_jobs/classify.py` (`str | None` in a dataclass).
- the .NET SDK (9.0.115, 10.0.203 and 10.0.303 are installed) and `DOTNET_ROOT`.
- **LibHac 0.19.0 as a local `.nupkg`**, SHA-256 `1431267861db5ff68216315b164f10c0edab4df162cedf5429bf8a143b76de19`.
  `nx_extract`'s `NuGet.Config` clears every online feed on purpose, so the package must be handed to it
  through `DM_NUGET_SOURCE`.

The extraction with the update applied, which is the command S1 needs:

```
nx_extract <prod.keys> <card.xci> <card.xci> <out dir> --manifest
```

### One change was needed to run the donor's script

The donor's vendored script is **locked to its own game** by two lines added when AoC copied it:

```
if app != 0x01002B00111A2000: raise BuildError('this target supports only Hyrule Warriors: Age of Calamity …')
if args.package != 'v327680':  raise BuildError('this target supports only 1.3.0 (v327680)')
```

Both were lifted **in the working copy outside the repository only** (the original is kept beside it as
`build_ipa_from_nsp.py.orig`); nothing in this repository was modified. Every other vendored copy of the
script in `games/*/runtime` carries the same kind of lock. This is the exact adaptation point S1 inherits,
and it means the donor's script is not a generic survey tool: it is a per-game file.

## What E0 did not establish

Two of E0's open questions were answered in S2, from `main` alone: the size this game reserves for every
NVN object the host writes into, and whether it ever reads the NVN API version (it does not). Both are in
[nvn-abi.md](nvn-abi.md); the SDK section below says 53 for the API, which is the **SDK's** number and not
a value this game ever asks the driver for. The rest still stands:

- **The game has been built and run, once** (2026-11-29). `HWDE.app`, 13 GB: host `dmhost` arm64 ad-hoc
  signed, the four NSO rewritten, 997 of 997 shaders translated and compiled (chain `b-37275f7782d0`,
  1,725 metallib). The bounded first boot with a window (`run_hwde.py --seconds 60 --window`, disposable
  profile, no audio) **crashed after 0.8 s**: SIGSEGV, the host's own handler dumped and exited 139.
  Still no frame rate and no power figure, because **no frame was ever presented** — it died before the
  first one. Nothing of the host's three failure vocabularies fired: 0 `FATAL`, 0 `UNIMPL`, 0 `[RED]`.
- **Where it died, and why it is structural.** `nv::GetGraphicsMemoryInfo(nv::MemoryInfo *)`
  (`sdk+0x2462e0`) `bl`s a non-exported helper at `sdk+0x24a500`, which does
  `adrp/add x9, sdk+0x9ec670` → `ldr x0, [x9, #0x10]` → `ldr x9, [x0]`: it loads the vtable of the object
  pointer at `sdk+0x9ec680`, which is **zero**, and calls slot `0x50`. That global is the `NvOsDrv`
  layer's own table — `NvOsDrvOpen`, `NvOsDrvClose`, `NvOsDrvIoctl`, `NvOsDrvIoctl2`, `NvOsDrvIoctl3` and
  `NvOsDrvMapSharedMem` all reference it. The helper is reached by a direct `bl` inside the same module,
  so no hook is consulted and nothing is reported as missing: that is why the count of unimplemented
  imports was 0 while the process died in the driver layer. It happens right after `fs mount rom:`
  succeeds, inside `nnMain`, before any NVN object is created.
- **Why that pointer is zero** — first written as a hypothesis about the `NvOsDrv*` takeover, then read
  out of our own source instead (2026-11-30). `runtime/gfx/hle_nv.c` replaces
  `nv::InitializeGraphics(void *, unsigned long)` with a no-op (`h_nv_Init`), on the stated reasoning
  that NVN is a host null device so the driver glue has nothing to do. The game **does** call it, at
  `main+0x2abef4` with 8 MB, 0x48 bytes before the crash — so the real SDK function, the one that would
  build the object at `sdk+0x9ec680`, never runs, while `nv::GetGraphicsMemoryInfo` and
  `nv::DumpGraphicsMemoryInfo`, which read that object, are **not** replaced. The same file already
  replaces `SetGraphicsAllocator`, `SetGraphicsDevtoolsAllocator` and `FinalizeGraphics`: the two
  readers are the gap in that set, not a new layer.
- **The block it dies in is a diagnostic whose output the game discards.** `main`'s function at
  `0x2abb40` does, in order: `nv::InitializeGraphics`, `nv::SetGraphicsAllocator`,
  `nn::os::QueryMemoryInfoForDebug(sp+0xaa8)`, `nv::GetGraphicsMemoryInfo(sp+0xa68)`,
  `nv::DumpGraphicsMemoryInfo()`. In all 420 instructions of that function the only mention of either
  buffer is the `add x0, sp, #…` that passes it, and neither address is ever stored anywhere, so both are
  dead stack memory: **nothing reads the numbers**. `QueryMemoryInfoForDebug` is not hooked and did not
  crash, which is what bounds a fix to the two `nv::` readers.
- **The shape a hook has to fill.** `nv::GetGraphicsMemoryInfo` zeroes a **16-byte** scratch, hands it to
  the helper, then sign-extends four **int32** out of it into a **32-byte** output: `ldrsw` from +0, +4,
  +8, +0xc → `str` to out+0, +8, +0x10, +0x18. So every value must be a valid int32. That is a width
  fact and **not** a units fact: it rules out handing back this game's 3.14 GB as one positive signed
  32-bit number, and says nothing about whether the driver counted bytes, kilobytes or pages (first
  written here as though it ruled out bytes, corrected 2026-11-30). The helper's own path is a virtual
  call through slot `0x50` whose `nn::Result` is checked against `0x1000`; what the four numbers mean to
  a real driver is not established here, and with no consumer in the game there is nothing to infer it
  from. Hence the decision for the hook: **four 64-bit zeros**, documented as information the replaced
  driver does not have, rather than plausible figures derived from the host's heap.
  `nv::DumpGraphicsMemoryInfo` (`sdk+0x246338`, 24 bytes) calls `sdk+0x24a590`, which reads the same
  singleton, so it crashes identically **four bytes after** the call that crashes now.
- **Second boot, with the two `nv::` readers hooked (2026-11-30).** The null dereference is gone and the
  game goes much further, then dies differently and with a name: `die()`, SIGABRT, exit 134, 0.9 s. It
  reached **Metal device Apple M5 Pro**, a swap chain of 3 textures at 1920x1080 format 0x25, the present
  thread at 60 Hz with a time-constraint policy, then `audren`'s `OpenAudioRenderer` (48 kHz, 240 samples
  per frame, 55 mix buffers, 11 submixes, 328 voices, 1 sink, 11 effects), `OpenAudioOut`, `Start` and the
  render thread. Still no frame presented. The crash is on the render thread:
  `abort → render_once+0x1450 → render_main`, and the host said why:
  `FATAL audren: missing SDK symbol _ZN2nn2os12SdkMutexType4LockEv`.
- **That one is an ordering defect in our own host, not a missing feature.** `runtime/host/hle_audren.c`'s
  `render_once` resolves `nn::os::SdkMutexType::Lock/Unlock` with `gsym`, which `die()`s when the symbol
  is absent, and only *afterwards* calls `update_lock()` — the routine that reads the SDK's own
  `AudioRenderSystem::Update` prologue to see which lock pair it really calls, and which would have
  chosen the other one. **SDK 3.5.1 exports no `SdkMutexType` at all** (`--find SdkMutex` on its `sdk`
  returns nothing); it exports `nn::os::LockMutex(MutexType *)`, `UnlockMutex`, `TryLockMutex`,
  `InitializeMutex` and `FinalizeMutex`. The file's own table of layouts starts at SDK 4.4.0, where
  `LockMutex` sits at +0x1d0; 3.5.1 is older than every entry in it. Note also that the fallback offset
  is `gen20 ? 0x2d0 : 0x1f0`, the SDK 16 value, which this file already records as having "wrote a lock
  word into another field" when taken for everything — so for this game the offset has to come from
  `update_lock()` measuring it, with no silent fallback.
- **The prologue, read (2026-11-30).** `nn::audio::server::AudioRenderSystem::Update` is at `sdk+0x188054`
  and its first instructions settle it: `+0x20 mov x20, x0` (`this`), `+0x24 add x19, x20, #0x1f8`,
  `+0x28 mov x0, x19`, `+0x44 bl PLT:nn::os::LockMutex(nn::os::MutexType *)`. So this game's update lock
  is an **`nn::os::MutexType` at +0x1f8** — a different family *and* a different offset from the +0x1f0
  `SdkMutexType` the fallback would have taken. `update_lock()` reads this correctly; it was simply never
  reached. Fixed by `resolve_update_lock()` in `hle_audren.c`: the offset is measured first, only the pair
  the measurement names is resolved (with `guest_sym`, so a missing symbol is a NULL and not a `die()`),
  and a prologue that cannot be read is a stop — there is no `+0x1f0` to fall into. `t_audren_lock.c`
  runs the production routine over the card's own 24 prologue words.
- **Third boot (2026-11-30): the game draws.** 60 s of the 60 s allowed, exit 0 on our own SIGTERM,
  `FATAL 0`, no unimplemented import called, and **six `[RED]` lines** — see the correction below; the
  report first said zero, and that was this agent's instrument, not the log. **3,360 frames presented, the first at t=0.831 s.**
  The log carries the measurement: `audren: AudioRenderSystem in the SDK 16 layout (update lock
  nn::os::MutexType at +0x1f8, measured off the Update prologue)`. The renderer ran for the whole minute.
  Two save commits were written.
- **And every one of those frames is black.** Not a judgement of a picture — a measurement. The host
  writes its own PNGs from the presented texture (`dm_gfx_shot_at`, `DM_NVN_SHOT`), so this needs no
  screen capture. Six frames were taken across two further runs — frames 60, 300, 900, 1,800 and 2,700
  (t ≈ 1 s to 45 s) plus one at t ≈ 5 s in a separate session — and **all six are byte-identical**
  (sha256 `36cad8a92368458a…`, 27,329 bytes each). Decoding one gives 2,073,600 pixels of exactly
  (0, 0, 0): per-channel min 0, max 0, mean 0.00. The rest of the log agrees: a steady 16.67 ms frame at
  60 fps whose **GPU time is 0.06 ms p50 / 0.07 ms p95** from frame 600 to frame 3,300, with 58 distinct
  NVN functions and 241 calls per frame and only 12 texture uploads (0.1 MB) in the whole run. So the
  game loops, submits and presents — it is not hung — but nothing it draws reaches the screen. **That is
  the next block**, and it is where this port stands: no crash, no picture.
- Measured and *not* evidence, lest it be read as one: the `brightness -1.00` on the on-screen row is
  `dm_brightness_now()`, a weak stub returning −1 for the *display's* brightness. It says nothing about
  the frame.
- **And the log says why, in six lines this agent's own report hid.** Subsystems put their tag between
  `[dm] ` and the keyword — `MLOG` writes `[dm] [nvn-mtl] `, and the `nvn` / `aoc-timing` / `mem` layers
  carry theirs in the format string — while `boot_report.py` anchored on the keyword coming straight
  after `[dm] `. So `[dm] [nvn-mtl] [RED] ...` matched nothing and the report printed `[RED] lines: 0`
  over a log that had six. `MDIE` would have been lost the same way (`[dm] [nvn-mtl] FATAL ...`). Fixed
  2026-11-30: every anchor takes the tag chain and prints the tag. The first and second boots really did
  have none; only the third's zero was false.
- **The six lines, and the lead they give.** Five shaders the host could not map —
  `8f8eab868b7515ae`, `325f8767a56be739`, `24344858e2453d06`, `4a9827c6eb662959`, `cc9d85b6133b41e5` —
  each as `shader <key> is not in the shader map`, plus **`program has no vertex shader (or it is not
  mapped)`**. None of the five is in `shader_map.tsv` (checked by key; the map has 997 entries, built
  from the BNSH / BAHS / GLSLC in RomFS and `main` by `dm/gfx/tools/shader_split.py`), so they come from
  somewhere that extraction did not look. A program with no vertex shader cannot draw, and the run
  created only 3 pipelines and loaded only 4 metallibs in the whole minute. That is the lead, and it
  outranks the general hypotheses this agent listed first.
- **E-BLACK-1 (2026-11-30): the five shaders are the game's own run-time compiles, and they are the
  whole of the picture.** Three measurements, two bounded windowed runs, no code changed.
  1. **Captured.** `DM_NVN_SHDUMP` (`boot-6-shdump`, 25 s) wrote all five as `<key>.ctl` + `<key>.code`.
     Each `.ctl` is 0x880 bytes with the control magic `0x98761234`, each `.code` a graphics code area
     (`0x12345678`): **one vertex shader** (`8f8eab868b7515ae`, 0x200 bytes of code) and **four pixel
     shaders** (`325f8767a56be739`, `4a9827c6eb662959`, `cc9d85b6133b41e5` at 0x200, `24344858e2453d06`
     at 0x100). Recomputing `sha256(control[:0x880] + code)[:16]` on the files reproduces all five keys,
     so the host's key is right and the absence from the map is real, not a hashing mismatch.
  2. **Provenance, proven rather than inferred.** A second run with `DM_GLSLC_CAPTURE`
     (`boot-7-glslc`, 20 s) captured **7 outputs the game's own GLSLC compiled at boot**, and running
     `shader_split.py`'s own `glslc_shaders()` + `skey()` over them gives **all five missing keys, byte
     for byte** (plus `801a8242326d37fd` and `4ebb90a8d0ce4166`, compiled but not used in the first 25 s).
     So they are in **no game file at all**: they are the KTGL built-in 2D shaders compiled at run time
     from the GLSL sources in `main` (see the Shaders section above). `shader_split.py` never saw them
     because it scans RomFS and `main` for compiled *outputs* (BNSH / BAHS / GLSLC magics) and reads a
     capture folder — `<version dir>/glslc_capture` or `DM_GLSLC_CAPTURE` — that was never made for this
     game. This is the documented Fire Emblem: Three Houses case on the same engine (`hle_glslc.c`), and
     the port inherited the reader for it without ever running the capture.
  3. **What the draws do, from `DM_NVN_PASSDUMP=600-601` with `PASSDUMP_ALL` on the same run.** A steady
     frame is three render passes and **five draws, and all five are dropped**: ten `Z` lines across the
     two frames, every one of them `draw skipped: no render pipeline (vertex - fragment -)`, and **not a
     single `d` row** — zero draws reach Metal. Both stages read `-`: the program has neither a mapped
     vertex nor a mapped pixel shader, which is also why `program has no vertex shader (or it is not
     mapped)` fires (`pso_get_` returns nil, `nvn_mtl.m:4284`). The colour target is `c0 ser=1 fmt=70
     1920x1080`, `C … cleared to 0,0,0,1`, then loaded by the next pass and never written. Three textures
     are bound to the fragment stage (`ser=83`, `337`, `336`) and never sampled by anything.
  **Verdict: 10 of 10 draws lost, 100% of the steady frame.** The clear to (0,0,0,1) is the only thing
  that touches the presented texture, which is exactly the byte-identical all-black PNG and the 0.06 ms
  p50 GPU time already measured. The five shaders explain the black screen completely — nothing else is
  needed to explain it, and nothing else is drawing.
- **What E-BLACK-1 does not establish**, said plainly because the measurement invites the opposite
  reading: these five shaders are KTGL's **2D built-in path** (a screen-space quad times a texture), so
  what they would draw is a boot / loading screen, not the game. Earlier frames did create 3 pipelines
  and load 4 metallibs from the 997-entry map, so mapped shaders were used before frame 600; by frames
  600 and 601 the only draws left are these five. Mapping them will make the port show *that* screen —
  it is no evidence that the game logic advances past it, and none that the 3D scene renders or that
  60 fps survives real work. `aoc-timing` still reports **0 updates** for the whole minute, which was
  recorded here as a separate open question — wrongly: E-INPUT-1 below measured that it reads a state
  page this game's build does not have, so it can never move whatever the game does.
- **And the build had already said it, on 2026-11-29, in a log nobody opened.**
  `build/logs/shader_split.log` line 1: `[RED] main holds GLSL sources and imports glslcCompile, but
  there are no captured GLSLC outputs in …/extract/v65536/glslc_capture: the shaders the game compiles
  at run time will have no translation`. Line 3 of the same file: `shaders: 997 (compute 29, geometry 2,
  pixel 606, vertex 360); sources data 921, main 76`. **997 + the 7 run-time compiles = 1,004**, which is
  exactly nxnative's published figure that the Shaders section above recorded as not lining up — so the
  gap was these seven all along. Two lessons, both this agent's: the boot report reads the run's log and
  nothing reads the build's, and a `[RED]` written at build time is as much evidence as one written at
  run time. The directory the build names, `build/extract/v65536/glslc_capture`, is where the capture
  belongs for the next story.
- **E-BLACK-2 (2026-11-30): the seven are in the package, and the screen is no longer black.** The
  capture `hle_glslc.c` wrote was placed at `build/extract/v65536/glslc_capture` (7 files, each whole by
  the build's own rule: magic `0x19866891` and the length at +0x44 equal to the file size), and the
  extraction's pin still verifies with it there — `inspect()` reads only `ExeFS/`, `RomFS/` and
  `romfs_manifest.tsv`, and still reports 8,698 files / 13,690,128,104 bytes against the pinned manifest.
  Then the port's own shader phase (`build_hwde.py --phase shaders`):
  - **The split: `shaders: 1004 (compute 29, geometry 2, pixel 612, vertex 361); sources data 921,
    main 76, other 7`**, and the `[RED]` about the missing capture gone. 997 + 7 = 1,004, the prediction
    and nxnative's figure. The key diff against the old table is exactly the seven added, none removed
    and none changed; the new rows are `vs_other.bin` (1 vertex, `8f8eab868b7515ae`) and `ps_other.bin`
    (6 pixel, the other four of the five plus `801a8242326d37fd` and `4ebb90a8d0ce4166`), which is the
    `ps_other / vs_other` the profile's own note had always said they belonged in.
  - **The libraries: `1,004 of 1,004 shaders ready (997 from the cache)`** — the seven compiled, the rest
    untouched; `b-37275f7782d0/` went from 3,745 to 3,767 files.
  - **The boot (`boot-8-mapped`, 25 s, windowed): `[RED] lines: 0`, `FATAL: 0`, 0 unimplemented imports.**
    Metallibs loaded went 4 → **9**, pipelines created 3 → **7**.
  - **The draws, same frames as before (`DM_NVN_PASSDUMP=600-601`, `PASSDUMP_ALL`): 10 `d` rows and
    0 `Z` rows** — the exact inverse of E-BLACK-1's 0 and 10. Every draw reaches Metal. They also say what
    the picture is: every one binds vertex `8f8eab868b7515ae_b` (the screen-space quad) with fragment
    `24344858e2453d06_b` (`vc=6`, one quad), `4a9827c6eb662959_b` (`vc=54`, 9 quads) and
    `cc9d85b6133b41e5_b` (`vc=270` and **`vc=6966`, 1,161 quads**) — a wall of glyph quads, i.e. a text
    screen.
  - **The pixels, measured not eyeballed.** Five frames (60, 300, 600, 900, 1,200) decoded by hand:
    1920x1080, **237,450 non-black pixels each (11.45%)**, max per channel (255, 234, 191), mean
    (24.11, 20.85, 14.77). Against E-BLACK-1's six byte-identical frames of 2,073,600 pixels at exactly
    (0,0,0), that is the black screen resolved. The five frames are *not* byte-identical any more (five
    different SHA-256s, mean moving 24.10 → 24.11), so something on it moves, slightly.
  - **GPU time 0.06 → 0.24 ms p50** (p95 0.26, max 0.26), frame time p50 16.66 / p95 16.81 ms against
    16.67 / 21.79 before, 299 of 300 frames on screen, 5 draws per frame. The host is drawing, and
    cheaply, because a text screen is cheap.
  **Still open, and not touched by this**: nothing here shows the game's own logic advancing past this
  screen; the 60 fps is 60 fps of a 2D text screen, not of the game; and the picture itself is for the
  owner to judge — this agent cannot see a screen and did not try to. This bullet cited `aoc-timing`'s
  **0 updates** as the ground for the first of those; E-INPUT-1 below retired that reading — the counter
  measures nothing in this build — and answered the question another way.
- **The build defect E-BLACK-2 exposed and did *not* fix.** The capture had to be placed by hand because
  the donor build's strict path has no capture step: `build_ipa_from_nsp.py`'s `extracted_main()` — the
  `--extracted` path this port uses, and the one `build_hwde.py` calls — goes straight from `rewrite()`
  to `split_shaders()`, while `capture_glslc()` is only reached from the full NSP `main()`. Measured, not
  guessed: `profile_guess.build_sources()` on this extraction returns **`glslc_capture: True` — "main
  holds 11 GLSL sources and calls glslcCompile in subsdk0"** — so the full path would have run it. A
  clean rebuild in a fresh work folder would therefore lose the capture and go back to 997 and a black
  screen. That is a copy adaptation of its own (`third_party/nxnative/build_ipa_from_nsp.py`, declared
  and re-pinned), and it is a story, not a footnote.
- **E-INPUT-1 (2026-11-30): the game reads the controller, acts on it, and walks into the movie
  decoder.** Run `input-1-difficulty`, 60 s windowed, the E-BLACK-2 package untouched (host
  `59a46fc8bb3cb4e0…`, the 1,004-row map), `DM_KEYS=f600:Left,f700:Up,f800:Down,f900:A,f1400:A,f2100:A`
  with `DM_HID_LOG=1` and shots at eleven frames. Frame-numbered steps, not seconds, so a busy machine
  cannot drift them off the screen they were aimed at.
  - **Input reaches the guest: 10 `hid state` lines, two per press** — the press and its release — at
    exactly frames 600, 700, 800, 900 and 1,400, the frames the steps asked for. `sampling` goes
    66141 → 66441 between frames 600 and 900: **300 samples in 300 frames, one read of player 1 per
    frame.** The game is polling the pad every frame and getting the buttons. The sixth step (f2100)
    never fired because the host was already gone.
  - **It acts on the press.** Non-black pixels per frame, decoded by hand from each PNG's own IDAT:
    237,450 at f596, f606, f706 and f806 — so the three direction presses changed nothing measurable —
    then **237,583 at f906**, right after the A at frame 900, and **230,650 at f960, f1050 and f1200**,
    identical across those three to the second decimal of every channel mean. About 6,900 pixels of the
    screen went away and stayed away. What that is, the owner judges; this agent cannot see a screen.
  - **And then it advances.** After the second A (frame 1,400): **f1406 has 0 non-black pixels**,
    **f1500 is 99.19% non-black, mean (226.49, 223.56, 224.54)** — an almost entirely white picture, the
    only one of the run — and **f1800 is black again**. The NVN work falls away with it:
    `frame 1500: 58 functions 201 calls`, `frame 1800: 19 functions 25 calls`.
  - **The wall it hit, with a name.** At 31.3 s: `CRASH sig=11 addr=0 pc=0 lr=h_movie_Configure+0x324`
    — a call through a null pointer, with a fourteen-deep guest backtrace. The log's last functional line
    is `[movie] RegisterClientEvents: 0x70be2de2c0 …`, and **the whole log holds no `[movie] decoder …`
    line**, so no constructor take-over ever fired. The game's `main` carries exactly one:
    `_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE` — **two arguments**, no mode and no
    priority. The host takes over the four-argument form (SDK 5) and the three-argument one (SDK 4) and
    nothing else, so the SDK built its own decoder, `self[1]` was never ours, `md_syms()` never ran, and
    `Configure`'s first `G.find_buf` went to address 0. `hle_movie.c:502` already describes this exact
    failure for Dark Souls Remastered — *"without this take-over the SDK built its own decoder and the
    host's Configure read it as a host one (a call through a null pointer)"* — so what this file carried
    as nxnative's untested finding about the SDK 3 constructor is now measured here, in this game.
  - **`aoc-timing` was the wrong instrument, and that closes it as an open question.** It printed
    `0 updates` in all six of its 300-frame reports while the game demonstrably advanced. It reads a
    patched state page: `aoc_timing.c` takes `dm_fps_state`, `hle.h:55` says that is "NULL when the build
    has none", and `loader.c:218` sets it only from a module's `fps_state_off`, which this game's rewrite
    has no page for. For HWDE the counter cannot move. It was never evidence about this game's logic, and
    three stories' worth of notes here treated it as if it were.
  - What this does **not** establish: whether the three direction presses were ignored or simply moved
    nothing on that screen; anything about the movie once the constructor is taken over; and nothing
    visual at all — the eleven PNGs are in `validation/input-1-difficulty/` for the owner. One more
    figure worth carrying: at frame 1,500 memory was `resident 3055 MB, GPU allocated 1548 MB`, with
    **`headroom to the system memory limit none`**.
- **What E-MOVIE-1 has to do, read out of the game before writing a line of it (2026-12-01).** All of
  this is static reading of `subsdk1.patched.bin` and `s2-abi/main.bin`; nothing was built or run.
  - **`DecoderMode` does not exist in this game.** Zero occurrences across `main`, `sdk`, `subsdk0` and
    `subsdk1`. SDK 3.5.1's `movie::Decoder` takes `(DecoderType, DecoderOutputFormat)` and nothing else,
    so there is no mode to read from the SDK: the host's fourth argument has to be *derived*, and what
    forces the derivation is the format, below.
  - **`DecoderType` matches the host exactly.** `DecoderImpl::DecoderTypeToMime` (`subsdk1` 0x2dbf8c) is
    a jump table at 0x4fa890 over types 1–5, anything else "unknown": **1 `video/avc`, 2
    `video/x-vnd.on2.vp8`, 3 `video/x-vnd.on2.vp9`, 4 `audio/mp4a-latm`, 5 `audio/vorbis`** — the same
    numbering as `MD_TYPE_AVC 1 / VP9 3 / AAC 4 / VORBIS 5`. The type passes through unchanged.
  - **`DecoderOutputFormat` does *not* match, and this is the substance of the fix.**
    `DecoderImpl::GetOutputBufferSize` (0x2dcde8) sizes the output arithmetically per format: format 3
    gives `w·h + 2·(w/2 · h/2) + 0x40` (**NV12**), format 2 gives `w·h·4 + 0x20` (**ARGB**), format 1 a
    fixed 32,800 (**PCM16**). The host has `MD_FMT_PCM16 1` (matches), `MD_FMT_ABGR 3` and
    `MD_FMT_NV12 4` — so **passing the game's format through would make the host read its NV12 as ABGR**
    and then refuse the decoder, because the host only accepts ABGR with `MD_MODE_TEX`, the mode this SDK
    has no concept of. The take-over must translate: SDK 3's 3 → `MD_FMT_NV12`, 1 → `MD_FMT_PCM16`, and
    2 (ARGB, which this game never asks for) gets a `[RED]` rather than a guess.
  - **What the game actually asks for.** The constructor is imported once (`.dynsym` index 256, JUMP_SLOT
    at 0xc21260, stub 0x6016b0) and called from two sites, both inside the function the crash's
    `main+0x5cc370` belongs to: **0x5cc2d0 audio** and **0x5cc338 video**. Both are *branch joins*, so
    neither argument is a constant: the audio type is 4 (AAC), 5 (Vorbis) or 0 depending on the file, the
    video type 1 (AVC) or 2 (VP8), with formats 1 and 3. Which pair runs is decided by the file, and the
    files settle it: **all 69 movies in `RomFS/movie/` are MP4, every one declaring `avc1`** (`KT_LOGO.mp4`
    carries an x264 banner; `STG15.mp4` is the one with a short brand list and is `avc1` too), with `mp4a`
    audio. So the live pair is **video (1, 3) = AVC to NV12 and audio (4, 1) = AAC to PCM16, both CPU
    buffers** — and both of those host paths already exist (VideoToolbox in `hle_movie_avc.c`,
    AudioToolbox for AAC).
  - **One thing that would have no decoder if it ever came up**: VP8. `runtime/third_party/libvpx/README.md`
    line 10 configures libvpx `--disable-vp8`, and `nm` finds **0** `vpx_codec_vp8_dx` symbols in
    `runtime/host/gen/vpx/libvpx.a` against 2 for VP9. No file in this game's RomFS is VP8, so it is a
    note, not a blocker.
  - **A mistake of this agent's, caught before it reached a plan.** The first pass read the call sites
    with a backward scan for the nearest immediate into w1 / w2 and reported the video decoder as a
    constant type 2, i.e. VP8 — which would have made the story about building a VP8 decoder. Both sites
    are branch joins, so the nearest immediate is whichever path happens to fall through, not the
    argument. Only the disassembly shows that, and the `.mp4` headers show which branch the game takes.
    A register scan is not a read of the code.
- **Open, found in that same boot and not fixed here: audren's counters never reach their log
  thresholds.** After "render thread started" and the layout line, a full minute carries no
  `audren: rendered N frames` (fires at capture 200) and no `render time mean ...` (every 2,000 renders).
  That bounds the run at **under 2,000 renders and under 200 captures in 60 s**, against the ~12,000 a
  5 ms frame would give — and that is the whole of what the log shows. It does **not** show the thread
  parked waiting for the output: `render_main` starts with `nfree = NBUF` (four free buffers), so its
  `while (!nfree)` wait is skipped and it can render four frames before any release ever arrives. An
  earlier note here claimed the silent sink's "no release event" explained it; that was an inference the
  evidence does not carry, corrected 2026-11-30. Counting renders needs a counter read, not a log line.
  This run was also made without `--audio`. Nothing was changed for it.
- The boot got this far, measured from the log: `nnosInitialize`, `nninitInitializeSdkModule`,
  `nninitStartup` (heap 3.14 GB of a 3.25 GB region), the four modules' `init_array` (42 / 5 / 46 / 103
  entries), `nnMain`, `oe::SetPerformanceConfiguration` twice (ignored), 0 add-on contents, RomFS mounted
  read-only. The front end came up — drawable 2560x1440 — and the null device reports 537 NVN names, 420
  implemented, 117 to the red-reporting stub. `stubs=0` were hit.
- The memory layout is unverified against a running game.
- The RomFS is now unpacked (2026-11-29, 8,698 files / 13,690,128,104 bytes) and checked against the
  pinned manifest within the scope stated above, but **no file inside it has been parsed**, and the
  bodies past each file's first 32 bytes are not verified against anything pinned.
- Whether `subsdk1`'s movie library needs the SDK 3 constructor take-over is no longer a premise:
  E-INPUT-1 measured it, and **E-MOVIE-1 fixed it** (below). The game has only the two-argument
  constructor; until 2026-12-01 nothing took it over and the host crashed in `h_movie_Configure` the
  moment the game started its opening movie.
- No audio path was exercised.


## E-MOVIE-1: the SDK 3 constructor take-over, and what the game did with it (2026-12-01)

Session `validation/movie-1-sdk3`, host `04e3d5f338fe173e`, source `c3ca7c74d116` plus this story's change.
Same presses as E-INPUT-1 (`f600:Left,f700:Up,f800:Down,f900:A,f1400:A,f2100:A`), 90 s, **with a window**.

**The change.** One take-over added to `runtime/host/hle_movie.c`, for
`_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE`. It passes `DecoderType` through
unchanged (1 AVC / 2 VP8 / 3 VP9 / 4 AAC / 5 Vorbis in both the SDK and the host), **translates**
`DecoderOutputFormat` (SDK 3: 1 PCM16, 2 ARGB, 3 NV12 → host: `MD_FMT_PCM16` 1, `MD_FMT_NV12` 4; ARGB is
refused with a `[RED]`, not guessed at), and passes mode 0 because SDK 3 has no `DecoderMode` to read.

**What the run measured.**

- **No crash.** The host ran the full 90 s and was shut down by our own SIGTERM: `FATAL: 0`,
  `[RED] lines: 0`, 0 unimplemented imports, 4,920 presents. E-INPUT-1's run died at 31.3 s on SIGSEGV
  in `h_movie_Configure`.
- **The hook fired with the translated pair**: `[movie] decoder 0x70be2defc0: type 1 output 4 mode 0
  priority 0` — the host's NV12, not the game's 3. End to end the SDK agrees: its own
  `GetOutputBufferSize → 1382400 (1280×720)`, which is 1280·720·1.5, the NV12 size.
- **The movie decoded**: `AVC: VideoToolbox decoding 1280×720, profile 77, reorder depth 4`, then
  `Configure: MediaData width 1280 height 720`, `Start`, and at the end
  `323 packets in, 315 frames out; decoded 319 packets, average 1.42 ms per packet, longest 57.73 ms`,
  followed by `Stop` and a clean destruction.
- **The game created exactly one decoder: the video one.** No AAC decoder was constructed in this run, so
  the audio half of the translation (format 1 → PCM16) is exercised by `t_movie` and not yet by the game.
- **Where the movie sits in the frame numbering**: the decoder is built just after presented frame 1800
  and destroyed just after 2100. `f1900.png` and `f2000.png` fall inside that window, and they are the
  **title screen over a moving background** — Hyrule Warriors Definitive Edition, "Press Any Button",
  amiibo / Language Settings — with the background changing between the two (castle wall and sky at 1900,
  grass and arrows at 2000). Clean image, no colour swap, no tearing or blocking: 99.99% non-black, full
  0–255 range, means 99.27/109.69/102.85 and 113.04/128.61/89.51.
- **After the movie, the main menu.** The third A (frame 2100) left the title screen, and `f2200`,
  `f2400`, `f2700`, `f3000` and `f3300` are all the **Select Mode** menu — Legend Mode, Free Mode,
  Adventure Mode, Challenge Mode, My Fairy, Gallery, Settings — rendered whole, at
  99.95% non-black and a mean stable to two decimals across 1,100 frames (136.4 / 118.1 / 72.7).
  NVN work per frame goes 19 functions / 25 calls at 1800 (the movie), 66 / 410 at 2100, then
  58 / 1,068 from 2400 on.
- Input is unchanged and still arrives: 10 `hid state` lines at frames 600, 700, 800, 900 and 1400, plus
  two at 2100 — all six scripted steps fired this time, where in E-INPUT-1 the crash came first.

**What this does not establish.** Nothing about sound (the run was made without `--audio`, and the game
built no audio decoder). Nothing about the rest of the movies: one of the 69 files in `RomFS/movie/`
played. Nothing about frame pacing — the run presents at about 55 fps with the display link reporting
p50 83 ms from the game's enqueue to the target display. And nothing about any screen past the main
menu: no mode was entered.

**Tests added with the change.** `tests/test_s3_movie.py` (5 tests) reads the game's `main` and asserts
the hook's mangled symbol is exactly the one the image carries, that neither SDK 4 form is there, and
that `DecoderMode` appears nowhere — the reason the hook passes mode 0 rather than reading one.
`runtime/host/tests/t_movie.c` (33 checks) builds the host decoder for (AVC, NV12) and (AAC, PCM16),
asserts the translated type, format and mode on the host object and that the SDK's accessors are
resolved (so `Configure` is no longer a call through null), then destroys it by D1, D2 and D0 and
asserts every method afterwards returns the SDK's failure code instead of crashing.

## play-1-audio: sin sonido y parón tras el skip (2026-12-01)

Sesión `validation/play-1-audio`, mismo host `04e3d5f338fe173e`, con ventana y `--audio`, **sin pulsaciones
programadas**: la jugó el dueño con su mando. Salida limpia (cerró la ventana), `FATAL: 0`, `[RED] lines: 0`,
0 imports sin implementar, 556 líneas de log, 55,6 s. Dos películas decodificadas con el hook de E-MOVIE-1
(`type 1 output 4 mode 0` las dos; 70 paquetes / 62 fotogramas la primera, 360 / 352 la segunda).

**Sin sonido, y el log dice por qué.** La cadena está abierta: `audren: OpenAudioRenderer rate 48000 samples
per frame 240 mix buffers 55 submixes 11 voices 328 sinks 1 effects 11`, `audio #0 OpenAudioOut … real
output`, `audren: render thread started`. El dispositivo se alimenta sin fallos: `device callbacks 4000:
512–512 frames each, 4.0 blocks queued on average, 0 underruns, 0.0 ms zero-padded`. Pero **ninguna de las
tres líneas que el host imprime cuando de verdad renderiza salió**:

- `audren: DeviceSink inputs …` (primera vez que encuentra el DeviceSink en la lista de comandos): 0 veces.
- `audren: rendered N frames, M of them not silent` (en el frame 200 y cada 12.000): 0 veces → **menos de
  200 fotogramas de audio renderizados**, donde 48 s a 240 muestras por fotograma piden ~9.600.
- `audren: render time mean …` (cada 2.000 renders): 0 veces → menos de 2.000 renders.

Tampoco salió el `[RED] audren: no DeviceSink … the game will have no sound`. Así que no es que el sink se
busque y no aparezca: es que esa ruta no se recorre. Lo que el dispositivo reproduce es el relleno del propio
host (`render_main`: si `got` es 0 hace `memset` de 240 fotogramas), que explica a la vez los 4.000 callbacks,
los 0 underruns y el silencio. **La pregunta abierta es si el juego llega a pedir `RequestUpdate` al
renderer**, y `DM_AUDREN_TRACE=1` la contesta: registra las 200 primeras actualizaciones con cuántos
fotogramas se renderizaron entre cada dos.

**El skip sí funciona; lo que viene después se para.** El dueño pulsó A en el fotograma presentado 2376
(`hid state … buttons 0x1 … frame 2376`) y acto seguido el log trae `[movie] Stop` y la destrucción del
decodificador. Es decir, saltar la escena hace lo que debe. Después sólo hay tres fotogramas más (2379) y el
bloque de estadísticas del fotograma 2400 nunca se imprime. `frames.tsv` lo cierra: la última fila es el
fotograma **2383**, con `@gpu_beg_ms 47265.214`, y el proceso siguió vivo hasta los 55,6 s — **8,3 s sin
enviar un solo fotograma** antes de que cerrara la ventana.

**Lo que esto NO dice.** Si eso es un bloqueo o una carga que necesitaba más tiempo: nadie esperó. El host
tiene un perro guardián para exactamente esto, `DM_WATCH_STALL=<segundos>`, que al pararse el progreso
dispara SIGALRM y vuelca todos los hilos del invitado con lo que esperan y su pila — el mismo volcado que
dio la caída de E-INPUT-1. Con él, una carga larga pasa de largo y un bloqueo queda nombrado.

## play-2-trace: una sola actualización de audio, y el juego se para de verdad (2026-12-01)

Sesión `validation/play-2-trace`, mismo host, con ventana, `--audio`, `DM_AUDREN_TRACE=1` y
`DM_WATCH_STALL=45`, jugada por el dueño con su mando. 135,1 s, terminada por el perro guardián
(`exit 142`, SIGALRM). Dos películas decodificadas con el hook de E-MOVIE-1 (100/92 y 440/432 fotogramas).

**El sonido: el juego actualiza el renderizador exactamente una vez.** El trazado completo de la sesión es
una línea: `audren update #1 t=183144573.861 ms, 0 frames rendered since the last update`. Ni una más en
135 segundos. Sin actualizaciones no hay lista de comandos, sin lista no hay DeviceSink, sin DeviceSink no
hay audio: el dispositivo recibe el relleno de ceros de `render_main`, que es lo que explica los 12.000
callbacks sin un solo underrun y el silencio.

**Y el volcado dice quién espera.** El hilo **0x1004**, prioridad 34, está parado en un condvar desde el
tick 0 — 134,2 s, y es apenas su **segunda espera** en toda la vida del proceso
(`waits:condvar addr=0x70d3a0077c … wait #2`, pila `sdk+0x86824 main+0x5ea878 sdk+0x8a8a8 sdk+0x8e958`).
El objeto que espera lleva al lado los parámetros del renderizador en claro: `0000bb80` = 48000 Hz,
`000000f0` = 240 muestras por fotograma, `00000037` = 55 mix buffers, `00000148` = 328 voces. Es el hilo de
audio del juego, dormido desde el principio esperando el evento que el renderizador debe señalar.

**El parón no es un falso positivo.** El guardián sí mide algo real aquí: `crash_watch_frame()` apunta
progreso en cada presentación y `g_watch_pregame` vale 1 y nadie lo apaga en este port. Disparó con
`no progress since second 45`, a los 135,1 s, o sea **la última presentación fue sobre el segundo 90**;
`frames.tsv` lo confirma, última fila fotograma **4576** con `@gpu_beg_ms 89683.268`. El juego presentó
hasta el segundo 89,7 y luego **45 segundos sin un solo fotograma**. Antes ya había habido un aviso
parecido: `display link recovered: stalled 7528 ms … fallback dropped 216 frames (stall #1)`.

**El hilo principal está bloqueado en la misma zona de memoria que el audio.** `0x1001 'main thread' …
waits:condvar addr=0x70d3a01310`, pila
`sdk+0x86448 main+0x5f1c74 main+0x5f1b0c main+0x5f1a00 main+0x5e5598 main+0x5c1f14 main+0x3fdcb0 …`. Su
condvar (`0x70d3a01310`) y el del hilo de audio (`0x70d3a0077c`) caen en la misma región que el work buffer
del renderizador (`0x70d3a07000+0x157000`), y sus puntos de espera (`main+0x5f1c74` y `main+0x5ea878`) están
a 28 KB uno del otro. **Es la pista fuerte, no una demostración**: falta resolver esas dos direcciones en el
desensamblado para decir que el bloqueo del hilo principal es el mismo problema del audio.

**Por qué el renderizador no avanza.** `render_main` llama a `ExecuteAudioRendererRendering` unas 8.500
veces (el dispositivo consume en tiempo real), pero el contador del propio host de procesos de CPU no llegó
a 2.000 y el de fotogramas del sink no llegó a 200. El host reconoció el sistema como **«SDK 16 layout»**
midiendo sólo el cerrojo de update (`+0x1f8`); el resto de los desplazamientos de `AudioRenderSystem`
(dispositivo de render, modo de ejecución, buffer de comandos) se dan por hechos de SDK 16, y este juego es
**SDK 3.5.1**. Es exactamente la forma del fallo que `resolve_update_lock()` ya arregló una vez: medir en vez
de suponer.

**La última captura es del fotograma 3000** (`f3000.png`), antes del parón: la pantalla de capítulo de
Legend Mode, con el castillo de Hyrule y el marco de pergamino. El estandarte del título **está en blanco**.
No hay captura del fotograma del parón (la siguiente pedida era la 6000).

## La ruta del renderizador de audio en SDK 3.5.1, leída (2026-12-01)

Lectura estática de `s2-abi/sdk.bin` y `main.bin`. Nada ejecutado, nada construido, ningún cambio de código.
Corrige mi propia lectura anterior: los desplazamientos `+0x48 / +0x4c / +0xf8 / +0x100` **sólo** se usan en la
rama SDK 20 de `render_once` (cuando existe `GenerateCommand(Span)`), y este juego no la toma. La rama que el
log llama «SDK 16» llama a los getters del propio SDK, así que ahí no se supone nada.

**La ruta, entera.** `nn::audio::ExecuteAudioRendererRendering(AudioRendererHandle)` (sdk 0x17e660) no llama a
nadie por su nombre: `ldr x8,[x0]; ldr x8,[x8,#0x78]; blr x8`, una llamada por la ranura 15 de la vtable. Esa
ranura es `…ImplTemplateBase…_nn_sf_sync_ExecuteAudioRendererRendering` (sdk 0x189394), que hace
`add x0, x0, #0x10` y un `bl` al stub PLT 0x3cda28. La ranura GOT de ese stub (0x915568) está ligada por
JUMP_SLOT a `AudioRendererManagerImpl::AudioRendererImpl::ExecuteAudioRendererRendering`. **Conclusión: la toma
del host sí dispara**, y el puntero que recibe es el mismo `this` que recibiría el SDK, `holder + 0x10`.

**El desajuste demostrado: `impl + 0x60` debería ser `impl + 0x50`.** El cuerpo propio del SDK para ese método
(sdk 0x188a00, 228 bytes) empieza:

```
188a10:  add  x19, x0, #0x50          ; <- el AudioRenderSystem
188a14:  mov  w20, #0x40000
188a1c:  movk w20, #0x299             ; w20 = 0x40299
188a18:  mov  x0, x19
188a20:  bl   0x3cdce8                ; PLT -> AudioRenderSystem::GetExecutionMode
188a24:  cmp  w0, #0x1
188a28:  b.ne 0x188ad0                ; -> devuelve 0x40299
188a30:  bl   0x3c8f08                ; PLT -> AudioRenderSystem::GetRenderingDevice
188a38:  b.ne 0x188ad0                ; -> devuelve 0x40299
```

`hle_audren.c:347` pasa `impl + 0x60`. Los dos stubs están resueltos por sus relocalizaciones, no por parecido,
y los getters son de una instrucción: `GetExecutionMode` es `ldr w0,[x0,#0x260]` y `GetRenderingDevice`
`ldr w0,[x0,#0x264]`. Con la base 16 bytes alta, el host lee los campos reales `+0x270` y `+0x274`. El
`return 0x40299` del host es literalmente el mismo valor que devuelve el SDK en ese rechazo.

**Dónde deja de avanzar: en el rechazo de modo/dispositivo, antes de generar nada.** Eso ocurre antes de
`atomic_fetch_add(&g_renders, 1)`, así que encaja con todo lo medido: ~8.500 llamadas a `exec`, `g_renders` sin
llegar a 2.000, ni una línea `DeviceSink inputs`, menos de 200 fotogramas de sink, y el relleno de ceros de
`render_main` alimentando el dispositivo sin underruns.

**Y el parón es el mismo fallo.** En `main.bin`, los dos puntos de espera del volcado resueltos por sus PLT:

- Hilo de audio, `main+0x5ea874`: `bl` → **`nn::os::WaitSystemEvent`** con `x0 = x19 + 0x430`. Está dormido
  esperando el evento del renderizador. Al volver haría `ldaxr w8,[x19+0xfc0]; add w8,w8,#1`.
- Hilo principal, `main+0x5f1c70`: `bl` → **`nn::os::WaitConditionVariable(x24+0xfe8, x24+0xfc8)`**, en un bucle
  con `nn::os::SleepThread(0x186a0 ns)`.

Mismo objeto: del volcado, la condvar del principal es `0x70d3a01310`, luego `x24 = 0x70d3a00328`; el evento del
hilo de audio estaría en `x19 + 0x430` = `0x70d3a00758` si `x19` fuese ese mismo `x24`, y la condvar interna que
el informe nombra para ese hilo es `0x70d3a0077c`, es decir `+0x24` dentro del `SystemEventType`. **El único paso
no leído directamente es ese `+0x24`**; lo demás sale de las relocalizaciones y del desensamblado.

Así que la cadena es: el host pasa una base equivocada → `ExecuteAudioRendererRendering` rechaza cada llamada
con 0x40299 → el evento del renderizador no se señala nunca → el hilo de audio del juego no despierta y nunca
toca su contador → el hilo principal se queda en su condición. Silencio y parón, un solo fallo.

**El arreglo, cuando toque, se mide, no se cambia un número por otro**: leer el `add xN, x0, #imm` del prólogo
del propio `AudioRendererImpl::ExecuteAudioRendererRendering` antes del primer `bl` a `GetExecutionMode`, igual
que `update_lock()` mide el cerrojo, y parar en vez de usar un valor por defecto si no se puede leer.

## E-AUDIO-1: el desplazamiento medido, y el renderizador produciendo sonido (2026-12-01)

**El cambio.** `hle_audren.c`: `render_system_off()` mide dónde está el `AudioRenderSystem` dentro de
`AudioRendererImpl` leyendo el prólogo del propio `ExecuteAudioRendererRendering` del SDK, y `h_ar_ImplExec`
usa lo medido en lugar del `+0x60` fijo. El lector **sigue el registro**: lleva la cuenta de qué registro
contiene `this + imm`, exige que sea ése el que está en `x0` en la primera llamada, y que esa llamada —
resuelta por su ranura GOT con `plt_target()` — sea `AudioRenderSystem::GetExecutionMode`. Cualquier
instrucción que el lector no modela se trata como si hubiera escrito su registro destino, así que una
instrucción desconocida sólo puede costar una parada, nunca una respuesta equivocada. Un prólogo ilegible es
`die()` con el motivo; no hay vuelta a `+0x60`.

**La medición, en vivo:** `audren: AudioRenderSystem at AudioRendererImpl +0x50 (measured off the
ExecuteAudioRendererRendering prologue)`.

**Y el renderizador arrancó.** Sesión `validation/audio-1-check`, host `32cde76d6b128a12`, 90 s, sin ventana,
con las mismas pulsaciones de E-MOVIE-1. Las líneas que en `play-2-trace` no existían:

```
audren: command headers in the SDK 6 layout (+4 size, +6 command ID, +0x10 enabled), DeviceSink is ID 0x10
audren: no command with ID 0x10 in the command list; the only 0x130-byte command is ID 0xf, taking it as the SDK 4 DeviceSink
audren: DeviceSink inputs 2 (7 8 …) rate 48000 samples per frame 240
audren: rendered 200 frames, 0 of them not silent
audren: rendered 12000 frames, 6730 of them not silent
audren: render time mean 0.08 ms / max 1.00 ms (5 ms budget per frame)
```

**6.730 fotogramas de 12.000 con señal.** Los primeros 200 salen en silencio, que es lo esperable en el
arranque. El coste de render es 0,08 ms de media contra un presupuesto de 5 ms. `FATAL: 0`, `[RED] lines: 0`,
0 imports sin implementar, 4.800 fotogramas presentados en 90 s.

De paso quedó registrado que este SDK no usa el `DeviceSink` con ID 0x10 que el host esperaba por la
disposición de cabeceras: el host encontró el único comando de 0x130 bytes, ID 0xf, y lo tomó como el
`DeviceSink` de SDK 4 — y lo dijo en el log en vez de callárselo.

**Lo que esto todavía NO demuestra.** Que se oiga (esta sesión fue con el sumidero silencioso, nadie
escuchaba) y que el parón de Legend Mode haya desaparecido: esta corrida no entró en Legend Mode. La
hipótesis de «un solo fallo» sigue sin confirmar hasta que el dueño juegue con sonido y pase del punto donde
se detuvo.

**Tests.** `runtime/host/tests/t_audren_sys.c` (10 comprobaciones, regla nueva en el Makefile): mide sobre el
prólogo real de este juego (24 palabras copiadas de `sdk+0x188a00`) y exige `+0x50`; falla si el `add` no
llega a `x0`, si la primera llamada no es `GetExecutionMode`, si algo no modelado escribe `x0`, si el prólogo
está vacío o si falta el símbolo del getter; y el caso ilegible muere con el mensaje, comprobado en un hijo
bifurcado. Banco de host entero verde (25 binarios), suite Python 115 OK.

## play-3-audio: dentro de la batalla, con audio corriendo (2026-12-01)

Sesión `validation/play-3-audio`, host `32cde76d6b128a12` (el de E-AUDIO-1), con ventana, `--audio`,
`DM_AUDREN_TRACE=1` y `DM_WATCH_STALL=60`, jugada por el dueño con su mando. **313,3 s, salida limpia** (cerró
la ventana), `FATAL: 0`, `[RED] lines: 0`, 0 imports sin implementar, **16.560 fotogramas presentados**. El
perro guardián no disparó: no hubo un solo minuto sin presentar.

**Las actualizaciones se encadenan.** Donde `play-2-trace` tuvo una sola línea de trazado en 135 s, aquí hay
las 199 que el trazado registra antes de callarse:

```
audren update #1   … 0 frames rendered since the last update
audren update #2   … 4 frames rendered since the last update
audren update #3   … 1 frames rendered since the last update
audren update #199 … 1 frames rendered since the last update
```

**Y el renderizador produce señal de forma continua**: `rendered 60000 frames, 57739 of them not silent`,
coste 0,08 ms de media contra 5 ms de presupuesto. Quedan 15.605 fotogramas de catch-up (actualizaciones que
no encontraron nada renderizado desde la anterior y rindieron uno en el hilo del juego); no es un defecto,
pero es un número que vigilar.

**El parón desapareció y el juego se juega.** La captura `f15000.png` es **Legend Mode en combate**: Link a
nivel 2, corazones, mapa de fuertes, enemigos en pantalla, el aviso «Destination Icon» y el marcador en
**397 K.O.**. Cinco películas decodificadas por el camino (338, 339, 226, 510 y 215 fotogramas de salida,
entre 1,1 y 2,0 ms por paquete).

Con eso, la hipótesis de «un solo fallo» **queda confirmada**: el `+0x60` por `+0x50` era a la vez el silencio
y el parón, tal como decía la cadena leída del binario — sin señalar el evento del renderizador, el hilo de
audio del juego no despertaba y el principal se quedaba en su condición.

**Lo que sigue sin sellar:** si se **oye** bien. Lo medido es que llega PCM con señal al dispositivo, no que
suene a tiempo ni sin artefactos; eso lo sella el dueño de oído.

**Ritmo, como nota y no como conclusión:** 16.560 presentaciones en 312 s son unos 53 por segundo, con
`p99 17,1 ms` y la mitad de los fotogramas por encima de 16,7 ms. Se crearon 162 pipelines de Metal de forma
síncrona en el hilo de envío, 2.082 ms en total: ahí está el tirón de los primeros segundos de cada escena
nueva, y es trabajo de otra story.

## El tartamudeo, correlacionado fotograma a fotograma (2026-12-01)

Sello de oído del dueño sobre `play-3-audio`: **«se escucha perfecto, sólo un tartamudeo al principio, pero
después de eso fue suave y 100% jugable»**. Con eso la calidad audible de E-AUDIO-1 queda sellada, con esa
reserva.

Los 2,08 s de compilación síncrona de pipelines explicaban trabajo que bloquea, pero atribuirles cada tirón
hacía falta medirlo. Hecho, contra `frames.tsv` de esa misma sesión, cruzando `@frame_ms` con `@pso_new`
(pipelines nuevos por fotograma):

| | fotogramas | mediana | p99 | máximo |
|---|---|---|---|---|
| con pipelines nuevos | 51 | 34,7 ms | 722,6 ms | 722,6 ms |
| sin pipelines nuevos | 16.567 | 16,7 ms | 35,2 ms | 116,6 ms |

Los 162 pipelines se concentran en **51 fotogramas de 16.618**, y el peor compila **54 de golpe en un solo
fotograma de 722,6 ms** (t = 78,4 s). Repartiendo por umbrales:

```
> 50 ms:  17 fotogramas = 11 con pipelines + 6 de mis propias capturas + 0 sin explicar
> 60 ms:  14 fotogramas =  8 con pipelines + 6 de mis propias capturas + 0 sin explicar
>100 ms:   6 fotogramas =  5 con pipelines + 1 de mis propias capturas + 0 sin explicar
```

**Todos los fotogramas por encima de 50 ms de los 313 segundos coinciden con una de las dos cosas**, y
coincidir no es lo mismo que explicar: la asociación es nítida (0 casos fuera de ella) pero esto es una
correlación, no una causa demostrada. Y una de las dos causas es mía: `DM_NVN_SHOT` escribiendo PNG de
1920×1080 coincide con seis de esos fotogramas, hasta 116,6 ms (los fotogramas 1201, 3004, 6005, 9006 y
15008 caen justo detrás de las capturas que pedí en 1200, 3000, 6000, 9000 y 15000). El instrumento forma
parte del tirón medido, y una sesión para juzgar ritmo no debe llevar capturas por número de fotograma.

Quedan **1.432 fotogramas en la banda 33–50 ms** sin pipelines ni capturas. Clasificarlos todos como «los 30
por segundo del juego» era falso, y la columna `@itv` lo desmiente: **922 están en `present interval 2`**, y
ésos sí son el modo de 30 por segundo que el juego pide en películas y en algunas escenas; los otros **510
están en `present interval 1`**, es decir fotogramas que debían durar 16,7 ms y duraron entre 33 y 50. Sobre
el total, **510 de los 15.207 fotogramas a intervalo 1 (el 3,4 %) tardaron más del doble de lo pedido**, sin
compilar pipelines ni escribir capturas. Eso no está explicado por nada medido aquí y es trabajo de una
story de ritmo.

**Sigue sin evaluar:** los 15.605 fotogramas de catch-up. No están demostrados ni inocuos ni dañinos; el
renderizado cuesta 0,08 ms de media y no hubo underruns, pero eso no dice qué pasa con la inicialización de
efectos que el camino de catch-up existe para proteger.

**Lo acreditado y lo no acreditado.** Acreditado: primera batalla alcanzada y jugada durante esta sesión, con
sonido que el dueño califica de perfecto tras un tartamudeo inicial. No acreditado: el juego completo, el
guardado y la recarga, y 60 fps sostenidos.

## Guardado: lo que sí pude probar solo, y lo que no (2026-12-01)

Versión conservada primero: commit `5c5f2e87` en la rama `hwde-reference-eblack2`, con E-MOVIE-1, E-AUDIO-1,
sus tests y esta evidencia. Árbol limpio. **Sin empujar**, la rama sigue sólo en esta máquina.

Copia intacta del guardado del dueño antes de tocar nada, en `~/MacNativeGames-work/hwde/keep/play-3-audio-save`:
`zmha.bin` 252.132 bytes `85abe360…`, `zmhasd.bin` 1.021.744 bytes `b04f3bd7…`.

**Sesión `validation/load-1-save`**: 80 s, host `32cde76d6b128a12`, fuente `5c5f2e87`, arrancada con
`--save-from` sobre una copia de ese perfil. `run.json` declara los dos archivos con los mismos SHA-256 con
los que entraron. `FATAL: 0`, `[RED] lines: 0`, 0 imports sin implementar, salida limpia.

Lo medido:

- **Cero `save commit` en 80 segundos.** En un perfil nuevo (`play-3-audio`, `play-2-trace`) el juego escribe
  dos nada más montar el guardado; con estos archivos ya presentes no escribió ninguno. Es coherente con que
  los leyera y los diera por buenos, pero el host no traza aperturas de archivo, así que **es indicio, no
  prueba**: nada en el log dice «el juego leyó `zmha.bin`».
- **Los dos diálogos de arranque vuelven a salir.** `f400`–`f1300` son byte a byte el primer diálogo (237.450
  píxeles no negros, las mismas medias que en E-INPUT-1) y `f1600` el segundo (230.650). Con el perfil cargado
  el arranque es el mismo que sin él. No sé si es que el juego no guarda esa elección o que no leyó el perfil.
- El resto del camino es idéntico: película y pantalla de título en `f2800` (medias 99,97 / 109,70 / 102,96,
  las mismas que la pantalla de título de `play-3-audio`).

**Lo que NO pude hacer, y por qué.** Terminar la batalla con entrada programada no es viable: de las 554
muestras de mando que el dueño dejó en `play-3-audio`, **448 llevan el stick analógico distinto de cero**, y
`DM_KEYS` sólo da direcciones discretas; y además ganar una batalla de Warriors exige reaccionar a lo que
pasa en pantalla, que es justo lo que un guion ciego no hace. Reproducir sus pulsaciones llevaría al mismo
sitio donde él lo dejó —397 K.O., batalla sin terminar—, no a una batalla completada.

Así que **«batalla terminada → progreso desbloqueado al recargar» sigue sin acreditar**, y necesita al dueño
al mando. Lo acreditado hoy es: el perfil viaja intacto, el juego arranca sobre él sin un solo `[RED]` y
llega a la pantalla de título por el mismo camino.

## Jugado por el agente: `play-5-battle` y `load-2-progress` (2026-12-02)

**Corrección de lo anterior.** Escribí que terminar la batalla «necesita al dueño al mando». Es falso por un
motivo que tenía delante: `DM_CTL` (hle_hid.c) no es un guion ciego, es un bucle cerrado —`shot <ruta>` guarda
el siguiente fotograma presentado y la siguiente línea del fichero es la pulsación que decido después de
mirarlo—. El propio comentario del código lo dice: «mirar una pantalla, decidir, pulsar, mirar otra vez». Con
eso jugué yo la partida. Lo que sigue sin estar acreditado es la batalla terminada, y el motivo es otro.

**Defecto nuevo, y es el que impide cualquier sesión desatendida: con la ventana en segundo plano el display
link deja de entregar.** En `play-4-battle` (ventana sin foco, el dueño en remoto) el host presentó 120
fotogramas y paró: sólo dos líneas `[bootprof] present #1` y `#120` en 200 s, mientras el contador de
fotogramas NVN seguía subiendo a 29,3 fps con 5 draws por fotograma y `[dm] oe focus state → 2`. El juego
simula y el host no presenta, así que no hay captura posible ni prueba visual. **`DM_PRESENT_LINK=0`** (el hilo
de presentación toma su propio drawable, nvn_mtl.c:99) lo arregla por completo: la misma sesión relanzada
presentó a 60 fps sostenidos. Toda sesión sin nadie delante de la pantalla debe llevarlo.

**Sesión `validation/play-5-battle`**: 2.937 s (49 min), host `32cde76d6b128a12`, fuente `76ce6e3d`, con
ventana, audio, `DM_PRESENT_LINK=0`, `DM_WATCH_STALL=300`. Salida limpia, `exit 0`.

- **172.080 fotogramas presentados en 2.937 s = 58,6 por segundo de media** durante los 49 minutos.
- **`FATAL: 0`, `[RED] lines: 0`, 0 imports sin implementar.** 3.188 muestras de mando leídas por el juego.
- **6 `save commit`**: dos al crear el perfil y cuatro durante la partida. El juego escribe su guardado.
- Recorrido: diálogo de estilo de control, logo, título, Select Mode, Legend Mode, salto de la cinemática,
  pantalla de carga, tutoriales, **la primera batalla de Legend Mode («The Armies of Ruin»)**, menú de pausa,
  Mission List, Battle Log, Command, Game Settings en combate, muerte y pantalla de derrota, vuelta al título,
  cambio de dificultad a Easy y segunda entrada a la batalla. **436 enemigos derrotados**, Link a Lv.2.
- **La batalla NO se terminó.** El bloqueo no fue el combate (en Easy la vida se mantenía sobre el 50 %) sino
  la navegación. Escribí aquí que «el stick derecho llega al juego pero la cámara no gira». **Era falso, y la
  prueba está abajo**: mis dos intentos de girar la cámara los hice con Link encajado contra la roca del
  suroeste y contra un muro de piedra, que es justo donde una cámara en tercera persona no puede orbitar
  porque choca con la geometría. Medí el síntoma en el único sitio donde no se puede medir.

**Sesión `validation/load-2-progress`**: 117 s, `--save-from` una copia intacta del guardado que escribió
`play-5-battle` (`~/MacNativeGames-work/hwde/keep/play-5-battle-save`, `zmha.bin` 252.132 B `747623ad…`,
`zmhasd.bin` 1.021.744 B `cb8664db…`). `FATAL: 0`, `[RED] lines: 0`, `exit 0`, 5.880 fotogramas presentados.

Lo que esto sí acredita, y es más de lo que tenía `load-1-save`:

- **El viaje escribir → leer está probado con un valor que sólo escribió la partida.** Durante `play-5-battle`
  puse Difficulty Level en **Easy** y Midbattle Cinematics en **Off** desde el menú del juego. Tras recargar ese
  perfil, Game Settings muestra **Easy** y **Off**. Son datos que no existen en un perfil nuevo (que arranca en
  Normal y On): el juego los escribió en `zmha.bin`/`zmhasd.bin` y los volvió a leer.
- **El arranque cambia con el perfil cargado**: no aparece el diálogo «select your preferred control style»,
  que un perfil nuevo pide siempre, y el fondo de la pantalla de título es otro. El `load-1-save` no mostró
  ninguna de las dos cosas porque aquel perfil sólo tenía las dos escrituras del primer arranque.
- Los dos archivos salen de la sesión con **el mismo SHA-256 con el que entraron** y con **cero `save commit`**:
  el juego los leyó y no tuvo nada que reescribir.
- **Free Mode no abre.** Es coherente: se desbloquea al completar un escenario, y no se completó ninguno. Esto
  da el criterio exacto y comprobable para la prueba que falta: **terminada «The Armies of Ruin», Free Mode
  debe abrirse y listar ese escenario**. Hoy no lo hace.

Resumen honesto: **«batalla terminada → progreso desbloqueado al recargar» sigue sin acreditar.** Lo acreditado
es que el juego escribe el perfil durante la partida, que lo vuelve a leer, que un ajuste cambiado en la
partida sobrevive a la recarga, y que el port aguanta 49 minutos de juego real a 58,6 fps sin un `[RED]`.

### `cam-1-probe`: la cámara sí responde al stick derecho (2026-12-02)

Prueba corta y controlada, como pidió la auditoría: personaje quieto en campo abierto —el puente ancho del
arranque de la batalla, nada más cerrar los tutoriales, sin haberse movido— fuera de menús, y capturas antes
y después. El guardado de entrada es la copia intacta de `play-5-battle`, así que el arranque salta el diálogo
de estilo de control. Medida: el desplazamiento horizontal que mejor casa la franja de fondo lejano
(y 70–170, x 420–1200: cielo y silueta del castillo, por encima de la horda y lejos del HUD y del minimapa),
buscado entre −700 y +700 px.

| entrada | desplazamiento del fondo |
|---|---|
| ninguna, 4 s entre capturas | **0 px** (diff 4,92) |
| `RLeft` 6 s | **−88 px** (diff 20,32 frente a 32,87 sin desplazar) |
| `RRight` 16 s | **+568 px** (diff 55,67 frente a 66,30 sin desplazar) |

Cero sin tocar nada, y signos opuestos para sentidos opuestos: **la cámara gira**. A ojo, las capturas lo
confirman sin ambigüedad: antes se mira el puente de frente con la puerta del castillo al fondo y después el
puente cruza la imagen en diagonal con el muro a la izquierda y la puerta fuera de cuadro.

Dos cosas más que deja la prueba:

- **El juego usa el `GetNpadState` simple, no el historial.** El log con `DM_HID_LOG=2` dice
  `hid state npad 0 style 0x1 buttons 0x400000 sticks 0,0,32767,0 … history 0` en fotogramas consecutivos: lee
  un único estado por fotograma, con `rx` a fondo. El arreglo de las 16 entradas de `GetNpadStates`
  (hle_hid.c:272, el caso de Super Mario Odyssey, mismo síntoma de «cámara que no gira») **no interviene aquí**.
- **Queda abierta la velocidad de giro.** 568 px de fondo en 16 s con el stick a fondo parece lento; a ojo el
  giro es de unas decenas de grados. No tengo con qué compararlo —ni consola, ni una medida del ángulo real—,
  así que lo dejo como pregunta, no como defecto. Los ajustes del juego no lo explican: Controller Settings
  sólo ofrece Rumble, Vertical Controls y Horizontal Controls (ambos en Standard) y Button Settings; no hay
  opción de velocidad de cámara ni nada que la desactive.

Así que la navegación no estaba bloqueada por el port: estaba bloqueada por cómo la conduje yo —tandas de
pulsos cortos del stick izquierdo, que se reorientan contra una cámara que persigue a Link por detrás, y la
consiguiente deriva hasta un rincón del que la cámara ya no podía salir.

### Registro aparte: filas vacías en Mission List

Durante `play-5-battle`, el menú de pausa → **Mission List** dibuja sus siete filas **sin texto** (pergaminos
vacíos) mientras en la misma pausa **Battle Log** y **Command** dibujan el suyo correctamente, con nombres de
posiciones, horas y las condiciones de victoria. Sin esa lista no se ven los objetivos vigentes, que es
justamente lo que hace falta para completar el escenario; tuve que leerlos del Battle Log. **No está atribuido
a ninguna otra causa ni comprobado contra la consola real**: queda como observación propia, pendiente de
investigar por su cuenta.

## Construcción limpia desde cero: `s4-clean` (2026-12-02)

Paso 2 del orden acordado: demostrar la construcción limpia de los 1.004 shaders, **incluida la captura
automática**. Directorio de trabajo nuevo y vacío (`~/MacNativeGames-work/hwde/s4-clean`), las mismas entradas
extraídas (`e1-romfs/extract`, que son ficheros del juego y los verifica el pin), `--phase all` y empaquetado
de la `.app`, desde el commit `0c52fcc0`. **Salió con éxito, exit 0**, en poco más de un minuto:

| fase | tiempo | resultado |
|---|---|---|
| rewrite | 0:06 | main, subsdk0, subsdk1, sdk |
| Mac host | 0:14 | `dmhost` `8327ee70…` (el anterior era `32cde76d…`) |
| shader split | 0:06 | **997 shaders** |
| Mac shaders | 0:40 | **997 de 997 listos, 0 desde la caché** (frío de verdad) |

**El parche sí viaja**: `source/dm/host/front_settings.m` del build limpio contiene `hud_text_style` (3
apariciones), así que el host nuevo lleva el arreglo de macOS 27 y cualquier sesión futura debe usar este
ejecutable, no el del 1 de diciembre.

**Y la respuesta al paso 2 es que no.** Una construcción limpia **no** incluye los 1.004: se queda en **997**,
y los siete que faltan son los que el juego compila en marcha por GLSLC. El build lo dice, en el log que nadie
abre — exactamente la lección que este mismo documento registró el 2026-11-29 y que acabo de repetir:

```
build/logs/shader_split.log línea 1:
[RED] main holds GLSL sources and imports glslcCompile, but there are no captured GLSLC outputs in
…/s4-clean/build/extract/v65536/glslc_capture: the shaders the game compiles at run time will have no translation
```

Lo medido alrededor de eso:

- **`glslc_capture` no existe en el build limpio.** En el viejo hay siete ficheros `.glslc`
  (`08db26f4…`, `13861ef4…`, `1aa9bf45…`, `4d2dd1df…`, `919ce670…`, `aa164522…`, `b5e42b30…`), que escribió
  `hle_glslc.c` durante una sesión y que alguien colocó a mano en `build/extract/v65536/glslc_capture`.
  **No están en el repositorio**: viven sólo en un directorio de trabajo de esta máquina.
- **El hueco es exactamente siete**: `shader_map.tsv` del build limpio tiene 997 entradas y el del viejo 1.004.
  El `pkg` limpio trae seis ficheros y el viejo ocho — le faltan `vs_other.bin` y `ps_other.bin`.
- **El empaquetado no se queja.** La `.app` limpia sale firmada, con 1.725 metallibs, y el log de arriba no
  tiene una sola `[RED]`; la única está enterrada en `build/logs/shader_split.log`. Un `exit 0` aquí no
  significa que el paquete esté completo.
- **Y la semilla de precalentado viaja vacía**: el `pso_manifest.tsv` dentro de la `.app` limpia tiene **0
  filas**, medido ya sobre el paquete y no sólo sobre el repo.
- Aviso aparte del propio build: *«built with this Mac's compilers, not the ones the shaders were tested
  with»* — spirv-cross `ab4e5ea0…` frente a `d9dc197f…` probado, y Metal 32023.922 frente a 32023.921. La
  cadena tolera la diferencia, pero una reconstrucción limpia hoy **no** es byte a byte la probada.

Qué falta para cerrar el paso 2, y es trabajo, no retoque: que los siete `.glslc` tengan un sitio que un
clon limpio tenga, y que la ausencia **falle en voz alta** en vez de salir con éxito. El precedente está en
el repo: `games/dread/scripts/package_dread.py:44` se niega a empaquetar sin su lista de precalentado
(`raise ValueError('shader seed has no warm-up list')`).

**Y esto ya estaba escrito.** El bloque de E-BLACK-2, el 2026-11-30, nombró el defecto y predijo este
resultado con estas palabras: «A clean rebuild in a fresh work folder would therefore lose the capture and go
back to 997 and a black screen». La construcción de hoy confirma la predicción por medida; lo que añade es que
ocurre **de extremo a extremo con paquete firmado y `exit 0`**. Lo que hoy **no** se ha medido es la pantalla
negra: sólo el recuento.

Verificado otra vez al revisar, porque una predicción conviene releerla contra el código y no contra su
resumen: `capture_glslc()` existe (`third_party/nxnative/build_ipa_from_nsp.py:935`) y se llama en una sola
línea, la 1693, dentro de `main()` (`def` en 1522), el camino del NSP completo. `extracted_main()` (1481) —el
camino `--extracted` que usa `build_hwde.py`— va de `rewrite()` directo a `split_shaders()`. Ese fichero **ya
es una adaptación declarada** (COPIES.md), así que conectar la captura es una edición dentro de una adaptación
existente y su re-pin, no una adaptación nueva.

**Corrección de lo que propuse al cerrar la construcción limpia.** Escribí que los siete `.glslc` «tengan un
sitio que un clon limpio tenga», dando a entender meterlos en el repositorio. Está mal y el repo tiene regla
escrita: `docs/how-it-works.md:216` dice que las imágenes del juego, las claves, los guardados y **los bytes
generados del juego no se versionan**, y `docs/first-launch-shaders.md:11` lo repite para la semilla de
shaders. Los siete son contenido derivado del juego: la solución es **producirlos en el build**, no guardarlos.

Consecuencia práctica, para que nadie la pase por alto: hoy **no existe una build que sea a la vez completa y
parcheada**. La única con la captura es el work dir viejo, cuyo host es del 1 de diciembre y no lleva el
arreglo de macOS 27; la parcheada es la limpia, y va corta de siete shaders.

## La captura conectada: `s5-clean` reconstruye los 1.004 sin tocar nada a mano (2026-12-02)

El hueco era una llamada. `capture_glslc()` ya hacía bien el trabajo —perfil desechable, plazo, predicado que
corta en cuanto tiene lo que falta, `BuildError` con las últimas 40 líneas del log si se queda corto— y sólo
se alcanzaba desde el `main()` del NSP completo. Ahora se llama también desde `extracted_main()`, **antes del
split**, que es quien lee la carpeta, y **sólo si el perfil nombra lo que quiere**.

El agujero de fondo era otro y más feo: `glslc_wanted()` sacaba la lista de lo exigido del `shader_map.tsv`,
que es **salida** del build. En una carpeta limpia no existe, así que sólo podía contestar «no hace falta
nada». Ahora lee primero `runtime/games/0100AE00096EA000/glslc_capture.tsv`, una tabla nuestra con los siete
nombres, como ya hacían `vk_capture.tsv` y `gl_capture.tsv` para las otras dos APIs de captura. **Se versionan
los nombres, no los bytes**: los `.glslc` son contenido derivado y siguen fuera del repositorio.

**Construcción limpia en `s5-clean`, directorio nuevo y vacío, medida:**

```
[3/6] GLSLC capture (0:01): 7 shaders in 0:01
[4/6] shader split (0:06): 1,004 shaders
[5/6] Mac shaders (0:39): 1,004 of 1,004 shaders ready (0 from the cache)
```

- **El desglose del mapa coincide exactamente con el de la referencia**, `ps_other.bin` 6 y `vs_other.bin` 1
  incluidos; el build sin captura (`s4-clean`) no tiene ninguno de esos dos paquetes. Misma cuenta en los
  otros seis: cs 29, gs 2, ps_data 574, ps_main 32, vs_data 347, vs_main 13.
- **`build/logs/shader_split.log` ya no tiene ninguna `[RED]`** (antes, la de la captura ausente).
- La corrida de captura **cierra limpia**: su log termina en `graceful exit done (0.000 s)`.

**La comprobación que se añadió, y lo que NO comprueba.** `check_captures_reached_the_map()` hace dos
preguntas distintas en los dos sitios que pueden contestarlas: **por nombre** sobre la carpeta de captura, que
es donde se decide «los siete que conocemos y no siete cualesquiera», y **por cuenta** sobre el mapa, porque
el mapa nombra los shaders por hash de sección de control y no se puede buscar en él por nombre de fichero —
lo que sí se puede es exigir que la captura aporte tantas filas `*_other.bin` como ficheros tiene. **Contar
1.004 es la comprobación débil y a propósito no es la que se hace**: un mapa puede llegar a un número con los
shaders equivocados dentro.

Mi primera versión de esa comprobación buscaba en el mapa la forma `/glslc_capture/<nombre>#`, que es la del
donante y **este juego no usa**: su mapa tiene cuatro columnas y no menciona `glslc` ni en el build viejo ni
en el nuevo. El build limpio ya estaba bien y mi verificación lo declaró roto. Corregida contra los mapas
reales.

**Control negativo, en el producto y no en un test**: `--phase package` sobre `s4-clean`, el build sin
captura, **se niega** — `exit 1`, nombra los siete que faltan y no crea ninguna `.app`. Antes ese mismo
directorio firmó un paquete y salió con 0.

**Y la build limpia se juega.** Sesión `s5-clean/validation/play-6-clean`: `FATAL: 0`, `[RED]: 0`, 4.320
fotogramas presentados, el **diálogo inicial aparece dibujado** y la pantalla de título sale entera, escena 3D
y texto incluidos. No hay pantalla negra.

Queda dicho lo que esto no cubre: el aviso de que los compiladores de este Mac no son los que probaron los
shaders sigue ahí, así que una reconstrucción limpia hoy no es byte a byte la cadena probada.

### La guarda, corregida: ahora liga cada captura con su clave en el mapa (2026-12-02)

La auditoría encontró un agujero real en la versión anterior de `check_captures_reached_the_map()` y lo
reprodujo: comprobaba **nombres** de fichero y **contaba** siete filas `*_other.bin`, así que **aceptaba siete
ficheros vacíos contra un mapa con siete claves equivocadas**. Los siete tests pasaban igual — y uno de ellos
escribía precisamente ficheros vacíos. `s5-clean` no estaba mal; la guarda sí dejaba pasar otro build
incompleto.

Corregida con el lector del propio build: `shader_split.glslc_shaders()` lee cada captura y
`shader_split.skey(ctl, code)` —`sha256(ctl[:ctl_len] + code)[:16]`— da su clave, que es **lo único que liga
una captura con una fila del mapa**: el mapa nombra los shaders por esa clave y por nada más. Los nombres de
fichero no aparecen en él (los siete de la captura son `08db26f4…`, `13861ef4…`, … y las siete claves del
mapa son `801a8242…`, `4ebb90a8…`, …: conjuntos distintos, y por eso buscar por nombre nunca podía funcionar).
El lector se carga desde la copia del work dir, no desde el repo, para que las claves se lean con el código
que escribió el mapa.

Controles, ejecutados contra el build real y no sólo en test:

| caso | resultado |
|---|---|
| `s5-clean` tal cual | **pasa** |
| una clave del mapa sustituida por `deadbeefdeadbeef` | **falla**, y nombra la captura dueña de la clave ausente (`919ce6709763ff7b.glslc`) |
| los siete ficheros con el nombre correcto y vacíos | **falla**: «hold no GLSLC output at all» |
| `--phase package` sobre `s4-clean`, sin captura | **falla**, exit 1, sin escribir `.app` |

El recuento de filas se conserva, pero como lo que es: la comprobación **secundaria**. Era justo lo que dejaba
pasar el caso de arriba. Doce tests en `tests/test_s4_capture.py`, con un lector de pega para que corran en
cualquier clon —las salidas GLSLC reales son contenido derivado y no están en el repositorio— más uno que se
salta si no hay build en la máquina y, si lo hay, pasa la guarda contra las capturas y el mapa de verdad.

### Prueba de arranque sobre la build limpia: `play-7-smoke` (2026-12-02)

Lo que el dueño pidió: ver que arranca y que todo va bien, no terminar la misión. Sesión de 350 s sobre la
`.app` de `s5-clean` —la reconstruida desde cero con su captura automática y con el parche de macOS 27
dentro—, host `ca556ffc2333d99f`, fuente `0d78e86a`, `exit 0`.

- **`FATAL: 0`, `[RED] lines: 0`, 0 imports sin implementar**, 2 `save commit` (el perfil nuevo).
- **19.320 fotogramas presentados** en 350 s.
- **Ritmo estable a 60**: `frame time p50 16.72 / p95 16.96 / max 17.55 ms` sobre las últimas 300.
- **Audio limpio**: 30.000 llamadas del dispositivo, **0 underruns, 0,0 ms rellenados con silencio**.
- Camino completo sin un tropiezo: diálogo de dificultad (se eligió Easy), diálogo de estilo de control,
  logos, título, Select Mode, Legend Mode, salto de cinemática, carga, los dos tutoriales y **la primera
  batalla**, con **141 K.O.** y 9 de 10 corazones tras dos minutos de combate.
- Sigue en pie lo conocido y esperado: `prewarmed and used: 0 / 0 / 0`, con 183 librerías cargadas y **161
  tuberías creadas sobre la marcha**. Es la semilla de precalentado, que es la siguiente historia.

**Corrección del párrafo anterior, el mismo día.** La auditoría acotó tres cosas y tenía razón en las tres;
dos se podían medir, y medidas me desmienten.

- **«Ritmo clavado a 60» era falso.** Esas cifras cubrían las **últimas 300 presentaciones**, unos cinco
  segundos, y resultaron ser un tramo tranquilo. Sobre los **19.392 fotogramas de la sesión entera**:
  `p50 16,68 · p95 33,33 · p99 34,28 · max 85,3 ms`, con **1.221 (6,30 %) por encima de 33 ms**, 6 por
  encima de 50 y ninguno por encima de 100. La mediana sí es de 60 por segundo; el percentil 95 no.
- **Y atribuir los tirones a las tuberías no es que estuviera sin demostrar: está refutado.** De los 1.221
  fotogramas largos, **sólo 5 crearon alguna tubería**. Los 55 fotogramas que sí crearon alguna tienen
  mediana 17,54 ms frente a 16,68 del resto. Las 161 creaciones no explican los tirones de esta sesión.
- Separando por intervalo de presentación, como enseñó `play-3-audio`: de los 1.221, **682 están a intervalo
  2** —los 30 por segundo legítimos del juego, y son 682 de los 971 fotogramas que hay a ese intervalo— y
  **539 están a intervalo 1**. Esos 539 pedían 16,7 ms y tardaron más del doble: **el 2,9 % de los 18.421
  fotogramas a intervalo 1**, repartidos del segundo 97 al 324 y con mediana en el 162, o sea a lo largo de
  toda la partida y no al arrancar. **Sólo 4 de ellos crearon una tubería.**
- Es la misma proporción que en `play-3-audio` (510 de 15.207, el 3,4 %) con otro host y otra build. Queda
  como lo que es: un rasgo reproducible, con causa sin identificar, y **no son las tuberías**.
- Y los contadores de audio dicen que el dispositivo nunca se quedó sin datos, no que suene bien. Lo que
  acredita que suena bien sigue siendo el oído del dueño el 2026-12-01: «se escucha perfecto, solo un
  tartamudeo al principio».

## La semilla de precalentado, sembrada y medida con A/B (2026-12-02)

`runtime/games/0100AE00096EA000/pso_manifest.tsv`, que venía vacío desde el principio, lleva ahora **376
filas: 194 shaders y 182 tuberías**, fundidas por `scripts/pso_seed.py` de cinco sesiones reales
(`play-6-clean`, `play-7-smoke`, `play-5-battle`, `play-3-audio` —la del dueño— y `cam-1-probe`) y
**validadas una por una contra el `shader_map.tsv` construido**: ninguna fila nombra un shader que la app no
tenga. La cabecera nombra cada grabación con su SHA-256. El sembrador y su `pso_skey_layout.m` vienen de
`games/aoc`, que es el donante correcto por medida y no por cercanía —`nvn_pso_skey.h` y `nvn_pso_norm.h` son
byte a byte iguales aquí y allí, y distintos en `games/la` y `games/ss`—, y aun así el layout se lee de la
cabecera **de este juego** en cada ejecución.

**El A/B, con el mismo binario y el mismo guion.** Una sola build (`s6-seed`), dos pasadas que sólo se
diferencian en `DM_PSO_MANIFEST=off`, y el recorrido no conducido a mano sino un `DM_KEYS` por **número de
fotograma** sacado del log de `play-7-smoke`, de modo que las dos hacen literalmente lo mismo. Perfiles
desechables, sin capturas periódicas. Las dos llegaron al fotograma ~12.855 en 236,8 s.

**Lo que la semilla hace, y lo hace del todo:**

| | sin semilla | con semilla |
|---|---|---|
| tuberías creadas sobre la marcha | **150** / 60,5 ms | **1** / 0,2 ms |
| librerías cargadas sobre la marcha | 169 / 43,0 ms | **2** / 2,4 ms |
| precalentadas e **instaladas en caché** | 0 / 0 / 0 | **192 shaders / 181 tuberías** |

**Y lo que NO hace, que es lo que hay que decir igual de claro: en este recorrido no mejora el ritmo.**

| ventana | | p50 | p95 | p99 | max | > 33 ms |
|---|---|---|---|---|---|---|
| sesión entera | sin | 16,68 | 33,41 | 34,60 | 82,9 | 978 (7,6 %) |
| | con | 16,68 | 33,40 | 34,30 | 82,4 | 998 (7,8 %) |
| combate | sin | 16,68 | 16,98 | 17,43 | 22,9 | **0** |
| | con | 16,68 | 17,00 | 17,28 | 22,3 | **0** |

En el tramo de combate **ninguna de las dos pasadas tiene un solo fotograma por encima de 33 ms**, y eso con
39 tuberías construidas en marcha en la pasada sin semilla. Los 352 fotogramas largos a intervalo 1 de la
sesión entera siguen igual en las dos: la semilla no los toca.

Lo que esto acredita, acotado a lo que mide: **en este recorrido y con la caché Metal del sistema caliente,
quitar casi todas las creaciones síncronas no mejoró el ritmo**. 150 construcciones costaron 60,5 ms en total
repartidos en 12.850 fotogramas, 0,40 ms cada una, y así repartidas no empujan ningún fotograma fuera de
presupuesto. **No descarta** que en sesiones anteriores, con otros costes de creación, sí provocaran tirones:
eso sigue sin resolver y no se resuelve aquí. Escribí «las tuberías nunca fueron el tartamudeo» y era más
ancho de lo que sostienen estos datos.

**El límite de esta medida, y es grande**: se hizo con la caché Metal del sistema **caliente**, después de un
día entero de sesiones con estos mismos shaders. Por eso cada tubería costó 0,40 ms. En una instalación nueva
cuestan mucho más —el README de AoC lo cifra en unos 14 s de precalentado con caché vacía frente a 0,1 s con
ella llena—, así que **este A/B mide el caso barato**. Lo que acredita es que la semilla sustituye el trabajo
síncrono por trabajo de arranque, no cuánto se nota en una máquina que ve el juego por primera vez. Eso
necesita una máquina con la caché limpia, y aquí no la hay.

**Dos precisiones sobre cómo leer la tabla de arriba.** El contador que el host imprime como
`prewarmed and used` **no cuenta usos por un dibujo**: se incrementa en `nvn_mtl.m:7231`, cuando el objeto
precalentado se **instala en la caché** (`hm_put_id`). Medido el 2026-12-02 y luego olvidado al redactar esta
misma sección. La prueba de que se usan de verdad es la complementaria, y está en la fila de arriba: las
creaciones sobre la marcha caen de 150 a 1, que es justo lo que no ocurriría si el juego no los estuviera
tomando de la caché.

### El adaptador del Launcher, recorrido de verdad (2026-12-03)

`games/hwde/build.py` corrido sobre `~/MacNativeGames-work/hwde/s7-adapter`, con una extracción ya válida
colocada en `<work>/game/extract` (clon APFS de la de siempre) para que el adaptador tomase su rama de
reutilización. **Salió bien**: dejó `game/` y `build/` separados como se diseñó, el build capturó sus siete
shaders, partió **1.004** y escribió **`HyruleWarriorsDE.app` firmada**, con **376 filas de semilla** y 1.733
metallibs dentro.

Eso acredita el manejo de argumentos, la rama de reutilización, que la ruta de extracción que el adaptador
pasa es la que `build_hwde.py` sabe leer —el fallo que la auditoría encontró— y el empaquetado completo.
**No acredita** las dos cosas que sólo ocurren cuando hay que extraer: la llamada a `extract_hwde.py` con una
tarjeta real y la descarga y verificación de LibHac. Las dos necesitan el volcado y las claves del dueño, que
este agente no maneja.

### Lo que falta para el compartido comunitario, y no es un olvido

Revisando `origin/main` (en `129c078d`) por los tres juegos de referencia aparece el canal real, y HWDE no
está en él. Las apps **suben por HTTPS** (`totk_contrib_upload.h`),
`games/totk/scripts/collect_shaders.py --inbox` funde lo que llega y el resultado se versiona en
`games/<juego>/assets/shader_list.tsv`; la ruta por issues de GitHub se retiró el 2026-11-12 y
`tests/test_contrib_inbox_only.py` impide que vuelva. El goteo es constante: `a92ed700` del 2026-12-02 trae
TotK 18.498 variantes / 92.467 tuberías, Ocarina 16.397 / 44.969, BotW 593 / 28.390.

**Catorce juegos llevan ese cabezal y los catorce están en el runtime de la línea Zelda**
(`third_party/d2r_gfx/gfx/nvn/`); los mismos catorce tienen `assets/shader_list.tsv`. **HWDE no tiene
ninguna de las dos, y `games/aoc` tampoco — pero `games/aocx`, que es AoC rehecho sobre ese runtime, sí.**

Así que de las dos mitades que el dueño pidió, la **precarga está hecha y medida** y el **compartir no**: el
canal está atado a la otra familia de runtime. La semilla de HWDE son 376 filas frente a las 44.969 tuberías
que el inbox trajo para Ocarina en un solo volcado. Dos caminos, y la elección es del dueño: portar la subida
al host de HWDE (cabezal, `assets/shader_list.tsv` y entrar en `collect_shaders.py`), o que HWDE siga el
camino `aoc` → `aocx`.

Otros cambios de main que tocan lo que medimos aquí: `4352aaf7` añade un bloqueo a 45 fps a TotK, BotW,
Ocarina, Bananza y Pokopia, y **`489aa4d4` (#2389)** hace que en el display link una imagen retenida a dos o
más refrescos se mantenga su periodo entero, «so a locked rate no longer stutters in short/long pairs» — que
es exactamente la familia de los fotogramas a intervalo 2 que medí el 2026-12-02.

## 2026-12-03 — Qué separa a HWDE del canal de sombreadores compartido (medido)

Cuatro correcciones a lo que afirmé antes, y la medida que faltaba.

**El espacio de claves sí es el mismo, y lo medí entero.** Copia instrumentada de
`shader_split.py` sobre los 1.004 sombreadores del RomFS + main + capturas (6 s), anotando por cada uno la
longitud del control y el digest con las dos reglas:

| medida | valor |
|---|---|
| sombreadores | 1.004 |
| digests que discrepan entre la regla de HWDE y la del canal | **0** |
| controles en la ventana que separa las reglas, `[0x760, 0x7cc)` | **0** |
| nuestra clave de 16 == prefijo exacto de la del canal | **1.004 de 1.004** |
| claves de 16 que cubren más de un digest completo | 0 |

Reglas comparadas: `shader_split.py:71 ctl_len` (`0x760 <= n < 0x880`) contra
`games/totk/.../nvn_ctl.h:64 ctl_key_update` (`n >= 0x7cc && n < 0x880`). Distribución real de `n`:
979 en `[0x7cc,0x880)`, 25 en `>= 0x880`. Ninguno cae en la ventana que las separa, así que para **este**
juego las dos reglas hashean los mismos bytes.

**Pero los artefactos están truncados.** `shader_map.tsv` sólo guarda `dm_ctl_sha16` (4 columnas, 1.005
filas): el digest completo no está en ninguna parte y sólo se recupera volviendo a correr el split.

**Lo que el auditor acertó, verificado:**

1. **Los nombres no son intercambiables.** `games/totk/scripts/shader_list.py:72`:
   `VARIANT = ^[0-9a-f]{64}-[0-9a-f]{12}_b$`. El nuestro, `8f8eab868b7515ae_b`, es 16 hex sin sufijo: lo
   rechaza. El sufijo de 12 es `answers_suffix(answers)` — estado de traducción que nosotros no tenemos en
   esa forma: nuestra tabla de respuestas son 29 filas `{"local":[64,1,1],"shared":N}` de sombreadores de
   cómputo, y su cabecera dice «This game has no PC version to pair with … other queries get the translator
   defaults». Los 975 gráficos irían con `DEFAULT_SUFFIX`; los 29 de cómputo no tienen hueco en su esquema.
2. **Los pipelines tienen otra disposición.** `nvn_pso_skey.h:17` (HWDE) `char vs[24], fs[24]`;
   `games/totk/.../nvn_pso_skey.h:35` y `games/aocx/…:24` `char vs[80], fs[80]`. El resto del struct es
   idéntico, así que la diferencia de tamaño es exactamente `2 × (80−24) = 112` bytes. Y la cabecera de TOTK
   documenta el fallo que ya pasaron: «Runtime-translated TOTK variant keys are up to 79 bytes … The old
   24-byte fields silently truncated them and made recorded render PSOs impossible to warm.» Estamos en la
   disposición previa a ese arreglo.
3. **El colector tiene registro cerrado.** `collect_shaders.py` `TITLES` (11 juegos) y
   `GAMES = {game: … for game in TITLES}`. `hwde` no está. Además `SEEDED`, `COMPLETE`, `OWN_SCRIPT` y las
   fuentes de claves por juego.
4. **Me equivoqué con aocx.** Sí llama al canal: `games/aocx/third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m`
   líneas 265, 364 y 401, `totk_contrib_add(...)`. Busqué sólo en `nvn_mtl.m` y me dejé fuera el recorrido.

**Dónde está de verdad la paridad con aocx.** `GAME_INBOX_ID` existe en `aocx` («aocx»), `mk8dx`, `p5r`
(«p5r») y `w3` («w3»), pero de ésos sólo `mk8dx` está en `TITLES`. O sea: **aocx sube con un id que el
colector no conoce**. Eso acredita una **diferencia de cobertura** entre las apps y el colector, nada más:
no demuestra que sea un flujo completo ni una política deliberada (retirado el 2026-12-03, con razón: lo
había llamado «el estado normal upstream»). El registro local y la aceptación del servidor siguen siendo
dos comprobaciones separadas.

**Sin verificar:** la configuración actual del servidor del inbox (`lib/validate.js GAMES`,
MacNativeGamesWeb/shader-inbox). El código local documenta que valida el id; no he inspeccionado el
servidor. Lo correcto es «hay que confirmar o añadir `hwde`», no «hoy lo rechaza».

### Cómo debe estar diseñado el probe (precisiones del auditor, 2026-12-03)

Tres correcciones al alcance de la prueba, aceptadas:

- **Las claves no son intercambiables.** Los 1.004 resultados acreditan que las dos reglas coinciden *en el
  corpus medido* y permiten construir una **correspondencia** clave corta → digest completo. No convierten
  los dos formatos en el mismo formato.
- **El sufijo por defecto prueba el formato, no la traducción.** Las 29 configuraciones de cómputo deben
  **conservarse explícitamente o rechazarse como no representables**. No pueden desaparecer al convertir.
- **Que `add_rows` acepte las filas sólo prueba que las lee.** El ida y vuelta tiene que conservar
  sombreadores, etapas y todos los campos significativos de los pipelines, sin pérdidas ni fusiones
  indebidas; el precalentamiento en el host se comprueba *después*.

**El par de arranque, concreto y medido.** Antes de convertir la semilla entera, un pipeline gráfico real y
un cómputo con configuración no predeterminada:

- Pipeline: la primera fila `R` de `pso_manifest.tsv`, decodificada → **432 bytes** exactos,
  `vs` en el desplazamiento 0 = `8f8eab868b7515ae_b`, `fs` en el **24** = `325f8767a56be739_b`,
  `vs_stage 0, fs_stage 1, merged 0, fz 0`. (El canal lee el fragmento en el 80: la cifra del auditor
  queda confirmada por medición, no por aritmética.)
- Cómputo: **`2ed34e646a3702fe`**, `{"local":[64,1,1],"shared":5168}` — configuración única entre las 11
  distintas que hay en las 29 filas, así que una pérdida de `shared` se ve en la primera comparación.

Nota de cobertura: la semilla tiene **0 filas `C`**, así que hoy no precalienta ningún cómputo; el cómputo
del par de arranque entra por la tabla de respuestas, no por la semilla.

**No se toca `pso_skey`.** El probe tiene que determinar primero si basta una conversión externa y
reversible. La misión del dueño y el monitor de rendimiento siguen pendientes, por separado.

**Criterios de aceptación del probe** (auditor, 2026-12-03; el cierre no es que el fundidor acepte las
filas, eso es un resultado intermedio):

1. **Pipeline `R`:** conversión y retorno a los **432 bytes originales**, sin perder campos ni alterar las
   claves. Comparación byte a byte contra la fila de partida.
2. **Cómputo `2ed34e646a3702fe`:** conservar `shared = 5168`. Si el formato del canal no puede
   representarlo, **rechazarlo explícitamente**: no vale perderlo en silencio.
3. **Control negativo:** una conversión que pierda o cambie ese valor **debe fallar**. Si el probe pasa con
   un `shared` corrompido, el probe no mide nada.
4. **Cierre:** recuperar el significado original y comprobar que el host **puede precalentarlo**.

### S8 — El probe, hecho y medido (2026-12-03)

`games/hwde/scripts/channel_probe.py` (197 líneas) y `games/hwde/tests/test_s8_channel_probe.py` (195, 16
tests). Nada subido, nada del runtime tocado, `pso_skey` intacto.

**Lo que mide la conversión.** Los dos formatos sólo se diferencian en el ancho de los dos nombres; todo lo
que va después son **384 bytes idénticos en ambos** (`vs_stage`, `fs_stage`, `merged`, `fz`, `fz_desc`,
`pso_key`), así que la conversión arrastra la cola verbatim y sólo reescribe los nombres. De ahí
`432 = 2×24 + 384` y `544 = 2×80 + 384`.

**Criterio 1 — el pipeline vuelve.** Con la correspondencia **real** (1.004 claves, reconstruida del RomFS +
main + capturas):

| medida | valor |
|---|---|
| claves distintas en los pipelines de la semilla | 194 |
| de ésas, sin digest completo | **0** |
| filas `R` que vuelven **byte a byte** | **182 de 182** |
| filas `S` que resuelven | 194 de 194 |
| filas `R` recuperadas que pasan `pso_seed.check` del host | **182, 0 rechazadas** |

Ejemplo real: `8f8eab868b7515ae_b` →
`8f8eab868b7515aec354317afa875ba6fe3009cf63311057a9f99f4d106510e2-b7530f698e76_b` → `8f8eab868b7515ae_b`,
y 432 → 544 → 432 bytes.

**Criterio 2 — el cómputo se rechaza, no se pierde.** `2ed34e646a3702fe` con `{"local":[64,1,1],
"shared":5168}`: el esquema del canal es `ANSWERS = dict(tex={}, img={}, attr={}, fout={})`, cuatro huecos
de estado de enlace. Ni `local` ni `shared` tienen sitio, así que `compute_answers_to_channel` lanza
`NotRepresentable` **nombrando `shared=5168`**. El control demuestra que la conversión callada sí lo
perdería: de nuestras dos claves, 0 sobreviven al esquema del canal.

Y el mismo criterio aplicado a los nombres: un nombre del canal con sufijo distinto del por defecto
(`b7530f698e76`, igual al que calcula su `shader_list.DEFAULT_SUFFIX`) se **rechaza** en vez de truncarse —
es el fallo que su propia cabecera registra.

**Criterio 3 — el control negativo encontró un agujero en mi propio probe.** Rompí la conversión de cinco
maneras. Las cuatro primeras, a la primera:

| sabotaje | 1ª vuelta | tras reforzar |
|---|---|---|
| A: `narrow` trunca en silencio | ROJO | ROJO |
| B: el cómputo descarta en silencio | ROJO | ROJO |
| C: `widen` se inventa el digest que falta | ROJO | ROJO |
| D: `to_channel` se come 8 bytes de la cola | **VERDE** ← pasó | ROJO |
| E: `to_ours` borra la cola tras el byte 40 | — | ROJO (3 fallos) |

**D pasó.** Las filas reales terminan en una tirada larga de ceros (`pso_key` deja limpio el estado que no
usa), así que poner a cero el final de la cola no cambiaba nada y mi comparación byte a byte era ciega
justo ahí. Arreglado con una fila de control **sin un solo byte cero** y un test que invierte cada uno de
los 384 bytes de la cola y exige que los 384 se detecten. Sin el control negativo habría entregado un probe
que no medía la mitad de la cola.

**Criterio 4 — el cierre, con un límite declarado.** Las filas recuperadas son idénticas byte a byte a las
de la semilla que ya se envía, así que el validador del host las acepta todas (182/0) y la medida de
precalentamiento del 2026-12-02 vale sin cambios: no hace falta una sesión nueva para afirmarlo, y no la
presento como evidencia nueva. **Para el cómputo este criterio no cierra**: la semilla tiene 0 filas `C`,
el host no precalienta cómputo por esa vía, y la respuesta de `2ed34e646a3702fe` es irrepresentable. Queda
declarado como no cerrado, no como aprobado.

**Conclusión acotada.** Una conversión **externa y reversible basta** para las filas gráficas de hoy: no hay
motivo para tocar `pso_skey`. Para convertirlas falta la **correspondencia 16 → 64**, que el puerto no
guarda (`shader_map.tsv` tiene 4 columnas) y que el split sabe reconstruir — `keymap_from_capture()` ya lo
hace para las capturas en un segundo, reusando el `ctl_len` del propio split para que no puedan separarse.

Dos límites, corregidos el 2026-12-03 porque los había dejado demasiado fuertes:

- **No es «lo único que falta».** Eso es lo único que falta *para la conversión del formato gráfico*. Para
  la integración faltan además el registro en el colector, la identidad del juego, escribir las
  contribuciones desde el runtime, exportar al manifiesto y la aceptación del servidor. El probe demuestra
  **viabilidad del formato gráfico**, no integración completa.
- **El rechazo del cómputo no demuestra imposibilidad.** Este convertidor lo rechaza correctamente, pero
  `local` y `shared` salen del **control del propio sombreador**, así que antes de proponer ampliar el
  esquema hay que comprobar si el build receptor puede recuperarlos del original identificado por su
  digest. Eso es una comprobación pendiente, no un «no se puede».

**El paso por el fundidor real, añadido al test (dictamen del auditor, 2026-12-03).** `round_trip()` sólo
encadenaba mis dos funciones; no atravesaba nada del canal. Ahora `contribution()` escribe el archivo como
lo haría la app de un jugador y `ShaderList.add_rows` lo funde de verdad:

| medida | valor |
|---|---|
| contribución escrita | 194 `V`, 194 `S`, 182 `R` |
| rechazadas por el fundidor | **0** |
| renombradas | 0 |
| variantes `V` que guardó | 194 |
| pipelines que guardó | **182** |
| conjunto devuelto idéntico al original | **sí** |
| filas `S` con su etapa | 194 de 194 |

Coincide con la medida independiente del auditor (182 entran, ninguna se rechaza, 182 salen).

**Y el recorrido enseñó dos cosas que no esperaba.** Escribí un control dando por hecho que el fundidor
rechazaría los pipelines cuyos sombreadores no declarase ninguna fila `V`: **aceptó los 182**. Su puerta es
`knows()`, que da por conocido el sufijo por defecto sin declaración alguna, y todos los sombreadores de
este juego se traducen con las respuestas por defecto. Así que «el fundidor aceptó nuestras filas» es una
señal más débil de lo que parece: para nosotros su puerta no muerde. Queda como test, para que el día que
eso cambie se ponga rojo. El control de verdad es otro: las mismas filas con un sufijo que no conoce se
rechazan **las 376**. Y la primera versión de ese control también pasaba en falso, porque una fila `R`
lleva los nombres dentro de un blob hexadecimal y mi `replace` de texto no los tocaba.

**Ocho sabotajes, todos en rojo** (A narrow trunca; B el cómputo descarta; C widen se inventa el digest;
D y E la cola; F manda la fila sin convertir; G falsea la etapa de los `S`; H se come las filas `S`).
G pasó en verde a la primera: contaba las filas `S` pero no comprobaba la etapa, un campo significativo de
los que exigía el criterio. Cubierto, con una comprobación previa de que nuestras etapas no son todas
iguales, porque si lo fueran la comparación no distinguiría nada.

Suite: `games/hwde/tests` **163 tests, OK (27 saltados)**; `tests.test_hwde_source` 3, OK.
`channel_probe.py` 241 líneas, `test_s8_channel_probe.py` 301.

## 2026-12-03 — S9: la película, apartada del juego y de la presentación

El panel ya tenía casi todo (`Off / FPS only / Full stats`, la gráfica de fotogramas, y una fila que
distinguía imagen del juego, salida del juego y ventana). Lo que faltaba era **la película**: `hle_movie.c`
conoce su tamaño y su propio ritmo, y nada de eso llegaba al panel, así que durante un vídeo el panel
enseñaba las cifras del juego como si fueran las de la película.

**Lo que se publica, y lo que no.** `mv_publish` / `mv_forget` / `dm_movie_stats` en `hle_movie.c`. Tres
cosas quedan separadas a propósito:

- el tamaño de imagen de la película, que no es el objetivo de escena ni la textura presentada;
- **imágenes decodificadas por segundo**, que no es el ritmo al que algo llegó a la pantalla: el reproductor
  decide qué muestra y cuándo. Se etiqueta `decoded/s` y la cortinilla dice «not frames shown»;
- nada de la presentación, que ya publica el lado gráfico.

**Cómo se sincroniza, después de la auditoría.** La primera versión era «sólo atómicos», copiando la forma
de `dm_gfx_scene_size`. **El auditor encontró dos faltas y las dos se confirmaron en código:**

1. `mv_forget` soltaba la propiedad y después ponía las cifras a cero, en dos pasos. Entre uno y otro, otro
   decodificador podía tomar el panel y quedarse con el tamaño del anterior a punto de borrarse encima.
2. `Stop` y `Reset` llamaban a `mv_forget` **antes** de que `md_reset(d, 1)` esperase al paquete en vuelo,
   así que el trabajador podía republicar después del borrado. Y `mv_win_ns` / `mv_win_n` (la ventana del
   ritmo) eran campos normales que escribían dos hilos.

El arreglo: un cerrojo de escritores (`g_mv_mu`) que abarca publicar, relevar y borrar entero, y un
**seqlock** (`g_mv_seq`, impar mientras hay un escritor dentro) para que la interfaz lea sin tomar el cerrojo
— dibuja en el hilo principal y esperar a un decodificador pararía un fotograma detrás de un paquete. El
lector reintenta un número acotado de veces y, si no consigue una lectura entera, **devuelve su última
lectura buena** (`static _Thread_local`) en vez de decir «no hay película», y cuenta esas rendiciones en
`g_mv_read_gaveup`. Y `mv_forget` pasa a ejecutarse **después** de la espera en los cuatro finales:
después de `md_reset(d, 1)` en `Stop` y `Reset`, después de `pthread_join` en el destructor.

**Varios decodificadores.** Las cifras publicadas nombran a su dueño. El de audio **nunca** publica, y el
filtro está **dentro** de `mv_publish`, no sólo en la llamada: lo descubrió el test al reforzarlo, porque un
decodificador de audio que llegaba a un panel libre se quedaba dueño y publicaba 0×0. Un segundo
decodificador de vídeo no le quita el panel a uno que sigue dando imágenes; sólo lo toma si el dueño lleva
más de un segundo callado. Y al relevarse no hereda el ritmo del anterior.

**Se borra en los cuatro finales**: `Stop`, `Reset`, `Configure` (reconfigurar el mismo decodificador es otra
película) y el destructor. Sólo el dueño puede borrar, así que una película que acaba no puede dejar en
blanco las cifras de otra. El panel vuelve a `--` en vez de dejar lo viejo sobre la escena siguiente.

**Medido en tres sitios, con sabotajes en los tres:**

| dónde | qué mide | sabotajes |
|---|---|---|
| `runtime/host/tests/t_movie_stats.c` (238 líneas, **28 comprobaciones**) | los números, con su propio reloj: el ritmo sobre la ventana, el audio, el relevo entre decodificadores, el borrado; y **cuatro controles con hilos de verdad** | **7, los 7 en rojo** (publica el audio; `mv_forget` no borra; deja el tamaño pegado; roba el panel a uno vivo; hereda el ritmo viejo; el ritmo al doble; no publica el tamaño) |
| `tests/test_s9_movie_stats.py` (177 líneas, **14 tests**) | el cableado que un test en C no ve: que los cuatro finales llaman a `mv_forget` **y en qué orden**, que el escritor toma el cerrojo, que el lector no, que el ritmo no se llama nunca fotogramas mostrados | **5, los 5 en rojo** (borrar antes de esperar en `Stop`, en `Reset` y en el destructor; `mv_begin` sin cerrojo; la última lectura compartida entre hilos en vez de por hilo) |
| `tests/panel_movie_probe.m` (79 líneas, **15 comprobaciones**) | **el panel real**: AppKit construye `DmSettingsPanel` y `DmPerformanceHUD` y el probe lee sus etiquetas sin película, con una en marcha y justo después | **4, los 4 en rojo** |

El arnés es real pero no sustituye al vídeo: la ventana es real para que AppKit haga el layout y nunca se
muestra (transparente, sin sombra, el ratón la atraviesa).

**La comprobación en producto, hecha (2026-12-03).** App recién construida en `~/MacNativeGames-work/hwde/s9b`
(exit 0, 1.004 shaders, la traza del panel comprobada en el binario con `strings`), arrancada con
`run_hwde.py --window --seconds 150`, `DM_AOC_STATS=2` y `DM_MOVIE_TRACE=1`, y un guion de botones
(`6:A,9:Plus,12:A,15:B,18:A` y después dejar de pulsar) que llega a una película sin saltarla.

Una captura de `DM_CTL shot` guarda el fotograma del juego y el HUD es una vista de AppKit por encima, así
que no sirve de evidencia. Lo que sí la da es una línea en consola: `settings_snapshot` escribe lo que el
panel está a punto de dibujar, detrás de `DM_MOVIE_TRACE` y sólo cuando el número cambia (una cifra que vive
medio segundo en un HUD que ninguna captura recoge no acredita nada). El recorrido entero, en orden en
`validation/live2/host.log`:

| línea | qué |
|---|---|
| 51 | `[movie] [panel] no movie: the panel draws --` (antes de cualquier película) |
| 166, 170 | `Configure: MediaData width 1280 height 720`, `Start` |
| 257 | `[movie] [panel] 1280x720, 0.0 decoded/s, 0.01 s since the last picture` |
| 1908 / 3661 | `Stop` y acto seguido otro `Configure`+`Start`: la fila sigue con el mismo tamaño, sin parpadear a `--`, porque la película siguiente llega antes del refresco de medio segundo |
| 3989 | `Stop` |
| **3991** | **`[movie] [panel] no movie: the panel draws --`**: dos líneas después del `Stop` |

Tres películas, dos vueltas a `--`, 143 líneas de panel en el arranque anterior con el ritmo estabilizado en
13,7 decodificadas/s y la edad entre 0,01 y 0,07 s. 0 `[RED]`, 0 `FATAL`.

**Tres precisiones sobre lo que esto acredita y lo que no** (las dos primeras son del auditor, 2026-12-03,
y las dos estaban bien vistas):

1. La vuelta a `--` que se ve en la línea 3991 llega **tras saltar la película**, no al acabarse por su
   cuenta. Son el mismo camino (`h_movie_Stop` → `mv_forget`), pero el final natural no está medido aquí.
2. Los cuatro identificadores de hilo del trazado son el `pthread_self()` de quien **llama al SDK**, así que
   dicen que el juego conduce el decodificador desde cuatro hilos, no que haya cuatro trabajadores
   decodificando: el host crea **uno** por decodificador (`pthread_create` en `hle_movie.c`, una sola vez).
   Lo que sí quedan son tres hilos distintos tocando las cifras publicadas por construcción — el trabajador
   del host publica, el hilo del juego que llama a `Stop` borra, y AppKit lee —, y eso es lo que miden los
   cuatro controles de hilos de verdad de `t_movie_stats.c`, no este arranque.
3. La traza no dice que el HUD **se vea** ni que esté bien colocado: eso lo sella el dueño mirando la
   ventana. La cifra que dibuja es la de estas líneas.

**Los números del arreglo.** El objetivo `t_movie_stats_tsan` del banco compila el mismo test con
`-fsanitize=thread`:

| código | control 1 (relevo en bucle) | TSan | `g_mv_read_gaveup` |
|---|---|---|---|
| original (sólo atómicos) | **rojo** | **3 carreras** (`mv_win_ns`, `mv_win_n`) | — |
| con el cerrojo y el seqlock | verde | **0 carreras** | 0 normal; 9-91 bajo TSan (cuatro medidas: 11, 59, 9, 91) |

**Cinco errores míos de método, apuntados porque los cinco dieron verde en falso:**

1. Silencié `make` en la primera tabla de sabotajes, así que cuando la compilación fallaba se ejecutaba el
   binario anterior y «sin sabotaje» salía también en rojo. La tabla entera no valía. Repetida sin silenciar
   nada y comprobando que el binario existe antes de ejecutarlo.
2. En los sabotajes del cableado tenía los argumentos descolocados, así que cuatro no se aplicaron y sus
   «OK» no significaban nada. Repetidos.
3. **El control 1 no cazaba la falta 1**: mi competidor nunca llegaba a ser dueño, así que su CAS fallaba
   siempre y el control pasaba con el código roto. Reescrito como `mv_publish(other); mv_forget(other);` en
   bucle, y entonces sí: rojo en el original, verde con el arreglo. Un control que no se ve fallar contra el
   error que persigue no acredita nada.
4. Me creí un `exit=0` que era del `echo`, no del programa: la reconstrucción con la traza **falló en el
   acto** (`--output must be a new .app path`) y el arranque siguiente corrió el host viejo, sin traza de
   panel. El árbol puesto en escena tampoco se refresca, así que la comprobación buena pidió carpeta y
   salida nuevas. Es la misma regla de siempre leída mal: la línea que vale es la del programa.
5. Con el arreglo puesto, el lector de reintentos acotados **falló el control 1 bajo TSan**: en una tormenta
   de 200.000 publicar+borrar informaba «no hay película». De ahí la última lectura buena por hilo y el contador
   de rendiciones, que es lo que deja medir cuántas veces pasa en vez de suponerlo.

**Fallo del banco que viene de antes, no mío:** `t_nro` no enlaza (`aoc_scene_start`, `aoc_timing_apply`
sin definir). Compila sólo `t_nro.c`, que incluye `loader.c` y `hle_ro.c`: ninguno de los archivos que toco.
Los otros 26 del banco pasan.

Suite: `games/hwde/tests` **177 tests, OK (27 saltados)**; banco del host 26 de 27 (`t_nro` roto de antes).
Adaptaciones declaradas 19 → **20** (`front_settings.h`, campos propios de la película), movido a mano en el
guardián y en el README como exige la regla.

## 2026-12-03 — S10: las páginas del Launcher (Guardados y Caches), y el muro que las frena

La story pedía integrar las dos páginas del Launcher para este juego y su ficha en el catálogo, sin cambios
preventivos en el runtime. El modelo del Launcher da por hecho una convención que este juego no sigue:
los demás guardan en `~/Library/Application Support/MacNativeGames/<carpeta>` y este, por su lanzador, en
una carpeta propia (`~/Library/Application Support/Hyrule Warriors Definitive Edition`, con `save/`,
`temp/` y `session.lock` dentro), que además `DM_HWDE_PROFILE` puede mover entera.

**Cuatro defectos reales del modelo, cada uno con su sabotaje en rojo:**

1. La página de Guardados leía `…/MacNativeGames/HWDE/profile`, una carpeta que **ningún** arranque de este
   juego escribe: el jugador habría visto «no hay guardado» con la partida en disco.
2. El rechazo de «el juego está abierto» vigilaba `game-slot/lock`, que es de otra convención. Este juego
   sostiene `session.lock` con `flock`. El sabotaje F **es el código original**: con el juego abierto, la
   restauración se habría ejecutado y el juego habría escrito su guardado encima.
3. La caché de sombreadores de este juego va **dentro** del app firmado (109 MB medidos en
   `Contents/Resources/game/shader-cache`). La página la ofrecía como caché externa limpiable: limpiar ahí
   no habría tocado nada, o peor, habría invitado a borrar dentro del app.
4. `build_hwde.py` no escribía `MNGWorkFolder` en el Info.plist. Sin esa llave, `recorded_work_folder` cae
   al respaldo `app.parent / <nombre>`, y el trabajo `apps` del Launcher informaba de
   `…/MacNativeGames-work/hwde/MacNativeGames-work/hwde` — una carpeta que no existe. El propio docstring
   de esa función cuenta que ese respaldo ya hizo una segunda carpeta de trabajo de 2,2 GB en otro juego.

**El agujero que encontró el auditor** (2026-12-03), reproducido tal cual antes de arreglarlo: con
`DM_HWDE_PROFILE` apuntando a una carpeta de nombre arbitrario, `profile_dir` daba `<perfil>/save` pero el
contexto de la página resolvía la carpeta por omisión, y `lock_file` nombraba el juego **por el nombre de la
carpeta**, que un perfil puesto en otro sitio no lleva. Con el juego sosteniendo el cerrojo de su perfil
desechable, la página no veía cerrojo ninguno. Arreglado con `profile_env` en la ficha, `data_dir(spec, home,
environ)`, y el cerrojo resuelto **por la ficha** y no por el nombre. La segunda mitad la encontré yo: la
página volvía a preguntar al entorno en vez de usar el perfil que su propio contexto ya había resuelto.

**La comprobación por el camino del Launcher**, no a través de los módulos sueltos: el mismo
`python -m tools.builder_jobs …` que la ventana ejecuta (`launcher/Sources/MNGBuilder/Jobs.swift`).
Precisión del auditor (2026-12-03), y tiene razón: esto prueba **el backend** que usa el Launcher, no la
ventana Swift. Lo que la ventana hace con estas respuestas — dibujarlas, encadenar plan y restauración,
mostrar el rechazo — no está medido aquí, y para eso hace falta la ventana corriendo.

| llamada | lo que contestó |
|---|---|
| `apps` (app recién construido) | `work: …/MacNativeGames-work/hwde/s10`, la carpeta de verdad |
| `apps` (app de S9, sin la llave) | `work: …/hwde/MacNativeGames-work/hwde`, la carpeta falsa |
| `tab storage state` | una sola fila, `work`, `kind: recorded`, `exists: true`; la nota dice que la caché va dentro del app |
| `tab saves state` (perfil real) | `…/s9b/validation/live2/save`, 2 ficheros, 1.273.876 bytes, `can_backup: true` |
| `tab saves backup` | copió los 2 ficheros a `…/MacNativeGames-Backups/Hyrule Warriors Definitive Edition/<etiqueta>-<hora>` |
| `tab saves plan` | `target: …/s9b/validation/live2/save` — el perfil en uso, no el de omisión |
| `tab saves restore` | copia previa hecha y restauración ejecutada; con un `plan_id` falso, **rechazada** |
| `tab saves restore` con `session.lock` sostenido | **rechazada**: «The game is running…»; `state` dice `running: true` |

El `MNGWorkFolder` del app nuevo se leyó del Info.plist con `PlistBuddy`: `…/MacNativeGames-work/hwde/s10`,
y la carpeta existe. Las tres copias que hizo esta prueba y la carpeta de backups quedaron retiradas; el
perfil real quedó con sus dos ficheros intactos.

**Dos faltas más que sólo aparecieron en esa comprobación:**

1. `plan` y `restore` calculaban la carpeta destino preguntando otra vez al entorno, en vez de usar la que su
   contexto ya había resuelto. En la ventana las dos respuestas coinciden, porque es un solo proceso; para
   cualquier otro llamador (una validación, `MNG_HOME`, este propio test) el plan apuntaba a la carpeta por
   omisión mientras la copia venía del perfil en uso. Dos tests nuevos lo fijan.
2. El rechazo para un app que las páginas no sirven nombraba a mano «Tears of the Kingdom, Breath of the Wild
   and Ocarina of Time» cuando ya servían **diecinueve** juegos. Ahora lo arma de `PAGE_GAMES`, y un test
   comprueba que nombra a todos.

### El muro: este juego todavía no es un juego que el Launcher publicado pueda construir

Nombrar `games/hwde/assets` en el catálogo puso en rojo `test_launcher_source`: el código que el Launcher
publicado se lleva no puede leer una carpeta que deja fuera, y `games/hwde` estaba fuera. Al meter el juego
en `repo.GAMES` y `GAME_FOLDERS` esa regla quedó verde y apareció la de verdad:

```
FAIL: test_no_launcher_game_build_runs_the_dotnet_sdk
  games/hwde/scripts/build_hwde.py, games/hwde/scripts/extract_hwde.py
  'a Launcher game's build runs the .NET SDK, which the Launcher does not carry: use a prebuilt program'
```

`extract_hwde.py` compila `nx_extract` con `dotnet restore` + `dotnet build`. El almacén que el Launcher
lleva **no trae el SDK de .NET** (el dueño lo quitó el 2026-11-21), y por eso mismo se sacaron del Launcher
Skyward Sword HD y WORLDEND SYNDROME. La regla dice cómo se arregla: un programa .NET que un juego necesita
va **precompilado** en el repositorio, como el traductor de TMNT el 2026-11-22. Este juego ya lleva su
`dmsh_xlate` precompilado en `games/hwde/prebuilt/macos-arm64`; lo que falta es el mismo trato para
`nx_extract`.

Y no es un detalle que se pueda saltar: medido, **todos** los juegos con páginas están entre los que el
Launcher construye — quitando este, `set(PAGE_GAMES) - {'hwde'} - (set(repo.GAMES) - {'hwde'})` es vacío:
19 juegos con páginas, 24 que el Launcher construye —, y las páginas sólo se abren bajo un app
que la ventana reconozca, lo que pide una vía de actualización. Sin extracción, no hay vía.

Aparte, `test_packaging_standard` estaba en rojo **de antes** (`games/hwde/build.py` existe en HEAD desde
`1163c9da` y no estaba en `PATHS`/`BUILD_SCRIPTS`). Queda **registrado** aquí, como exige su propio test y
como insistió el auditor: medido contra las diez normas de empaquetado, este juego cumple **una** («un cambio
de runtime conserva las traducciones») y las otras nueve quedan declaradas una por una con su motivo
verdadero. Dos merecen leerse, porque no son incumplimientos de fondo sino de forma:

- «listas de precalentado junto al mapa de sombreadores»: **están** junto al mapa (`pso_manifest.tsv` y
  `shader_map.tsv` en `Resources/game/profile/`), pero en esa carpeta y no en `build/`, que es lo que esa
  comprobación lee.
- «ningún programa corre dentro de un app nuevo»: el host **sí** arranca para capturar sombreadores, pero en
  la carpeta de trabajo y nunca dentro del app; lo que falta es el ayudante compartido (`bundle.staged`) que
  lo acreditaría por el texto.

Las otras siete son de fondo: no hay bundle de datos de sombreador firmado aparte (los 1.004 `.metallib` van
en `Resources/game/shader-cache`, 109 MB, dentro del app firmado), no hay archivo de pipelines, no hay puerta
de precalentado antes del título, la caché de traducción se indexa en el paso de sombreadores y no por los
dígitos compartidos, el app se reemplaza por `rename` de un `.partial.app`, y cada cambio es una construcción
completa. Declararlas no es implementarlas: eso es su propia épica.

### Lo que se retira

La comparación «45 antes y 45 después» que usé como prueba de ausencia de regresiones **queda retirada**: la
línea base estaba contaminada. La evidencia aprovechable es la clasificación individual, test por test.

### La suite entera, clasificada test por test (no por comparación de conjuntos)

| suite | tests | rojos |
|---|---|---|
| `games/hwde/tests` | 182 | 0 (27 saltados) |
| `tests/test_launcher_hwde.py` (nuevo) | 40 | 0 |
| `tests` en mi venv (Python **3.13**) | 2.654 | 41 |
| `tests` en el Python **3.14** del Launcher | 2.800 | 14 |

La diferencia entre 41 y 14 no es un arreglo: en el 3.13 veintisiete módulos **ni se cargaban**, porque
`compression.zstd` es biblioteca estándar del 3.14 y el repositorio pide ese intérprete
(`test_tests_environment`: `(3, 13) != (3, 14)`). Con el 3.14 esos módulos se ejecutan de verdad. De los 14
que quedan:

- **mío: uno**, `test_no_launcher_game_build_runs_the_dotnet_sdk` — el muro de arriba. Dice la verdad, y es
  el único que queda en rojo después de registrar el empaquetado.
- **de antes, de este juego: uno**, `test_every_game_with_its_own_build_is_checked` — `games/hwde/build.py`
  estaba en HEAD desde `1163c9da`, anterior a esta story, sin entrada en `PATHS`/`BUILD_SCRIPTS`. **Ya está
  registrado** con sus nueve carencias: ese test quedó verde (8 tests, OK), así que de los 14 quedan 13.
- **los doce restantes (los 13 menos el mío), ajenos por su causa**, que es lo que lo decide: `cryptography` y `capstone` no están
  en este 3.14 de homebrew (7), el SDK `iphonesimulator` no se encuentra (1), el compilador de Metal falla en
  un test de OoT (1), el recibo de TMNT (1), y dos importaciones cruzadas entre módulos que sólo fallan
  dentro de `discover`. Ninguna de esas causas pasa por código que esta story toca.
  Que `grep -c hwde` dé 0 en todos esos ficheros (el único que lo nombra es `tests/test_offline_store.py`, que
  es mi línea) **acompaña** pero no prueba nada por sí solo — precisión del auditor, 2026-12-03 —: un test
  puede caer por un cambio mío sin nombrar el juego, y por eso lo que vale es la causa leída test por test.

Archivos de la story: `tools/builder/{games,saves,game_state,storage}.py`,
`tools/builder_jobs/{tabs,tab_storage,tab_saves,installed,repo}.py`, `update_runtime.py`,
`games/hwde/scripts/build_hwde.py`, `games/hwde/third_party/aoc-import.json` (repin),
`games/hwde/tests/test_s1_gate.py`, `tests/{test_launcher_source,test_offline_store,test_packaging_standard}.py`,
`tests/test_launcher_hwde.py` (nuevo), `launcher/Sources/MNGBuilder/{Model,GameStrings}.swift`.

### Lo que el auditor corrigió del plan de S11, verificado en el código (2026-12-03)

Los tres puntos son ciertos, y uno de ellos es más grave de lo que decía:

1. **Precompilado no basta.** `nx_extract.csproj` es `net10.0` y se construye con `dotnet build -c Release`:
   un apphost **dependiente del framework**, que busca el runtime por `DOTNET_ROOT`. Y `tools/deps/offline.py`
   dice `NOT_CARRIED = ('dotnet', 'libhac', 'cmake', 'glslang', 'xcodegen')`: el Launcher publicado **no lleva
   ni el SDK ni el runtime de .NET, ni el paquete de LibHac**. Copiar el ejecutable dejaría al jugador sin
   nada que lo ejecute. Tiene que ser autónomo.
2. **No debe reconstruirse solo si falta.** El repositorio ya tiene el patrón exacto, y no es el mío:
   `games/xc3/tools/totk_xlate/publish_native.sh` compila con **NativeAOT** «un solo programa arm64 que no
   necesita runtime de .NET», lo deja en `games/xc3/prebuilt/macos-arm64/totk_xlate` con su `.sha256` y sus
   licencias, y su propio comentario dice que construir el app «no necesita .NET en absoluto» y que ese script
   se ejecuta sólo al cambiar el traductor. Eso es una herramienta de desarrollo, no un respaldo del jugador.
3. **Dos dependencias más en el camino normal.** `extract()` hace
   `env = dict(os.environ, DOTNET_ROOT=str(dotnet_root()))` **aunque reciba un ejecutable ya construido**, y
   `dotnet_root()` revienta si no hay `dotnet`. Y LibHac se resuelve por `--libhac` / `HWDE_LIBHAC` con su
   SHA-256, que es el `.nupkg` que el almacén tampoco lleva.

**Y una cuarta, que encontré al verificar las tres:** el traductor de sombreadores de este juego,
`games/hwde/prebuilt/macos-arm64/dmsh_xlate`, **también** es dependiente del framework — lleva
`dmsh_xlate.runtimeconfig.json`, y `build_hwde.py:348 pinned_tools()` le da `DOTNET_ROOT` desde
`tools.deps env('dotnet')`, que está en `NOT_CARRIED`. Los juegos del Launcher que traducen sombreadores
llevan su traductor en NativeAOT (`totk_xlate`); este lleva el de nxnative tal cual. Así que el camino del
jugador tiene **dos** dependencias de .NET que retirar, no una: el extractor y el traductor.

### S11, primera mitad: el extractor ya no es .NET en el camino del jugador (2026-12-03)

Hecho y medido:

- `games/hwde/prebuilt/macos-arm64/nx_extract`, **2.137.672 bytes**, SHA-256
  `c04724d7f7315e58a074cae32e1f75bf848d08290e4be15939cf331f58fe74b8`, que es la línea que lleva su
  `SHA256SUMS`. `otool -L` no nombra nada fuera de `/usr/lib` y `/System/Library`: ningún runtime de .NET.
  Lo construye `games/hwde/tools/nx_extract/publish_native.sh` (NativeAOT), que es herramienta de
  desarrollo, no respaldo del jugador — el patrón de `games/xc3/tools/totk_xlate/publish_native.sh`.
- `games/hwde/scripts/extract_hwde.py` (154 líneas) ya no tiene `dotnet_root()`, `build_nx_extract()`,
  `LIBHAC_SHA256` ni `--libhac`. `extract()` ejecuta el programa que el repositorio lleva y **no pone
  `DOTNET_ROOT`**: pedirlo ahí haría fallar la extracción en los mismos Macs para los que es el cambio.
  `prebuilt_nx_extract()` se niega con diagnóstico si el programa falta, no es ejecutable, no tiene digest
  registrado (`<tool>.sha256` al lado, o su línea en `SHA256SUMS`) o el digest no cuadra.
- `games/hwde/build.py` (93 líneas) ya no descarga nada: fuera `libhac(work)`, que bajaba el `.nupkg` con
  `urllib.request.urlopen`.

Lo que mide el cambio: `tests/test_offline_store.py::test_no_launcher_game_build_runs_the_dotnet_sdk`
antes señalaba `extract_hwde.py` y `build_hwde.py`; ahora señala **sólo** `games/hwde/scripts/build_hwde.py`,
que es la otra mitad de S11 — el traductor. El `publish_native.sh` queda declarado en `SDK_NOT_IN_A_BUILD`
y en `NOT_FETCHED`, como los once `publish_native.sh` de los otros ports; es el único de esa lista que
reconstruye un extractor y no un traductor de sombreadores, y el motivo lo dice la propia entrada. **Ese
rojo se queda rojo a propósito**: es la medida de lo que falta, no un fallo que tape nada.

La gate de S1 pasó de 20 adaptaciones declaradas a **23** (`SHA256SUMS`, `prebuilt/.../README.md` y
`THIRD_PARTY_NOTICES.md`), con los tres ficheros nuevos de S11 en el conjunto de los nuestros y
`scripts/build_hwde.py` re-pinchado tras leer su diff. 28 tests de la gate en verde, 183 de la suite de
este juego en verde.

### El traductor: la cadena de sombreadores no mira el apphost (verificado, 2026-12-03)

`dmsh_chain.lock` tiene siete campos, y `dmsh_chain.tools_now()` los produce así:

- `sha16` de `dmsh_xlate.dll`, `Ryujinx.Graphics.Shader.dll` y `Ryujinx.Common.dll`;
- `xlate_source` = la salida de `dmsh_xlate --source-sha` (hoy `16bbef6c762573ee`);
- `spirv-cross` y las dos versiones de `metal`.

**El fichero `dmsh_xlate` —el apphost— no se mide en ninguno de los siete.** De ahí sale la ruta corta:
sustituir sólo el apphost dependiente del framework por un binario NativeAOT que imprima el mismo
`--source-sha` deja el lock idéntico, y con él `V` y la caché de 1.004 sombreadores. El precio es que las
once DLL de .NET siguen en `prebuilt/` como peso muerto. La ruta limpia (cadena nueva, host reconstruido,
`b-<V>/` entero) las retira, y cuesta una reconstrucción completa desde el cartucho y una comparación de
los 1.004 sombreadores. **Esa elección es del dueño.**

### Corrección: hoy el Launcher no puede construir este juego en absoluto (2026-12-03)

Le dije a Albert que la entrada en `tools/builder_jobs/repo.py GAMES` significaba que el Launcher ofrecería
construir HWDE. No es así, y lo medí: `build_job.PORTS` no incluye `hwde`, y el despacho de
`tools/builder_jobs/build_job.py:136` es

```
script = repo.REPO/f'games/{plan["game"]}/build.py' if plan['game'] in ('dread', 'tmnt', 'acnh', 'eow', 'odyssey', *PORTS) else repo.BUILD_APP
```

así que un trabajo de construcción de `hwde` iría a `repo.BUILD_APP`, que no sabe de este juego. La entrada
en `repo.GAMES` hace que el Launcher **lleve** `games/hwde/` y sepa cómo se llama su `.app`; construirlo es
otra story. Lo que S10 entrega son las páginas de Guardados y Caches sobre un app ya construido a mano.

### Los puntos del auditor sobre S11, verificados — y la «ruta corta» retirada (2026-12-03)

**Tenía razón, y mi planteamiento era peor que lo que conté.** Lo que medí al verificarlo:

1. **No hay fuentes del traductor en este repositorio.** Los únicos `.cs`/`.csproj` de este juego son
   `runtime/tools/nx_extract/`. `prebuilt/macos-arm64/dmsh_xlate/` son los 12 ficheros de nxnative en el
   commit `7861e7c1a9913e020600b1cc7f65132427e9cc50`, y su propio README dice que la fuente **no se duplica
   aquí a propósito**. Así que «sustituir sólo el apphost» no era una ruta corta: un binario NativeAOT no es
   un apphost distinto, es el programa entero compilado; las 12 DLL dejarían de cargarse y el lock seguiría
   midiendo tres ficheros que ya no traducen. Esa ruta queda **retirada**.
2. **`--source-sha` no acredita procedencia por sí solo.** Hoy lo imprime el programa que corre desde
   `dmsh_xlate.dll`, así que el campo `xlate_source` del lock sí deriva de lo que traduce. Un binario nuevo
   que imprimiera el mismo valor sin haberse compilado de esa fuente sería una afirmación sin respaldo.
3. **El patrón de la casa existe y es otro.** `games/xc3/tools/totk_xlate/publish_native.sh` compila con
   NativeAOT el subconjunto de Ryujinx que este repositorio sí lleva (`vendor/ryujinx`: `Ryujinx.Common`,
   `Ryujinx.Graphics.Shader`, `Spv.Generator`) más los parches del port y su `Service.cs`, y compila
   SPIRV-Cross dentro. Para este juego habría que traer la fuente de nxnative en `7861e7c` del mismo modo que
   ese script trae SPIRV-Cross en su pin.

Queda **una** ruta, con los cuatro pasos del auditor: compilar con procedencia verificable; comparar los
1.004 sombreadores ejecutando los dos traductores de verdad y sin reutilizar caché; cambiar `tools_now()`
para medir el binario que corre y retirar las DLL inactivas; y registrar la cadena honestamente, con `V`
nuevo y su `b-<V>/` reconstruido si cambia, sin conservarla artificialmente.

**La mitad del extractor, medida por mí y no por el agente (2026-12-03).** Con el árbol en su estado final y
`env -i … DOTNET_ROOT=` (`dotnet NO esta en el PATH`), el binario que lleva el repositorio leyó el cartucho
del dueño: `EXIT_MANIFEST=0`, los seis de ExeFS, los cinco *build id* y `romfs_manifest.tsv` con SHA-256
`b7e439b9ffbfc174b58fcd50e78b1dd7cc2cb5e0696dfddd4eea905df63d1004`, **el mismo** que las nueve extracciones
anteriores hechas con el binario dependiente del framework (`s1-extract`, `e1-romfs`, `s5-clean`, `s6-seed`,
`s9-movie`, `s9b`, `s7-adapter`, `extract-with-update`, `s1-extract2`). Nada de lo extraído entra en el
repositorio; borré el árbol de la comprobación.

**Lo que no doy por cerrado.** Que `nm` y `strings` no encuentren `brotli` en el binario no demuestra que el
componente vulnerable no esté (CVE-2026-111497 contra ILCompiler 10.0.12). Queda como aviso abierto, no como
descartado.

### El traductor, paso 1: compilado con NativeAOT y con procedencia acreditada (2026-12-03)

**La procedencia se puede acreditar, y queda acreditada por tres caminos que coinciden.** `dmsh_xlate.csproj`
empotra sus dos ficheros de fuente (`EmbeddedResource` `src0` = `Program.cs`, `src1` = el propio csproj) y
`--source-sha` imprime los 16 primeros dígitos del SHA-256 de esos dos, en ese orden. Medido:

| lo que mido | valor |
|---|---|
| `sha256(Program.cs ‖ dmsh_xlate.csproj)[:16]` de la fuente traída de nxnative `7861e7c` | `16bbef6c762573ee` |
| `xlate_source` en `dmsh_chain.lock` | `16bbef6c762573ee` |
| `dmsh_xlate --source-sha` del binario que llevamos hoy | `16bbef6c762573ee` |

Así que el campo del lock **sí** deriva de la fuente compilada, y esa fuente es exactamente la que bajé. De
ahí sale lo importante: NativeAOT se pide **en la línea de órdenes** (`-p:PublishAot=true`), nunca editando
el csproj, porque el csproj es uno de los dos ficheros que la huella cubre. Con eso, `xlate_source` se
mantiene legítimamente.

**Una trampa que encontré al verificar, y que habría dado un traductor distinto.** `vendor/ryujinx` de este
repositorio **no** es el árbol que usa `dmsh_xlate`: son los mismos 363 ficheros, pero **12 difieren**.
El de nxnative lleva tres correcciones que su propio README documenta — los desplazamientos AOFFI no
constantes (SPIR-V inválido arriba, 8 sombreadores en cuatro juegos), el *handle* sin ligar seguido a través
de los phi (218 sombreadores de pixel en Monster Hunter Rise) y la lectura de textura 1D / *texture buffer*
(al menos 15.000 sombreadores en Age of Calamity y Three Houses). Compilar contra `vendor/ryujinx` habría
producido un traductor que traduce distinto. El script usa el árbol del commit pinchado, y lo dice.

**Lo hecho:** `games/hwde/tools/dmsh_xlate/publish_native.sh` (70 líneas), al modo de
`games/xc3/tools/totk_xlate/publish_native.sh`: lee el commit de `third_party/nxnative/import-manifest.json`
y el `xlate_source` del lock, trae la fuente en ese commit (o `NXNATIVE_SRC=<copia>`), **se niega a compilar
si la huella de la fuente no es la que el lock nombra**, compila con NativeAOT, y comprueba dos cosas en el
resultado: que `otool -L` no nombre nada fuera de `/usr/lib` y `/System/Library`, y que el programa imprima
esa misma huella.

Resultado: **3.492.008 bytes**, sin enlaces fuera del sistema, `--source-sha` = `16bbef6c762573ee`.

**El riesgo nuevo, que no tenía el extractor.** La compilación AOT da **seis avisos IL2026/IL3050** en
`Program.cs:190-194`, y no son decorativos: son las líneas que escriben el `.res.json` — la reflexión que el
anfitrión necesita (`cbufs`, `sbufs`, `textures`, `images`, `fetch1d`) — con `JsonArray.Add<T>` de tipos no
primitivos, que es justo lo que NativeAOT no puede generar en tiempo de ejecución. `nx_extract` compiló con
cero avisos; este no. Así que **la comparación de los 1.004 sombreadores no es una formalidad, es la puerta**:
hasta correrla no se sabe si este binario escribe la misma reflexión o ninguna. El binario queda fuera del
repositorio hasta entonces.

### S11, el traductor: E0 y la comparación acotada (2026-12-04)

**E0 — el agujero del script, cerrado.** `publish_native.sh` verificaba la procedencia hasheando dos ficheros,
`Program.cs` y el csproj. Pero el traductor son 365 ficheros: esos dos y los 363 del subconjunto de Ryujinx que
hacen la traducción. Con `NXNATIVE_SRC` apuntando a cualquier árbol, el gate pasaba con
`16bbef6c762573ee` impecable y se compilaba contra el Ryujinx que hubiera allí — `vendor/ryujinx` incluido, que
difiere en 12 ficheros. Un traductor distinto, correctamente firmado. Ahora los dos subárboles se comparan
contra el commit pinchado (`git diff --quiet <commit> -- …`, no contra HEAD: el checkout puede estar en
cualquier rama mientras su contenido sea el del pin) y `status --porcelain -uall` rechaza también un fichero
**nuevo**. Cuatro medidas:

| caso | resultado |
|---|---|
| árbol limpio al pin | `365 files at nxnative 7861e7c…, none changed`, compila, 3.492.008 bytes |
| `BindlessElimination.cs` de `vendor/ryujinx` puesto encima | sale 1: `M dm/third_party/ryujinx/…/BindlessElimination.cs` |
| `Planted.cs` nuevo dentro de Ryujinx.Graphics.Shader | sale 1: `?? …/Planted.cs` |
| árbol sin el commit pinchado | sale 1: `does not have the pinned nxnative commit 7861e7c…` |

El `bin/` y `obj/` que deja la propia compilación no molestan: el `.gitignore` de nxnative los cubre
(`dm/third_party/ryujinx/.gitignore:1:bin/`), así que el gate pasa en la segunda ejecución.

**E1 — la selección.** 47 de los 1.004 sombreadores cubren **todos** los caminos de reflexión, tomando
enteros los raros: los 33 con `sbuf`, los 21 con `drvcb`, los 20 con `fetch1d`, los 20 con `support`, los 2 de
geometría, más 8 de cada camino común. Corrección a la tabla que di antes de medir: los «29 con imágenes» no
eran imágenes sino `sbuf` con `rw`. En los 1.004 no hay **ni un** enlace de imagen (`kind` sólo toma cbuf, c1,
tex, samp_tex, support, drvcb, sbuf, geometry), así que `res['images']` está vacío en todo el juego y esa rama
del escritor no se puede comparar: no existe para HWDE.

**Las variantes, enumeradas.** Son tres formas de invocación y se midieron: 4 llamadas base (12+12+11+12 = 47
trabajos, una por sombreador), 2 llamadas de geometría × 5 topologías (`_g0`..`_g4`, 10 trabajos) y 4
retraducciones de entradas enteras (`job1_<key>`, 1 trabajo cada una). 61 trabajos, 61 `.res.json`, 71 `.spv`
(los de geometría escriben también `.reader.spv`). Capturadas con un tap en `XLATE` colocado junto a las DLL
pinchadas, para que el `check_tools` de la cadena viera el juego de herramientas real; `own_compilers.py` es
el que permite que spirv-cross y Metal de este Mac no coincidan con el lock sin cambiar la cadena.

**El resultado, byte a byte.** `shaders 47: ok 47` con el traductor pinchado; el de NativeAOT sobre los mismos
61 trabajos:

| | iguales | distintos | ausentes |
|---|---|---|---|
| SPIR-V (71) | **71** | 0 | 0 |
| `.res.json` (61) | 41 | 0 | **20** |

**El núcleo de la traducción es equivalente: los 71 SPIR-V son idénticos byte a byte.** Lo que falla es sólo
la reflexión, y en una sola línea. Los 20 que faltan son **exactamente** los 20 con `fetch1d`, con
`NotSupportedException: JsonTypeInfo metadata for type 'System.Int32' was not provided by TypeInfoResolver of
type 'EmptyJsonTypeInfoResolver'`. La línea es ésta de `Program.cs`:

```csharp
if (acc.Fetch1D.Count > 0) { var f1 = new JsonArray(); foreach (int h in acc.Fetch1D) f1.Add(h); res["fetch1d"] = f1; }
```

`f1.Add(h)` con `h` entero resuelve a `JsonArray.Add<T>(T)`, que pasa por `JsonSerializer` con el resolutor por
defecto: bajo NativeAOT no hay metadatos para `System.Int32` y lanza. Todas las demás escrituras usan
`new JsonObject { ["x"] = valor }`, que son las conversiones implícitas a `JsonValue` y sí son seguras en AOT —
y están **probadas**: `cbufs` en 34 de los 41 que sí se escribieron, `sbufs` en 23, `textures` en 8, `notes`
(que usa el cast `(JsonNode)n`) y `geometry_stride` y `frag_out_map`. De los seis avisos IL, muerde uno.

Así que el aviso era una señal real, no decorativa, y la comparación acotada la localizó en 47 sombreadores en
vez de 1.004. Pero la conclusión del auditor se cumple en el otro sentido: hace falta **cambiar `Program.cs`**,
y eso mueve `xlate_source`, el lock y por tanto `V` — que de todos modos se movía, porque `dmsh_chain.py:18`
mete `tools/dmsh_chain.py` y `tools/dmsh_chain.lock` en `FILES` y `version()` hashea su contenido. `V` hoy es
`37275f7782d0`. De ahí que E2 deba repetirse **sobre el binario final** y que E5 no sea opcional.

### S11, el traductor: E3, el parche declarado (2026-12-04)

El arreglo es **una línea**, en `games/hwde/tools/dmsh_xlate/patches/0001-fetch1d-json-without-the-generic-add.patch`:

```diff
-                if (acc.Fetch1D.Count > 0) { var f1 = new JsonArray(); foreach (int h in acc.Fetch1D) f1.Add(h); res["fetch1d"] = f1; }
+                if (acc.Fetch1D.Count > 0) { var f1 = new JsonArray(); foreach (int h in acc.Fetch1D) f1.Add(JsonValue.Create(h)); res["fetch1d"] = f1; }
```

Se aplica a una **copia**: el checkout se queda en el pin, y el orden del script es el que exige la procedencia.
Primero verifica las fuentes originales contra el commit (los 365 ficheros) y que su huella sea la que el lock
nombra hoy (`16bbef6c762573ee`); después `git apply --check` por cada parche, que **rechaza** un parche que ya no
encaje exactamente; después calcula la huella sobre las fuentes ya parcheadas; y al final exige que el binario
imprima esa huella. La procedencia pasa a ser dos cosas, las dos verificadas y las dos impresas: el commit
`7861e7c1a9913e020600b1cc7f65132427e9cc50` y los parches `43652913fd819e87`.

```
pinned source 16bbef6c762573ee at nxnative 7861e7c…: the fingerprint the chain records today
patch applied: 0001-fetch1d-json-without-the-generic-add.patch
source compiled: 5e6362881fe70ffc  (nxnative 7861e7c… + patches 43652913fd819e87)
note: dmsh_chain.lock still names 16bbef6c762573ee: the chain step has to record 5e6362881fe70ffc (and V moves)
wrote …/dmsh_xlate  (3491992 bytes, source 5e6362881fe70ffc, nxnative 7861e7c… + patches 43652913fd819e87)
```

El aviso IL **sigue** en esa línea, ahora como `Add<JsonValue>(JsonValue)`: `JsonValue.Create(int)` devuelve un
`JsonValue`, y la resolución de sobrecargas elige igualmente el genérico `Add<T>`. La diferencia es que con un
`JsonNode` ese camino añade el nodo directamente, sin pasar por el serializador — que es exactamente lo que ya
hacían las líneas 190-193 con `Add<JsonObject>`, probadas por los 41 `.res.json` idénticos de E1. Medido sobre
los 61 trabajos capturados: **10 llamadas con código 0, 71 de 71 SPIR-V idénticos, 61 de 61 `.res.json`
idénticos**. Un `(JsonNode)` delante quitaría el aviso del todo, pero ensancharía el parche sin cambiar el
resultado medido, así que no se hace.

Una precisión que el auditor pidió y que hay que mantener: lo acreditado son **los caminos ejercitados**. Las
imágenes no tienen cobertura en HWDE porque el juego no tiene ni un enlace de imagen, así que de esa rama del
escritor no se puede decir nada.

### S11, el traductor: E2 completa sobre el binario final (2026-12-04)

Corpus entero, cero reutilización de caché (`shader cache: hit 0, rebuilt 1004`), `shaders 1004: ok 1004` con el
traductor pinchado. Las tres formas de invocación, enumeradas y medidas en esa captura:

| variante | trabajos |
|---|---|
| base (una por sombreador) | 1.004 |
| retraducción de entradas enteras (`job1_<key>`) | 240 |
| geometría × 5 topologías (`_g0`..`_g4`) | 10 |
| **total** | **1.254** en 250 llamadas |

El binario final (fuente `5e6362881fe70ffc` = nxnative `7861e7c…` + parches `43652913fd819e87`) corrido sobre
esas mismas 250 llamadas, en directorios separados:

| | iguales | distintos | ausentes |
|---|---|---|---|
| códigos de retorno (250 llamadas) | 250 (0 en los dos) | 0 | 0 |
| SPIR-V (1.254) | **1.254** | 0 | 0 |
| `.reader.spv` de geometría (10) | **10** | 0 | 0 |
| `.res.json` (1.254) | **1.254** | 0 | 0 |

Ni un fichero de más ni de menos. **Equivalencia acreditada sobre el corpus completo y todas las variantes
declaradas, con el binario final**, que es lo que el auditor exigía: que se hubieran escrito los SPIR-V no
convertía en correcta una ejecución terminada con excepciones, y ahora no termina con ninguna.

Queda pendiente la cadena (E4: `tools_now()` identifica el binario que se ejecuta, se retiran los tres campos de
DLL muertas, lock nuevo, `V` se mueve desde `37275f7782d0`, y `dotnet` sale de `BUILD_TOOLS`) y la app (E5:
paquete reconstruido para la cadena nueva y sesión corta con título, película y combate). S11 **no** está
cerrada.

### S11, el traductor: E4, la cadena (2026-12-04)

**Lo que mide la cadena.** `tools_now()` hasheaba tres DLL al lado del lanzador, porque el traductor era .NET
dependiente del framework y el lanzador era sólo el apphost de .NET — los mismos bytes cualquier cosa que
cargara, así que las DLL eran lo único que valía la pena medir. Ya no existen: ahora mide el programa.

| lock | antes | ahora |
|---|---|---|
| `dmsh_xlate.dll` | `08d31903d666ea0c` | — |
| `Ryujinx.Graphics.Shader.dll` | `eb315f0da558ca5a` | — |
| `Ryujinx.Common.dll` | `b99db57e72c1fa16` | — |
| `dmsh_xlate` | — | `609d8495f8963913` |
| `xlate_source` | `16bbef6c762573ee` | `5e6362881fe70ffc` |
| `spirv-cross`, `metal_macosx`, `metal_iphoneos` | sin tocar | sin tocar |

Las tres líneas de compilador se quedan **exactamente** como estaban, y eso costó un intento: `--update-lock`
las reescribió con las de este Mac (`242d2c694be3ec91`, metal 32023.922) y lo deshice. El lock es el registro
de los compiladores con los que las bibliotecas se **probaron** (`own_compilers.py`), y este cambio no probó
nada con otro Xcode ni otro spirv-cross; dejarlas habría sido un registro falso. `--update-lock` tampoco puede
hacer el primer paso solo: se niega a escribir un lock cuya fuente no coincide con el pin que él mismo lee
(`dmsh_chain.py:97`), que es justo la protección contra un cambio de fuente silencioso. Mover ese pin es el
acto declarado.

**`V` se movió: `37275f7782d0` → `b81744968b78`**, y el header regenerado (`--header`) ya lo dice. No es porque
las traducciones cambien — son idénticas byte a byte — sino porque `version()` hashea el contenido de
`dmsh_chain.py` y del lock, y los dos cambiaron. Consecuencia: la biblioteca que la app lleva hoy
(`b-37275f7782d0`) no vale para esta cadena y hay que construir `b-b81744968b78/`. Eso es E5.

**El prebuilt.** `prebuilt/macos-arm64/dmsh_xlate/` pasa de 12 ficheros copiados de `games/aoc` (declarados en
`aoc-import.json`, que baja de 462 a 450 entradas) a un solo programa de 3.491.992 bytes compilado aquí. El
registro del repositorio (`tools/translator_changes.json`) pierde la entrada del `.dll` y gana una del
programa, donde lo que antes era igualdad de bytes con el donante pasa a ser la comparación del corpus
completo — el gate de S1 ahora exige justamente eso: que el hash **no** sea el del donante y que la entrada
responda con la medición (`1.254`) y no con un hash.

**Lo que NO hice, y por qué.** `dotnet` sigue en `BUILD_TOOLS` de `build_hwde.py`, así que
`test_no_launcher_game_build_runs_the_dotnet_sdk` sigue rojo. No es olvido: el SDK no lo invoca
`build_hwde.py`, lo invoca el driver copiado de nxnative, `third_party/nxnative/build_ipa_from_nsp.py:360-363`
(`dotnet restore` + `dotnet build` de nx_extract, desde `build_nx_extract`, llamada en las líneas 466 y 1638),
más el `shutil.which('dotnet')` de la línea 1576. Quitar `dotnet` del PATH sin tocar eso rompería la build en
`--phase host`. Ese rojo sigue siendo la medida de lo que falta: que el driver use el `nx_extract` que ya está
en el prebuilt en vez de compilar el suyo.

**La cadena nueva, de punta a punta.** No basta con que el lock cuadre; hay que construir con ella. Con un
árbol de fuentes montado como lo monta `build_hwde.py` (el prebuilt copiado a `dmsh_xlate_bin`, y los tres
ficheros de cadena cambiados encima) y tres sombreadores: `shaders 3: ok 3`, la biblioteca sale en
`b-b81744968b78/` con sus 13 ficheros, y la reflexión de cada uno es **idéntica** a la de
`b-37275f7782d0/` salvo el propio campo `chain`. `dmsh_chain.py --check-tools` deja ver sólo lo que debe: las
tres líneas de compilador de este Mac, que `own_compilers.py` tolera con su nota; los dos campos del traductor
coinciden.

**Las suites.** Gate de S1 28 OK y la de hwde 183 OK. La del repositorio da 7 fallos y 33 errores, y eso no
dice nada por sí solo: medido contra un árbol separado en HEAD (`79cfd52a`), **los dos dan 2.663 tests, 7
fallos y 33 errores, y los 42 nombres son exactamente los mismos**. Son preexistentes (botw, oot, xc3,
odyssey, mods del Launcher, iOS, el Python que lleva el Launcher), y entre ellos ya estaba
`test_no_launcher_game_build_runs_the_dotnet_sdk`. Ninguna regresión de este cambio.

### S11, el traductor: el cierre de .NET y el lock corregido (2026-12-04, misma tarde)

**El .NET que quedaba, fuera — y era menos de lo que yo temía.** Lo medí antes de tocar nada: el driver
compila `nx_extract` con el SDK en `build_nx_extract`, llamada en dos sitios, y **ninguno de los dos está en el
camino de este juego**. La línea 466 está dentro de `survey()`, que sólo corre cuando no hay perfil de juego
(y el `which('dotnet')` de la 1576 también); la 1638 está en el `main()` del NSP completo, y `build_hwde.py`
llama al driver con `--extracted`, una rama que nunca llama a `build_nx_extract`. Lo único que quedaba era
`check_prereqs`, que exigía `dotnet` en el PATH para un paso que nadie ejecuta.

Tres cambios, ninguno a ciegas:

| | |
|---|---|
| `build_ipa_from_nsp.py` | `check_prereqs(..., dotnet=True)`; la rama `--extracted` pasa `dotnet=False`. El `main()` completo mantiene la exigencia, porque ahí sí se compila el extractor |
| `build_hwde.py` | `dotnet` fuera de `BUILD_TOOLS`, `pinned_tools()` sin `DOTNET_ROOT`, y fuera los `NUGET_*` / `DOTNET_*` y `DM_NUGET_SOURCE` |
| `build_hwde.py` | fuera `prepare_offline_dependencies` y `LIBHAC_SHA256`: **nadie los llamaba** desde que el extractor es prebuilt, así que preparaba un feed de NuGet para nada |

**`test_no_launcher_game_build_runs_the_dotnet_sdk` está verde**, y con él toda la suite de la tienda offline:
26 OK. Ese rojo era la medida de lo que faltaba desde el 2026-12-03 y ya no mide nada.

**El lock, corregido.** Conservar las huellas viejas de spirv-cross y Metal era un error, y el auditor lo
señaló: hacían del lock el registro de lo que probó **upstream**, no de lo que construye estos artefactos. Y
ninguno de los dos valores es alcanzable aquí:

| herramienta | el lock decía | lo que de verdad corre |
|---|---|---|
| spirv-cross | `d9dc197f061b42a5` (el binario de upstream) | `ab4e5ea02f71cdd4`, compilado de la fuente pinchada 1.4.363.0 commit `f11ba9f` por `tools/deps`, que es lo que `pinned_tools()` pone primero en el PATH (el de Homebrew, `242d2c694be3ec91`, no lo usa la build) |
| Metal (macOS e iOS) | `32023.921 (metalfe-32023.921.6)` | `32023.922 (metalfe-32023.922.4)`, la única cadena Metal instalada |

Así que el lock ahora nombra lo que corre, y **`dmsh_chain.py --check-tools` pasa en estricto, exit 0**, con el
PATH que monta la build: la tolerancia de `own_compilers.py` ya no hace falta para este juego. Lo que probó
upstream se guarda en `third_party/COPIES.md`, no en el lock. Un aviso para E5: sin `DEVELOPER_DIR`,
`xcrun -sdk macosx metal --version` **no encuentra el compilador** en este Mac, así que la build tiene que
llevarlo puesto.

**`V` se movió otra vez: `b81744968b78` → `75e4fecce5f1`**, y corrige lo escrito más arriba: la biblioteca a
construir es `b-75e4fecce5f1/`. No costó nada porque todavía no se había construido ninguna para la anterior
(los tres sombreadores de la comprobación de punta a punta eran de un directorio temporal, no de una entrega).

**Y una corrección a mi propio informe:** la comparación del traductor en E1 y E2 corrió con el spirv-cross de
Homebrew en el PATH, no con el de la build. No afecta a nada de lo medido — spirv-cross corre **después** del
traductor, y lo que se comparó fueron los `.spv` y `.res.json` que el traductor escribe — pero queda dicho.

Lo que sigue pendiente es lo que dijo el auditor: construir los 1.004 para la cadena nueva, empaquetar, y
después la prueba del dueño con esa app y sin mezclarla con las anteriores. Y el CVE-2026-111497 del
ILCompiler 10.0.12 sigue siendo decisión suya.

### S11, E5: dos defectos que sólo salen construyendo (2026-12-04)

La build completa falló dos veces antes de llegar a los sombreadores, y las dos causas valían el intento.

**1. `verify_prebuilt()` llevaba un día roto, y nadie lo sabía.** Compara el fichero `SHA256SUMS` **entero** con
el contenido de `dmsh_xlate/` sólo:

```python
expected = {cada rel de SHA256SUMS}          # dmsh_xlate/dmsh_xlate  Y  nx_extract
actual   = {ficheros dentro de dmsh_xlate/}  # nunca puede contener nx_extract
if actual != expected: raise
```

En cuanto S11 añadió la línea de `nx_extract` (2026-12-03), el check empezó a fallar sobre un árbol **correcto**:
`error: shader translator file set differs from SHA256SUMS`. No se notó durante un día porque ningún test lo
ejecutaba y no hubo build completa en medio. Arreglado comparando sólo las líneas de `dmsh_xlate/` con esa
carpeta — cada línea sigue verificada por digest, y lo que la comparación de conjuntos caza es un fichero
**intruso** dentro de la carpeta del traductor, que ahora el error nombra. Y con cinco tests nuevos
(`tests/test_s11_prebuilt.py`, suite de hwde 188 OK): el árbol real pasa su propio check, las dos líneas existen,
un fichero plantado se caza, un byte cambiado se caza, y el programa es el que el lock nombra.

**2. El compilador Metal no se encontraba, y el mensaje mandaba al sitio equivocado.** La build murió con
«install it with `xcodebuild -downloadComponent MetalToolchain`» teniendo la cadena Metal instalada. La causa:

```
xcode-select -p  →  /Library/Developer/CommandLineTools     (no lleva metal)
DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer  →  Apple metal version 32023.922
```

Una build que depende de que quien la lanza haya exportado `DEVELOPER_DIR` falla distinto para cada persona, así
que `environment()` lo nombra cuando el llamante no lo ha puesto y hay un Xcode al que apuntar. El entorno sigue
ganando, que es como se elige un segundo Xcode. Lo comprobé a propósito **sin** `DEVELOPER_DIR` en el entorno,
para que lo pusiera el código y no yo.

### Un tercer defecto: el `xcrun` que corre este proceso (2026-12-04)

El arreglo anterior no bastó. `environment()` devuelve un diccionario para los *subprocesos*, y `package()`
—que corre en este mismo proceso— le pregunta al compilador de Metal su versión para `build-info.json` sin
pasar entorno:

```
build_hwde.py:242   subprocess.check_output(['xcrun','-sdk','macosx','metal','--version'], text=True)
```

Así que la build llegó hasta el final de los shaders y murió al empaquetar, con los 1.004 ya compilados:

```
[11:16:20] ✓ [5/6] Mac shaders (0:41): 1,004 of 1,004 shaders ready (0 from the cache)
xcrun: error: unable to find utility "metal", not a developer tool or in PATH
```

La elección del Xcode pasa a `select_developer_dir()`, que escribe en `os.environ` y no sólo en el diccionario
que se les pasa a los hijos; `environment()` la llama y hereda el valor. Medido a propósito sin `DEVELOPER_DIR`
en el entorno:

```
before: None
selected: /Applications/Xcode.app/Contents/Developer
Apple metal version 32023.922 (metalfe-32023.922.4)
```

### E5, cierre: la app final y lo que lleva dentro (2026-12-04)

Orden del auditor: quitar la dependencia restante, construir con herramientas correctamente identificadas y
verificar que el paquete lleva esa cadena.

**Las herramientas que esta build ejecutó de verdad**, no las que el lock decía antes. `tools_now()` bajo el
PATH de la build, al lado del fichero de registro, línea por línea:

```
  dmsh_xlate       609d8495f8963913        dmsh_xlate      609d8495f8963913
  xlate_source     5e6362881fe70ffc        xlate_source    5e6362881fe70ffc
  spirv-cross      ab4e5ea02f71cdd4        spirv-cross     ab4e5ea02f71cdd4
  metal_macosx     ...32023.922...         metal_macosx    ...32023.922...
  metal_iphoneos   ...32023.922...         metal_iphoneos  ...32023.922...
```

`dmsh_chain.py --check-tools` sale 0 sin una sola línea de aviso. Ninguna discrepancia que resolver. Las rutas
reales, para que conste cuál spirv-cross es:

```
spirv-cross  -> ~/Library/Caches/MacNativeGames/deps/spirv-cross-1.4.363.0-f11ba9f0b21b/bin/spirv-cross
zstd         -> ~/Library/Caches/MacNativeGames/deps/zstd-1.5.7/bin/zstd
metal        -> (no está en el PATH; se llama por xcrun con DEVELOPER_DIR)
```

**Los 1.004 de la cadena nueva.** Se compilaron enteros, sin caché, en la pasada de las 11:15
(`1,004 of 1,004 shaders ready (0 from the cache)`) dentro de `b-75e4fecce5f1`; la pasada de las 11:20, la que
terminó el paquete, los revalidó contra la caché (`1,004 from the cache`) y empaquetó. Ni un shader de otra
cadena entró.

**El paquete lleva esa cadena.** `HyruleWarriorsDE.app`, 13 GB, firmada y verificada
(`codesign --verify --deep --strict` dentro de la build):

```
Contents/Resources/game/shader-cache/b-75e4fecce5f1      3.767 ficheros
build-info.json  chain            75e4fecce5f1
build-info.json  compiler         Apple metal version 32023.922 (metalfe-32023.922.4)
build-info.json  repository_head  79cfd52a5f340ef456ae61a31f2d86edb005856e
source/dm/gfx/nvn/dmsh_chain.h   #define DMSH_CHAIN "75e4fecce5f1"
```

**La dependencia de .NET.** El test del repo que lo mide pasó de rojo a verde, y es la única diferencia en toda
la suite. 2.663 tests; en HEAD 7 fallos + 33 errores (40 nombres), ahora 6 + 33 (39 nombres), y el `diff` contra
la línea base de HEAD tiene exactamente una línea:

```
36d35
< FAIL: test_no_launcher_game_build_runs_the_dotnet_sdk
```

Ningún test nuevo falla respecto a HEAD —que es lo que esta comparación permite decir, y no "no hay
regresiones"—, y el único que cambia es el que esta story existía para arreglar. Suite de hwde: 188 OK (27
omitidos). `tests/test_offline_store`: 26 OK.

Lo que falta de E5 es lo que no me toca: la prueba del dueño con **esta** app y ninguna anterior —título,
película y entrada en combate—. Hasta entonces S11 sigue abierta.

### E5 en producto: la sesión del dueño con la app final (2026-12-04)

Albert jugó la app de la cadena `75e4fecce5f1` con un perfil desechable
(`DM_HWDE_PROFILE=~/MacNativeGames-work/hwde/e5/profile`, la vía que ya tenía `launcher.c`), así que ni una
línea de esta prueba cayó en `~/Library/Application Support/...` —carpeta que, dicho sea de paso, **no
existía**: no había partida anterior con la que mezclarse—. Su veredicto, textual: *"se juega muy bien,
desempeño correcto y pulido, gráficos impecables y lo mejor de todo ni un solo tartamudeo"*, y pasó la primera
misión. Lo visual y el feel los sella él; esto es lo que el log de sesión mide, 2.306 líneas.

**La cadena, desde dentro del producto.** Lo que ninguna comparación de ficheros acredita:

```
pipeline prewarm done: shaders 194 / render pipelines 182 / compute 0, background 49.5 ms;
  shader keys not in the shader map (another game version) 0
prewarm render rows: 182 reached compilation; 182 created, 0 failed
```

Cero shaders pedidos y no encontrados en `b-75e4fecce5f1`. El paquete lleva la cadena y el juego la consume.

**Película.** Entera y cerrada limpia, con el ritmo de presentación cambiando solo y volviendo:

```
[nvn] the game sets present interval 1 → 2        (60 → 30 para la película)
[movie] decoder destroyed: 176 packets in, 168 frames out; decoded 172 packets,
        average 2.84 ms per packet, longest 78.28 ms
[nvn] the game sets present interval 2 → 1        (vuelta a 60)
```

**Combate y misión.** 121.801 presentaciones y una entrega al display clavada a lo largo de 127.740 ticks:

```
submission ahead of target display p50 49.614 ms / min 49.450 ms
audio #0 device callbacks 292000: 0 underruns, 0.0 ms zero-padded
audren: rendered 624000 frames, 616484 of them not silent; render time mean 0.08 ms / max 0.26 (5 ms budget)
16 save commits, el más lento clone + swap 849 us
```

Décimas de milisegundo de desviación en la entrega, a lo largo de una partida entera. Eso es lo que se siente
como pulido, y es la medida de su "ni un solo tartamudeo".

**Los 28.136 frames descartados no son tartamudeo, y hay que decir por qué.** A mitad de partida le dije que el
contador seguía en 1.049; al cerrar estaba en 28.136, así que la frase se queda corta y la corrijo aquí. Los
cinco parones del display link son estos, y los cinco llegan pegados a `oe focus state → 1`, la ventana
perdiendo el foco:

```
stalled  23878 ms (26 ms of it active), dropped   702   (#1)
stalled  14120 ms (35 ms of it active), dropped   343   (#2)
stalled 571081 ms (37 ms of it active), dropped 16561   (#3)
stalled 362607 ms (37 ms of it active), dropped 10524   (#4)
stalled  21617 ms (30 ms of it active), dropped   631   (#5)
```

La clave está en el paréntesis: de 571 segundos de parón, **37 ms** tuvieron al juego intentando presentar. El
resto es la ventana en segundo plano, donde macOS no dispara el display link y el fallback descarta lo que nadie
iba a ver. 5 de 5 correlan con el foco. Ningún frame perdido mientras jugaba.

**Un rojo, y es real: el rumble.** 10 líneas `[RED]` en 2.306, todas lo mismo:

```
[RED] haptics: Couldn’t communicate with a helper application.           (línea 354)
[RED] haptics: ... (com.apple.CoreHaptics error -4810.)                  ×9
```

Ocho al empezar la partida (líneas 354-381) y dos sueltas después (1533, 1748). CoreHaptics no pudo hablar con
su proceso auxiliar. No es gráficos ni rendimiento, no afecta a nada de lo anterior, y es su propio arreglo:
queda **pendiente**, medido y sin diagnosticar.

**Cierre.** `received Mac game window closed: graceful exit` → `graphics suspended: in-flight GPU work drained`
→ `graceful exit done (0.009 s)`. Sin fuga, sin bloqueo, sin un error en el apagado.

### E5, la última pieza: la recarga del progreso (2026-12-04)

Relanzada la misma app con el mismo perfil. Lo que el host le entregó a la nueva sesión es, byte a byte, lo que
la anterior escribió al cerrar:

```
save/zmha.bin    6d007c83…  →  save.work/zmha.bin    6d007c83…
save/zmhasd.bin  dd7fa579…  →  save.work/zmhasd.bin  dd7fa579…
fs mount save: → …/profile/save.work (transactional save: work directory, swapped in atomically on Commit)
```

Y el arranque calentó **más** que el primero, porque aprendió de la partida: `prewarm done: shaders 225 /
render pipelines 234` contra 194/182, con los 83 renglones que la sesión dejó en `pso_user.tsv`. Cero `[RED]`
en este arranque, el rumble incluido: falla cuando el juego pide vibración por primera vez, no al arrancar.

El dueño confirmó en pantalla que la primera misión vuelve pasada. **E5 cerrada y S11 cerrada**, a falta del GO
del auditor para subir: nada commiteado todavía.

Lo que S11 deja abierto, declarado y no implementado:

- **El rumble.** `com.apple.CoreHaptics error -4810` y «couldn't communicate with a helper application». Su
  propio arreglo, sin diagnosticar.
- **Las nueve normas de empaquetado** declaradas una por una más arriba. No el test: corrección mía, porque
  lo dejé escrito como rojo pendiente y no lo es. `games/hwde/build.py` entró en `PATHS`/`BUILD_SCRIPTS`
  dentro de S10 (`334edd5a`), y medido hoy `tests/test_packaging_standard` da 8 tests OK. Que el test pase no
  convierte las nueve carencias en cumplidas: siguen siendo carencias, y siguen siendo su propia épica.

Lo que S11 **cierra**: `test_no_launcher_game_build_runs_the_dotnet_sdk` pasó a verde y es la única diferencia
en 2.663 tests respecto a HEAD. El muro que impedía que el Launcher publicado construyese este juego por .NET
ya no está.

## S12, E0 y E1: el rumble, leído y acotado fuera del juego

**Dónde falla.** `games/hwde/runtime/host/haptics_apple.m:50`, `[CHHapticEngine startAndReturnError:]`.
`report()` tiene cuatro sitios (50, 68, 71, 79), pero sólo el 50 es alcanzable mientras el reproductor está a
nil, que es el estado en el que queda tras cada fallo, y es el único que se puede repetir sin llegar a crear
un patrón. Lo que falla es **arrancar** el motor, no crearlo ni enviarle parámetros.

**El error, del header del SDK y no de memoria.** `CoreHaptics.framework/Headers/CHHapticErrors.h`:

```
CHHapticErrorCodeServerInitFailed = -4810,     //  "The haptic server failed to initialize."
```

La primera línea del log de la sesión del dueño, «Couldn't communicate with a helper application», es el mismo
fallo dicho por el sistema. `CHHapticErrorCodeNotSupported` es -4809 y no aparece en ningún renglón.

**El motor sí se crea.** `apply:` sólo se alcanza con el bit de `available` puesto, y ese bit sólo se pone en
`haptics_apple.m:129` (`dm_haptics_route(p, channels[p].count != 0)`) cuando `configure()` consiguió un
`CHHapticEngine` de GameController. Si el mando no declarase haptics no habría canal, no habría ruta, y no
habría un solo `[RED]`. Luego GameController entrega un motor que después no arranca.

**El reparto exacto de los diez renglones** del log `session-1796361826-781949000-44127.log`:

```
línea  68   controller 'Xbox Wireless Controller' connected: player 1 (npad 0)
líneas 120-220   oe focus state → 2 / 1, cuatro veces, ANTES del primer fallo
línea  354  [RED] haptics: Couldn't communicate with a helper application.      ← fallo 1
líneas 356, 358, 361, 364, 376, 379, 381   error -4810                          ← fallos 2-8
línea  1533  error -4810                                                        ← fallo 64
línea  1748  error -4810                                                        ← fallo 128
```

El contador `errors` de `haptics_apple.m:33` es **uno solo**, estático, compartido por los cuatro sitios de
`report()`: imprime los 8 primeros y después uno de cada 64. Así que diez renglones acreditan un **volumen
agregado** de entre 128 y 191 fallos, sin decir de qué sitio salió cada uno: la cuenta vale sea cual sea el
reparto, pero no acredita que todos fuesen de arranque. Que la línea 50 sea el único sitio alcanzable con el
reproductor a nil es un argumento de código, no una medición del log. Precisión del auditor, aplicada: lo
agregado está medido, la atribución está razonada, y E2 es lo que la medirá.

Y el motor se crea en la línea 68 y se intenta arrancar en la 354: **minutos después**, con cuatro cambios de
foco por medio. El hueco entre crear y arrancar es parte del contexto, no un detalle.

**Un hueco que E0 destapa.** El host no registra **nada** de la ruta de vibración: ni las localidades que
declaró el mando, ni cuántos canales montó, ni si quedó disponible. Lo único que llega al log es el `[RED]` con
límite de ruido. `grep` sobre `front_mac.m`, `haptics_apple.m` y `hle_haptics.c` no encuentra un solo log de
esa decisión, y el log de sesión no tiene ninguna aparición de «rumble» ni «vibrat».

**E1: cuatro contextos fuera del juego, 48 arranques, 48 OK.** Programas en
`scratchpad/s12e1/probe*.m`, cada uno copiando la regla del host (`configure()`: izquierda **y** derecha si el
mando ofrece las dos, si no la por defecto), su configuración (`playsHapticsOnly=YES`,
`autoShutdownEnabled=NO`) y su cola serie. Ninguno vibra: crean motores y llaman a `startAndReturnError:`.

```
mando medido: Xbox Wireless Controller (Xbox One), haptics present
localidades : All, Default, Handles, Left Handle, Left Trigger, Right Handle, Right Trigger, Triggers
regla aplicada: DOS motores, Left Handle + Right Handle

binario suelto, un motor, 5 recreados + 5 reutilizados         10/10 OK
binario suelto, DOS motores como el host, 5 + 5 intentos       20/20 OK
helper re-exec'd dentro de un .app ad-hoc, abierto por `open`  10/10 OK
motores envejecidos: creados en t=0, arrancados a 15/60/130 s   6/6  OK
motores parados cuatro veces sin haber arrancado (el stop()
de suspend() en cada cambio de foco), y luego arrancados        2/2  OK
```

Las dos primeras tiradas corrieron **con el juego vivo** (pid 45335), así que tampoco es que el juego ocupe el
servidor.

**Qué acreditan esos 48 y qué no.** Acreditan que para este mando la capacidad existe, el servidor de haptics
levanta y el motor arranca, en este Mac y hoy, en los cinco contextos de arriba. **No** acreditan que el host
lo monte mal: lo que queda aislado es una diferencia de contexto del proceso del juego, sin nombrar. Tampoco
acreditan permanencia del fallo dentro del juego: 128 fallos en una sesión son 128 fallos en esas condiciones.
Correcciones del auditor, aplicadas.

**Diferencias de contexto que E1 no ha cubierto**, declaradas una por una porque son el terreno de E2:

- El proceso del juego es `dmhost`, firmado ad-hoc con identidad propia (`dmhost-5555…`) e `Info.plist=not
  bound`, exec'd por el launcher del bundle. Esto **sí** lo copié (tercera tirada) y arranca igual, así que la
  identidad del helper por sí sola no es la causa.
- Lo que no copié: Metal, audio, el hilo de presentación con política time-constraint, las decenas de hilos y
  los puertos mach del juego real; el momento exacto dentro del combate; y el ciclo de vida completo de
  `suspend()`/`dm_haptics_clear()` encadenado con las notificaciones de AppKit.

**Lo que `available` nunca hace.** Tras el fallo, `apply:` reporta, llama a `dm_haptics_clear(self.player)` y
**deja la ruta puesta**: nada marca la vibración como no disponible, así que la siguiente petición con
intensidad distinta de cero vuelve a intentar arrancar el motor. Por eso 128 fallos en una sesión. El límite de
ruido existe; rendirse, no.

**Un contraste del propio juego, con su límite.** La segunda sesión con esta misma app
(`session-1796365027-569542000-45335.log`, 5.261 renglones, el mismo Xbox conectado en la línea 68) tiene
**cero** `[RED]` de haptics. Eso sitúa el fallo en el momento de pedir vibración y no en arrancar ni en
conectar el mando — pero cero errores **sin solicitudes no acredita que la ruta funcione**: hoy el host no
registra cuántas peticiones recibió, así que de esa sesión no se puede decir si pidió vibración y le salió
bien, o si no pidió. Precisión del auditor, y una razón más para instrumentar: sin contar las solicitudes, el
silencio no se puede leer.

## S12 E2: dar ojos a la ruta, sin cambiar su conducta

Lo que E1 dejó claro es que el fallo no se reproduce fuera del proceso del juego, así que la pasada siguiente
instrumenta y **no decide nada**. Conducta idéntica: los reintentos, el `dm_haptics_clear()` y la ruta son los
del donante, línea por línea. Límite del auditor, aceptado: cambiar cuándo se deja de reintentar podría tapar
una recuperación que todavía nadie ha medido, así que esa decisión no entra aquí.

**Lo que ahora dice el log.** Tres archivos, 30 renglones netos de código.

| en `haptics_apple.m` | antes | ahora |
|---|---|---|
| un fallo | la frase localizada del sistema y nada más | el sitio (`start`, `pattern/player`, `player start`, `sendParameters`), el motor por identidad y localidad, **su edad en segundos**, el dominio y el código del error, y las cuentas de ese motor |
| un arranque que funciona | nada | el primero de cada motor, y **el que funciona tras un fallo**, bajo su propio límite, porque el límite compartido se lo tragaba |
| la ruta | nada en absoluto | el mando, las localidades que declaró, cuántos motores montó y si quedó enrutada |
| el cierre | nada | un resumen de todos los contadores |
| el proceso | nada | una línea con el bundle, la ruta y el ejecutable, porque la identidad del proceso **no** quedó descartada por E1 |

El límite de ruido del donante se mantiene exacto —los 8 primeros y luego uno de cada 64—, pero **cada
intento se cuenta aunque no se imprima**: por motor, intentos / éxitos / fallos, y en total fallos y
recuperaciones. El contexto caro (el recuento de hilos de la tarea, que es una llamada trampa al kernel) se
recoge **una sola vez, asíncrono y fuera de la cola de haptics**, porque el primer fallo llega dentro de un
fotograma.

**Y los contadores de lo que el juego pide**, en `hle_haptics.c`, bajo el cerrojo que ya estaba tomado:
escrituras de motor recibidas, las que cambiaron un motor enrutado, y las tres formas de descartarlas —sin
ruta, valor repetido, apagado o suspendido—, más las instantáneas entregadas al sumidero. Existen por la
precisión del auditor: **cero errores no acredita que la ruta funcione**, porque puede significar que el juego
no pidió nada, y hasta hoy el host no sabía distinguirlo. Sólo cuentan; nada decide por ellos.

**Medido, con el adaptador real y motores falsos** (`t_haptics_apple`, que ya existía y ahora comprueba los
contadores: que los descartes y las escrituras enrutadas suman las recibidas, que cada motor lleva su
identidad, su localidad y su hora de nacimiento, y que el único fallo forzado y el arranque que funcionó
después están los dos contados):

```
[dm] haptics: engine #1 created for player 1 (Left Handle)
[dm] haptics: engine #2 created for player 1 (Right Handle)
[dm] haptics: engine #1 (Left Handle) started, 0.0 s after it was created
[RED] haptics: start failed on engine #1 (Left Handle), 1.1 s after it was created: ? code 0 —
      engine unavailable  [this engine: 4 attempts, 3 ok, 1 failed; all engines: 1 failures]
[dm] haptics: process context at the first failure: 3 threads, app active 1, pid 49553
[dm] haptics: engine #1 (Left Handle) started after 1 failures  [this engine: 5 attempts, 4 ok]
[dm] haptics: summary: the game wrote 16 motor values — 16 routed, 0 with no route, 0 repeated,
      0 off or suspended; 8 snapshots reached the engines
[dm] haptics: summary: engine #1 player 1 (Left Handle): 5 start attempts, 4 ok, 1 failed
[dm] haptics: summary: 1 failures in all, 1 starts that worked after a failure, 1 lines printed
```

**El coste declarado del libro de copias.** Cuatro archivos más entraron en la tabla de adaptaciones de
`third_party/COPIES.md` (26 → 30), con su `ours_sha256` repinado, y los tres números escritos a mano que la
acompañan —el del test y los dos del README— movidos a mano, que es lo que la casa exige: mover la cuenta
tiene que ser un acto declarado, no un efecto secundario.

**Un rojo que ya estaba.** `runtime/host/tests/t_nro` no enlaza: pide `aoc_scene_start` y `aoc_timing_apply`,
que viven en `hle_aoc_scene.c` y `loader.c`, y su regla sólo compila `t_nro.c`. Su binario nunca ha existido en
este árbol y no toca nada de esta story. Los **otros 24 tests de C del host pasan**, el de haptics incluido.

**La suite del repositorio, medida dos veces con el mismo método.** Un árbol desprendido en `HEAD`
(`0c39963e`) contra el árbol de trabajo, los dos con el Python del launcher:

```
HEAD          2.663 tests — failures=6, errors=33, skipped=65
este árbol    2.663 tests — failures=6, errors=33, skipped=65
diff de las 41 líneas FAIL/ERROR capturadas: ninguna diferencia
```

(La misma etiqueta que la sección de la integración corrige más abajo: 6 + 33 son **39** rojos de esta
suite; las 41 son líneas distintas de una captura que lleva también la de una suite hija.)

Ni un rojo nuevo y ni un verde nuevo: lo esperable de una story que sólo añade registro. Los 39 rojos son los
mismos de siempre, y el `diff` de nombres está medido, no supuesto.

### S12, lo que queda abierto al cerrar este commit (2026-12-05)

Este commit conserva el diagnóstico **con sus pendientes a la vista**, sin ampliar la story para fingir que
está cerrada. Lo que falta, nombrado:

- **La sesión real de combate.** Todo lo medido arriba sale del adaptador real con motores falsos
  (`t_haptics_apple`, pid 49553, 3 hilos): es el banco, no el juego. Los contadores de solicitudes existen
  precisamente porque **cero errores sin solicitudes no acredita nada**, y hasta que el dueño juegue un combate
  con la app instrumentada no hay ni una escritura de motor real medida. La app y su perfil están preparados;
  el log se recoge con `tee`.
- **La causa sigue sin determinarse.** E1 acotó que el fallo no se reproduce fuera del proceso
  (48 arranques, 48 bien, en cinco contextos) y E2 da ojos a la ruta dentro de él. Ni una de las dos nombra
  la causa. Dicho con el límite del auditor: el diagnóstico puede quedar cerrado aunque la causa no lo esté, y
  **eso por sí solo no cierra el rumble de S12**, que serán vibración real confirmada por el dueño o una
  limitación concreta nombrada y comunicada.
- **Limitar los reintentos no está decidido.** Si se propone, tiene que definir qué significa persistente,
  cuánto espera y cuándo vuelve a intentarlo —tras reconectar el mando, por ejemplo—, sin convertir un fallo
  transitorio en desactivación para toda la sesión. Hoy la conducta es la del donante, intacta.
- **Las cifras de suite de arriba describen este cambio, no la integración de upstream.** El merge de
  `origin/main` entra en un commit aparte y hay que volver a medirlas allí, porque con él entran un port nuevo
  y los tests de raíz que lo acompañan.
- **Un punto que ese merge deja que mirar:** upstream generalizó los ports NS2 con su propio `build.py`
  (`_update_standalone_ns2`, para `oot` y `fefw`) en `update_runtime.py`. HWDE hoy sólo figura en
  `FULL_BUILD_ONLY` y en `FULL_BUILD_VERSIONS`. Que las dos líneas se fusionen sin conflicto no dice que HWDE
  esté en la rama correcta de la estructura nueva; es una comprobación de la integración, no de esta story.

### La integración de upstream, medida (2026-12-05)

El merge de `origin/main` (`d70cf8f2`) entra en su propio commit, aparte del de S12. Lo que trae: un port
nativo nuevo entero —Fire Emblem: Fortune's Weave—, el orden de la estantería que el dueño del repositorio
fijó el 4 de diciembre, las carátulas de GameTDB, los mods de Ocarina y el techo sin tope a 165 fps.

**Lo que no tocó.** Ni un archivo de `games/hwde`, y ninguna de las 450 fuentes del donante (`games/aoc`) que
`third_party/aoc-import.json` pinea: el pin `4953283253fb…` sigue válido y el gate de copias no se mueve por
el merge. Eso está medido, no supuesto.

**Tres conflictos, los tres en registros de juegos**, porque los dos lados añadimos un juego a la misma tabla:

| archivo | resuelto como |
|---|---|
| `launcher/.../GameStrings.swift` | el orden nuevo de upstream **literal**, y `hwde` al final, provisional |
| `tools/builder/games.py` | la línea de `PAGE_GAMES` de upstream (con `fefw`) más `HWDE.id: HWDE` |
| `tools/builder/saves.py` | el diccionario reescrito de upstream más la entrada `hwde` |

El puesto de HWDE en la estantería **no bloquea la fusión y no se le atribuye a nadie**: la lista de arriba es
del dueño del repositorio, y de HWDE nadie ha preguntado, así que queda último con ese motivo escrito en el
código. Sin identificador de GameTDB: hay que verificarlo antes de añadirlo, y sin él la funda muestra el
icono de la app, que es conducta normal del Launcher.

**Los registros combinados, comprobados uno contra otro.** 26 juegos en la estantería sin duplicados,
`PAGES` y `PAGE_GAMES` con las mismas 20 claves, `Model.swift gamePages` igual a `PAGES`, `PROFILE_ENV` con
`hwde` → `DM_HWDE_PROFILE` y `fefw` → `TOTK_PROFILE_DIR`, y `hwde` fuera del mapa de GameTDB.

**El punto que el merge dejaba abierto, resuelto midiendo.** En `update_runtime.py` upstream generalizó los
ports con su propio `build.py` (`_update_standalone_ns2`, `oot` y `fefw`). HWDE **no cae ahí**: `plan()`
comprueba `FULL_BUILD_ONLY` en la línea 764, antes de la rama de esos ports en la 775, así que una app de HWDE
sigue pidiendo reconstrucción completa desde los archivos del juego, que es su conducta de antes del merge.

**La suite del repositorio, árbol fusionado contra upstream solo, mismo intérprete:**

```
árbol fusionado   2.725 tests — failures=5, errors=33, skipped=64, expected failures=1
origin/main solo  2.673 tests — failures=5, errors=33, skipped=64, expected failures=1
diff de las 43 líneas FAIL/ERROR capturadas: ninguna diferencia, en ningún sentido
```

**Una corrección de etiqueta, porque 5 + 33 son 38 y no 43.** Los rojos de la suite exterior son **38**,
los que dice su resumen. Las 43 son las líneas `FAIL:` / `ERROR:` distintas que hay en la *captura*, y la
captura lleva además la salida de una suite hija: `test_tmnt_source` corre las 89 pruebas de TMNT en su
propio proceso y las suyas (`FAILED (errors=9)`) se imprimen en el mismo flujo. La comparación sigue en
pie —los dos árboles dan el mismo resumen **y** el mismo conjunto de 43 líneas—, pero el número que se
compara son líneas capturadas, no rojos de esta suite. Corregido aquí antes de que viajara a una PR.

52 tests más (los de HWDE) y **cero rojos nuevos**. La comparación de la story anterior —2.663 tests contra
`0c39963e`— describe aquel cambio, no esta integración; ésta es la suya.

**Los tests del Launcher, que hasta hoy no se habían corrido en esta rama.** Y ahí había un rojo mío sin ver:

```
origin/main solo        179 tests — 2 rojos
HEAD antes del merge    159 tests — 1 rojo  ← mío, y llevaba días ahí
árbol fusionado         179 tests — 2 rojos (los mismos dos de upstream)
```

El rojo mío era `test_porting_contract`: su lista escrita a mano no llevaba `hwde`. No lo vi porque la suite
del repositorio descubre `tests/` y no `launcher/tests`, y yo nunca corrí la segunda. Movidos a mano, como
exige la casa, los dos números del merge: la cuenta de `test_launcher_gametdb_covers` (25 → 26) y la lista de
`test_porting_contract`. **Los dos rojos que quedan son de upstream, no míos**: su propio commit de los mods
de Ocarina metió `'mods'` en `PAGES['oot']` y en `Model.swift`, y no movió
`launcher/tests/test_launcher_pages.py`, que sigue afirmando `('controls', 'storage', 'saves')` y que la
página Mods se rechaza. Se reproducen en `origin/main` limpio, sin nada de HWDE dentro, y no los toco.

**HWDE sobre el árbol fusionado:** sus 188 tests verdes (27 saltados), los 29 binarios de test de C del host
verdes, y el Launcher compila (`swift build`, 4,2 s). `t_nro` sigue sin enlazar, el rojo previo ya declarado.

### S12, la sesión del dueño: el fallo tiene nombre y no es el que creíamos (2026-12-05)

Media hora de combate real, nivel 2 completo, el juego perfecto. El log de esa sesión no es el que yo había
mandado recoger: **el `2>&1 | tee` no capturó nada**, porque el lanzador no hereda la tubería y escribe la
sesión dentro del perfil, en `session-<reloj>-<pid>.log`. Ahí está todo.

**La ruta se monta como el host quiere.** Esto retira cualquier sospecha sobre la configuración:

```
[dm] haptics: engine #1 created for player 1 (Left Handle)
[dm] haptics: engine #2 created for player 1 (Right Handle)
[dm] haptics: player 1 route: controller 'Xbox Wireless Controller', haptics present,
     localities [All, Default, Handles, Left Handle, Left Trigger, Right Handle, Right Trigger,
     Triggers], 2 engine(s) mounted → routed
```

**Y aquí se cae la premisa de la que partía toda la story.** El motor arranca:

```
[dm] haptics: engine #1 (Left Handle) started, 400.6 s after it was created
[RED] haptics: pattern/player failed on engine #1 (Left Handle), 400.6 s after it was created:
      NSCocoaErrorDomain code 4097 — Couldn't communicate with a helper application.
      [this engine: 1 attempts, 1 ok, 1 failed; all engines: 1 failures]
[dm] haptics: process context at the first failure: 44 threads, app active 1, pid 88958
[RED] haptics: start failed on engine #1 (Left Handle), 404.6 s after it was created:
      com.apple.CoreHaptics code -4810 …
```

El reparto por sitio, contado: **un fallo de `pattern/player` con 4097, y todos los demás arranques con
-4810**, 256 en media hora, hasta los 2.186,6 s, sin una sola recuperación. Ésta es exactamente la
atribución que el auditor prohibió dar por sabida con el contador compartido, y ahora está medida: el único
arranque que funcionó en toda la sesión es el primero, y el primer error **no es un arranque**.

Lo que cambia en el diagnóstico:

- **No es que el servidor nunca inicialice.** Inicializó: el motor arrancó. Lo que rompe la sesión es la
  primera petición real, la de construir el patrón y su reproductor. 4097 es la conexión XPC caída.
- **El -4810 pasa a ser consecuencia, no causa**, por orden medido: los 256 vienen todos después del 4097.
  La causalidad sigue siendo hipótesis; el orden no.
- **Las peticiones del juego están acreditadas sin necesidad del resumen.** `apply:` sólo cuenta un arranque
  después de `if (level.intensity == 0) return;`, así que cada uno de esos 256 intentos **es** una petición de
  vibración real y no nula. El juego pide; el ayudante no responde.
- **El motor #2 (Right Handle) se creó y nunca se intentó arrancar**: la ruta se atasca en el #1, que vuelve
  a empezar en cada petición porque `self.pattern` quedó en nil.
- **Un hueco de E1 que no vi.** Allí envejecí motores hasta 130 s y sólo les pedí *arrancar*. Aquí el motor
  llevaba **400 segundos** creado y lo primero que se le pidió fue un patrón. Ese caso no se probó nunca, y es
  la hipótesis más barata de comprobar: crear los dos motores como el host, esperar más de 400 s, arrancar y
  **entonces** pedir un `pattern/player`, fuera del juego.

**Y un defecto de mi propia instrumentación, que esta sesión destapó.** El resumen del cierre **no se imprimió
ni una vez**: `dm_haptics_apple_shutdown()` estaba registrado sólo con `atexit`, y la salida graciosa del host
termina en `_exit(0)`, que no ejecuta los `atexit` —el donante lo dice en su propio comentario para
`hlecount_flush()`, dos líneas más arriba, y yo no lo leí—. Corregido en `runtime/host/hle_lifecycle.c` con
una llamada débil junto a ese `hlecount_flush()`, declarada como la adaptación 31 del libro de copias. La
conducta del cierre no cambia: el mismo orden, el mismo plazo de 1,5 s y el mismo código de salida.

**El arreglo, medido.** El `dmhost` reconstruido, arrancado y cerrado con SIGTERM a los 50 s sin tocar el
mando (y una corrección de camino: la primera reconstrucción falló sin que yo lo viera, porque
`build_hwde.py` rechaza un `--output` que ya existe, así que lo que verifiqué la primera vez era el binario
viejo):

```
[dm] haptics: summary: the game wrote 33234 motor values — 6 routed, 0 with no route,
     31516 repeated, 1712 off or suspended; 6 snapshots reached the engines
[dm] haptics: summary: engine #1 player 1 (Left Handle): 0 start attempts, 0 ok, 0 failed
[dm] haptics: summary: engine #2 player 1 (Right Handle): 0 start attempts, 0 ok, 0 failed
[dm] haptics: summary: 0 failures in all, 0 starts that worked after a failure, 0 lines printed
[dm] received SIGTERM: graceful exit
```

El resumen ya sale, y de paso enseña para qué servían los contadores: en 50 segundos de menú el juego
escribió **33.234 valores de motor** de los que sólo **6** cambiaron un motor enrutado —31.516 repetían el
valor que ya tenía y 1.712 llegaron con la vibración apagada o suspendida—, y las sumas cuadran. Cero fallos
con cero arranques: sin estos contadores, ese cero se habría leído como «la ruta funciona».
