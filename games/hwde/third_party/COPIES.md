# Hyrule Warriors: Definitive Edition — intended provenance and upstream reference (story E0)

E0 recorded which revisions a port would be built from, so that S1 copied from a pin instead of from
whatever was current that day. **S1 copied 460 files, each pinned by the donor's own SHA-256 in `aoc-import.json`; 450 are left,
because S11 stopped copying the twelve binaries of the donor's shader translator (see the end of this
file).** No file in this folder is read by any build, test or job in this repository.

## The donor, and the revision S1 copied from

| | |
|---|---|
| donor | `games/aoc` (Hyrule Warriors: Age of Calamity) — the same Koei Tecmo KTGL engine |
| donor revision | MacNativeGames `4953283253fb5d83b44acd797e12fd8eb5467687` |
| what would be copied | `games/aoc/runtime` → `games/hwde/runtime`, as `games/aoc/scripts/build_aoc.py` stages it |
| the donor's own donor | `games/jamboree` at MacNativeGames `8c9c71b9503f9b7d9643a4f45aa8fbcb1aff1f02` |
| the donor's upstream | nxnative `7861e7c1a9913e020600b1cc7f65132427e9cc50` (MIT) |

The house rule this follows is AoC's own, in `games/aoc/third_party/COPIES.md`: an import manifest records
every copied file's original SHA-256 before adaptations, the original notices stay in the sources, and
**no donor folder is read by the build or the runtime**. S1 owes the same two files for HWDE.

**Two files S1 left behind, found by the first build (2026-11-29).** `prebuilt/macos-arm64/` carried the
twelve binaries of the vendored shader translator and not the `SHA256SUMS` and `README.md` beside them, so
`build_hwde.verify_prebuilt()` — the check that the translator has not been tampered with — had no input
and the build stopped on it at `--phase host`: `No such file or directory: prebuilt/macos-arm64/SHA256SUMS`.
Both are now copied from the donor at the pinned commit and declared here like any other copy, which is
why the count above is 459 and not 457. The check still passes, but it no longer covers the donor's
twelve files: S11 replaced them (see the end of this file).

## What S1 and S2 changed in the copied files

The manifest pins each file's SHA-256 **as the donor has it**, so these twenty-three show up as a diff against the
pin rather than a mismatch in it:

**The hole this used to leave, and its closing (E-COPIES-1, 2026-11-29):** until this story the integrity
check *exempted* these files, because the only pin they had was the donor's. Inside them **an accidental edit
was not caught** — protection for the other 444 copies, which is not the same thing as protection for the
copy, and the document said so rather than describing it as more.

