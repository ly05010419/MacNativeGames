# Hyrule Warriors: Definitive Edition on the Zelda-line runtime — what was found and done

A prototype, opened 2026-12-07 after upstream declined the nxnative-derived port (pull request #2477: "We keep one
implementation, our runtime, d2r_gfx and totk_xlate"). It does not replace that port: the playable one stays on
`hwde-reference-eblack2`, backed up, and is the reference this one is compared against.

What may be reused from it, and what may not: its **findings** — which module does what, which instruction forms appear
where, what the game's files hold — not a line of its nxnative-derived implementation. `games/aocx` did the same with
`games/aoc` ("was only read for findings").

## 1. The scaffold (2026-12-07)

Branch `hwde-on-zelda-runtime` from `origin/main` at `df507d0d`, in a worktree of its own.

`games/hwdex` copied from `games/aocx` — upstream's own Age of Calamity port, the same engine (Koei Tecmo's KTGL on NVN)
on the stack upstream accepts. 121 symlinks copied as symlinks, **0 broken**: the relative depth is unchanged, so they
still reach `shared/runtime` (51), `shared/third_party/d2r_gfx` (63), `games/totk` (3).

Changed from the copy, and nothing else yet:

| file | change |
|---|---|
| `runtime/game_version.h` | written fresh: title `0100AE00096EA000`, update v65536 (1.0.1), SDK 3.5.1, `GAME_HWDEX`, folder `HWDEX`, inbox id `hwdex`. The build IDs are the ones measured from the owner's cartridge; no game-specific address is defined until it is verified |
| `runtime/game_info.plist` | bundle id `org.macnativegames.hwdex-native` |
| `Makefile` | `GAME_HWDEX=1`, target `hwdex-native` |
| `third_party/d2r_gfx/gfx/nvn/nvn_mtl.m` | `GAME_HWDEX` added to the conditional that already lists ODYSSEY / MK8DX / RDR / AOCX (line 539). A local real copy, so no other game is touched |

Still aocx's text, to be rewritten and **not to be read as this port's provenance yet**: `README.md`,
`third_party/COPIES.md`, `scripts/build_aocx.py`, `scripts/prepare_aocx_shader_seed.py`, `tests/test_aocx.py`, `ios/`.

### Not done, and not claimed

Nothing has been built and nothing has run. There is no window, no screen and no input. The first milestone —
a recognizable screen and a visible response to a button press — is untouched.

## 2. The ARM64 rewrite, first run: two modules of four (superseded by section 4)

Upstream's own rewriter, with no change to it:

```sh
DM_RULESET=native DM_PRIVATE_GATES=0 python3 third_party/d2r/patch_nso.py <ExeFS>/<module> <work>/rewritten/local <module>
```

against the ExeFS already extracted from the owner's cartridge:

```
main  {'ldrsw_table': 1, 'plain': 2482, 'cond': 59, 'pcrel': 39, 'br': 1}
      cuts 0 obs 0 patch 103880 PATCH_OFF 0xd00000 PATCH_LEAD 0x0 slot_refs 2581 gates 0     → main.patched.bin, 13,735,368 B
sdk   {'ldrsw_table': 2, 'window': 7, 'plain': 6286, 'pcrel': 30, 'cond': 87, 'br': 2,
       'tpidrro_r': 48, 'cntpct': 29, 'tpidr_w': 4, 'svc': 106, 'tpidr_r': 2}
      cuts 0 obs 0 patch 265088 PATCH_OFF 0xa20000 PATCH_LEAD 0x0 slot_refs 6601 gates 135   → sdk.patched.bin, 10,881,920 B
```

