# The shader translator, ready-made

`totk_xlate` is the program the game starts to translate its shaders (`totk_xlate --service`): the Ryujinx shader
translator (`vendor/ryujinx`, MIT) with this project's patches (`games/totk/tools/totk_xlate/patches`) and the service
(`games/totk/tools/totk_xlate/Service.cs`: Maxwell code -> SPIR-V -> SPIRV-Cross -> Metal Shading Language and its
reflection file), compiled ahead of time with .NET NativeAOT for arm64 macOS. It is here so that building the app needs
no .NET and the app needs no .NET runtime and no Python.

- Built with `games/totk/tools/totk_xlate/publish_native.sh` from the sources in this repository (.NET SDK 10.0.301; the early-fragment-tests build was rebuilt here from the merged sources after PR #222 rather than taking the contributor's binary, and the 1.4.3 seed it prepares differs from the previous one only by `[[ early_fragment_tests ]]` in 1,722 fragment shaders).
- `totk_xlate.sha256` is its SHA-256; `build_app.py` refuses to package a different file.
- NativeAOT builds are not byte-for-byte reproducible across folders (paths end up in the binary), so a rebuild gets a
  different hash; what matters is that it translates the same. Check a rebuild by replaying a shader cache through it
  and comparing every MSL, SPIR-V and reflection file with the previous build (the development tree has
  `scripts/diag/retranslate_cache.py --service <program> --compare <cache>` for that). The build before patch 0005 gave
  the same output as the .NET translator with the Python service for all 7,570 shader variants of the development cache.
  Patch 0005 changes only vertex shaders: over the 18,064 startup variants of a 1.4.3 build, 6,679 vertex functions
  gained the initialisation of their outputs and nothing else changed (see docs/how-it-works.md).
  The depth sampling rewrite after PR #104 (Service.cs MatchSwitchDepthSampling) changes 2,650 of the 20,368 seed MSL
  files of a 1.4.3 build, each exactly by the two rewrites; reflection and every other file are unchanged.
  The early fragment tests flag (request field early_fragment_tests, NVN control +0x718) changes 1,722 of the 33,264
  seed MSL files of a 1.4.3 build, each only by `[[ early_fragment_tests ]]` before the fragment entry, all of them
  fragment shaders with the flag; the reflection files differ only by the chain name. Without the field, 1,380 replayed
  variants of a player cache translate to the same MSL and reflection as the previous build.
  Geometry shaders as Metal compute kernels (2026-11-03; patch 0007, `Geometry.cs`, `GeometryService.cs`, from
  seedds/nxnative): new request fields only (`"stage": "gs"` with `geometry_topology`, and `geometry_capture` on a vertex
  request). Without them, 1,169 requests (150 recorded Tears of the Kingdom requests, 1,019 Donkey Kong Bananza variants
  of a run cache) give byte-identical MSL, SPIR-V and reflection files and replies to the previous build, with DebugMode
  on and off.

SPIRV-Cross is compiled into the program (2026-10-23, `games/totk/tools/totk_xlate/spirv_cross_inproc.cpp`): its own
`main.cpp` at the pinned commit (build_app.py `SPIRV_CROSS`) with the same arguments the service passed to the program,
so no process is started per shader (`TOTK_XLATE_SPIRV_CROSS=process` still runs the `--spirv-cross` program). Checked
by preparing the whole 1.4.3 seed with both builds from the same inputs: all 95,227 files (MSL, reflection, variant
indexes) byte-identical; the translation took as long (268 s / 270 s: the preparing script's 8 workers wait on each
reply) for about half the CPU (508 s instead of 961 s, system time 90 s instead of 294 s).

Patches `0008`-`0016` come from Ocarina of Time's translator (`0031`, `0018`, `0011`, the generic half of `0012`, `0013`-`0016`, `0020`): predicated Ampere deferred writes land only when executed, predicated block-tail instructions keep pending commits, and fixes to uniform bit reverse, the UP2UR predicate mask, F2IP, compare-and-swap, surface reduction and dead-code removal around multi-result producers. Float atomics (`0028`/`0029`) are not included: no RED.F32 occurs in the 749 Bananza and Pokopia shaders checked. Replay against the previous build (2026-11-09): 3,472 TotK shaders byte-identical; 191 of 597 Bananza and 54 of 107 Pokopia shaders changed. Not run in a game. Switch 2 seeds pick up a new cache folder through the translator's hash in `translation_context`; the chain name is unchanged so TotK and BotW caches stay valid.

## Each game's translator (2026-12-11)

`publish_native.sh [dotnet] [prebuilt folder]` builds a translator with the patches its folder's `totk_xlate.patches`
names, in that order, from the one source in `games/totk/tools/totk_xlate`. This folder's translator (Tears of the
Kingdom, Breath of the Wild, Pokémon Pokopia, and `games/aocx`, `games/w3`, which link to it) is built with `0001`-`0016`
and was not changed. A Switch 2 game whose shaders need a fix the others do not has its own (`build_app.py` `NS2`
`own_translator`, `game_translator`): `games/totk2/prebuilt/macos-arm64` and `games/dkb/prebuilt/macos-arm64`, built with
`0001`-`0018`, so that the fix makes no other game's players translate every shader again (user: "翻译器 能不能 每个游戏独立，
这样 ns1的游戏 不用重新更新全部着色器重翻"). The update makes a Switch 2 seed again when it records another translator than its
game's (`update_runtime.check_seed_chain`). `tests/test_translator_recipes.py` keeps the recipes, the programs and the
fixtures of `0017` / `0018` in step; `tools/translator_changes.json` answers every change.

- `0017`: a pixel shader's depth register is R(4 x colour targets with any component + 1), where the colours are read;
  the component count read another register after a partly written target (Ocarina of Time's `0033`).
- `0018`: Ampere 64-bit float arithmetic (F2F with a double side, DADD, DMUL, DFMA), lowered to single precision for
  Metal by the service's softfloat64 retry, as the Maxwell double instructions.
- Checked by making Tears of the Kingdom NS2 Edition's seed again in its work folder with only the translator changed and
  comparing the two translation caches file by file: of 28,244 variants, the MSL and SPIR-V of 42 (28 shaders, all of
  them the depth register's) changed, 81 shaders that failed on F2F.F64 translate now, and every other file is
  byte-identical; 26,557 of 26,559 shaders translate (26,476 before). Donkey Kong Bananza's seed made twice from the
  same runtime and list, with this folder's translator and with its own: of 24,132 variants, the MSL and SPIR-V of 46
  (46 shaders, all of them the depth register's) changed and every other file is byte-identical.

## Licences of what is compiled in

`totk_xlate` contains, besides this repository's own MIT code and Ryujinx's shader recompiler (MIT; see `THIRD_PARTY_NOTICES.md` at the repository root):

- SPIRV-Cross (Apache-2.0): `SPIRV-Cross.LICENSE` in this folder.
- The .NET runtime of the NativeAOT build (MIT): `dotnet-runtime.LICENSE` in this folder.
