# This game's iPhone / iPad shader translator

`libtotk_xlate.a` is this game's on-device shader translator (`build_app.py` `NS2` `own_device_translator`,
`game_device_translator`): the same NativeAOT static library design as `games/totk/prebuilt/ios-arm64` and
`games/totk2/prebuilt/ios-arm64` (see their READMEs: what it is, how `libtotk_xlate_bootstrap.o` and SPIRV-Cross are
linked, and the licences of what is compiled in), built with the patches `libtotk_xlate.patches` names (`0001..0021,
0024, 0025`, matching `../macos-arm64/totk_xlate.patches`). It is the game's own so that Breath of the Wild NS2 fixes
(`0020`, `0021`, plus `0017`..`0019`, `0024`, `0025`, `Service.cs` `word_offsets`, and `TensorMsl.cs` HMMA /
`InRegisters` / small-scratch lowering) do not alter `games/totk/prebuilt/ios-arm64` or force Switch 1 iOS players to
retranslate their caches.

- Rebuild: `games/totk/tools/totk_xlate/publish_ios_lib.sh <dotnet> games/botw2/prebuilt/ios-arm64` (writes
  `libtotk_xlate.a`, `libtotk_xlate_bootstrap.o`, and their `.sha256` files; `build_app.py` refuses to package different
  files). Built with .NET SDK 10.0.405 and NativeAOT runtime pack `ios-arm64` 10.0.16.
- Every change of its code is answered in `tools/translator_changes.json` (why, whether necessary, evidence).
- Patches beyond `games/totk2/prebuilt/ios-arm64`: `0020` (Ampere guard-band cull instruction `0x80d`, present in 2,447
  of 8,939 vertex shaders) and `0021` (64-bit integer conversions and carry / deferred-write capacity for the 5 movie
  upscaler compute shaders), alongside `0024` (shared-memory matrix load barriers, #2573) and `0025` (register-resident
  HMMA matrix parts with `TensorMsl.cs` `InRegisters`, #2573 / #2622).