What that does and does not say. It says these two modules pass through the rewriter without tripping any of its known
rejections. It does **not** say the rewriter is compatible with SDK 3.5.1, and it does not answer the host's main
unknown: nothing has run, so nothing is known about whether the rewritten code behaves. Real progress, with that scope
and no wider. (This paragraph replaced a first version that claimed "the AOT rewriter accepts this game's SDK 3.5.1
main and sdk" and called it "the single most load-bearing unknown answered" -- an overclaim the audit caught.)

## 3. The first concrete blocker (lifted in section 4)

`subsdk0` (GLSLC, NVN's run-time shader compiler) and `subsdk1` (NintendoSDK_movie 3.5.1) both stop at
`third_party/d2r/patch_nso.py:780`, `assert base and width` — a `br x18` dispatch whose jump table d2r does not
recognize:

```
AssertionError: jump table 2b7e24     (subsdk0)
AssertionError: jump table 1a8884     (subsdk1)
```

Disassembled, the two forms are different from each other:

```
subsdk0+0x2b7e24 — the bounds value is the index itself, after a subtraction
    sub    w18, w18, #0x18
    cmp    w18, #0x20
    b.hi   #0x2b7e68
    ldrsw  x18, [x11, x18, lsl #2]
    add    x18, x18, x11
    br     x18

subsdk1+0x1a8884 — the entry is loaded into x13; only the add writes x18, and two movs sit between it and the br
    sub    w18, w13, #3
    cmp    w18, #0x1a
    b.hi   #0x1a87f0
    ldrsw  x13, [x10, x18, lsl #2]
    add    x18, x13, x10
    mov    x1, x12
    mov    w13, w14
    br     x18
```

Both shapes are **already described** in the reference port's own rewriter, as findings about other games: a GLSLC whose
bounds check is on a subtracted copy, a movie module whose index arrives through a register copy, and an entry loaded
into a register other than x18 where only the add writes it (that last one credited there to armyja, nxnative pull
request #1). The reference port needed extra recognition for exactly these two module roles. d2r has not met them yet.

What this does **not** say: that the two sites above are the same instructions as the ones those notes name. Those notes
are about another game's modules. What is measured here is this game's two sites, printed above.

### What it costs, as far as can be told

The two modules that rewrote clean took minutes. The blocker is in one function of one tool, and the shapes are known
shapes — but "teach d2r two dispatch forms" is an estimate, and this log has already been wrong once by estimating
before building. No number is given here. The next step is to teach it the first form, re-run, and read what comes next.

## 4. The blocker lifted: four dispatch forms taught to d2r, four modules of four

One form at a time, with a re-run after each, `third_party/d2r/patch_nso.py`'s `ldrsw_table` was widened. The assertion
at the end of it is untouched: a dispatch that is not one of the recognized shapes still stops the rewrite, and no
`br x18` is accepted on trust. The recognition was written from this game's disassembly and the invariants that hold in
it, not copied from the reference port's implementation.

| form | measured at | what was widened |
|---|---|---|
| far base | `subsdk0+0x2b7e24`, base set 86 instructions earlier at `+0x2b7ca4` / `+0x2b7ccc` | the `adrp`/`add` that sets the table base is searched over the whole function prefix, not only the 48-instruction context d2r looked at |
| intervening instruction | `subsdk0+0x2b7e48` (`mov w8, #4`), `subsdk1+0x1a8884` (`mov x1, x12 ; mov w13, w14`) | the walk back from the `br` to the `add` that forms the target now steps over instructions, and refuses any that writes `x18` or branches |
| bound on a copied-from register | `subsdk0+0x72c56c` (`add w17,w17,#1 ; mov w1,w17 ; cmp w17,#4`), `+0x72c5e4` | the `cmp` may name the register the index was copied from, provided neither is written between the copy and the load |
| bound on a masked copy | `subsdk0+0x44cafc` (`and w16,w18,#0x3f ; cmp w16,#0xe ; … ; and x18,x18,#0x3f`) | the walk carries `(source, mask)`, so a bound proven on the same source under the **same** mask counts; a different mask does not |

All four modules now rewrite clean, and `main` and `sdk` print the same counts as before the edits. Equal counts mean
the recognizer took the same decisions at the same number of sites; they are **not** a demonstration that nothing
regressed, since nothing has run.

```
main      {'ldrsw_table': 1, 'plain': 2482, 'cond': 59, 'pcrel': 39, 'br': 1}
          cuts 0 obs 0 patch 103880 PATCH_OFF 0xd00000 slot_refs 2581 gates 0
subsdk0   {'ldrsw_table': 9, 'plain': 4448, 'cond': 184, 'pcrel': 18, 'br': 9}
          cuts 0 obs 0 patch 194008 PATCH_OFF 0xd90000 slot_refs 4659 gates 0
subsdk1   {'ldrsw_table': 4, 'plain': 6699, 'cond': 174, 'pcrel': 23, 'br': 4}
          cuts 0 obs 0 patch 292176 PATCH_OFF 0x6c0000 slot_refs 6900 gates 0
sdk       {'ldrsw_table': 2, 'window': 7, 'plain': 6286, 'pcrel': 30, 'cond': 87, 'br': 2,
           'tpidrro_r': 48, 'cntpct': 29, 'tpidr_w': 4, 'svc': 106, 'tpidr_r': 2}
          cuts 0 obs 0 patch 265088 PATCH_OFF 0xa20000 slot_refs 6601 gates 135
```

The one jump table checked by hand, independently of the rewriter: table at `0x959958`, 33 signed entries, every target
4-aligned, all inside `0x2b7ce8..0x2b7e68` and within ±8 KiB of the dispatch, 5 distinct targets.

### The test

`tests/test_d2r_jump_tables.py`, 10 cases, no game file needed: each case is assembled with `xcrun clang`, disassembled
with capstone, and placed in a crafted image with a signed-offset table laid where its `adrp`/`add` point. Four cases
are the accepted forms; seven are rejections — a bound under a different mask, a source written between the two masks
(section 4.1), a bound on a register written again afterwards, no bound at all, `x18` overwritten between the `add` and
the `br`, a target outside the function, and a target that is not 4-aligned.

That the tests bite was measured, not assumed: run unchanged against upstream's own copy of the recognizer
(`games/aocx/third_party/d2r/patch_nso.py`), **exactly the four acceptance cases fail and the rejections pass** — so
the four forms are what the widening adds. That says nothing about forms nobody wrote a case for: a battery of
rejections passing is not evidence that no hole is left, as section 4.1 shows.

### 4.1 A false positive in the masked-bound form, found by the audit and fixed

The first version of the masked-bound widening checked that the compared value and the index were masked from the same
register with the same mask, but not that the register still held the same value at both. The audit reproduced it on
the harness, with no game file:

```
and w16, w18, #0x3f
mov w18, #63            <- the register the bound was proven on, reassigned
cmp w16, #2
b.hi fuera
and x18, x18, #0x3f
ldrsw x18, [x15, x18, lsl #2]
```

It was accepted, returning a three-entry table while the index that reaches the load can be 63. The walk that refuses
writes to the tracked source ran only from the entry load back to the `b.hi`, so a write before the `cmp` was never
seen.

Fixed: the position of the index-forming `and` is now kept, and the masked bound additionally requires that no
instruction between the two `and`s writes the source. Measured: with the fix reverted the new case is accepted as
`(0x100000, 3)`; with the fix it is refused, and the other ten cases are unaffected. The four `.patched.bin` are
byte-identical before and after the fix, which credits that **this correction does not alter the four modules measured**
-- HWDE's own site at `subsdk0+0x44cafc` has no such write. It still credits nothing about running them.

### What it cost

Four widenings and the test, in one sitting: the four forms were found by enumerating the unrecognized dispatches with a
throw-away copy of the rewriter, and the last one took three attempts, because its real rejection was earlier in the walk
than it looked (`and x18, x18, #0x3f` writing a register the walk was tracking).

## 5. `make prepare`: the module tables are written; the RomFS is the blocker

`assets/expected-1.0.1.json` written, measured here and not copied: title `0100AE00096EA000`, update v65536 (1.0.1),
SDK 3.5.1, the five NSO build IDs read from the ExeFS headers, the five ExeFS SHA-256 (checked against the extraction's
own `EXPECTED.sha256`: all five OK), the four `rewritten_sha256` and sizes from section 4's run, and the RomFS facts in
this game's form. The ExeFS hashes and build IDs are the same measurements the reference port's pin file records --
findings, re-measured, not that port's implementation.

`scripts/prepare_runtime.py` changed for this game: the pin file, and `MODULES = ('main', 'subsdk0', 'subsdk1', 'sdk')`
instead of Age of Calamity's three. `rtld` is deliberately not rewritten: the host is the loader.

**The module half of `make prepare` works, for all four.** Run against the work folder:

```
main: DT_INIT ctor flag at 0xc2e108 (adrp x19 at +0x10, ldr at +0x14)
subsdk0: DT_INIT ctor flag at 0xd7df68 (adrp x19 at +0x10, ldr at +0x14)
subsdk1: DT_INIT ctor flag at 0x5990b8 (adrp x19 at +0x10, ldr at +0x14)
sdk: DT_INIT ctor flag at 0x9268a8 (adrp x19 at +0x10, ldr at +0x14)
→ build/runtime_tables.h, 8,815,009 B
```

| module | symbols | relocations | gates |
|---|---|---|---|
| main | 425 | 52,186 | 0 |
| subsdk0 | 98 | 70,823 | 0 |
| subsdk1 | 11,388 | 21,694 | 0 |
| sdk | 19,866 | 29,090 | 135 |

Every pin matched, the dynamic tables decoded, the RELR and RELA relocations passed their bounds assertions, the
constructor-state word was decoded in all four, and `_ZN2nn2os13GetSystemTickEv`'s PLT stub was located in `main` (the
script asserts exactly one match). What this does **not** say: that any of it is correct at run time. Nothing has run.

### The RomFS: packed flat, not merged again (the audit's third way)

`prepare_runtime.py` stopped at `romfs_config`: no `extracted/local/romfs/index.json`. Age of Calamity's RomFS arrives
as one merged image out of two NSPs; this game's extraction is 8,698 loose files. The first reading of that was a
two-way fork -- rebuild the image from the container, or give `romfs.c` a second read mode -- and both were wrong to
reach for. The audit named the third way, which is the one taken: `runtime/romfs.c` consumes paths, offsets, sizes and
hashes; it does **not** require the image to keep the container's structure. So the files that were already extracted
are packed into a flat image of this port's own, and BKTR is not solved again for it. No second read mode in the host.

`scripts/pack_romfs_image.py`, run against the extraction and its recorded manifest:

```
8698 files, 13690128104 bytes (13.69 GB) under .../hwde/e1-romfs/extract/RomFS
evidence: 8698 paths, sizes and first-32-byte headers all agree (not a hash of each file: the manifest holds none)
every one of the 8698 packed ranges is byte-for-byte its source file
{"files": 8698, "bytes": 13690128104, "image_sha256": "0bfa3b8a9fb0f036af2983004db007cbeffdc81c22482bc6634f762d8b2d3470"}
```

* The order is deterministic: sorted over the encoded bytes, which is what `romfs.c` asserts (`strcmp(previous, name) < 0`,
  line 229) and binary-searches with. Duplicate paths are refused; paths are relative, no leading slash, as
  `romfs_path_relative` produces before a lookup.
* No padding, so the image is exactly the sum of the file sizes -- 13,690,128,104 B, the figure the pin file records.
* Nothing is written inside the extraction; the script refuses an `--output` under it.
* **What this credits:** the image holds exactly the extraction it was given -- every packed range was read back out of
  the image and compared with its source file by SHA-256, all 8,698. **What it does not:** the integrity of the original
  cartridge. And the `--evidence` check is weaker than it sounds -- the recorded manifest holds paths, sizes and each
  file's first 32 bytes, not a hash of every file, so agreeing with it is not the same as the extraction being unaltered.

### `make prepare`, complete

```
{"runtime": {"modules": 4, "relocations": 173793, "main_plt": "0x6009e0"},
 "romfs": {"files": 8698, "index_bytes": 560083},
 "shared_fonts": "missing (the game stops with a message if it asks for one)"}
```

(`prepare_runtime.py`'s docstring had announced loose-file support its `romfs_config` never implemented -- the audit
caught it; it now says where the image comes from and leaves the reading to that script.)

## 6. It builds, the probe passes, and the first boot has a named blocker

**`make runtime`** -- after fetching SPIRV-Cross at the pinned commit `aa217aeb` into the work folder, which the
Makefile documents as a prerequisite -- stopped at the link:

```
Undefined symbols for architecture arm64:
  "_runtime_offline_override", referenced from: _runtime_override in services.o
```

That is the one shared-code change section 1 listed as a candidate and deliberately did not make on a guess. The
linker asked for it, so it was made: `GAME_HWDEX` added to `shared/runtime/offline_host.c`'s `#if` list (and to its
header note and `#endif` comment). Gated on the token, so no other game's build changes. Then:

```
→ build/hwdex-native, 13,393,824 B
```

**`make probe` passes:**

```json
{"status":"pass","execution":"native arm64 main PLT -> sdk -> host timer -> return","calls":4000,"threads":4,
 "modules":[{"name":"main","relative":51475,"symbolic":711,"cross":707,"weak_zero":4},
            {"name":"subsdk0","relative":70739,"symbolic":84,"cross":79,"weak_zero":4},
            {"name":"subsdk1","relative":1751,"symbolic":19943,"cross":8478,"weak_zero":4},
            {"name":"sdk","relative":8564,"symbolic":20526,"cross":10,"weak_zero":6}],
 "scope":"cross-module calls; constructors and game entry not run"}
```

**`make boot` gets a long way and then crashes.** It maps and relocates all four modules, runs `nn::init::Start`,
`nnosInitialize`, `nninitInitializeSdkModule`, `nninitStartup`, then every module's `DT_INIT` (state=2 in all four,
init_array 42 / 5 / 46 / 103), enters `nnMain`, verifies the 13.69 GB RomFS in 4.5 s, mounts it ("native read-only
RomFS ready: 8698 files"), creates its first game thread, opens a window (3024x1700 at 120 Hz) and initializes Metal on
an Apple M5 Pro. Then:

```
signal=0xb  fault=0x0  esr=0x92000006
pc = sdk+0x24a51c   __nnDetailNintendoSdkNsoFile +0x1106c   (a non-exported helper)
lr = sdk+0x246304   nv::GetGraphicsMemoryInfo(nv::MemoryInfo*) +0x24
     main+0x2abf40 → main+0x2ad288 → nnMain+0x1c
```

A null read inside the helper. **Correction, after the audit refused the first reading of this stack:** that stack
does not show the call was inlined, and it does not show a hook on the exported symbol cannot work. Both claims were
wrong. The LR simply falls *inside* the exported function. Disassembled, the path is plain:

```
main+0x2abf38  add  x0, sp, #0xa68
main+0x2abf3c  bl   #0x600b80     → PLT stub → slot 0xc20cc8, JUMP_SLOT (kind 1026) → nv::GetGraphicsMemoryInfo
main+0x2abf40  bl   #0x600b90     → PLT stub → slot 0xc20cd0, JUMP_SLOT          → nv::DumpGraphicsMemoryInfo

sdk+0x2462e0  nv::GetGraphicsMemoryInfo, 88 bytes, exported:
   ... str xzr,[sp] ; mov x0, sp ; bl #0x24a500   ← a real call to the internal helper, not an inlined one
   ldrsw x8,[sp] ; str x8,[x19] ; ldrsw x8,[sp,#4] ; str x8,[x19,#8] ; ... ; str x8,[x19,#0x18] ; ret
```

So the game reaches both through PLT stubs whose relocations name the exported symbols, and a hook on those names
**does** fire: `runtime/loader.c:256` consults `runtime_override` for every symbolic relocation **before** a module's
own definition (lines 262-263). Nothing was overridden, so the slots simply bound to sdk's own code -- which reads the
object `nv::InitializeGraphics` would have built, and the host replaces that with a Metal context and never builds it.
That, and only that, is what was missing. The two calls being consecutive is why answering one alone moves the fault.

The crash and the pair of readers are a **finding** of the reference port, which died in the same helper on 2026-11-30
and names `sdk+0x24a500`. The finding is reused with attribution; none of its implementation is.

## 7. The two nv readers answered, and the boot moves on

**The contract, read off this SDK's own code** (above, `sdk+0x246304..0x246320`): the helper fills a 16-byte scratch
with four int32, and the exported wrapper sign-extends each into a 64-bit field at the caller's buffer +0, +8, +0x10,
+0x18. The wrapper writes four signed 64-bit fields, each of which must fit in an int32 to be what the SDK would have
produced. That is the **write extent** this hook has to satisfy, 32 bytes, and it is what the tests below pin; it does
not by itself establish `nv::MemoryInfo`'s total size, which nothing here measures. `DumpGraphicsMemoryInfo` takes nothing and returns nothing.

**Written in `runtime/gfx_bridge.c`**, as two more `__DATA,totkgfx` entries beside the `nv::InitializeGraphics` one
already there. All four fields are reported as **zero, stated as "not available"**: the driver they describe is not
present -- NVN is a host null device and the graphics context is Metal's -- so plausible figures derived from the
host's heap would be an invented reading of hardware nobody measured. This is not a claim about the device's memory.

That is safe only because the game reads nothing back, and that was measured here rather than taken from the reference
note: the caller is `main+0x2abb40`, 419 instructions; it passes the buffer at `sp+0xa68`, and in the whole function
there is **no load from `sp+0xa60..0xa8f`** and the address is never stored anywhere -- the only mention of `#0xa68`
is the `add` that passes it. If a consumer ever appears that stops holding, and the int32 range is the constraint on
whatever replaces the zeros.

**`tests/test_nv_meminfo.py`, 8 cases, green.** It checks what the audit asked for -- that resolution picks the host's
implementation, not merely that something links:

* `runtime_override` is consulted before a module's own definition in `loader.c` (the claim that was wrong above is now
  a test), and it reaches the graphics table. This one reads the code; it does not run the resolver. The integration
  evidence is the boot itself -- the hook's own line appears in the log below;
