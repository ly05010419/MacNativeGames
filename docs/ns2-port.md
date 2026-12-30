# Switch 2 (NS2) in the Tears of the Kingdom runtime

NS2 dumps containing only ExeFS/RomFS have no Control-NCA icon. A `.nup` carries its game's own icon in its package
table's meta block (TLV ICON, a JPEG, the picture a card image's control NCA holds for a Switch 1 game), so an app built
from one takes that icon; a dump folder has none and gets an original one drawn on this Mac (the game's name on its two
colours, `games/*/assets/app-icon-original.json`). Either becomes `build/AppIcon.icns` outside the source tree, and both
the Mac app and the iOS asset catalog use it. Check the packaged `CFBundleIcons`, `Assets.car`, and the installed phone's
SpringBoard icon image; a successful build alone does not prove that a home-screen icon exists.

Branch `ns2` (started 2026-11-02). Goal: Switch 2 games run on the same runtime as Tears of the Kingdom and Breath of the
Wild (`games/totk/runtime`, `third_party/d2r_gfx`, the `totk_xlate` translator), not as a separate copy of another
project. First target: **Donkey Kong Bananza** (title `040074A01BF12000`, update v458752, SDK 20.5.19, NVN2) on the Mac,
because seedds/nxnative (MIT) already runs it there and every step can be compared with it.

## Reference

