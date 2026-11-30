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
  60 fps survives real work. `aoc-timing` still reports **0 updates** for the whole minute, which is a
  separate open question and is not touched by any of this.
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
  **Still open, and not touched by this**: `aoc-timing` reports **0 updates** for the whole run, so
  nothing here shows the game's own logic advancing past this screen; the 60 fps is 60 fps of a 2D text
  screen, not of the game; and the picture itself is for the owner to judge — this agent cannot see a
  screen and did not try to.
- **The build defect E-BLACK-2 exposed and did *not* fix.** The capture had to be placed by hand because
  the donor build's strict path has no capture step: `build_ipa_from_nsp.py`'s `extracted_main()` — the
  `--extracted` path this port uses, and the one `build_hwde.py` calls — goes straight from `rewrite()`
  to `split_shaders()`, while `capture_glslc()` is only reached from the full NSP `main()`. Measured, not
  guessed: `profile_guess.build_sources()` on this extraction returns **`glslc_capture: True` — "main
  holds 11 GLSL sources and calls glslcCompile in subsdk0"** — so the full path would have run it. A
  clean rebuild in a fresh work folder would therefore lose the capture and go back to 997 and a black
  screen. That is a copy adaptation of its own (`third_party/nxnative/build_ipa_from_nsp.py`, declared
  and re-pinned), and it is a story, not a footnote.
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
- Whether `subsdk1`'s movie library needs the SDK 3 constructor take-over was not tested here — it is
  nxnative's finding, carried forward as S2's premise.
- No audio path was exercised.