* both symbols have an entry, since answering one alone moves the fault;
* the `Get` entry's recorded reason says the figures are *unavailable*, not that they are device memory;
* the hook is **compiled out of the shipped file and run** under AddressSanitizer against a 32-byte buffer inside a
  96-byte `0xA5` canary field: exactly the 32 bytes are written, nothing before, nothing after, all four fields zero,
  each within int32, and a null buffer is refused rather than faulted on;
* and on the four shared lines: `GAME_HWDEX` is in the gate of the region that *defines* `runtime_offline_override`,
  `GAME_HWDEX 1` is in this port's `game_version.h`, and `nm` finds `_runtime_offline_override` in the built host.

**The boot after it.** No SIGSEGV; the dump hook's line appears in the log, so the override fired. It now reaches:

```
native VI display initialized
[nvn] WindowInitialize swapchain 3 images, interval 1, first 1920x1080, format 0x25
[nvn-mtl] presentation 60 Hz, interval mode game
[audio] CoreAudio output 48000 Hz stereo
[audio] renderer open 48000 Hz x240, voices 328 effects 11 submixes 11 sinks 1 splitters 0/0 REV3
seven more game threads, services audren:u and set, 1 local user ("Local")
```

and then stops on an SDK assertion, not a crash:

```
guest Break reason=0 result=0
  sdk+0x4305c   nn::diag::detail::AbortImpl(...)
  sdk+0x431a4   nn::diag::detail::OnAssertionFailure(...)
  sdk+0xabf90   nn::account::CloseUser(nn::account::UserHandle const&)
  main+0x2ac530 → main+0x2ad298 → nnMain+0x1c
FAIL: original SDK Break
```