They are now pinned twice over. Each of the twenty-three carries an **`ours_sha256`** in `aoc-import.json`,
beside the donor's `sha256`, which stays exactly as the donor has it. `test_every_copy_is_the_bytes_of_its_own
_pin` compares all 460 against a pin of their own and **nothing is exempt**:

| the file is | pinned by | a mismatch means |
|---|---|---|
| a copy we have not changed (444) | `sha256`, the donor's bytes at `commit` | an undeclared change, or a wrong pin |
| one of the twenty-three we adapted | `ours_sha256`, our own bytes | an edit inside our adaptation that nobody re-pinned |

**What it costs, stated plainly:** exactly what this document said it would. A story that changes one of the
twenty-three has to re-pin it, with `scripts/repin_copies.py --write`. That tool **writes nothing by default**: it
prints which pins are stale and stops, because a tool that re-pins whatever is on disk the moment the check
goes red would bless an accidental edit as readily as a deliberate one — the point of the check is that a
person reads the diff first. It also refuses to give a pin to a file this table does not declare, so the
declaration comes before the pin, and `test_the_manifest_and_the_document_declare_the_same_adaptations` keeps
the two lists identical.

`test_the_integrity_check_fires_when_it_should` is what shows the check bites, in four parts: compared against
the donor instead, exactly these twenty-three come back; then each of the twenty-three is reded on its own **twice**,
once by doctoring its pin and once by a real one-byte edit to a **copy** of the file in a temporary directory,
so the check is shown to read the file's current bytes and not merely to compare two strings; and last, an
`ours_sha256` that is the donor's own hash has to be reported as a claimed change that is not there. The
checkout is never written: the test holds the twenty-three files' digests from before it ran and compares them
afterwards.

| file | change |
|---|---|
| `scripts/inspect_inputs.py` | this game's title, version pins and ExeFS set; `main` alone tells 1.0.0 from 1.0.1; the RomFS manifest form; add-on content refused |; an **unpacked** RomFS is checked row by row against the pinned manifest of the same card (`tree_against_manifest`), never by a pin computed from the extraction itself. `ROMFS_SCOPE` is that check's reach written down and reported with it: path, size and first 32 bytes per file plus the two totals, so the contents past those bytes are not verified
| `scripts/build_hwde.py` (from `build_aoc.py`) | this game's identity and bundle; the DLC path removed; **every phase past `inspect` held behind the ABI gate and, since S2, behind the first-boot hold** (`first_boot_hold()`, `assets/first-boot.json`); `stage()` regenerates the gate's assertion header |; since 2026-11-29 the build reads its OWN lock (`build_hold()`), separate from the boot's, because a build starts nothing and what it produces is something to read
| `scripts/run_hwde.py` (from `run_aoc.py`) | this game's identity; **refuses to start while the gate is shut or the first boot is held** |; it ends by printing `scripts/boot_report.py --read` on its own session, so one watched boot produces a page and not a path to a log
| `runtime/host/front_mac.m` | the day's active-player report said `@"aoc"`, which would have counted this game as the donor; it says `@"hwde"` and is registered in `tests/test_active_players.py`. **Since 2026-12-02**: `check_captures_reached_the_map()`, which fails the build unless every file the profile's `glslc_capture.tsv` names is IN the shader map the split wrote — after the shaders phase and again inside `package()`, because `--phase package` runs on its own and complete libraries for an incomplete map is exactly what signed a package and exited 0 on 2026-12-02. Counting 1,004 is the weaker check and deliberately not the one made Since 2026-12-04 (S11) it names no .NET at all: `dotnet` is out of `BUILD_TOOLS`, `pinned_tools()` no longer exports `DOTNET_ROOT`, and the `NUGET_*` / `DOTNET_*` entries and the dead LibHac feed went with it — the extractor and the shader translator are both prebuilt NativeAOT programs now, so `test_no_launcher_game_build_runs_the_dotnet_sdk` is green for this game. And `verify_prebuilt()` now compares only the `dmsh_xlate/` lines of `SHA256SUMS` with that folder's contents: S11 added `nx_extract` to that file on 2026-12-03 without touching the comparison, so `expected` held a name `actual` could never contain and the check failed on a correct tree. The first full build after it is what found it (2026-12-04). Every line is still verified by digest; what the set comparison catches is a stray file inside the translator's folder, and the error now names the difference. And `environment()` names `DEVELOPER_DIR` when the caller has not (2026-12-04): `xcode-select -p` on this Mac answers `/Library/Developer/CommandLineTools`, which carries no `metal`, so the build died in the shaders phase with the driver telling us to download a Metal toolchain that was already installed. A build that needs the caller to have exported that variable fails differently for each person. The environment still wins, which is how a second Xcode gets selected. |
| `scripts/pso_seed.py` | the header line that names the script, which has to say this game's path, and a docstring note on why `games/aoc` is the right donor and not merely the nearest: `runtime/gfx/nvn/nvn_pso_skey.h` and `nvn_pso_norm.h` are byte for byte the same here and in `games/aoc` (`5ccab5ae…`, `7b1ee296…`) and differ in `games/la` and `games/ss`, so the key it reads and the normalization it applies are this game's own. The layout is still read from THIS game's header every run (`scripts/pso_skey_layout.m`, the donor's bytes untouched, built against `runtime/gfx/nvn`), never assumed from the donor |
| `runtime/host/front_settings.h` | the movie's own four fields in `DmMacSettings` (S9, 2026-12-03): `movie_width`, `movie_height`, `movie_dec_fps`, `movie_age_s`. Fields of their own on purpose, so a movie's size and its decode rate can never be read as the game's picture, its output or its FPS |
| `runtime/host/front_settings.m` | the donor's own macOS 27 crash fix, taken on 2026-12-02 (`e1767405`, one hunk, +13 lines): `monospacedSystemFontOfSize:weight:` is declared nonnull and returns nil now and then while other threads of the process make fonts, a nil value in an `NSDictionary` literal throws, and a throw inside `drawRect:` ends the app (AppKit's `_crashOnException:`). `hud_text_style()` leaves a nil value out and `DmFrameGraph`'s `drawRect:` makes its font once and keeps it. Reachable here: this file builds that view at line 267 and the machine is macOS 27.2.1. Taken as an adaptation rather than by moving the import, so the donor's `sha256` stays at the pinned commit and the `nvn_mtl.m` update stays untaken. **Since 2026-12-03 (S9)**: `movie_text()` and a movie line in the resolution row and the full stats pane. A movie's picture is neither the scene target nor the presented texture, and the rate shown is DECODED pictures per second, never pictures shown — the player decides what reaches the screen — so it is labelled `decoded/s` and the pane says "not frames shown". `"--"` while no movie has decoded, and again once one is stopped or destroyed, so a finished movie's numbers never sit over the next scene |
| `runtime/gfx/nvn/hle_nvn.c` | includes the gate's generated assertions at its end, after every `FITS` pair is in scope; and the **descriptor pools' whole state moved into the host's own table** (`dpool_e`, with `dpool_get` / `dpool_init` / `dpool_final` / `dpool_slot` replacing `dpool_add` / `dpool_base`), so nothing is written inside the game's `NVNtexturePool` / `NVNsamplerPool`: that is what took the ABI gate from shut to open |
| `runtime/gfx/nvn/nvn_obj.h` | `dpool_t` and its two `FITS` pairs removed with that change; `p_set_pool.pool` is now `const void *`, the game's pointer as an opaque key; `NVN_DPOOL_IDS_MAX`, the host's ceiling on descriptor IDs per kind, declared here because both `hle_nvn.c` and `nvn_mtl.m` read it |
| `runtime/gfx/nvn/nvn_mtl.m` | the texture-pool capacity published to Metal is `_Atomic` and published monotonically, and `tex_by_id` reads it once instead of three times from a plain `int`; `mtl_tex_pool_n()` added so a test can read it back; static assertions beside both descriptor tables' `realloc` that the ID ceiling plus each table's growth margin plus the ID a handle carries at replay still fits in `int` and cannot overflow the allocation size. **This is the file with the pending donor update below: taking that update is now a merge, not a copy** |
| `runtime/gfx/tests/Makefile` | rules for `t_dpool` and `t_nv_meminfo`, our own tests, and their lines in the `run` target |
| `runtime/gfx/hle_nv.c` | the two READERS of the object `nv::InitializeGraphics` builds, which this file already replaces with a no-op: `nv::GetGraphicsMemoryInfo` writing its 32-byte `nv::MemoryInfo` as four 64-bit **zeros**, and `nv::DumpGraphicsMemoryInfo` as a no-op. The game's first boot died on exactly that gap (2026-11-30): with the builder no-oped and the readers not replaced, `sdk+0x9ec680` stays null and the SDK loads its vtable. Zeros and not figures because there is no driver to ask, and `main`'s function at `0x2abb40` passes the buffer, never stores its address and never reads it back |
| `runtime/host/hle_audio.c` | the **`AudioOutBuffer`'s whole description moved into the host's own table** (`abuf`, with `ab_set` / `ab_get` / `ab_probe` and one refusal path in `ab_no_room`), keyed by the game's pointer, so nothing is written or read inside the game's object; `AppendAudioOutBuffer` **snapshots** `{ptr, size}` into the host's own queue entry (`qent`, through `au_append`), so the device callback reads only the host's memory; the released queue carries the game's pointers as identities. `GetReleasedAudioOutBuffer` returns `void *` and `dm_pcmout_append` takes the description, because the host's own renderer owns its blocks and must not go through the guest table |
| `runtime/host/hle_audren.c` | its own output blocks are `rbuf` now, not a second declaration of the guest `AudioOutBuffer`'s front, and it passes `{ptr, size}` to `dm_pcmout_append` instead of letting the callback read the struct. Plus `resolve_update_lock()`: `render_once` used to take the `SdkMutexType` pair with `gsym()` (which `die()`s) **before** calling `update_lock()`, the one thing that knows which pair the SDK in hand uses, and fell back to SDK 16's `+0x1f0` when the measurement failed. This game's SDK 3.5.1 exports no `SdkMutexType` at all, so the host aborted on the render thread at 0.9 s. The offset is now measured first and only the pair it names is resolved, and a prologue that cannot be read is a stop, not a default (2026-11-30). And the same treatment for a second guessed offset, 2026-12-01: `h_ar_ImplExec` passed `impl + 0x60` as the `AudioRenderSystem`, which is where it sits in the SDKs this host was written against; SDK 3.5.1 puts it at `impl + 0x50`, so `render_once` read the execution mode and the rendering device sixteen bytes high, neither was 1, and every one of ~8,500 calls returned 0x40299 before generating a command — the game played in silence and its own audio thread never woke from `nn::os::WaitSystemEvent`. `render_system_off()` measures the offset off the SDK's own `ExecuteAudioRendererRendering` prologue, following the register that carries `this + imm` to the argument of the first call and checking that the call is `GetExecutionMode`; an unreadable prologue is a stop, not +0x60 |
| `runtime/host/hle_movie.c` | the take-over for **SDK 3's two-argument `movie::Decoder` constructor** (`_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE`), the only one this game carries. The donor's file took over SDK 4's three-argument form and the host's own four-argument one, so neither fired here: the SDK built its own decoder, `self[1]` was never the host's object and `h_movie_Configure` called through a null accessor — the crash at the first movie, after the control-style dialog (SIGSEGV addr=0, measured 2026-11-30). The hook **translates** `DecoderOutputFormat` instead of passing it through, because SDK 3's enum is not the host's (SDK 3: 1 PCM16, 2 ARGB, 3 NV12, read from `DecoderImpl::GetOutputBufferSize`; the host: 1, 3, 4), and passes mode 0 because SDK 3 has no `DecoderMode` at all — the name appears in none of the game's four modules. **Since 2026-12-03 (S9)**: `mv_publish` / `mv_forget` / `dm_movie_stats`, what the settings panel is told about a movie. Atomics only, because the UI draws on the main thread and taking a decoder's mutex there would stall a frame behind a packet — the same shape `dm_gfx_scene_size` already uses. The published numbers name their owner, so a movie's audio decoder never publishes (the guard is inside `mv_publish`, not only at the call site: reaching a free panel it would own it and publish 0 x 0) and a second video decoder does not take the panel from one still producing pictures. `Stop`, `Reset`, `Configure` and the destructor give it up. **Corrected the same day, by audit**: individual atomics do not make «release the panel, then zero the numbers» one step — a decoder could be overtaken in between by another claiming it and publishing, and then zero the newcomer's figures — and the window counters were plain fields the worker and whichever thread called `Stop` both wrote, a data race whatever the globals are (TSan: 3 on `mv_win_ns` / `mv_win_n`, 0 after). So publication, handover and clearing all happen under `g_mv_mu`, taken by the decoders and never by the UI, which reads through a sequence counter and retries; `Stop` and `Reset` give the panel up **after** `md_reset` has waited for the packet in flight, and the destructor **after** the worker is joined, because before those the worker could take it straight back |
| `runtime/host/tests/t_audio.c` | the game's buffer is an opaque `obuf` the test checks is **still all zeros** after every scenario; the surround case builds the host's own `qent` queue entries directly, and the descriptions go in through `SetAudioOutBufferInfo` |
| `runtime/host/tests/t_audio_spsc.c` | same: 100,000 opaque guest buffers, described through the hook, and all 100,000 are checked untouched at the end |
| `runtime/host/tests/Makefile` | rules for `t_audio_buf` and `t_audio_buf_tsan`, ours, their lines in `run`, and the new one added to the `tsan` goal; plus the rule and `run` line for `t_audren_lock`, ours; and the same for `t_movie` and `t_audren_sys`, ours, the movie decoder's constructor take-overs and the measured AudioRenderSystem offset (2026-12-01); and for `t_movie_stats`, ours, what the panel is told about a movie, plus its `tsan` build and its line in the `tsan` goal — the window counters' data race is reported by nothing else (S9, 2026-12-03) |
| `app/launcher.c` | **the bundle's launcher, which S1 never copied at all** (found by the first build, 2026-11-29: `clang: error: no such file or directory: games/hwde/app/launcher.c`, with `games/hwde/app/` not existing). It is a per-game file in every port — `games/aoc`, `games/jamboree` and `games/worldend` each carry their own — and this one carries: the profile under `~/Library/Application Support/Hyrule Warriors Definitive Edition`, this game's name in the already-running message, `DM_HWDE_PROFILE` in place of `DM_AOC_PROFILE`, and **no add-on directory**: the donor's `aoc` folder and `DM_AOC_DIR` are gone, because this game accepts no add-on packages and `package()` refuses any, so looking for that folder would read as support for DLC this port has not validated |
| `third_party/nxnative/build_ipa_from_nsp.py` | **the per-game locks, which E0 named as the adaptation S1 inherits and S1 did not do** (found by the first build, 2026-11-29): it loaded the donor's profile (`gamemod.load('01002B00111A2000')`) and the build stopped at `[RED] no game profile .../games/01002B00111A2000/game.tsv`, with the host's own line naming the right one. Three lines now carry this game: the profile it loads, and the two locks that refused anything but Age of Calamity 1.3.0 (`v327680`) now refusing anything but this game and 1.0.1 (`v65536`). This is the donor's house pattern, not an invention: `games/jamboree` and `games/worldend` each carry their own title in the same two places. **Since 2026-12-02, two more**: `extracted_main()` now captures the run-time shaders before splitting (`capture_glslc`, which only `main()` reached), and `glslc_wanted()` reads the profile's own `glslc_capture.tsv` before falling back to the shader map. Both are the same defect: the map is an output of the build, so on a clean work folder it could only say "nothing is wanted", the capture never ran and the build made 997 shaders instead of 1,004 with a `[RED]` in a log nothing reads And, 2026-12-04 (S11), `check_prereqs` takes a `dotnet` flag that the `--extracted` path sets to False: only `build_nx_extract` runs the SDK, and that path never calls it (the extractor is the repository's prebuilt one), so requiring the SDK there demanded a tool no step runs. |
| `prebuilt/macos-arm64/SHA256SUMS` | rewritten (S11, 2026-12-03 and 2026-12-04): this folder no longer holds the donor's vendored shader translator at all. It first gained a line for `nx_extract`, a tool **this repository compiles itself**, which `scripts/extract_hwde.py` reads to verify that binary before running it; then the donor's twelve `dmsh_xlate/` lines were replaced by the one line of `dmsh_xlate/dmsh_xlate`, the translator compiled here by NativeAOT. Two lines, both ours |
| `prebuilt/macos-arm64/README.md` | the provenance of that binary (S11, 2026-12-03): the commit and the two source files' SHA-256 it was built from, the exact publish command, the SDK and NativeAOT compiler versions, its own SHA-256 and its size, the `otool -L` result that shows it links no .NET, and the extraction of the owner's own card it was checked against. The donor's text for `dmsh_xlate/` is kept word for word under a heading of its own; what changed above it is the title, which named only the shader tooling |
| `runtime/gfx/tools/dmsh_chain.py` | what the translation chain measures as its translator (S11, 2026-12-04): `tools_now()` hashed three DLLs beside the launcher (`dmsh_xlate.dll`, `Ryujinx.Graphics.Shader.dll`, `Ryujinx.Common.dll`), because the translator was framework-dependent .NET and the launcher was only .NET's apphost — the same bytes whatever it loaded, so the DLLs were the only thing worth measuring. Those DLLs are gone: it is now one program compiled ahead of time, and measuring them would have measured dead files. It hashes that program instead. The donor still loads DLLs, so this is ours and not upstream's |
| `runtime/gfx/tools/dmsh_chain.lock` | the fingerprints of the tools the shaders were translated with (S11, 2026-12-04): generated by `dmsh_chain.py --update-lock`, not hand-written. The three DLL lines are gone and one line names the translator program itself, `dmsh_xlate 609d8495f8963913`, with `xlate_source 5e6362881fe70ffc` — the patched sources' hash, which the program prints. The three compiler lines are left exactly as they were: the lock is the record of the compilers the libraries were **tested** with (`own_compilers.py`), and this change re-tested nothing with another Xcode or spirv-cross, so `--update-lock` writing this Mac's versions over them would have been a false record and was undone **Corrected the same day:** keeping the old compiler lines made the lock a record of what *upstream* tested and not of what builds these artifacts, and neither value is reachable here — `d9dc197f061b42a5` is upstream's own spirv-cross binary, while this Mac builds that tool from the pinned source (1.4.363.0, commit `f11ba9f`) and gets `ab4e5ea02f71cdd4`, and the only Metal toolchain installed is `32023.922`, not `32023.921`. So the lock now names the tools the build really runs, and `dmsh_chain.py --check-tools` passes strictly (exit 0) with the PATH `pinned_tools()` sets — `own_compilers.py`'s tolerance is no longer needed for this game. What upstream tested is kept here instead of in the lock: spirv-cross `d9dc197f061b42a5`, Metal `32023.921 (metalfe-32023.921.6)`. `V` moved again for it, `b81744968b78` → `75e4fecce5f1`, which cost nothing because no library had been built for the first one yet. |
| `runtime/gfx/nvn/dmsh_chain.h` | the chain version the host expects (S11, 2026-12-04): generated by `dmsh_chain.py --header`. `V` moved from `37275f7782d0` to `b81744968b78`, because `version()` hashes the contents of `dmsh_chain.py` and of the lock, and both changed. The translations did not change — 1.254 SPIR-V and 1.254 `.res.json` byte for byte identical — so this is a new library folder `b-b81744968b78/` for the same shaders, and the app has to be rebuilt for it The same day it moved once more, to `75e4fecce5f1`, when the lock stopped carrying upstream's compiler fingerprints and started carrying this build's. |
| `THIRD_PARTY_NOTICES.md` | what that binary distributes (S11, 2026-12-03): the LibHac row now says the package is **compiled into a binary this repository ships** and no longer "offline restore only, not vendored", and a row of its own records the **.NET runtime** that NativeAOT links in, with its MIT text in `prebuilt/macos-arm64/dotnet-runtime.LICENSE`. The closing paragraph said none of the fetched dependencies is redistributed here, which stopped being true with that binary, and now names it as the one exception. The donor has no ahead-of-time compiled tool, so none of this is in its file |
| `runtime/host/haptics_apple.m` | the diagnosis of the rumble (S12 E2, 2026-12-04). The donor's `report()` printed the system's localized sentence and nothing else, so a failure said «Couldn't communicate with a helper application» and the log never named which of its four call sites had failed, on which engine, or how old that engine was. `note()` and `note_ok()` keep its noise limit exactly — the first 8, then every 64th — and add what the diagnosis needs: the site, the engine's own identity and locality, its age in seconds, the error's domain and code, and per-engine counts of attempts, successes and failures that are kept **whether or not the line is printed**. A start that works after a failure is printed under its own limit, because that outcome is the one the diagnosis most needs and the shared limit would swallow it. `configure()` now logs the route it decides (the controller, the localities it declared, how many engines were mounted, routed or not), which was invisible: the only thing that ever reached the log was the rate-limited red. The costly context — the task's thread count — is gathered once, asynchronously, off the haptics queue, because the first failure arrives inside a frame. `dm_haptics_apple_shutdown()` prints one summary of every counter. **No conduct changed**: the retries, the clearing and the route are the donor's, line for line |
| `runtime/host/hle_haptics.c` | the counters of what the game actually asked for (S12 E2, 2026-12-04), incremented under the lock that was already held: motor writes received, writes that changed a routed motor, and the three ways a write is dropped — no route, repeated value, disabled or suspended — plus the snapshots handed to the sink. They exist because zero errors in a session does not say the route works: it can equally mean the game asked for nothing, and until now the host could not tell those apart. Counting only; nothing here decides anything |
| `runtime/host/hle_haptics.h` | `dm_haptic_tally` and `dm_haptics_tally()`, the type and the one accessor for the counters above (S12 E2, 2026-12-04) |
| `runtime/host/hle_lifecycle.c` | the haptics summary reaches the graceful exit (S12 E2, 2026-12-05). The donor ends this path with `_exit(0)`, which does not run `atexit`, and its own comment says so for `hlecount_flush()`; the haptics counters were registered with `atexit` only, so the owner's session of 2026-12-05 closed with 256 counted failures and not one summary line. One weak call, beside the flush that is there for the same reason. **No conduct changed**: the order of the shutdown, the 1.5 s fallback and the exit code are the donor's |
| `runtime/host/tests/t_haptics_apple.m` | the counters are tested where the adapter already is (S12 E2, 2026-12-04): `add_engine()` takes the locality now, and the test asserts that the tally's drops and routed writes add up to the writes received, that each engine carries its own identity, locality and birth time, and that the single forced failure and the start that worked after it are both counted — the outcome the printed limit would otherwise swallow |

`runtime/gfx/nvn/nvn_abi_assert.h` is generated, not copied.

## The donor has moved since the pin

The pinned revision is what this game copied; `games/aoc` goes on living. A donor file that moved since
then is an **update available**, not a corrupted copy, and
`tests/test_s1_gate.py::test_a_donor_file_that_moved_since_the_pin_is_recorded` requires it to be written
down here and in `aoc-import.json`'s `donor_moved`, with the donor's content today — so a *further* move
cannot hide inside an old record.

| | |
|---|---|
| file | `runtime/gfx/nvn/nvn_mtl.m` |
| moved by | MacNativeGames `52c76a72d2283bfeb42333c1386582173f22f8f1` |
| what | the display link's rescue: with the link silent for 500 ms while the app is active, the present thread takes drawables itself and retries the link after a doubling interval. **The donor's comment says "up to 60 s" and its code does not** — the guard doubles while under 60 s, so the interval reaches 96 s (3, 6, 12, 24, 48, 96). That is the donor's discrepancy, in `games/aoc` and `games/totk`, not an adaptation of ours, and it is recorded before anybody calls this behaviour validated here |
| our copy | **adapted since 2026-11-28**, and **pinned by our own bytes since 2026-11-29** (`ours_sha256`), so the integrity check does compare it — against our pin rather than the donor's. It was the donor's file byte for byte until the descriptor-pool story touched it (the atomic capacity, the accessor and the two static bounds); what the pool story changed is in the adaptations table |
| decision | **pending, the owner's** (2026-11-27). Its cost went up on 2026-11-28: our copy is adapted now, so taking the update is a **merge of the donor's rescue into our four changes**, not a copy of the file, and it means re-pinning this entry, the manifest's `commit`, the donor revision above and, since 2026-11-29, this file's `ours_sha256` (`scripts/repin_copies.py --write`). Nothing presses on the boot side either way: the ABI gate is open since the pool story, but **the first boot is still held** (`assets/first-boot.json`), so this game presents no frame yet. **Note 2026-12-02: that premise has expired.** Both locks in `assets/first-boot.json` read `authorised: true` since 2026-11-29 and the game plays: one 49-minute session presented 172,080 frames (`validation/play-5-battle`). **Correction, same day:** an earlier wording called this the fix for that session's blockage, and it is not demonstrated to be. The rescue needs `active`, which is `dm_focus_now() == 1`, and `hle_oe.c:58` gives 1 InFocus, 2 OutOfFocus, 3 Background — that session logged `oe focus state → 2`, so out of focus the rescue would not have fired. What holds is narrower: the game presents now, so a stall is reachable in play. Still the owner's |

| | |
|---|---|
| file | `runtime/host/front_settings.m` |
| moved by | MacNativeGames `e17674056c0efc1785ab62addb0e78a60ad84f97` |
| what | a crash fix: the corner boxes and graphs keep their monospaced font and leave a nil font out of their text attributes (+13 lines here, all in this file). On macOS 27 `monospacedSystemFontOfSize:weight:` is declared nonnull but returns nil now and then while other threads of the process make fonts; a nil value in an `NSDictionary` literal throws, and a throw inside `drawRect:` ends the app (AppKit's `_crashOnException:`). The donor adds `hud_text_style()`, which leaves a nil value out, and `DmFrameGraph`'s `drawRect:` makes its font once and keeps it. Read against the diff: the commit subject says 21 games and the commit touches 23 files, this one among them |
| our copy | the donor's file byte for byte at the pinned commit (`d1b560af…`), not adapted and not in the adaptations table |
| decision | **taken on 2026-12-02**, on the owner's word in the session chat ("Aplica el parche"), and taken **as an adaptation**: our copy carries the fix and is pinned by our own bytes (`ours_sha256`), the donor's `sha256` stays at the pinned commit, and this record stays because the donor has still moved. It was reachable here, not theoretical: this file builds that view at line 267 and the machine is macOS 27.2.1. **Correction, same day:** an earlier wording said taking it meant moving the whole import and dragging the `nvn_mtl.m` rescue along, after a wholesale copy of the donor's newer file was refused by `test_the_pinned_hashes_are_the_donor_at_the_pinned_commit`. Wrong conclusion from a correct refusal: `sha256` is not what has to move, and the adaptation mechanism the other seventeen files already use does this alone. The `nvn_mtl.m` decision is untouched and still the owner's |

## The upstream profile this is read against

| | |
|---|---|
| repository | `seedds/nxnative` (MIT) |
| profile | `dm/games/0100AE00096EA000/` |
| pinned at | `95dc61e2dd38a07abf16141bdf0a4ae031948081`, 2026-11-01 |
| that commit | "nfc: Initialize, Finalize, GetState and IsNfcEnabled answered without nfc:user; NFC reads as switched off (#711)", fixing #708 |

The pin is the newest commit touching that folder. It is a reference, not a source: no nxnative file was
copied in E0.

## Differences between the upstream profile and what E0 measured

Measured here against that pin. Agreement is as important to record as disagreement.

| key | nxnative's pinned profile | measured here | |
|---|---|---|---|
| `title_id` / `program_id` | `0100AE00096EA000` | same, read from the card's contents | agrees |
| `modules` | `main subsdk0 subsdk1 sdk` | same, and the same load order | agrees |
| `build` v65536 `main` | `815a2c19d176789688ff33ea875c26c5` (a 16-byte prefix) | same prefix, **only with the update applied**; the full 32-byte field is in `game-facts.md` | agrees, conditionally |
| `build` v65536 `subsdk0` | `8e7d6d12b5980b540e55f0feda56d246` | same | agrees |
| `build` v65536 `subsdk1` | `798c30e126697f2222cf843f78f5c140` | same | agrees |
| `build` v65536 `sdk` | `ae34e75d02925f4417b24499ad80c394` | same | agrees |
| `mem_reserve` … `sys_resource` | the five provisional values | the same five, from the same generator (`profile_guess.py`: three are constants in it, `mem_reserve` is its formula) | reproduces, does **not** corroborate |
| `romfs_marker` | `sound/BGMProduct.g1l` | the file is present | agrees |
| RomFS | 8,698 files, 12.75 GB | 8,698 files, 12.75 GB | agrees |
| movies | 69 MP4s, 3.9 GB | 69 MP4s, 3.93 GB | agrees |
| shaders | 1,004 outputs, "plus 7 built-in captured" | three sources found; 36 output magics in `main` and 11 GLSL sources, neither in the upstream profile | **to resolve in S3** |
| `pad_layout` | `full` | not derivable from the files | upstream only |
| `name`, `ipa`, `app_category`, `zip_store`, `shader_groups`, `shader_note`, `package`, `shader_versions` | set | not derivable from the files | upstream only |
| display version | profile says update v65536 = 1.0.1 | the card's NACP reads `1.0.0` | upstream is right; the string is the base's |

Upstream facts E0 carries forward **without having tested them**: the SDK 3 `movie::Decoder(type, format)`
take-over, the two short timed waits treated as polls, and the amiibo/NFC answers. They are premises for
S2, S2b and S4, not measurements of ours.

## The shader translator

Until S11 `prebuilt/macos-arm64/dmsh_xlate/` was the donor's translator, copied like the rest: twelve
framework-dependent .NET files whose code was byte-for-byte the AoC one, so no player re-translated a
shader because this target existed.

**S11 (2026-12-04) stopped copying it.** The released Launcher carries no .NET SDK and no .NET runtime
(`tools/deps/offline.py` `NOT_CARRIED`), so those twelve files only ran on a Mac that had .NET installed.
The folder now holds one arm64 program compiled ahead of time by
`tools/dmsh_xlate/publish_native.sh`, from nxnative's pinned commit `7861e7c` plus this port's one-line
declared patch in `tools/dmsh_xlate/patches/`. The twelve copies are out of `aoc-import.json`, which is
why the count at the top of this file went from 460 to 450.

What used to hold the translator to the donor was byte equality. That cannot hold any more, so a
measurement replaces it: on the whole corpus, in 250 translator calls, the donor's program and this one
write **1.254 SPIR-V, 10 geometry `.reader.spv` and 1.254 `.res.json` byte for byte identical**, with exit
code 0 in every call and not one file more or fewer. So still no player re-translates a shader. That
comparison is the `necessary` and `evidence` of the new entry in `tools/translator_changes.json`, and
`tests/test_translator_changes.py` together with this game's gate is what holds it. Every game here still
carries its own translator and reads nothing from another game's folder at build or run time.
