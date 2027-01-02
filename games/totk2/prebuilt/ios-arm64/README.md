# This game's iPhone / iPad shader translator

`libtotk_xlate.a` is this game's on-device shader translator (`build_app.py` `NS2` `own_device_translator`,
`game_device_translator`): the same NativeAOT static library design as `games/totk/prebuilt/ios-arm64` (see its README:
what it is, how `libtotk_xlate_bootstrap.o` and SPIRV-Cross are linked, and the licences of what is compiled in), built
with the patches `libtotk_xlate.patches` names (`0001..0019, 0024, 0025`, matching `../macos-arm64/totk_xlate.patches`).
It is the game's own so that Switch 2 fixes (`0017`, `0018`, `0019`, `0024`, `0025`, `Service.cs` `word_offsets`,
`TensorMsl.cs` HMMA / `InRegisters`) do not alter `games/totk/prebuilt/ios-arm64` or force Switch 1 iOS players to
retranslate their caches.

- Rebuild: `games/totk/tools/totk_xlate/publish_ios_lib.sh <dotnet> games/totk2/prebuilt/ios-arm64` (writes
  `libtotk_xlate.a`, `libtotk_xlate_bootstrap.o`, and their `.sha256` files; `build_app.py` refuses to package different
  files). Built with .NET SDK 10.0.405 and NativeAOT runtime pack `ios-arm64` 10.0.16.
- Every change of its code is answered in `tools/translator_changes.json` (why, whether necessary, evidence).
- Patches beyond `games/totk/prebuilt/ios-arm64`: `0017` (a pixel shader's depth register after a partly written colour
  target: `R(4 x targets + 1)`), `0018` (Ampere 64-bit float arithmetic: `F2F` with a double side, `DADD`, `DMUL`,
  `DFMA`, lowered to single precision for Metal, required by 81 fire/torch/lantern shaders including prologue vertex
  shaders `f6476f1c`, `cadfabe7`, `5403aa4f`), `0019` (the raw write log is written only when the host asks), `0024`
  (barriers around the matrix loads of shared memory: the cutscene upscaler on M1 / M2, #2573), and `0025` (the parts
  of its matrices stay in registers with `TensorMsl.cs` `InRegisters`: that upscaler in a third of the GPU time, #2573 /
  #2622), plus current `Service.cs` (`word_offsets` for compute `c0+0x4` dispatch counts) and `TensorMsl.cs`
  (`simdgroup_matrix` HMMA).