**The next blocker is in `nn::account`** -- see section 8, which corrects the function this first read of the
backtrace named.

**One gate to note for the milestone**, measured in this same log and not yet touched: `[nvn-mtl] GPU submission
disabled: work is encoded but never submitted (no picture, no GPU results); TOTK_GPU_ALLOW_SUBMIT=1 re-enables it`.
So even past the account assertion, a picture needs that flag.

## 8. The account abort: not `CloseUser`, and not a handle the host built wrong

The audit refused the first reading -- reaching an assertion inside `CloseUser` does not show the host built the handle
wrong -- and it was right twice over, because the assertion is not in `CloseUser` at all.

**Who called what, measured.** `main` imports exactly **three** `nn::account` symbols, and nothing else in the game
imports any:

| symbol | answered by |
|---|---|
| `nn::account::Initialize()` | the host (`shared/runtime/account.c`) |
| `nn::account::GetUserId(Uid*, UserHandle const&)` | the host |
| `nn::account::OpenPreselectedUser(UserHandle*)` | **nobody -- so sdk's own code ran** |

There is **no relocation for `CloseUser` anywhere in main**, and no instruction in any module calls `sdk+0xabf90`
directly (scanned all four). So `CloseUser` was never called. The backtrace blamed it for an arithmetic reason:

```
sdk+0xabed8  nn::account::OpenPreselectedUser, 184 bytes
   adrp x21,#0x933000 ; add x21,x21,#0x520
   ldp  x8,x9,[x21,#0x10] ; orr x8,x9,x8 ; cbz x8,#0xabf78     ← the preselected Uid is zero → abort
   ldr  x0,[x21,#0x28] ; ldr x8,[x0] ; ldr x8,[x8,#0x70] ; blr x8   ← otherwise open it through the service
   ... cbz w0,#0xabf48 ; ... str x8,[x19,#0x10] ; stp x9,x10,[x19] ; mov x0,x20 ; ret
0xabf78:  adrp x0,#0x78e000 ; add x0,x0,#0x20b ; mov x1,x0 ; mov x2,x0 ; mov w3,wzr
0xabf8c:  bl #0x3ced88        ← the abort. Its return address is 0xabf90 -- CloseUser's first byte.
```

`0xabf8c` is the **last instruction** of `OpenPreselectedUser`, so the link register pushed by that `bl` is `0xabf90`,
which is where `CloseUser` begins. A frame walk that attributes an address to the symbol containing it therefore
reports `CloseUser`. That is all the earlier report's "assertion in CloseUser" was.

**The exact condition:** `OpenPreselectedUser` reads the preselected Uid from its account-state block at `0x933530`
and `0x933538`, ORs the two halves, and aborts if both are zero. Nothing fills them without the account service this
host does not run. The cause was not a malformed handle -- it was an **unanswered call**.

**The contract, from the same code:** the success path returns a **Result in w0** (`mov x20, xzr` then `mov x0, x20`),
and writes the Uid at the handle's +0 and +8 with an account-object pointer at +0x10. So the variant that may be
registered is the Result-returning one, not the aborting `void` one two other games use. `CloseUser` and that +0x10
pointer are the same object's release path (`ldr x8,[x0] ; ldr x8,[x8,#8] ; br x1`), which is why the host's own
handle layout (`{Uid, token}`) held on the path this boot took: the three imported symbols keep the handle between
the host's own functions. That is the **measured route**, not a proof that no SDK code anywhere dereferences +0x10 --
counting imports does not establish that, and a path this boot did not reach could still do it.

**The change**, in `shared/runtime/account.c` (which this port reaches by symlink), gated on `GAME_HWDEX` exactly as
two other games gate their own variants, and **not** a no-op `CloseUser` to get past the gate:

```c
#if defined(GAME_HWDEX)   /* SDK 3.5.1 (games/hwdex): the Result-returning variant, for the reason above */
 ,{"_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE",open_preselected_result}
#endif
```

A test in `tests/test_nv_meminfo.py` checks the token selects that variant and refuses the `void` one, in the same
shape as the one the audit asked for on the shared lines. No claim of general `nn::account` compatibility is made.

**The boot after it, exit 2.** The abort is gone and it reaches considerably further: nine more game threads, the
native keyboard, the game initializing its vibration devices and sending its first value, the **save storage mounted**
(`fs mount save -> user-data/save/49ea5e...`), the shader cache checked (no bundled seed), the pipeline archive folders
prepared, the warm-up lists ready, and the runtime shader translation service started. Then:

```
[shader] runtime translation service started (pid …, build/shader-service/totk_xlate)
[survey-shader] frame 0 translation FAILED vs 25d69b30…-a3f3b4b755d2 after 332.12 ms:
  RuntimeError: fail … ArgumentOutOfRangeException: Specified argument was out of the range of valid values.
```

**The next blocker, named:** `totk_xlate` cannot translate this game's first vertex shader. **What this does not say,
and a first version of this entry wrongly did:** that it is the SDK 3.5.1 vs 9.6.0 divergence. `ArgumentOutOfRangeException`
does not establish that. It could equally be truncated control or code, a wrong length, translator state, or a defect in
the translator itself. The attribution is withdrawn until it is measured; section 9 measures it.

**The visual test, when it comes**, must carry the GPU flag explicitly and let the runtime close cleanly (its progress
watchdog is what reports a hang rather than a picture):

```
cd <work> && TOTK_ROMFS_MMAP=1 TOTK_GPU_ALLOW_SUBMIT=1 ./build/hwdex-native rewritten/local boot
```