- nxnative at `e52afc48`, local clone `<local nxnative clone>`. Its Switch 2 work, in order: `8dd0c98a` (boot into
  the frame loop, dump packing), `d3995ca4` (Ampere shaders translated natively, menu renders), `a7bd05f4` (tensor
  instructions for agl's upscaler, NVN2 compute c0 and push constants, mip chains), `fdb3710d` (Switch 2 GOB order),
  `5b2d4606` (`nn::codec` video decoder, sync point events), `5251763d` (jump tables, BRXU, REDUX), `c4b0618c` (plays:
  terrain through loaded pointers, Switch 2 device values), `4de40e62` (60 fps), `99947471` (dump folders without keys),
  `c8521eeb` (Splatoon Raiders), `163a9905` (NVN2 versions for SDK 21.4.4). Its game note:
  `dm/games/040074A01BF12000/README.md`.
- About 6,300 lines of code in those commits, besides generated tables: the Ryujinx translator about 3,900 (five new Ampere
  files and about fifteen changed ones), the NVN layer about 3,300 (2,600 of them the generated `nvn_thunks.S`, 202 NVN2
  names), the host about 600 (`hle_codec_video.c` 430), packing about 200.
- Our `vendor/ryujinx` is Ryujinx 1.3.2 unmodified; nxnative's copy before its Switch 2 work (`8dd0c98a^`) has 166 of the
  190 shader translator files identical to ours, the other 24 carry its own earlier fixes. Our translator changes stay in
  `games/totk/tools/totk_xlate/patches/*.patch`, applied by `publish_native.sh`.
- The game: the dump `<dump folder>/DonkeyKongBananza` (`base/`, `updates/458752/`, `dlc/`). nxnative's
  build of it, with every translated shader for comparison: `<nxnative build folder>/040074A01BF12000_build`.

## Phases

Each phase ends with a check that needs no one at the keyboard, and is committed on `ns2` on its own.

| # | Phase | Done when |
|---|---|---|
| 1 | **Ampere shader translation**: nxnative's decoder and emitters (ALU, memory, tensor, attributes), the NVN2 control section (magic `0x98761234`, version `0xc9`, its lengths and register count), as patch `0006` on `vendor/ryujinx` and in `Service.cs` | Every Bananza shader in nxnative's split translates with our translator, and the MSL matches nxnative's (or each difference is explained) |
| 2 | **Packing a dump**: a dump folder (`base/`, `updates/<version>/`, `dlc/`) as input, no keys, a control record made up from the profile, the RomFS image; Switch 2 modules (`main`, `sdk`, `subsdk*`) through `patch_nso.py` | `build_app.py` prepares Bananza's modules and data; the rewriter's counts match an instruction census of the modules |
| 3 | **Host for SDK 20.5**: what nxnative's host answers for the Switch 2 SDK (GetInfo 0x21 for the VAMM granule, 9 GB application pool, the services and SDK calls of its `hle_*` changes) | The game reaches its frame loop on the Mac (log) |
| 4 | **NVN2**: the 202 new entry points, NVN2 shader keys, compute c0 and push constants, the Switch 2 GOB order in the deswizzle (per texture, from its device's flag 0x10000), sync point events | The menu renders |
| 5 | **The rest of the frame**: tensor instructions and agl's NDSR upscaler, mesh geometry, `nn::codec` video | The first level renders and plays with its guide movies |
| 6 | **Speed and the iPhone** | 60 fps on the Mac as nxnative; then the iPhone build |

## Rules for this work

- Port behaviour, not copies: each change is read in nxnative, written into our code where our code does the same thing,
  and credited (`from seedds/nxnative <commit>, MIT`) in the comment, as earlier ports from it.
- No Bananza-only branches where a Switch 2 rule holds for every Switch 2 game (NVN2, SDK 20 / 21): key them on what the
  module shows (its NVN2 control sections, its SDK version), the way the runtime already keys TotK and BotW behaviour.
- The TotK and BotW builds must not change: every phase that touches shared code is checked against them (the
  translator replay `scripts/diag/retranslate_cache.py --compare` for phase 1; their unit tests and a Mac boot for the rest).

## Status

**Phase 1, done 2026-11-02.** `totk_xlate/patches/0006-ampere-switch-2-shaders.patch` carries nxnative's Ryujinx changes
`8dd0c98a^..c8521eeb` (Ampere decoder and emitters, tensor pass, NVN2 compute c0, goto elimination without nested loops),
its image atomics at MSL 3.1 (`c3a08803`, `2e655b79`, `f8642c48`) and its texture gather with register offsets as four gathers
(`b3f25a09`); they apply to our Ryujinx 1.3.2 with patches 0001-0005 except one context line (`TranslationFlags.Ampere`,
added by hand at nxnative's value `1 << 4`). `totk_xlate`: job `arch: sm86` sets `TranslationFlags.Ampere`, `nvn2_cs` gives an
NVN2 compute shader's c[0] layout, a request's `shared` is passed through, and every job sets `MetalImageAtomics`;
SPIRV-Cross writes a module with `OpImageTexelPointer` at MSL 3.1 (`Service.cs MslVersion`), every other at 2.3 as before.
The prebuilt `totk_xlate` is rebuilt with it (`publish_native.sh`, .NET 10, no error).
Checks:
- Bananza (`check_bananza.py`, outside the repository: every record of nxnative's Bananza split sent to our service with
  `arch: sm86`, its c1 segment and, for compute, `nvn2_cs` and the thread group of nxnative's facts): **22,845 of 22,845**
  vertex, pixel and compute shaders translate; sampled MSL and both image-atomic compute shaders compile with Xcode 26.6.
  Open: 7 geometry shaders (our service has no geometry stage; nxnative draws them as mesh geometry, phase 5).
- TotK 1.4.3 (`scripts/diag/retranslate_cache.py --compare` over the 8,673 variants of a v4 cache, main's prebuilt translator
  against this one): 8,673 translate, 0 fail; 1,890 identical; 6,735 differ only in `precise::` for `fast::` (main's
  `0cd6cc1d`, now built); 48 differ in SPIR-V: the goto-elimination change leaves out a `do { } while (false)` around the
  program (48 loops in main's MSL, 0 here), and all 48 compile. The MSL changes under the same variant names, so the chain is
  `totk-native-v9-unverified` now. BotW shares the translator and the chain; its shaders are Maxwell as TotK's.

**Update 2026-11-03 night:** a 10-minute play session (walking, punching, jumping) ran 49,662 frames (about 83 fps) with no
crash; the cave and tunnel render clean after the mip-chain fix. TotK 1.4.3 alive and rendering at 155 s (Link in the cave).
Open besides the list below: a scaled texture-to-texture copy (2304x1296 -> 360x202, likely a menu background or thumbnail)
is not implemented (red line, skipped).

**Phases 2-4 and part of 5, 2026-11-03: Donkey Kong Bananza plays on the Mac** (M-series Mac, macOS 26.5, five-minute
scripted sessions): the mode menu, the opening text, the mining tunnel with Donkey Kong, rocks, rails and the HUD (gold
counter rising), the guide movie looping in its panel, about 50 fps; no crash in 300 s. TotK 1.4.3 boots and renders with
the same runtime (100 s, no failure); its tables are byte-identical to before.

How it is built and run (outside the repository; game files stay with the dump):
- `games/totk/scripts/import_dump.py <dump> --output extracted/dkb` (ExeFS + RomFS image, 77,342 files, 9.2 GB), then
  `prepare_modules.py`, the rewriter (`DM_RULESET=native DM_PRIVATE_GATES=0 patch_nso.py` for `sdk` and `main`),
  `verify_rewrites.py --version dkb` (all gates pass), `make game-data-dkb runtime-dkb SHADER_LIST=../dkb/assets/shader_list.tsv`.
- `build/totk-native-dkb rewritten/dkb boot` with the launcher's GPU settings (`TOTK_GPU_ALLOW_SUBMIT=1 TOTK_GPU_WIDEN=1
  TOTK_GPU_BLOCKRT=1 TOTK_GPU_MIDCLEAR=1`). build_app.py does not know the game yet (Pokopia it does since 2026-11-04).

Found on the way (general fixes, each in the code with its reason):
- a mip-chain pass sampled the level it renders (Metal fetches it at weight 0; undefined data, 0 x NaN): the environment
  cube's NaN spread as bright blotches with black specks; the draw now samples the levels below, or the one level its sampler pins, since an upsample reads the level above
  (nvn_mtl.m mip_feedback_view);
- the equivalence checker modelled an ARMv8.0 CPU (no LSE atomics, LDAPR) and counted alignment exceptions as differences;
- released recording copies were freed while the translation thread still had them queued (a game may add control memory
  again right after a submit; TotK never did): freed once every earlier submission is replayed;
- host replacements with more than 8 integer arguments read host-stack garbage: the stack switch now copies the guest's
  first 8 stack slots (nn::codec's NV12 readback, 12 arguments; it also brought the 3D scene);
- NVN_EXTRA implementations were hidden behind the table's stubs once the NVN2 names were added.

Open:
- geometry stage (7 shaders, mesh geometry in nxnative): their draws are skipped;
- storage through pointers loaded from memory is bound to an empty buffer (nxnative's memory pool table not ported):
  the terrain's indirect draw records are not reset by gsys's vertex shader;
- unimplemented NVN2 entries answer 0 with a red line (non-fatal in GAME_NS2 builds); 60 entries nxnative implements are
  missing here (transform feedback, indirect-count draws, ClearBuffer, ReportValue, CommandBufferFenceSync, ...);
- add-on content: Bananza's pack is built from its `.nup` or its dump folder's `dlc/` and mounted (2026-11-23), Pokopia's is
  not packed; H.264 / AV1 video not served; Switch 2 device values (nvnDeviceGetInteger) are Switch 1's;
- build_app.py packaging, an app bundle, iPhone; the BotW and TotK 1.0.0 binaries do not link on main either (VR symbols),
  unrelated to this branch.

**Pokemon Pokopia (`0400A3A01EE4C000`, update 655360 / display 2.0.1), 2026-11-03: boots and runs its frame loop, picture
black.** Variant `runtime-pkp` / `GAME_POKOPIA` (with `GAME_NS2`), profile folder `pkp`, `games/pokopia/assets`. It passes
nnMain, the graphics, audio and hid setup and runs past frame 1,200 with no failure; no game picture yet (draws without a
translated vertex stage are skipped: open). Reference: kirakira-dev/ouncenative (MIT; nxnative fork with NX2 support, Pokopia
v327680 with offline PokeDinner shaders, GPL patches not taken).
Added for it (general where possible, each with its reason in the code):
- rewriter: `mov sp, x18` (alloca) rewritten (`site_sp`), structck accepts a scratch register saved through an `entry_sp`
  alias;
- host: AudioOut (AudioQueue), Opus multistream decoders (libopus), fs (allocator, free space, save data size / extend,
  directory entry counts, uncached rom mounts), time (location, zone rules, network clock tasks), account / nsa / friends /
  ldn / prepo / bcat / ssl / socket stubs answering offline, hid single-state reads, hold type, handheld activation, the
  public six-axis state;
- translator: Ampere MEMBAR (group or device memory barrier), ERRBAR and CCTL (no-ops after it), ATOMS (shared atomics);
- NVN: fence syncs on command buffers; `CommandBufferFenceSync` no longer clears the sync at the record (the engine polled
  a sync of a command buffer not submitted yet forever; the frame loop stopped at ~517); stencil views (X32_Stencil8);
  recording modes 0-2 checked; `oe::GetCurrentGraphicsScale` 0 and streamplay work memory 0 as PokeDinner answers
  (Bananza not re-checked with these two);
- test scripts: `TOTK_WINDOW_FLOAT=1` keeps a test window above other windows (a covered window stops presents).

**Pokopia, later 2026-11-03: shaders prepared before the game runs; draws reach their programs.**
- `games/totk/scripts/ns2_shader_corpus.py --romfs extracted/pkp/romfs --modules extracted/pkp/elf/*.elf --out <corpus>`:
  every GLSLC output (0x00220015) in the modules, LINKDATA and the RDB data files, keyed as the runtime keys shaders:
  2,385 shaders in 90 s. `build/totk-native-pkp rewritten/pkp seed-shaders <corpus>` (TOTK_SHADER_CACHE, TOTK_RT_BG_WORKERS=8)
  translates each for the default bind state through totk_rt_variant: 2,379 in 20 s; the other 6 use Ampere 0x301, 0x883,
  0xf8c and a bindless LDC (open; their draws are skipped). `games/totk/scripts/build_shader_libs.py --cache <cache> --out
  build/shader-libs` compiles their MSL ahead (build_app.py's flags; the runtime loads them by the MSL's SHA-256): 1,645
  libraries in 59 s, none failing.
- Translator: F2FP.MERGE_C and F2I from an F16 half. A refused translation no longer ends a GAME_NS2 run or a seed: its
  draws are skipped (red line), TotK / BotW still stop.
- Replay: BindProgram binds the stages its mask names. A compute program no longer replaces the graphics one (Pokopia
  binds compute programs between draws: every draw had been skipped, a black picture), and separately bound vertex and
  fragment programs make a combined program (not yet checked in a run).
- Open: the frame loop sometimes stops at a varying frame (20 / 466 / 517); test windows float (`TOTK_WINDOW_FLOAT=1`, an
  accessory app, also over full-screen Spaces).

**Pokopia, afternoon 2026-11-03: first picture (the Ditto loading icon); a GPU hang at the first full scene is open.**
- Separable programs now combine (the log names them); `nvnTexturePoolRegisterImage` registers images in the texture
  table (compute images had named nothing: a GPU address fault, then a hang).
- Virtual cores move an owner to an idle core it may run on when a waiter can only use the owner's core (Horizon's
  migration of suggested threads): Pokopia's 0x1009 (core 1 only) starved behind 0x1023 with cores 2-5 idle, and the
  frame loop stopped at a varying frame. With it 13,000 frames in 4 minutes.
- Translator: BREV, ATOMS.POPC.INC (0xf8c), UP2UR (0x883) and the shared-memory index stride of LDS / STS / ATOMS
  (78..80, Ra shifted by stride + 1: the FFT compute shaders indexed shared memory wrongly). The seed translates 2,384 of
  2,385 (one bindless LDC left). Caches translated before this need translating again (the cache key does not change).
- Open: at the first full scene (frame ~640: 95 draws, 20 dispatches) the GPU hangs (kIOGPUCommandBufferCallbackErrorHang)
  and macOS ignores the process's later submissions (black). Not an indirect draw; the FFT and 70ab27e1 compute shaders
  are bounded. Diagnostics added: TOTK_SKIP_CS=all|<prefixes>, TOTK_SKIP_CS_LOG=1, TOTK_CS_UBO_LOG=<prefix>.

**Pokopia, evening 2026-11-03: the GPU hang is fixed; the game reaches its language selection.**
- Cause: a translator bug. A two-source half-pair operation (HADD2, HMUL2, HSET2, HSETP2, HMNMX2) in forms 2, 3 and 7 takes
  its second source from the 32-bit slot (here an immediate); patch 0006 took the unused register field at 64 instead (R0).
  Fragment shader 85446a67 (a bilateral blur) steps its loop with `HADD2 R6, R6, 2.0, 2.0`: the step became the bits of
  whatever R0 held, the loop never ended, the GPU hung, and macOS reset the GPU for every app (other apps' renderers failed
  too). Fixed as seedds/nxnative 03d92a9f (MIT) does: `AHalfSecond`, and an immediate's bits 62 / 63 are not modifiers.
  It changed 260 of Pokopia's 2,384 translations; Bananza's are Ampere too (its cache needs translating again).
- Found without hanging the GPU again: `DM_NVN_SKIP_FS=<prefixes>` (up to 16) halves the fragment shaders whose draws are
  skipped; `TOTK_FS_UBO_DUMP=<folder>` (new) writes the uniform buffers a skipped draw would have read. A hang test that
  hangs resets the whole GPU: run such bisections only with the user's agreement.
- Also: a compute pipeline whose kernel does not take its declared thread group is built again for it (nvn_mtl.m cs_new;
  none of Pokopia's needed it).
- Open: Pokopia's offline corpus misses some shaders the game draws. 85446a67 was translated at run time, and no 32-byte window
  of its instructions (but the common tail) is in the modules, LINKDATA or any IDRK entry, decompressed: it is not stored
  as it is drawn (made or changed at load, or in a container not read yet).

**Pokopia, night 2026-11-03: the language screen flickers black (about 10 frames in 12); fixed (see the next entry).**
- The chain behind it is the auto-exposure: compute 8699f064 clears a 64-bin histogram (storage buffer, 0x100 bytes),
  2118ab53 counts the scene's (texture ser 8190, read over 1728x972) log-luminance into it (threadgroup bins, then one
  global atomic add per bin: MATCH.ALL fails, so every lane adds its own bin), d0c17f1f reads the histogram back as a
  BUFFER texture (64x1, format 0xb, the same memory) and writes a 2x1 image, b2d97f59 copies it into 2x1 ser 5510, and
  2c74cdd9 writes 8 bytes the CPU reads. Uniforms of 2118ab53 c2[2] = (1/32, 0.5, 1728, 972): bins cover 2^-16..2^16.
- Fixed on the way (translator, Program.cs TexSlot): combined texture handles (nvnCommandBufferBindTexture, c[2] + 0x20,
  32 slots with the separate table's numbers) had no slot, so the runtime's per-slot target answer was never read and a
  fetch through one was typed as the instruction says. d0c17f1f's histogram fetch became a texture1d read of a texture
  buffer (undefined on Metal); now it is a texture_buffer read. 154 of Pokopia's run-cache variants named a combined
  handle without a type (moved to run2/cache-pre-combined and translated again). It did not end the flicker (1 of 12).
  Not yet compared over a Tears of the Kingdom cache: only fetches that ask the slot's type change (TLD / TLDS buffer
  test, TXQ, bindless), on combined handles.
- Measured with the bind trace (below): the histogram buffer reads all zero on the CPU in every frame from 3900 on, and
  2c74cdd9's result is [0, 1e6] (float 0 and 1,000,000). So 2118ab53 counts nothing: no texel of ser 8190 has a luminance
  above 0 in the clamp's window (or the reads miss). Next: dump ser 8190 and check its content and its writer (texdump of
  frame 4011 is in ns2-work/totk/run2/td_a), then why its luminance is 0 (pre-exposure from the previous exposure would
  close a loop: exposure 0 -> black scene -> empty histogram).
- Ruled out (A/B, 12 screenshots a second apart): present timing, TOTK_GPU_BLOCKRT, writeback, render stream, async
  replay, CPU deswizzle, window texture uploads, sync lag; ResourceAlias visibility on the barriers between dispatches
  (2 of 12).
- Diagnostics (default off): TOTK_BIND_TRACE=<key prefixes> ("," = every shader; TOTK_BIND_TRACE_FROM=<frame>,
  TOTK_BIND_TRACE_N=<count>): per encode, the textures / images / typed buffers (id, serial, memory, size, target, format,
  first floats), the storage buffers (up to 64 words) and the uniform buffers (12 floats) a shader reads; with it also
  [pool] lines (texture / sampler pool initialisation, bound pool changes, registrations and highest ID per pool).
  TOTK_QUEUE_TRACE, TOTK_T2T_LOG, TOTK_REUP_LOG, TOTK_INV_LOG, TOTK_PRESENT_FINISH, TOTK_DESWZ_CPU. A zero-copy linear
  texture tried on the way (2x1 exposure textures read from their pool) did not change anything and is not kept: those
  textures are written by the CPU.

**Pokopia, night 2026-11-03: the black frames fixed: a texture ID is checked against the bound texture pool.**
- The exposure chain was a lead, not the cause: the final picture is the background layer (ser 5431) copied into the
  window texture with the interface drawn over it, and in a black frame every render target was 0, the interface too.
  Screen captures of the window (not only the game's own shots) showed the same 9 black of 12.
- Pokopia makes three texture pools (33,024, 16,640 and 4,352 descriptors) and three sampler pools, registers its
  textures in the first, about 143 new IDs a frame, wrapping from 32,992 to 256 every ~229 frames. The ID bound check
  (an ID past the pool reads 0, as on hardware) took the capacity of the pool initialised last (4,352) and the replay
  ignored nvnCommandBufferSetTexturePool: every texture from ID 4,352 on read as an empty slot. Only the ~30 frames after
  each wrap had a picture. The log had said so all along ("池外贴图号 4352（池容量 4352）").
- Now the replay keeps the bound pool's descriptor count in the draw state (OP_SET_TEX_POOL -> S.tex_pool_n) and the
  check uses it. Texture IDs stay in one table for all pools, equal to hardware while one pool holds the registrations;
  a red line marks the first registration in a second pool (the sign the table has to become per pool). Pokopia: 12 of
  12 frames with a picture, past the language screen into its opening scene and the first area; Tears of the Kingdom
  1.4.3 boots to its title (155 s) as before.

**Pokopia, late 2026-11-03: the stalls in the world fixed: the control-memory callback is called.**
- In the world the game stopped for 0.4-0.6 s every 1.5 s, worse the longer it ran. Time Profiler: the replay thread
  spent the stalls in pin_scan; the log: 100,000 live recording copies (2 GiB) after four minutes, released none.
- Pokopia gives each command buffer its control memory once (1 MiB, 3 MiB) and adds more only from its memory callback
  (main+0x1144990, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY). The host never called it: past the memory a
  recording carried no mark, the game never added memory again, and no copy was ever released.
- Now a recording that needs control memory beyond what is left calls the game's callback first (ctl_ensure; not for
  Breath of the Wild, whose handles are not in control memory), and the game adds memory: re-adding releases the copies
  recorded there (release_copies). Marks are used with the translation thread too: copy_free already keeps a released
  copy until every submission before it has been replayed; the sweep frees those waiting copies (retired_sweep).
- Same save, five minutes: 29,000 live copies / 7.8 MiB (was 120,000 / 2.5 GiB), frames over 200 ms 4 (2.2 s; was 103,
  59.5 s), 14,618 frames (was 11,722). Bananza 3 minutes as before (310 copies released by their marks), Tears of the
  Kingdom 1.4.3 to its title (2,500 live copies, as before). TOTK_CTL_LOG=1: callbacks, control memory additions.
- Still open for Pokopia: shaders compiled the first time a scene is entered (seconds, cached after); static
  block-compressed textures re-uploaded every submission as written (~170 MB a frame, TOTK_REUP_LOG); a second texture
  pool registering in some scenes (the table per pool); nvnCommandBufferDrawArraysIndirect and SetCopyImageStride.

**Pokopia, 2026-11-04: packaged as a Mac app by build_app.py, its shaders prepared at packaging.**
- `build_app.py <dump folder> [--shared-fonts <folder>]` (fonts optional since 2026-11-16: without them the build takes
  open-source Noto fonts, `build_app.ns2_shared_fonts` / `tools/deps/open_fonts.py`; no Bananza or Pokopia log of this
  Mac shows the game reading them): a folder as the game argument is a Switch 2 dump (base/,
  updates/<version>/ with exefs/ and romfs/); the title ID in its main.npdm picks the game (NS2 table: Pokopia
  0400A3A01EE4C000, update 655360), no keys. Steps: import_dump.py, the ExeFS / RomFS / rewrite checked against
  games/pokopia/assets/expected-v2.0.1.json (the verified rewrite), `make runtime-pkp` (launcher with GAME_POKOPIA /
  GAME_NS2), the shader seed, the startup libraries, the pipeline archive, the app (data folder Pokopia, bundle
  org.macnativegames.pokopia). The shared fonts are a TOTK / BotW build's (a dump has none). Mac only.
- Seed (scripts/prepare_ns2_seed.py): the corpus (ns2_shader_corpus.py), then the game binary's `seed-shaders
  <corpus> <shared list>` translates every shader for the default bind state and for each bind state the list names
  (totk_contrib_answers, so variants carry the list's names), into a cache kept in the work folder; the seed is that
  cache's translations in prepare_shader_seed.py's layout (seed-manifest.json, shader-keys.json), so the TOTK app steps
  take it as they are. Pokopia: 2,384 of 2,385 shaders, 21 s; 1,646 libraries.
- Shared list games/pokopia/assets/shader_list.tsv (identifiers only): merged from development runs. `shader_list.py
  merge` now renames a pso_user.tsv's on-the-spot variant names to the names a build gives (through the merged cache's
  .variants, as the runtime does for contributions): 636 of 640 rows had been refused. The dkb / pokopia lists carry A
  rows like TOTK's (OUR_RUNTIME).
- Measured (the in-world save, an empty shader cache, 4 minutes): frames over 100 ms 29 / 16.9 s without the prepared
  data, 29 / 14.2 s with the app; pipelines built in play 184 -> 90, libraries 190 -> 107; the title waited 3 ms. Every
  shader translated in play (99) is one the game files do not hold: Pokopia makes some shaders itself while it runs
  (xFractals/pokopia-native: 154 on 2.0.1, about 20 on the title screen; it records them and rebuilds). They are
  translated on first use and cached by the player; open: start their translation when the game finishes writing them
  instead of at the first draw. 337 warm rows of the list name such shaders and are left out of the app's lists.
- Translating them early (2026-11-04, measured, off by default): TOTK_PROG_TIMING=1 logs each stage's key at
  nvnProgramSetShaders and at the program's first draw. All 260 stages drawn in a 4-minute run had the key they had at
  SetShaders (the code is final there), 150 ms to 20 s before their first draw; but the game sets 8,179 programs (8,026
  shaders) in that time and draws 260. TOTK_SHADER_PREFETCH=2 translates every shader set without a cached
  translation in the background and compiles its library: built in play 90 -> 21 pipelines, 107 -> 27 libraries, frames
  over 100 ms 14.2 -> 10.9 s, but 6,207 translations and 2,456 libraries (about 930 s of thread time) at the first start,
  and a 5.1 s stop of the game's own threads at the start (the CPU taken). Next: the same on two background threads of
  low priority.
- Found on the way: a signed program written over in place (cp onto a file that had run) is killed at launch (SIGKILL,
  Code Signature Invalid): the seed tool replaces the translation service with a new file. GAME_NS2 reads
  build/game-data/<v>/process.txt, now in the app's game data.

**Pokopia, night 2026-11-04: all of its shaders found; one ID space per descriptor pool; two more NVN2 calls.**
- The shader extractor missed 98 % of the game's shaders. scripts/ns2_shader_corpus.py found the control section from
  other header fields and took it as 0xe0 bytes long; the GLSLC header gives the control section's offset (+0x60) and
  the control section its own size (+0x30) and the code length (+0x44), as kirakira-dev/ouncenative's
  nx2_shader_extract.py (MIT) reads them. Pokopia's files hold 131,090 distinct shaders (RDB data 130,904, LINKDATA 26,
  modules 160), not 2,385; of the 8,026 the game set in a 4-minute run, 7,717 are among them (the earlier note that it
  makes most of its shaders while it runs was wrong: about 65 drawn ones are in no file).
- The seed takes the modules' and LINKDATA's shaders and those of the RDB data the shared list names (ns2_shader_corpus.py
  --listed): all 131,090 would be about 23 GB of translations and libraries, and most are never loaded. The list holds the
  keys the game was seen to set (8,556 shaders, identifiers only); the runtime adds, to the player's contribution file,
  each shader the game sets that the seed lacks (totk_rt_note_set, GAME_NS2), so the list grows with play. shader_list.py
  prune refuses a Switch 2 list (its V rows are what the seed translates).
- One ID space per descriptor pool (seedds/nxnative's design, MIT): each texture / sampler pool gets a base in the host
  table at its first initialisation; registrations go to base + ID, the handles a command buffer binds get the base of the
  pool it last bound, and the replay's bound check takes base + size of the bound pool. Pokopia's second texture pool
  registered textures over the first one's IDs in some scenes. Games with one pool of each kind keep base 0. Deferred
  binds of a non-first pool are named in red (not rebased yet; Pokopia uses none).
- nvnCommandBufferDrawArraysIndirect (the GPU reads {count, instances, first, base instance}) and
  nvnCommandBufferSetCopyImageStride (the bytes between the 2D images of a 3D / array copy), both recorded as nxnative does.
- Synchronous replay (the default since eec5983b) needs a replay section: Donkey Kong Bananza submits from two threads, and
  their replays overlapped ("提交重入") and a memory-pool write-back on one thread used the other's upload batch. Submits,
  presents and every operation that waited for the translation thread (x_drain: pool / program finalize, Read / Write
  Texels, QueueFinish, suspend, memory-pool write-back) now hold a recursive lock with synchronous replay, and the thread
  holding it is the upload batch's owner; with the translation thread the section is x_drain as before.
- Measured (the in-world save, an empty shader cache, 4 minutes, the packaged app): frames over 100 ms 5.9 s (16.9 s
  without the prepared data, 14.2 s with the first app), of them while building shaders 3.2 s; pipelines built in play
  51, libraries 73. Bananza 3 minutes (11,700 frames) and Tears of the Kingdom 1.4.3 in the world (p50 9.6 ms) as before.
- Open: recording copies still grow slowly in Pokopia (56,000 live, 129 MiB after 6 minutes); DrawArraysIndirect was not
  called in the runs (no longer red); about 65 drawn shaders are made at run time (TOTK_SHADER_PREFETCH=2, to throttle);
  the import step of build_app.py's Switch 2 path was not run end to end (the test work folder had the verified import).

**Bananza regression found and fixed (2026-11-03 afternoon).** The vibration graph classes stubbed for Pokopia
(VibrationNode, VibrationTarget, VibrationPlayer, VibrationNodeConnection, VibrationConverter) emptied their constructors:
Bananza's own nodes derived from VibrationNode had no vtable and it called garbage from VibrationNode::Update about 20 s
in (main+0x2ee06c, signal 10). The SDK's own classes run again; Bananza runs 23,000 frames. Bisected away on the way:
the graphics scale and streamplay memory (back to the values Bananza was played with), core migration
(`TOTK_CORE_MIGRATE=0` turns it off), the fence-sync record rule (back to clearing at the record).
Missing floors in later areas: those draws use a vertex / geometry / fragment program, and the geometry stage has no
translation chain yet, so they are skipped (`TOTK_SKIP_LOG=1` names them). Next: geometry stages as compute (Ryujinx
`Translate(asCompute)`, as seedds/nxnative's nvn_geometry.inc does).

**Geometry stages as compute: Bananza's floors (2026-11-03 evening).** Done as the to-do below says (host
`nvn_geometry_rt.inc`, translator patch 0007; scheme and ABI from seedds/nxnative). Bananza has one geometry kernel,
5d537f76 (the terrain: triangles in, pass-through, 3 vertices out; it also appends through an atomic counter in storage
buffer s0 and a compare-and-swap table in s1), about 300 such draws a frame. Measured on the Mac, same save, same input:
- one draw at a time (`TOTK_GEO_RUN=0`, for comparison): correct, about 89 ms a frame;
- batched (default): correct, about 23-24 ms a frame (GPU about 20 ms, submit and present about 10-11 ms). Runs of
  58-64 geometry draws; none ended by a memory dependency, a few by an ordinary draw.

The batched path committed in 0cc0f18b drew wrong pictures (big black triangles over the scene; the commit message
called it correct). Causes, fixed at their source:
- the reader's input (the geometry output vertices, `g_geo_bind`) is not part of the bind state `S`, so `encode_args`
  reused the first geometry draw's argument block for the run's later draws in the same pass: their indices read the
  first draw's vertices. One draw at a time hid it (every geometry draw opened a pass of its own). The stage is now
  marked dirty around those bindings (`args_dirty_stage`).
- the look-ahead let ordinary draws and other commands pass. It now follows nxnative's `geo_run_walk`: only state
  changes between a run's draws (an ordinary draw, a render condition, a barrier, a copy, a dispatch end the run), and a
  draw joins only when it shares no written memory with the run's earlier jobs (vertex, uniform and storage buffer
  ranges; any other memory access counts as unknown and ends the run). Kernels are separated by device barriers.
- a geometry draw with rendering disabled ran its kernel (and its appends); the console skips the whole draw.
- `RED_ONCE` ids 141 and 160-171 wrote past its 128-entry array; it now has 256 and checks the id at compile time.

Frame-rate overlay: its resolution is the canvas the game presents, 2880x1620 for Bananza (the log line
`[overlay] resolution shown` names it when it changes). The internal resolution in brackets is found only for TotK's and
BotW's compose shaders (`scene_size_note`), so Bananza shows none: open. On a 3440x1440 display a 2880x1620 window
(`TOTK_WINDOW_SIZE`) is cut to 2455x1377 by macOS.

**Lean kernels for pass-through geometry shaders (2026-11-03 night).** As nxnative (dmsh_geometry.lean, geo_pack.metal
geo_lean_tri): the translator also writes `<variant>_l` for a pass-through shader with point, line or triangle input and one
invocation (tools/totk_xlate/GeometryLean.cs, named in the full kernel's layout as "lean"). It stores only each output
vertex's viewport mask and reads only the capture words it decides with (5d537f76: words 0, 1, 3, 16, 17, 18 of 144).
The host (`nvn_geometry_rt.inc`) captures those words, runs the lean kernel, turns each kept triangle into its original
vertex numbers (dropped ones collapse), and draws the game's own vertex and fragment shaders through them: no 134-word
output vertex, no reader. Taken for triangle input, one instance, and a vertex shader without memory writes;
`TOTK_GEO_LEAN=0` keeps the full kernel. Same build, same scene (the save had moved on, so this is not the scene above):
full kernel GPU 14.9 ms, frame 18.0 ms; lean GPU 12.0 ms, frame 16.5 ms (about 60 fps); the pictures match.

Then (same night): the run's kernels have no barriers between them (its jobs share no written memory, geo_run_conflict;
the barrier after every dispatch had been taken for the garbage triangles, whose cause was the argument block), and the
lean draws' host kernels run in phases with one barrier between phases (`nvn_geometry_lean.inc` geo_lean_phases). Same
scene: GPU 12.0 -> 11.0 ms; the frame stays at about 16.4 ms, the game's 60 fps. Point and line input take the lean path
too, packed: geo_lean_cull turns dropped vertices into restarts, nxnative's pack kernels (count, scan, write) compact the
strips into a list in primitive order with the count in indirect arguments, geo_lean_index maps them to vertex numbers,
and the draw is indexed indirect. Bananza has no point or line geometry draws; `TOTK_GEO_LEAN_PACK=1` sends its triangle
draws through the packed path as a test: same picture, GPU 11.3 ms.

Next for speed: mesh shaders (below).

**To do / to compare (geometry stages).**
- Done (above): geometry stages as compute (Ryujinx `Translate(asCompute)`: the vertex stage as a compute kernel writing its
  outputs to a buffer, the geometry stage as a compute kernel per primitive reading them, then the geometry output drawn
  with a pass-through vertex shader and the program's fragment shader). General, Ryujinx's own Metal backend's route,
  seedds/nxnative runs it; costs an extra dispatch or two and a buffer round trip per such draw.
- To compare later: Metal object + mesh shaders, vertex, geometry and rasterization in one pipeline with no intermediate
  buffer (in theory faster). Neither Ryujinx nor SPIRV-Cross generates mesh shaders, so it needs a translation backend of
  its own. Measure once the compute route is correct (Bananza's floors, Pokopia).

**To do: speed (paused 2026-11-03).** Bananza holds the game's 60 fps in the test scene (GPU about 11 ms, submit thread
about 6.9 ms); what was measured and planned:
- The primitive map on the GPU. Geometry costs the submit thread about 3.7 ms a frame: prepare 1.6 ms (reading the
  indices and making the primitive map 1.4 ms of it), the runs' walk and encoding about 1.9 ms, the rasters 0.2 ms.
  Bananza's terrain draws are triangle lists of 16-bit indices without restarts, lowest index 0, and the position stream's
  bound size is exactly their vertex count (816 bytes / 24 = 34 vertices, hi 33). So for a list without restarts the capture
  can take every vertex the vertex buffers hold and a GPU kernel can write record = index + base vertex from the index
  buffer itself (this also reads indices that GPU work of the same submission wrote). Written, built, not run or measured:
  the work folder's `patches/gpu-map-wip.patch` (applies to 4d9280f4 / 0201ee16; new file nvn_geometry_map.inc).
- The runs' encoding (about 1.9 ms a frame on the submit thread).
- Stutter: the slowest frame of each test run is 244-366 ms. Check that these are shader translations / library builds, then
  prepare Bananza's shaders offline as Pokopia's (scripts/ns2_shader_corpus.py reads Koei Tecmo's containers only; nxnative
  has split Bananza's).
- A repeatable scene: the work folder's run1/series.sh and quick.sh now restore run1/save-bench (the save of the scene
  above) before each run. Compare GPU time and submit time, not frame time, while the game holds 60 fps.
- Where the GPU time goes, per pass (games/totk/scripts/metal_perf_report.py, merged from main), before choosing the next
  GPU change; then mesh shaders (above).

### Tears of the Kingdom, Nintendo Switch 2 Edition (tk2), 2026-12-10

The third Switch 2 game on this runtime (`GAME_TOTK2`, `games/totk2`, app `Tears of the Kingdom NS2.app`, data folder
`TOTK2`): built from the player's `.nup` (one program package, 0400F2C0115B6001, whose RomFS already holds the upgrade
pack's files), with its own app, data and saves, never the Switch 1 app's. Its save data owner is the Switch 1 game's
(`main.npdm`), so a Switch 1 save loads as it is. What it needed beyond Bananza and Pokopia: the porter NRO through `nn::ro`
(`runtime/ro_host.c`, `lazy_bind.S`, `scripts/prepare_nro.py`), `nn::socket::EventFd` offline
(`shared/runtime/eventfd_host.h`), the user clock's timespec (`shared/runtime/time_host.c`), a RomFS mounted under several
names (`romfs_mounts.h`), `gs::SetGraphicsFrameLengthMode`, its dictionary-compressed shader archives
(`ns2_shader_corpus.py`), and the driver words an NVN2 compute shader reads (`nvn_refl.h nvn_drv_word_filled`: its
dispatch counts at c0+0x4, which the translator's older table still lists as unfillable).

One run from the Switch 1 test save at Lookout Landing (same save, both apps express-updated to the same runtime, 60 s
standing still, M6 Mac, 100 Hz display): it loads the save and renders the world, 98 fps (Switch 1: 125), GPU 5.8 ms a
frame (5.4). Open:
- **Game speed: fixed.** The in-game clock ran 50 minutes in 30 s (Switch 1: 30): the game steps a fixed 1/60 s per
  presented frame and the presenter is uncapped. `runtime/tk2_patches.h` gives it 1.4.3's real-time frame step (the same
  producer, its offsets moved); with it the clock runs 0.935 game minutes a second against the Switch 1 version's 0.957
  (same save, a picture every 2 s in both, 28 pictures read with Apple's Vision, 2026-12-10). Of 1.4.3's other
  high-frame-rate fixes it takes the trampoline check (normalised to its own 60 Hz, where 1.4.3's is normalised to 30 Hz)
  and the fade counters at the same four sites. It needs no cloth and hair fix: the NS2 Edition builds that clock from
  FrameRateMgr's frame ratio times the time factor (1.4.3 uses the time factor alone), so with the real-time step it
  follows real time already; 1.4.3's veneers would apply the ratio twice. `tests/test_tk2_patches.py`.
- **Textures: fixed.** Magenta patches on the ground; the hearts, map and sensor ring drawn as blocks; flat cobblestones.
  Its device asks nvnDeviceBuilderSetFlags for 0x10000 (its log: `device flags 0x10000`), which on the NVN2 driver keeps
  the Tegra X1's order of a GOB's 16-byte pieces (seedds/nxnative a3e5ec1e3, MIT, from the drivers of Bananza and Fire
  Emblem: device bit 16 goes into texture descriptor word 2 bit 24, and the driver's CPU copies follow it); its textures
  are the Switch 1 game's files, in that order. The layer chose the order by the build (`GAME_NS2`), so it read every
  texture in the Switch 2's order. Now a texture takes its device's order at nvnTextureInitialize
  (`nvn_texdesc.gob_switch2`, `nvn_gob_switch2_of_device`) and the CPU tiling, the Metal untiling and the texel-region
  kernels follow it; Switch 1 games always have the X1's order. Bananza, Pokopia and Ocarina of Time give the flags 0
  (one boot each, `DM_NVN_LOG=1`), so they keep the Switch 2's. Same save and place, window picture: magenta pixels
  6,472 → 0; the tower ability icon as the game decodes it, mean jump across its 4-pixel block edges 41.4 → 6.6 (8.7 inside
  the blocks). `tests/test_gob_order.py` (both orders on the CPU and in the Metal 3 and Metal 4 encoders).
- **Shaders.** 83 of its 26,396 shaders have no translation (80 vertex, 2 fragment, 1 compute; the seed log
  `ns2-seed-tk2.log`): 81 stop at Ampere instruction 0x310, 1 at subgroup builtins in a vertex shader, 1 at an argument out
  of range in the translator. 4 of them were drawn in that run, and their draws were skipped.
- **Issue #2547's two shaders (2026-12-14).** The corpus reader now follows the agl package's BAHS table, not every
  CTL-looking record in the file: the compute `0b58f095…` the issue named was a lookalike inside another entry's payload
  and is not one of the game's shaders (the same over-scan had counted two more lookalikes). The corpus is now 26,556
  shaders. The table is at the header's start + 0x150 in all 35 packages of 1.4.3, the NS2 Edition and Bananza; Bananza's
  agl_common.sharcb keeps names in those 0x150 bytes, so the first non-zero word is not the table there (taking it
  stopped Bananza's corpus). Read that way, Bananza loses two lookalikes, each inside another entry's data. The vertex `8a7d656a…` is the NS2 Edition's visibility counter; `VertexCounterLowering.cs` now lowers its
  exact code hash the way 1.4.3's counter is (one atomic per passing vertex). The 2026-12-14 seed translated
  26,556 / 26,556 default variants and 1,708 / 1,708 listed bind states.
- **Pipelines: carried from the Switch 1 list.** With no list it had no pipeline archive: 738 render pipelines and 60 shader
  libraries were built after it reached the world (9 and 7 of them after its first 10 s there); 26 frames took 100 ms or
  more, the longest 3.7 s. Its shaders are Nintendo's Switch 2 builds of the Switch 1 game's, each where the Switch 1
  build sits (the same file without its platform tag, BNSH file, program and stage; agl's BAHS entries; the modules'
  BNSH files by name: 101,629 Switch 1 and 101,545 NS2 program stages), so `games/totk/scripts/ns2_carry_list.py`
  carries the Switch 1 list's rows to the NS2 shaders at the same places: bind states by depth slot rank (the NS2 runtime
  names a variant by the default translation's deps with the depth slots marked), vertex attributes to the NS2 inputs of
  the same name, T and B argument ids by texture slot, a program's two shaders to the NS2 program at that position only
  (pairing each shader by all its places first carried 25,195 pairs no NS2 program has, 41% of the rows; the Switch 1
  list has 494). A row it cannot carry the same way is left out (72 rows, each with its reason). Written to
  `games/totk2/assets/shader_list.tsv`: R 32,854, T 2,201, B 827, C 76, S 61 and the 1,687 bind states they name. Of the
  first run's played rows: R 1,011 / 1,031, T 52 / 55, B 18 / 18. Two more gaps the seed had: `ns2_shader_corpus.py`
  reads `UI/LayoutArchive` (163 shaders of its UI layouts, 139 of them drawn in that run, in no seed before), and
  `prepare_ns2_seed.py` lists a compute pipeline for every compute variant it makes, as `prepare_shader_seed.py` does
  (261; before, none, so every compute pipeline was built in play; Bananza's and Pokopia's archives, with the 51 and 22
  compute pipelines of their lists for 206 and 535 compute shaders, get theirs at their next update). Same save, same
  place, a fresh shader cache (2026-12-10: `ns2-lookout-4`, the first start after packaging, and `ns2-lookout-5`, the
  second; Switch 1 `s1-lookout-2` and `-3`): pipelines built after reaching the world 738 → 17 and 16, shader libraries
  60 → 3 (Switch 1: 5 and 0); frames of 100 ms or more after reaching the world 26 → 6 (Switch 1: 4), the longest
  3,714 → 770 and 309 ms (Switch 1: 198 ms); the wait for the title 29.0 → 21.6 and 19.0 s (Switch 1: 24.3 and
  13.6 s), its warm-up building 36,044 pipelines from a 2,058 MB archive of 4,689 files (4,910 files opened; Switch 1:
  33,029 pipelines, 4,999 files opened).

### Breath of the Wild, Nintendo Switch 2 Edition (bw2), 2026-12-16

The fourth Switch 2 game on this runtime (`GAME_BOTW2`, `games/botw2`, app `Breath of the Wild NS2.app`, data folder
`BotW2`): built from the player's `.nup` (program 04007EF00011E001, version 1.9.0, with its add-on contents). It is a
Switch 2 program over the Switch 1 game's data: the base RomFS and the two DLC packs hold the Switch 1 files, and add-on
content 3, the upgrade pack, holds the Switch 2 ones (its shaders, its layouts), which the game mounts over them
(`romfs_mounts.h`, `aoc_romfs.c`). Its save data owner is the Switch 1 game's, so a Switch 1 save loads as it is. What it
needed beyond Tears of the Kingdom NS2:
- **NVN2 command memory sizes** (`nvn2_driver_sizes.h`). The game asks the driver how much command memory its calls take
  and carves its buffers by the answers; the Switch 1 driver's numbers made it write past one (main+0x140aadc).
- **Translator** (its own copy, `games/botw2/prebuilt`; no other game's changed): the Ampere instruction 0x80d (patch 0020,
  guard-band culling), the 64-bit integer conversions and the carries of its films' upscaling networks (patch 0021), and
  a smaller threadgroup scratch for the one matrix shader that asked for more than Metal's 32,768 bytes
  (`TensorMsl.cs`; every other shader of it is byte-identical). All 21,203 shaders translate, none fails.
- Its device gives the flags 0x10000, so its textures keep the Tegra X1's order, as Tears of the Kingdom NS2's do.
- **Game speed** (`runtime/bw2_patches.h`, with the helpers it shares with Tears of the Kingdom NS2 in
  `ns2_edition_patches.h`). It steps a fixed 1/60 s per presented frame and the presenter is uncapped, so it ran faster
  than real time above 60 frames a second. It now has 1.9.0's real-time frame step, and what follows it: held buttons,
  the first step of a camera blend, the sound's frame, the arrows' fall, the moving platforms' small turns and the
  particle emitters' waits; each has its own switch. Same save, standing still in Kakariko Village, the HUD clock (whole
  5 minutes) read from a picture every 4 s: 815 to 905 minutes in 93.4 s at about 83 frames a second, which only a rate
  of 0.987 to 1.000 game minutes a second explains. As shipped (`TOTK_REALTIME=0`, which also holds the presenter at
  60 Hz: about 47 frames a second on this display) 0.80 to 0.85, as a fixed 1/60 s per frame gives. The physics needs no
  patch of its own: it already takes its substeps from the frame ratio. `tests/test_bw2_patches.py` runs the patched
  code. The arrows, platforms and emitters were tested that way only, not looked at in the game. High-fps Havok
  deactivation / sleep-counter pacing and slow-body scaling (`runtime/botw_phys_tick.h`, `bw2_patches.h`) are now ported
  across single- and multi-threaded world steps and free/constrained bodies, and pre-rendered movies hold the presenter
  at 30 fps (`shared/runtime/movie_host.c`, `bw2_patches.h`, `tests/test_movie_pacing.py`).
- **Resolution** (`runtime/bw2_canvas.h`; the settings panel's part is `ns2_edition_output.h`, shared with Tears of the
  Kingdom NS2). The game draws at 2560x1440 docked and lets its 3840x2160 swapchain show it. The docked branch of its
  display-mode routine (main+0xf3da48) now takes the size from the settings panel, and a change in play asks the game,
  once for each pick, to apply its display mode again (a pre-rendered movie has the canvas to itself: the game sets its
  1920x1080 in every frame and applies its mode when it ends): 720p, 1080p (`EDITION_OWN_IS_2K`,
  `tests/test_bw2_1080p_mode.py`) and 2560x1440 (its own, the default), each also with MetalFX, 4K, 4K with MetalFX to
  5K, and native 5K in an app with the `native-5k` mark. The texture heaps grow for 4K at every start (+576 MiB of address space, committed on demand).
  `tests/test_bw2_patches.py` runs the patched branch at every size. One scripted run in the world (M6 Mac, 16 GB, Hebra):
  every choice but 5K, which this Mac does not include, pressed in the panel and drawn right; GPU time 5.4 ms a frame at
  2560x1440, 9.7 ms at 4K, 9.6 ms at 4K with MetalFX to 5K, 3.0 ms at 720p (different views). Footprint standing at its
  own size 6.0 GB, as before; after 4K and back about 0.4 GB more than the same kind of route without it.
  `TOTK_OUTPUT_RES=0` leaves the code as shipped.
- **Picture ratio** (`runtime/botw_aspect.h`, shared with the Switch 1 game; `bw2_patches.h` has this program's words).
  The main camera takes the picked ratio at its update (main+0xdb6df0), the present stretches the 16:9 canvas over the
  window and the graphics layer squeezes the UI back (`nvn_obj.h`, the Switch 1 game's rule). New here: the pouch's Link
  is a scene of the whole canvas with a camera of his own (made at main+0x9e768c), not a picture the UI shows, so that
  camera follows the ratio too, with its centre and angle (`bw2_patch_pouch`, after main+0x9ea920).
  `tests/test_bw2_patches.py` runs both patched cameras at 16:10, 64:27, 21:9 and 32:9. One scripted run (Hebra): the
  world, pouch and map right at 16:10, 21:9, 32:9 and back at 16:9, also changed with the pouch open. Not looked at:
  cutscenes, shrines, the album and the other menus.

- **Effects, post-processing, FOV and shadows** (`runtime/botw_effects.h`, `runtime/settings_game.h`,
  `gfx/nvn/botw_finish.h`, `gfx/nvn/totk_ssao.h`, `gfx/nvn/totk_fx.h`, `runtime/bw2_patches.h`): `TAA_COMPOSE` and
  scene-boundary shader mapping wire MetalFX upscaling and frame interpolation alongside the finish pass (Off / FXAA /
  SMAA, RCAS sharpening, and an optional `color-filter.cube` 3D LUT colour filter), tunable 8-tap SSAO, and grass /
  sun-shadow effect switches. Live field-of-view scaling (`1x`–`1.5x`, `botw_fov.h`) and 2048 per-cascade sun shadow
  maps (`botw_shadow_res.h`, shipped 480/1080/1080/1440, applied from the next launch via `shadows.txt` or
  `TOTK_SHADOW_RES=2048`) are exposed on the Effects page (`tests/test_botw_effects.py`, `tests/test_botw_finish.py`).
- **Mods and Characters** (`runtime/aoc_romfs.c`, `runtime/bw2_overlay_guard.h`,
  `games/totk/scripts/bw2_runtime_sites.txt`, `runtime/bw2_pchtxt_sites.h`, `shared/runtime/pchtxt.h`):
  `TOTK_ROMFS_MODS` overlays onto `aocup:` as well as base RomFS (`tests/test_bw2_aocup_overlay.py`), MNG Launcher
  exposes the Mods page (alongside Controls, Storage and Saves), and the in-game settings panel enables the
  Characters/Models tab (GameBanana 6386). `bw2_runtime_sites.txt` records the runtime's own patched words (including
  FOV, shadows, Havok and mouse camera) so `build_app.py --mod` rejects conflicting code mods, and runtime `.pchtxt`
  patches are supported (`tests/test_bw2_mod_sites.py`, `tests/test_runtime_pchtxt.py`).
- **Controls, haptics and cheats** (`runtime/botw_mouse_camera.h`, `shared/runtime/gamepad_mouse.h`,
  `shared/runtime/gyro_tilt.h`, `shared/runtime/bow_state.h`, `runtime/cheats_mng.h`): direct Mac mouse camera control
  (auto-enabled while no controller is connected; `tests/test_bw2_mouse_camera.py`), controller tilt mode for
  motion-control puzzles (`tests/test_gyro_tilt.py`), DualSense R2 bow trigger resistance and BotW key labels
  (`tests/test_bow_state.py`), and the in-game Cheats page for build `417ADA05F4C747CD` with 4 built-in cheats
  (Equipment Never Wears Out, Invincible including ice water, Infinite Stamina, and Infinite Arrows;
  `tests/test_cheats.py`).
- **Runtime, replay and save thumbnails**: Metal 4 pipeline archive (`PSO4_BUILT`) with post-warmup archive close on
  macOS and precompiled patched shader variants stamped during `build_app.py` packaging (`nvn_pso4.h`,
  `totk_pipeline_archive.h`, `tests/test_bw2_pso4.py`, `tests/test_variant_libs.py`); write-back late-slots and sync-lag
  with sbuf snapshot (`tests/test_bw2_writeback.py`), with guest queue ordering on and the async queue-order thread
  (`OOT_QO_ASYNC`) kept off by default (opt-in via `OOT_QO_ASYNC=1`); sharded live copy index eliminating the
  multi-threaded recording-handle boot race (`tests/test_nvn_recording_race.py`); pinned caption textures kept alive
  across submissions to fix black thumbnails on the second and subsequent manual saves
  (`tests/test_bw2_save_thumbnail.py`); plus transition hold, dirty-range splitting (`nvn_dirty.c`), memory saver,
  `pt-BR` locale, and prebuilt rewritten-word table `games/botw2/assets/rewritten-words/bw2.bin`.

Two runs of the packaged app (M6 Mac, 100 Hz display): the opening from a new game to Link in the Shrine of Resurrection
(150 s), and a Switch 1 save of 1.6.0 (Hebra, 170 s): the save loads into the world, walking, climbing, the pouch and the
map drawn right, both closed cleanly; footprint 5.2 GB. The build's structural check of the rewritten code passes for its
three modules; the equivalence check (`verify_rewrites.py`, needs unicorn) was not run. Not played through. No VR or
iPhone / iPad build yet.
- **Pipelines: carried from the Switch 1 1.9.0 list**, as Tears of the Kingdom's (`ns2_carry_list.py --game botw`), and the
  rows the first runs met merged in. Its material shader file holds more programs than the Switch 1 one (28,800 and 28,296
  program stages) in another order, so a program there is found by its options, not its index. The option keys are in the
  order of the shading model's programs, and each of those points at its program in the BNSH file (+0x60, 0x30 bytes each,
  +0x10), which is another order again: the first list (release 1.2.7) read the two as one, so most of its rows named
  shaders no mesh draws so, and a walk through Kakariko Village built over 100 pipelines in play, 50 to 150 ms at a time
  (2026-12-17). Read right, 12 texture slots and 18 missing translations leave rows out instead of 75,869 vertex inputs; of
  1,563 render pipelines met in play 1,445 are carried exactly (753 before), of the 179 that walk built 168 (none before);
  and of the 12,361 rows whose material the game's models use, 10,943 have the vertex layout of a mesh of that material. The
  tool now stops when a program's skinning option and its bone inputs disagree (`check_skinning`). Same save, an empty
  shader cache, 3 minutes in the village with the pouch and the map: 1 pipeline built in play.

## HDR output (experimental)

The Mac effects setting has three Switch 2 choices. **Off** presents an SDR image; the stable FP16 EDR layer gets a
linearized SDR copy. **BT.2446** reports SDR through VI and inverse-tone-maps an 8-bit game window into EDR. **Game's HDR**
reports HDR through VI and decodes a 10-bit PQ window into the EDR layer when the game supplies one; an 8-bit window takes
the BT.2446 route. The present queue captures both the VI answer and the EDR mode with each frame, so a later setting
change cannot change how an already queued frame is decoded. **HDR highlight boost** expands only PQ luminance above
SDR white (1× preserves the game's PQ brightness; higher values brighten its highlights while leaving SDR-range values
unchanged). **HDR game brightness** still scales the whole decoded PQ picture. This path is experimental and still needs
a visual run on an EDR display; it does not claim scene-authored HDR for an 8-bit game window.

## HDR and late image stores

Bananza's final compute upscale can write a scene texture already promoted to an
FP16 HDR companion. Companions allow shader writes as well as rendering and
sampling. Image slots bind the writable companion itself, not its RGB-only
sampling view (whose alpha is forced to one). After dispatch, convert written
companions back to the guest-format originals so texture copies and readbacks see
the result. Otherwise the image write is rejected and discarded into a dummy
texture: the UI remains visible over the purple clear colour even though
intermediate scene targets contain valid geometry.

The new-game intro also uses non-HDR render targets allocated without image
usage. Before opening the compute encoder, promote those targets to shader-write
storage using the existing content-preserving format-view upgrade path, including
shared-storage aliases. Metal's swizzled views remain read-only even when their
parent is writable, so image slots use a separately cached, unswizzled view of
the same format, mip range, layers and type. Sampling keeps its original swizzle;
both views retire together when the registration or backing storage changes.

The upscaler also reads NVN2 push constants from bank 24. Reflection from the
bundled translator calls this `drvcb`, but it must resolve to the existing pushed
constant block, not the synthesized c0 driver table. Correct this at reflection
load time so existing shader caches work without regeneration. Write permission
alone does not fix a new game: the upscaler still needs the pushed image
rectangles and scaling parameters.

`probe-gpu-dispatch-chain` checks RGB writes through the production dispatch,
the sampling view's alpha-one swizzle, guest-format readback, HDR without a
companion, SDR, and swizzled SDR with predeclared or late image usage.
The output colour comes from bank-24 push constants, checked through both
`drvcb` and explicit `cbuf` metadata.
Removing companion write permission reproduces the missing
writable-usage warning and incorrect RGB. Mac v458752 was also checked in the mining tunnel from a save
copy with Metal API validation enabled: the presented scene replaces the purple
output. A separate save copy was used to start a new game without validation:
the island opening and the initial punch tutorial (rock, lighting and fracture
animation), continuing into the playable tunnel with DK and HUD, replace the
purple output. Strict validation during that new-game
flow stops on a separate zero-width dispatch; it is not a clean full-game
validation run. This does not constitute a full-game or iOS playthrough.

## Offline shader depth mode

Offline preparation does not execute the game's `nvnDeviceSetDepthMode` call. Its depth mode must therefore be an
explicit build input: Bananza and the Nintendo Switch 2 Editions of Tears of the Kingdom and Breath of the Wild use `minus-w`, Pokopia uses `zero`, as observed in their device setup. `build_app.py`
passes this to `prepare_ns2_seed.py --depth-mode`; direct `seed-shaders` invocations must set `TOTK_SEED_DEPTH_MODE`.
For `minus-w`, vertex translation converts clip z to `(z+w)/2` for Metal. Applying the wrong convention can clip the
entire fullscreen copy and leave the swapchain's previous contents on screen even with no missing shaders.

The seed manifest records `nvn_depth_mode` and `translation_context_sha256` (runtime binary, translator and requested
mode). Both offline translations and the app's writable shader cache use that context; changing it cannot reuse stale
vertex translations under unchanged shader keys. Offline pipeline generation reads the mode from the same manifest.

Verification uses one real fullscreen vertex shader translated in both modes: only `minus-w` must contain the clip-z
conversion. On the device, capture the presented swapchain texture, the final draw's actual uniform/vertex data and
consecutive frames, then check the visible cropped output as well as the window screenshot. A draw submission count
alone does not prove that the rasterizer produced pixels. Use a save copy and verify the restored original's hashes.

**Bananza custom rendering size (2026-11-04, Mac verified; iOS default 960x540 requested).**
`TOTK_OUTPUT_RES=1280x720` (or e.g. `960x540`) selects the initial native render size. The v458752 framebuffer maximum
getters at `main+0x5bf770/+0x5bf780` read an independent writable parameter page. Their original instructions are
verified on the Mac and exported into the signed iOS code; the phone only verifies the code and fills the data.
The verified `main+0x5399ec` copy publishes gsys's creation parameters. It skips the argument's 8-byte vtable:
its 0x108-byte payload has flags, 24 extents at +4, six output scales at +0xc4 and a 20-byte tail. Only the extents
and scales change. `ns2_resolution.h` defines and checks that layout; regression checks preserve the flags and tail
and reject malformed, overflowing and mismatched inputs. No NVN texture-size matching or mip remapping is involved.
Mac tests from save copies ran 1280x720 and 960x540 for about 70 s each, reached the mining tunnel and captured
canvas PNGs, crops and main render targets at exactly the requested size. The default-size gsys constant alone
is overwritten later and is insufficient. The iOS start screen offers 540p, 720p, 1080p and custom width x height;
Settings has the same engine parameter, default 960x540 (user request). Original texture dimensions and full mip chains stay intact.

The earlier iOS read-load Jetsam was VM page shortage near 4 GiB. A shared scratch-file heap mapping now defaults
on for Bananza on iOS only (`TOTK_FILE_HEAP=0` for comparison); macOS and other games retain their earlier backing.
The anonymous address/heap budget stays unchanged. The file is unlinked while mapped, so exit releases its disk space.
On the iPhone 14, 512 MiB CPU write-back/page-in and Metal physical/virtual alias checks passed, followed by a 263 s
original-resolution save-copy run that reached the tunnel without termination (peak footprint 1175 MiB; original
save restored and all hashes matched). Loading and pipeline creation were slow; this is not a claim of sustained
playable frame rate. The initial combined 720p/default-memory build was not installed because the phone disconnected.
The requested 960x540 build was subsequently signature-verified and installed over USB; all seven original profile
files matched their pre-install SHA-256 hashes. The first launch for verification was denied by iOS lock state,
so this build has not yet been verified in the real iPhone game. The test profile was removed and the original
profile restored with matching hashes. Evidence: external `codex/bananza-ios-20261104/{crash-after-save,resolution}/`.


**Bananza Mac display settings and 4K verification (2026-11-04).** Mac now defaults to native 1920x1080
when TOTK_OUTPUT_RES is absent. The Mac settings panel offers 540p, 720p, 1080p, 1440p, 4K and custom dimensions;
it stores graphics-output-size.txt beside controls.txt. The initial implementation applied changes on the next launch;
the live native rebuild described below supersedes that behavior. An explicit environment value sets the initial size.

4K needs the complete native memory chain. The graphics creation argument copied at main+0x53a068 has its
200 MiB primary dynamic render-pool budget at copied payload +0x20; the adjacent +0x28 is a 32 MiB fallback
block size, and the fallback heap is null in the real failure. The first attempted fallback-size change did
not affect the primary pool and was removed. The primary pool is now scaled by requested pixels above 1080p,
rounded to 64 KiB (4K: 800 MiB). Its parent GSys heap, from
System/HeapSize/Product.Nin_Ounce_NVN2.HeapDef.byml.zs, starts at 518144 KiB. Grow it by exactly the same delta
(4K: +614400 KiB), and add that delta to the reported application budget so other heap budgets stay intact.
Growing the primary pool alone cannot fit it into the original parent heap. The shared output-overlay builder
supports --version dkb, validates the original values and changes only GSys's Size field. The normal NS2 build
prepares 2560x1440 and 3840x2160; a custom size above 1080p needs its matching generated overlay.

Final real Mac tests used save copies and no TOTK_OUTPUT_RES override: default 1080p ran about 70 s, and a saved
4K setting ran about 121 s. Both reached the mining tunnel, captured native canvas PNGs at the requested size,
and exited normally. The 4K run's later footprint was about 5171 MiB. The setting was also selected in the actual
Mac menu and its saved file checked. Original texture dimensions, mip chains and effects were retained. These
are short load/image checks, not long gameplay or frame-rate acceptance. Evidence: external
codex/bananza-ios-20261104/resolution/mac-display-verification.json and mac-final-display-* directories.
The desktop command and installed 960x540 iPhone build have not been replaced by these Mac tests.


**Desktop entry installed (2026-11-04).** The existing `大金刚 Bananza.command` now starts the verified native
binary in the external `codex/bananza-ios-20261104/work/totk` tree. The player's original `play/profile` and
`run1/cache` paths are retained. Settings persist in `Application Support/MacNativeGames/Bananza` (a link to the
external artifact volume), including `graphics-output-size.txt`; keyboard 1 opens the panel. Default output stays
1080p until changed. The previous desktop entry is backed up beside `resolution/desktop-entry-record.json`,
which binds the entry to the exact executable tested and records the unchanged save hashes. Creating the entry
did not start the player's game. A per-launch command file lets the existing idle watchdog request a normal close.
The latest shared sources also compile for generic iOS. The installed phone remains the previous 960x540 build;
its exact-size real-game verification is still blocked by the phone's lock state. Full Mac-settings parity on iOS
has been requested and remains unimplemented.

Pre-commit validation also ran 1452 repository tests (7 skipped). The first run found one stale assertion counting
two device-translator build routes, updated for NS2's third route, and three synthetic update-helper scripts whose
shebang could not name a venv interpreter path containing spaces. The failing cases plus the complete device-translator
group passed a targeted 9-test recheck with a space-free path for those stdlib-only child fixtures. The complete suite
was not repeated after this targeted remediation. No game data, saves or raw captures are included in the commit.

**Live NS2 resolution and camera aspect (2026-11-04, Mac checkpoint).** Bananza and Pokopia settings now queue
native display changes during the current game. The resolution row, custom dimensions and 16:9 / 16:10 / 21:9 /
32:9 choices share that path and save the resulting dimensions. Windowed content follows the chosen size, scaled
proportionally to the available screen; fullscreen window bounds stay unchanged. Rounded-pixel capacity checks keep
32:9 at exactly 3840x1080 instead of losing a row to float rounding. Mac defaults remain 1920x1080.

Bananza's native display object belongs to SystemTask+0xd8. Its display calculation at main+0x30f85c consumes one
packed request, updates its native mode extents and invalidates the cached mode. The original renderer then rebuilds
its targets. With the prepared 4K overlay, framebuffer capacity, the dynamic render pool, GSys parent and application
budget reserve 3840x2160 while rendering at the selected extent. Pokopia snapshots requests before main+0x22d598,
uses the native size getters, then invalidates the cached mode after the committed canvas changes at +0x22d648.
Its bounded Resize(width,height,maxWidth,maxHeight) reserves both color and depth capacity. Reserving color alone
failed when an FSR view retained old 1080p color while depth had shrunk to 720p: native RT-stack Push rejected the
mismatched extents. Its +0x2964 is stack depth, not a frame index; the fix preserves the native target lifecycle.

Scene-camera aspect is updated before native projection/frustum construction: Bananza's registered projection
transfer (+0x31f3bc), and Pokopia's active gameplay-camera/render-view transfer (+0x8cd884). These change camera-owned
source parameters and invoke native cache updates; they do not stretch the final image or rewrite GPU matrices.
Pokopia also updates the selected standard UI camera's logical canvas before its per-frame snapshot (+0x1f9bcc8).
The native setter rebuilds the camera and adapter together. Custom UI cameras bypass this standard-camera path.

Real Mac save-copy runs continuously switched 16:9, 21:9, 32:9 and 16:10 and returned to 16:9. Both scene projections
matched the requested ratios and exposed additional horizontal world view. Pokopia's clean UI run lasted 161 s,
exited 0 and kept B/X icons at 30x30 pixels in 21:9; their horizontal position moved into a centered safe area.
Both original profiles matched their pre-run hashes. Earlier live-resolution runs also covered 540p through 4K;
Pokopia fullscreen bounds remained 3440x1440 across render-size changes. These are short correctness checks, not
long-session or performance acceptance. Evidence is outside the repository in codex/bananza-live-resolution:
dkb-camera-7, pkp-camera-6, pkp-live-5 and pkp-ui-final.

**Still open:** Bananza HUD aspect. Its scene is wide, but the last controlled UI comparison measured a heart at
43x31 pixels in 16:9 versus 56x31 in 21:9. Updating an outer DrawInfo did not resolve the authored root projection.
The experimental HUD changes are excluded from this checkpoint and retained externally under pending-hud.
The most recent root-pane run had additional settings changes and is not accepted as a controlled comparison.
This checkpoint does not claim complete Bananza ultrawide UI support. It also does not add the full Mac settings
panel to iOS or claim new phone gameplay verification; the installed phone remains the earlier 960x540 build.

Checkpoint validation: both Mac runtimes built; the Bananza app built for generic iOS, and Pokopia's NS2 patch
translation unit compiled for arm64 iOS. No new phone installation or device gameplay test was performed. The six
resolution/aspect/memory regressions and 19 settings/iOS-packaging checks passed. Full discovery ran 1454 tests
in 291 s with seven skips and three errors in synthetic hactool fixtures: their shebang used the venv interpreter's
space-containing path, so the OS could not launch them. With a separate space-free venv entry using the same installed
dependencies, all 15 update tests passed in 2.7 s; no product or test-source workaround was applied. Full discovery
was not repeated after that environment-only recheck. Logs and source/executable hashes are in the external
commit-validation.json, commit-tests.log, commit-updates-recheck.log and commit-*-build.log files.

**GameShare button (2026-12-22).** Bananza ended when a player chose GameShare (reports 888, 890). The host answered
`nn::streamplay::OpenSessionWithMatchmakeSupport` with an open session and wrote 0x40 zero bytes to its `SessionInfo`, which
is 4 bytes: over the saved registers and the return address of the caller. That page of the console is now closed by the
player like the others (`shared/runtime/console_pages.c`: the library's own result 0x3d1f, nothing written), which Bananza and
Pokopia take as "not shared"; `GetConnectionState` fills both words of its struct. Checked with Bananza's own code for the
button in `probe-memory`: the old runtime stopped at the reports' main+0x186f6b4, the new one goes on. Not yet pressed in a
running game.

## Splatoon Raiders (0400380020056000, update v65536, SDK 21.4.4)

The third game on this host, built from a `.nup` or a dump folder with `GAME_SPLR` / `GAME_NS2`
([`games/splr`](../games/splr/README.md)). Its SDK 21.4.4 and NVN2 231.39 needed, beyond the SDK 20 games:

- NVN2 231.39 from `nvnDeviceGetInteger` (the game refuses the Bananza value 231.30), and
  `nvnProgramSetShadersExt`'s extension field, which this game fills; the host ignores it instead of aborting.
- SDK 21 `pl`: `GetBuiltInFontData` / `GetBuiltInFontDataSet` / `GetSharedFont` / `RequestLoadNxFont` are answered from the
  shared-font region rather than the unserved `pl:u`; the BFTTF header stays for the game's
  `ScalableFontEngineHelper::Decode`.
- SDK 21 audio (`AcquireAudioOutputDeviceNotification`), account (`IsNetworkServiceAccountAvailable`), time
  (`IsAccuracySufficient`) and fs (`EnableGlobalFileDataCache`); each would fault or abort in the SDK when the service is
  absent.
- SDK 21 HID (`GetTouchScreenStates<16>`, `GetGyroscopeZeroDriftMode`).
- Metal descriptor mip clamps: the game declares 9 mip levels on 256x256 targets whose block-render auxiliary is 64x64;
  Metal allows 7 there and aborts, so `tex_desc`, `blk_aux` and the storage-shared upgrade paths keep
  `1 + log2(largest dimension)`.

State 2026-12-05: the `.nup` imports, rewrites and packages; the app renders the difficulty screen, starts a new game and
renders the opening scenes on an M3. An earlier translated-shader cache made the 3D picture almost solid magenta; with
the cache cleared the runtime translates again and 2D UI, subtitles and the sky/clouds are right, but opaque 3D geometry
(the pod, the ship and the water) is still magenta. The translator also picked up the texture-metadata merge fixes from the
`Splatoon` branch (a Lod-derived shape no longer overrides a sample's type, and merged metadata is published for later
bindings), and the newly published `prebuilt/macos-arm64/totk_xlate` is what the app carries. The first level, combat and a play-through are not validated. The app ships
without a translated shader seed: the seed disagreed with the runtime (every draw skipped, the window stayed magenta),
so the shaders translate on demand; `TOTK_GPU_WIDEN=1`, the launcher's default, hung the GPU watchdog at the first
cutscene and is off for this game.
