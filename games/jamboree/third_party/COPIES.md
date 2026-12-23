# Sources and licenses

This port targets [MacNativeGames cdac1991](https://github.com/ly05010419/MacNativeGames/tree/cdac199186760a0a9f05526abbe1685fdb710b36).
All repository paths below refer to that revision. It follows the shared implementation
used by `games/hwdex`. `GAME_AOCX` selects the common implementation and
`GAME_JAMBOREE` selects this title's additions. The latter is defined by this
game's Makefile and for its standalone app launcher.

## Files used in place

- The relative symlinks at `runtime/`, `app/` and `third_party/` point to the same
  paths under `shared/`, with the five exceptions below. These select the existing
  host, graphics, input, settings, media, rewriter and launcher code. Building
  does not download code or run another game's build scripts.
- `nvn_dirty.c` and `nvn_dirty.h` point to `games/totk/third_party/d2r_gfx/gfx/nvn/`.
  `totk_shader_rt.h` points to the counterpart under `games/aocx/`.
- `prebuilt/macos-arm64/totk_xlate` and its `.sha256` point to the translator and
  digest under `games/totk/prebuilt/macos-arm64/`. The build checks the file against
  that digest, and its code (`tools/translator_code.py`, the same whatever signed it)
  against `translator_code_sha256` in `assets/expected-2.3.0.json`.
  There is no second translator binary or source tree.
- The build imports the project's `tools/port_app` for work paths, app staging,
  game and shader data bundles, signatures and launcher checks.

## Adapted code and data formats

| Local path | Origin and changes |
| --- | --- |
| `Makefile`, `runtime/game_info.plist` | Based on `games/hwdex` and `games/aocx`. Mac-only, prepared dependencies, local SPIRV-Cross, Jamboree flags, generated headers and bundle ID. |
| `scripts/prepare_runtime.py` | Startup layout, ELF dynamic tables, constructor flag and font rows from the corresponding hwdex / aocx scripts. Uses the local three-module layout, pinned index and additional NRO digests. |
| `scripts/rewrite_nros.py` | The uncompressed NSO header approach in `games/ssbu/scripts/rewrite_nros.py`, with the local NRR membership check in `inputs.py` and the shared native rewriter. |
| `runtime/jamboree_relro.inc` | Per-page permission bookkeeping adapted from `games/totk/runtime/ro_host.c` for registered NROs. The linked host still owns loading, binding and unloading. |
| `runtime/jamboree_pad.h` | Additional controller queries. The IR camera reports unconnected, following the status names in [libnx irs.h](https://github.com/switchbrew/libnx/blob/master/nx/include/switch/services/irs.h). |
| `scripts/shader_inventory.py` | The SCNE / ASST reader checks the inline record table and zstd lengths in the player's verified image. BNSH offsets follow `games/totk/scripts/prepare_shader_seed.py`. Shader key ranges follow the shared NVN host. |
| `scripts/prepare_shaders.py`, `assets/shader_list.tsv` | V, R and C rows follow `games/totk/scripts/shader_list.py` and `nvn_pso_skey.h`. The maintainer used the project's list tooling offline to merge local observations, resolve aliases and drop shader-only warm rows. Every pipeline must name listed variants and its pointer fields must be zero. The build uses only the local list and original inputs. |
| `scripts/vertex_compaction.py`, `tests/compaction.m` | Local analysis of three vertex allocation passes. The build uses the external SPIRV-Cross interface of the shared translator. Opcode numbers follow the pinned SPIRV-Cross `spirv.hpp`. The project's `VertexCounterLowering.cs` is a reference for one-lane ballots. These passes also use shuffle and the atomic result to select a unique output slot. The optional probe supplies synthetic records. |
| `third_party/d2r_gfx/gfx/nvn/names.txt` | NVN API names from the corresponding hwdex file. |
| `third_party/d2r_gfx/gfx/nvn/jamboree_*` | Local Metal vertex-only conversion, buffer slot layout, binding checks and downsample kernel. Tests use synthetic inputs. |
| `shared/runtime/audio_effects.c` | NoDelay and Hall have matching late delay and decay tables in the MIT [ReverbState](https://github.com/alula/Ryujinx/blob/4930dced25c0d9ec33096b0f2601d262daa477bf/src/Ryujinx.Audio/Renderer/Dsp/State/ReverbState.cs) and [mode enum](https://github.com/alula/Ryujinx/blob/4930dced25c0d9ec33096b0f2601d262daa477bf/src/Ryujinx.Audio/Renderer/Common/ReverbLateMode.cs). Normalize mode 4 on the host's parameter copy before table lookup. |

The game-specific checks and graphics fixes were developed from local observations.
No addresses or patches were taken from other mods. The version file contains
digests and counts. No executable images, resource paths, shader code, translated
libraries or pipeline archives from the game are distributed.

## Dependencies and notices

- The MIT runtime and graphics notices, deko3d notice, Ryujinx.Audio MIT notice,
  AMD FidelityFX MIT notice and SMAA license are retained under `third_party/` from
  `games/hwdex/third_party/`, including `licenses/nxnative.txt` for shared code
  ancestry. SMAA's license uses LF. The bcdec notice is linked with its source.
  See the repository's [third-party notices](../../../THIRD_PARTY_NOTICES.md).
- [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross/tree/aa217aeb6c9f0ace7a0ab233b28807edf45eb165)
  uses the aocx / hwdex pin and its upstream license. The player provides the
  local Git objects. The prepared Opus, libvpx and open font inputs use
  `tools/deps`. The font license travels with the private app.
- Python 3.14 supplies zstd. Python wheels are pinned in `requirements.txt`.
  The builder reads extracted local inputs directly. It needs no keys, NuGet restore or emulator runtime.