The milestone is unchanged and untouched: build, a recognizable screen, and a visible response to a button press.
A compile, a black window or a logged button press does not count. The two geometry shaders remain an explicit pending
item, and do not block a first 2D screen.

## 9. The shader failure, measured: the translator is handed an empty program

Upstream closed PR #2477 on 2026-12-07 and asked, twice, for exactly this: *"Please implement this port on MNG's
engine (the runtime of games/totk, d2r_gfx and totk_xlate, as games/aocx does for Age of Calamity)"*, and *"A port of
Hyrule Warriors: Definitive Edition on MNG's engine ... is welcome as a new PR."* It also added
`tests/test_one_implementation.py` (`d94d571`), which fails CI for a game folder carrying nxnative's runtime
(`runtime/host`, `dmsh_xlate`, `dm/host`, `dm/gfx`). Measured against this prototype: **zero markers**, and the
translator it ships is `totk_xlate`. That test is not in this branch's base (`df507d0d`) yet.

### 1. The exact input, preserved

`TOTK_SHADER_XLATE` lets another program stand in for the translator with the same arguments, so a wrapper that
`tee`s both directions captured the protocol without changing it. The request, verbatim:

```json
{"variant":"25d69b30…-a3f3b4b755d2","stage":"vs","depth_minus_w":false,
 "code":"…/rt-aocx-native-v6-shared-memory/25d69b30…-a3f3b4b755d2.code",
 "c1":"", "attr":{"0":"float","1":"float","2":"float"}, "tex":{}, "img":{}, "fout":{}}
```

argv: `--service --spirv-cross <…>/spirv-cross --out <cache dir> --chain aocx-native-v6-shared-memory`. The `.code`
file the runtime wrote is 464 bytes and is kept in the cache directory.

### 2. Reproduced outside the game

Feeding that same line to the shipped `totk_xlate --service` with the same argv gives the same reply, byte for byte:

```json
{"ok": false, "error": "RuntimeError: fail 25d69b30… ArgumentOutOfRangeException: Specified argument was out of the range of valid values."}
```

Its one-shot mode (a JSON **array** of requests as `argv[0]`) reproduces it too, printing
`【红】：ArgumentOutOfRangeException` and `翻译 0 成功，1 失败`. **The full stack could not be obtained**: both modes
catch the exception and report only its message, and `TOTK_SHADER_DEBUGMODE=1` changes nothing. Unhandled exceptions
*do* escape with a stack from that binary (a wrong argument type printed `System.Text.Json … JsonNode.AsArray() + 0x58
at SwshXlate.Main(String[] args) + 0x180`), so a stack is reachable only by building the translator from source
(`games/tomodachi/tools/totk_xlate/`) — not needed, because of what step 3 found.

### 3. Those bytes are not the expected shader

**All 464 bytes are zero** (0 non-zero bytes, sum 0). So the translator is being asked to translate nothing, and its
exception is a symptom, not the fault.

The control block, on the other hand, is populated. Its first word is NVN's `0x98761234`, and:

| field | value | what the host does with it |
|---|---|---|
| `+0x20` | **`0xa28`** (2600) | `ctl_key_len` (nvn_mtl.m:5618) accepts a length only in `0x7cc..0x880`, so it ignores this and keys on 0x880 |
| `+0x700` | `0x200` | read as the c1 offset (totk_shader_rt.m:324) |
| `+0x704` | `0x200` | read as the code length by one caller and as the c1 end by the other — hence the 464 bytes (`0x200 - 0x30`) and the empty `c1` |
| `+0x714` | `0` | read as the NVN stage → vertex |

And around the code pointer, scanned ±256 KiB with `mach_vm_read_overwrite`: **129 of 129 pages readable, and the only
non-zero byte in the whole range is at −4096** — the page before it, which holds an allocator header (`ffffffff…`
followed by three pointers and a size `0xfa0`), not a program. From the pointer onward, a quarter of a megabyte is
zero.

**What this does and does not establish**, with two sentences a first version of this entry overstated and the audit
refused:

  * it establishes that the region the host read was zero **when it was read**, over a quarter of a megabyte. It does
    not establish that region's history, nor that the host took the right pointer: "the program was never written
    where the host looked" was written here and is withdrawn — a region zero at read time can be one written later,
    one written elsewhere, or one that was never the shader's;
  * it establishes that the word at `+0x20` is `0xa28`, outside the window the host's parse accepts, which is a real
    discrepancy. It does **not** establish what that field means in this block, and the earlier sentence that the
    block therefore has another layout and that `0x700` / `0x704` / `0x714` are read on a wrong assumption is
    withdrawn too: one field out of range does not settle the meaning of that field, let alone invalidate the others.

So the next bounded step is not the control block's field map but the delivery of the shader: the game's own NVN call,
its arguments and descriptor as this SDK defines them, the pointers the host receives, and every transformation up to
the `.code` file. Guessing a field is exactly what this log has been corrected for before. No general per-SDK
adaptation of the translator is opened, and none is needed: the translator never saw a shader, and no stack out of it
is needed while its input is invalid.

The diagnostic instrumentation used for this (a control-block dump and the neighbourhood scan, both behind
`HWDEX_DUMP_CTL`) was reverted; the tree carries none of it, and the host was rebuilt without it.

## 10. The shader's delivery, followed: the game uploads the code with a GPU copy the host still has pending

The audit's step, taken as written: the game's own NVN call, its arguments, the pointers the host receives, and every
transformation up to the `.code` file. Measured with the switches the host already ships (`DM_NVN_LOG`,
`TOTK_POOL_LOG`, `TOTK_CS_PROBE`, `TOTK_CTL_DUMP`, `DM_NVN_PASSDUMP`); nothing was added to the tree for it.

### The call and its arguments

`main` imports `nvnProgramSetShaders` (not the `Ext` variant any other port needed), and over the boot it calls it 55
times with `NVNshaderData = {NVNbufferAddress data; const void *control;}`. For each shader, in this order:

```
[pass] F0 Y copy_b2b cmd=0x78375fc348 src=0x7b700a8000 dst=0x7bbf273000 bytes=512
[nvn] ProgramSetShaders 0x7bc13b82b0 n=1 data0=0x7bbf273000
[pass] F0 Y copy_b2b cmd=0x78375fc348 src=0x7b700a8000 dst=0x7bbf273200 bytes=256
[nvn] ProgramSetShaders 0x7bc13ba590 n=1 data0=0x7bbf273200
```

Every copy's destination is exactly the `data` the next call hands over, and its byte count is exactly the length the
control section declares at `+0x704` (512 = `0x200`, 256 = `0x100`). The source is a staging pool with flags `0x22`
(CPU_UNCACHED | GPU_CACHED); the destination is the pool `data` falls in, flags **`0x61`** = CPU_NO_ACCESS |
GPU_CACHED | **SHADER_CODE**. So the game never writes the shader with the CPU: it uploads it with
`nvnCommandBufferCopyBufferToBuffer`, which is legal and is why the destination is declared CPU-unwritable.

### The host's two readings of the same bytes

`nvnCommandBufferCopyBufferToBuffer` (hle_nvn.c:1244) only **records** `OP_COPY_B2B`. At submit, nvn_mtl.m:11972 runs
`mtl_sub_copy` (nvn_mtl.m:1663), which does two things: it encodes a Metal blit **on the GPU timeline**, and it logs
the write with `pend_note(dst, n, src, 1)`, the host's pending-write log. Readers inside the host are supposed to read
through that log — `pend_materialize` is what the texture-handle read (nvn_mtl.m:6520) and the uniform reads
(nvn_mtl.m:10424, :10625) use, precisely so they see "memory plus every pending write in order".

`prog_get` (nvn_mtl.m:5645-5665) does not. It dereferences `p->sd[i].data` directly -- `CC_SHA256_Update(&ctx, (const
void *)(uintptr_t)p->sd[i].data, length)` -- for the shader key, and hands the same pointer to the translator. A
shader whose upload is still only a logged pending write and a GPU blit is therefore read out of memory that does not
hold it yet.

### That this is the failure, proven on the artefacts

The failing variant kept from the earlier boot is `25d69b30…-a3f3b4b755d2`, and the shader that translates in this
boot is `8f8eab86…-a3f3b4b755d2`. The host's key is `sha256(control[0:ctl_key_len] || code[0:length])`. Taking **this**
boot's control section for that shader (`TOTK_CTL_DUMP`, 2,176 bytes, `+0x20 = 0xa28`, `+0x704 = 0x200`) and its
translated code:

| what is hashed | result |
|---|---|
| control + the real 0x200 code bytes (0x30 header `12345678`+zeros, then the cached 464) | `8f8eab868b7515aec354317afa875ba6fe3009cf63311057a9f99f4d106510e2` -- **the successful key**, bit for bit |
| control + 0x200 **zero** bytes | `25d69b30d81e08cfea2ed1ac88452db23ed5a0569c16c3b0e84bca810d225d73` -- **the failing key**, bit for bit |

So the failing run was the same program, the same control section and the same code pointer, read as 512 zero bytes.
Two things follow that earlier entries of this log got wrong and are corrected here:

  * the host **did** take the right pointer, and its field reads are right: the first table above reproduces a working
    key only with `length` from `+0x704` and the 0x30 skip, so `0x704` and `0x708` are read as this layout means them;
  * `+0x20 = 0xa28` outside `ctl_key_len`'s `0x7cc..0x880` window is a **separate** defect, not this one: it makes the
    key hash 0x880 bytes, and it did not cause the empty program. It stays on the list. (A first version of this entry
    said that hashing 0x880 "reaches the next section's bytes" -- withdrawn: `0x880 < 0xa28`, so if `+0x20` is this
    section's size the key **truncates** it instead. What `+0x20` means here is still unconfirmed, so neither reading
    is asserted.)

### What is not established

The boot no longer fails: five runs reach 3,300-17,700 frames with 5 draws a frame, eight shaders translated and no
error. So the *order* in the failing run was not re-observed, and no claim is made here that a particular submit
boundary caused it. What is measured is the structural fault that admits it: the only writer of those bytes is a copy
the host keeps pending, and the reader does not consult the pending log. The fix belongs at that reader
(`prog_get` / `prog_resolve` / `mtl_prog_prefetch` reading the code through `pend_materialize`), and before claiming it
fixes anything there has to be a reproduction that fails without it -- a fix measured only against runs that already
pass measures nothing.

## 11. The reproduction, and the reader fixed

### probe-gpu-shader-upload

A new probe in the house style (`third_party/d2r_gfx/gfx/nvn/nvn_shader_upload_probe.h`, run as
`./build/hwdex-native rewritten/local probe-gpu-shader-upload`) does what the game does, with a program nothing can
mistake for zeros: a staging pool holds a 0x200-byte image whose word 0 is `0x12345678` and whose Maxwell program
header at `+0x30` has DoesGlobalStore set (so `sph_keeps_memory` must answer 1; zeros answer 0), the destination is a
pool with flags CPU_NO_ACCESS | GPU_CACHED | SHADER_CODE whose memory is zeroed first, and a control section carries
the length at `+0x704`, the skip at `+0x708` and stage 0 at `+0x714`, as the game's does.

Then, inside one submission and with **nothing waiting for the GPU**, it runs the upload through the production
execution of `OP_COPY_B2B` (`mtl_sub_copy`, the one line nvn_mtl.m:11973 runs) and immediately reads the program the
way the draw path reads it before translation: the program header `sph_keeps_memory` inspects, all 0x200 bytes, and
the shader key. Only afterwards does it commit and wait, and check the GPU copy landed too -- the fix adds a reader,
not a writer. Four rounds, 2,060 checks.

Measured, on this machine, with one build:

```
$ TOTK_PROBE_NEGATIVE=1 ./build/hwdex-native rewritten/local probe-gpu-shader-upload
[dm] [nvn-mtl] FATAL shader upload probe round 0: the program header reads as 0, so this reader saw zeros,
     not the program                                                                   (exit 134)

$ ./build/hwdex-native rewritten/local probe-gpu-shader-upload
{"status":"pass","probe":"probe-gpu-shader-upload","checked":2060, ...}                 (exit 0)
```

`TOTK_PROBE_NEGATIVE=1` is not a weakened probe: it puts back the **exact** read the draw path did (the direct
dereference of `p->sd[i].data`), so the negative run is the reproduction of the boot that handed the translator 512
zero bytes, and it stays in the tree.

### The fix

`shader_code_snapshot(data, length)` (nvn_mtl.m, before `sph_keeps_memory`) reads the code through
`pend_materialize` -- memory plus this submission's pending writes in order, the same reader the texture-handle
(nvn_mtl.m:6520) and uniform (nvn_mtl.m:10424, :10625) paths already use -- and interns the bytes by content, as the
control sections are interned, so repeated `SetShaders` of one shader share a copy and the pointer stays valid for the
program's life.

`prog_get` takes one snapshot per stage, on the submit thread, after the upload copy's op has run, and **every**
pre-translation reader now uses it:

| reader | before | now |
|---|---|---|
| `sph_keeps_memory` (the audit named it) | `p->sd[i].data` | `snap[i]` |
| the shader key | `CC_SHA256_Update(ctx, p->sd[i].data, length)` | `code_bytes` |
| `TOTK_CTL_DUMP`, `TOTK_CS_PROBE` | `p->sd[i].data` | `code_bytes` |
| what the translator is handed (`totk_rt_variant`) | `p->sd[i].data` | `code_bytes` |
| `o->code[st]`, re-read by `prog_resolve` when a stage is answered later | `p->sd[i].data` | `code_bytes` |

So the asynchronous path keeps a valid snapshot rather than a pointer into memory the game may have reused:
materialising only for the key and then handing the translator the old pointer would have left the fault half fixed,
which is what the audit required not to happen.

One reader is deliberately left out and says so in place: `mtl_prog_prefetch` (nvn_mtl.m:7279). It is off unless
`TOTK_SHADER_PREFETCH=1`, it runs on a background thread where a submission's pending-write log is not valid, and a
key computed from bytes that are not there yet only warms nothing -- which is what its own note already said about a
reused guest buffer.

### What was run

  * `probe-gpu-shader-upload`: negative run fails at round 0, normal run passes with 2,060 checks (above).
  * `probe-gpu-copy-alias`: passes, 524,288 checks -- the copy path itself is unchanged.
  * two boots after the fix: 3,300 frames each in 60 s, 5 draws a frame, the eight shaders answered from the
    translation cache, no error (the only line carrying 红 is the startup count of unimplemented NVN stubs).
  * 60 tests, 2 skipped. `tests/test_shader_upload.py` is new: it checks the probe is reachable from the command line,
    that it keeps its negative control and reads before committing, and that no reader inside `prog_get` goes back to
    the guest pointer -- drift a GPU-less machine could not otherwise catch.

### What this still does not claim

The boot did not fail before the fix either, in any of the seven runs since. The probe is the evidence that the reader
was wrong and is now right; it is not evidence about which submit boundary produced the zeros in the boot that failed,
and that question stays open and unanswerable from here. And the milestone is still not met: thousands of frames and
five draws a frame are not a **recognisable screen** and a **visible response to a button press**. That is the owner's
to see, with `cd <work> && TOTK_ROMFS_MMAP=1 TOTK_GPU_ALLOW_SUBMIT=1 ./build/hwdex-native rewritten/local boot`.

## 12. The black screen, measured: the game stops loading 0.3 s in, and keeps presenting

The owner ran it and reported a black window. That is right, and "thousands of frames" was never evidence against it.
What those frames are, measured with switches the host already ships (`DM_NVN_SHOT`, `TOTK_FS_LOG`, `TOTK_IPC_DUMP`,
`TOTK_TRACE_SVC`, `DM_NVN_PASSDUMP`):

**The picture.** `DM_NVN_SHOT` writes the presented texture to PNG. Four captures -- frames 120, 600 and 1800 with the
existing save, and 600 and 1800 with no save -- are **one and the same image**, md5 `1b38251e…`: 1920x1080, every
pixel black. The picture does not change over 30 s, and it does not depend on the save.

**What a frame contains.** Four render passes, five draws. The colour target is 1920x1080 cleared to `0,0,0,1`, and
each draw is a six-vertex quad (one with a 256x256 texture bound) using the eight shaders that translate. GPU work is
0.04 ms a frame. The pacing is exact: 60 Hz, 0 dropped frames over thousands, present intervals p50 = p95 = 16.67 ms.

**Where it stops.** `TOTK_FS_LOG` logs every RomFS open with the time since start. The game reads its tables in the
first 70 ms -- `data/voice/EXCL_*.bin` (dozens), `data/story/storydata.bin.gz`, `data/challenge/challengedata.bin.gz`,
`data/common/VoiceInf.bin.gz`, `VoiceMes.bin`, `VoiceMesChange.bin` -- and then:

| run | last file activity | after that |
|---|---|---|
| with the save from an earlier run | `0.286 read save:/zmha.bin`, `save:/zmhasd.bin` | nothing, for 60 s |
| with the save moved aside | `0.330 rom:/data/common/scenario_initdata.bin`, `fairy_initdata.bin`, then `0.333 write save:/zmha.bin`, `0.339 write save:/zmhasd.bin` | nothing, for 50 s |

So it gets as far as its save (reading one, or creating one: the write path works) about a third of a second in, and
from then on **opens no file at all**. It never loads a screen, a model, a font or a movie.

**It is not blocked on the host.** In the steady state the only IPC is `IAudioRenderer` (the audio update, every audio
frame) -- 2,000 of the last 2,000 dumped requests -- and no other service is asked for anything. No unimplemented stub
is hit at run time. A `sample` of the process shows ~16 game threads asleep in `__psynch_cvwait` and the host's own
threads working; the process sits at ~15% CPU. Audio output is digital silence: 21.6 M callback frames, **0 non-zero**.

**What this establishes, and what it does not.** Three sentences of a first version of this entry went past the
evidence and the audit refused them; they are corrected here, and section 13 measures two of them away:

  * "it is not blocked on the host" is withdrawn. No new IPC and no missing stub only says the game asks for nothing
    more; it does not say the host answered correctly. An event never signalled, a wrong result or a structure read
    the wrong way all leave a game waiting without asking again.
  * "nothing is drawn" is withdrawn. There are five draws. What is shown is that **they put no visible pixel in the
    presented texture** -- resources, constants, blend, the index data or the coordinates can all still be at fault.
  * "it opens no file after 0.3 s, so it never loads a screen" is withdrawn as a claim about the logic. 0.3 s is the
    last **file activity observed**, not proof of where the logic stopped, and assets can be embedded, pre-loaded or
    inside containers already read. Section 13 shows exactly that: the screen's artwork is in memory. The next bounded step is the guest side: map the sleeping threads' own program counters
back to module offsets and read what they wait on, and trace the SDK calls the game makes after 0.33 s. Naming a
culprit before that -- the startup logo, an error applet, an event never signalled -- would be a guess.

The milestone is unchanged and not met: no recognisable screen, no visible response to a button.

(The save folder now holds a save this run created and the earlier one as `…aecbed.bak`; both are derived game
content and neither is committed.)

## 13. The guest's waits, and the screen's artwork: the game is at a UI screen whose draws write nothing

Taken the way the audit asked: the threads first, no `sample` (it can disturb the very waits being read), and the
boot-coordinating thread before any blanket tracing. The host already ships what is needed -- `TOTK_DUMP_AFTER=<s>`
(shared/runtime/threads.c) prints every guest thread's wait state and its guest return chain.

### The thread table, 20 s into a boot

26 guest threads: one running, 16 on a condition variable, one on a handle.

| thread | guest chain (module+offset) | waiting on | SVCs since start |
|---|---|---|---|
| h=0x1001, the main thread | `sdk+0xa2e200 <- main+0x2acd54 <- main+0x2ad780 <- main+0x3aea8c <- main+0x3af23c <- main+0x2ad378 <- main+0x39d20c <- observed_main+0x3c` | running; its host frames sit in `nvnWindowAcquireTexture -> mtl_link_wait_tick`, the present pacer | 8,836 |
| h=0x1005 | `sdk+0xa2e408 <- main+0x5ea878` | `WaitSynchronization` on **handle 0x1004**, which it resets and re-waits (svc 0x17 then 0x18) | 15,567 |
| h=0x1008 | `main+0x45dfb4 <- main+0x5c5218` | condition variable | 3,470 |
| h=0x1002 | `main+0x53ab38` | condition variable | 4,084 |
| 9 threads | `main+0x5c520c` | condition variable | **2 each** |
| 5 threads | `main+0x5f7e64` | condition variable | 2 each |

So the main thread is alive and turning the frame loop (that is where the 60 Hz comes from), one thread cycles on an
event 15 thousand times, and **fourteen worker threads have made two system calls since they started**: they went to
sleep at creation and have never been given work. The game is not stuck in a lock -- no core owner, no lock owner, the
account lock unowned -- it simply has nothing queued.

### The screen it is on

`DM_NVN_TEXDUMP=600:<path>` with `DM_NVN_TEXPNG_FS=<the frame's fragment shader keys>` saves the frame's colour
targets and the textures those shaders actually bound. Five images came out, and two of them answer the audit's second
point:

  * `ser=336`, 4096x512: **the font atlas, fully populated** -- digits, the whole Latin set with accents, arrows, ®, ★.
  * `ser=83`, 256x256: **a parchment UI panel** with its painted border and corner ornament. Game artwork, uploaded
    correctly.
  * `ser=1`, 1920x1080, the frame's own colour target: **black**.

So the textures are there, in memory, right. The vertex constants the draws bind are right too: the pass dump shows
`f=0.00104167,-0.00185185,-1,1`, which is 2/1920 and -2/1080 -- the 2D orthographic projection for this target. The
draws are six-vertex quads with those textures bound, full-screen scissor and viewport, all colour channels writable.

**And the target they draw into comes out black.** That is a much narrower fault than "the game never got anywhere":
the game is at a UI screen, holding its font and its panel, issuing the draws for it, and the draws put no pixel in
the target.

### What this does and does not say

It does not name the cause. What remains possible, and is the next bounded step, is on the draws themselves: the
vertex and index data of one of those five draws, followed from the game's own buffer to what the replay encodes --
the same route that found the shader upload in section 10, and the same reason not to guess between blend, winding,
degenerate indices and coordinates before reading them. It also does not clear the host: a draw that writes nothing
can be the host's fault as easily as the game's.

(The milestone is unchanged. The owner saw a black window, and it is black.)

## 14. The draw, followed end to end: the clip-z convention, and the screen

The step section 13 named was taken: one draw of the five, followed from the game's own buffer to what Metal is given.
The draw chosen is the parchment panel, because its texture had already been dumped and recognised.

### The five draws of frame 600

`DM_NVN_PASSDUMP=600 DM_NVN_PASSDUMP_ALL=1` records each one. The frame is four passes; two of them hold draws:

| pass | vertex shader | fragment shader | vertices | indices | stream |
|---|---|---|---|---|---|
| 2403 | `8f8eab86…` | `24344858…` | 6 | `0x74362c537c`, uint16 | `0x743629ace0` / 96 B |
| 2404 | `8f8eab86…` | `24344858…` | 6 | `0x74362c5388` | `0x743629ad40` / 96 B |
| 2404 | `8f8eab86…` | `4a9827c6…` (the parchment) | 54 | `0x74362c5394` | `0x743629ada0` / 864 B |
| 2404 | `8f8eab86…` | `cc9d85b6…` (the font atlas) | 270 | `0x74362c5400` | `0x743629b100` / 4320 B |
| 2404 | `8f8eab86…` | `cc9d85b6…` | 6966 | `0x74362c561c` | `0x743629c1e0` / 111456 B |

All five share one vertex shader. Every one of them: `cull=0` (so winding cannot be the fault), `dt=0` (no depth test),
`cmask=0xffffffff`, `clamp=0`, scissor and viewport `0,0,1920,1080`.

### The parchment draw's own bytes

`DM_NVN_GEODUMP_VS=8f8eab86` with `DM_NVN_CBDUMP` copies each stream and index buffer **on the same GPU queue, before
the draw**, so what is saved is what Metal reads, not what the guest memory happened to hold. The parchment draw:
three attributes on one stream of stride 24 -- position `float3` at offset 0, colour `RGBA8` at 12, texcoord `float2`
at 16 -- 864 bytes, 36 vertices; 54 uint16 indices, `(0,1,2, 0,2,3, 4,5,6, …)`, nine quads, every index in `0..35`,
none degenerate.

Decoded, it is a nine-slice panel: x in 603..1316, y in 364..715, colour `ffffffff` throughout, texcoords inside the
parchment's region of the 256×256 atlas. Valid geometry, in pixels, inside the screen.

### Where it disappeared

The translated vertex shader is three lines of arithmetic:

```
gl_Position.x = fma(in.position.x, c.x, c.z);
gl_Position.y = fma(in.position.y, c.y, c.w);
gl_Position.z = fma(in.position.z, 2.0, -1.0);
```

With the bound constants `c = (0.00104167, -0.00185185, -1, 1)` -- 2/1920 and -2/1080 -- x and y are correct NDC
(603 → -0.372, 364 → +0.326). **The z is not.** Every vertex of this 2D layer has `position.z = 0`, so clip
`z = -1`: the OpenGL convention, where the near plane is `-w`. Metal clips to `0 ≤ z ≤ w`. All five draws were thrown
away before rasterisation, with correct geometry, correct constants and correct textures.

That shader is the game's own code, and it is right for its platform: NVN's default depth mode is
`NEAR_IS_MINUS_W`. The host already knows what to do about it -- `totk_shader_rt.m` passes `depth_minus_w` to the
translator, which inserts `z = (z + w) / 2` -- and `hle_nvn.c` sets that flag from `nvnDeviceSetDepthMode`. But the
flag's **initial** value was compiled in as "near is zero" for every game except BOTW, Odyssey and MK8DX, and
Hyrule Warriors never calls `nvnDeviceSetDepthMode`: no `深度模式` line in any boot log of this port, and the symbol
is absent from `main`. It sets only the window origin. So NVN's default stood on the guest side and the opposite
assumption stood on the host side.

This is the same fault BOTW hit, recorded in `botw.md`: its full-screen copy had clip z = -1 and the window stayed
magenta.

### The fix, and what it shows

One line: this port joins that gate in `hle_nvn.c`, so the flag starts at `NEAR_IS_MINUS_W`. `nvnDeviceSetDepthMode`
still overrides it, for any game that calls it. `depth_minus_w` is part of the vertex variant's fingerprint, so the
translations made under the other convention are neither reused nor invalidated by hand: the vertex key moved from
`8f8eab86…-a3f3b4b755d2_b` to `8f8eab86…-0bb0442cbf73_b` by itself.

Built, and the same frames captured again with `DM_NVN_SHOT_FRAME=1`:

* frame 600, before: md5 `1b38251e…`, the all-black 1920×1080 of section 12.
* frame 600, after: md5 `bc781d58…` -- the difficulty prompt. The parchment panel with its border and corner
  ornament, three lines of English text, and `Yes` / `No` with `No` in green.

And the press. `TOTK_INPUT_SCRIPT="10:3:150"` holds the D-pad left for 150 ms at ten seconds (keycode 3 → `Left`,
`runtime/input.c`). Frame 540, before the press: `No` green. Frame 700, after: `Yes` green, `No` black. Frame 900:
still `Yes`. The game read the button and moved its selection.

**That closes the milestone this port has carried since the beginning: a recognisable screen, and a visible response
to a button press.** The screenshots are `analysis/shots/fix-f600.png` and `analysis/shots/press-f540.png` /
`press-f700.png`; the owner has seen them.

### What this does not say

* It does not say the renderer is correct. One UI screen draws. Nothing here measures the 3D path, and sections 10
  and 11 fixed a different fault in the same frame.
* The black background around the panel is the pass's own clear to `0,0,0,1`, which is what this screen asks for; it
  is not evidence either way about what else should be on it.
* In the run with no input, frame 1800 is black again (md5 `1b38251e…`). That is not explained here. It may be the
  prompt timing out into a screen that draws nothing, or a second fault; it is measured, not diagnosed.
* The two geometry shaders are still pending, and the audit's limits hold: the panel and the text rendering correctly
  is what shows the constants reach the right binding and the atlas is sampled correctly -- the dumps alone never
  showed that.

The tests are 66, two skipped, green, including `tests/test_depth_mode.py`, which pins the gate, the default inside
it, that `nvnDeviceSetDepthMode` still overrides it, and that the flag is hashed into the variant.
