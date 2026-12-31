# Ocarina of Time's iPhone / iPad shader translator

`libtotk_xlate.a` is Ocarina of Time's on-device shader translator (`games/oot/build.py` calls
`build_app.build_device_translator` on the `ios` build path): the same NativeAOT static library design as
`games/totk/prebuilt/ios-arm64` (see its README for how `libtotk_xlate_bootstrap.o` and SPIRV-Cross are linked, and
`../macos-arm64/README.md` for licences of the compiled-in components), built from Ocarina of Time's own
`games/oot/third_party/ryujinx` and `games/oot/tools/totk_xlate` with the 33 patches (`0001`–`0034`) listed in
`libtotk_xlate.patches` (matching `games/oot/tools/build_shader_service.py` and `../macos-arm64/totk_xlate`, chain
`oot-native-v30-voteu-uniform-predicate`).

- Rebuild: `games/oot/tools/totk_xlate/publish_ios_lib.sh <dotnet> games/oot/prebuilt/ios-arm64` (writes
  `libtotk_xlate.a`, `libtotk_xlate_bootstrap.o`, and their `.sha256` files; `build_app.build_device_translator` refuses
  to package different files). Built with .NET SDK 10.0.405 and NativeAOT runtime pack `ios-arm64` 10.0.16.
- SPIRV-Cross is not in `libtotk_xlate.a`: `build_app.build_device_translator` compiles the pinned SPIRV-Cross sources
  and `games/oot/tools/totk_xlate/spirv_cross_inproc.cpp` for `iphoneos` into `build/ios-xlate/libtotk_spirv_cross.a`
  and clones both prebuilt files beside it, keeping `build/ios-xlate/{libtotk_xlate_bootstrap.o,libtotk_xlate.a,libtotk_spirv_cross.a}`
  compatible with `build_ipa.py`.
- `RawWriteCapsule.Create` returns `null` when `OperatingSystem.IsIOS()` is true (`nvn_raw_write_auto.inc` disables
  `raw_write_auto` on `TARGET_OS_IPHONE`), which NativeAOT folds at compile time so `libtotk_xlate.a` has no
  `oot_spirv_tools` (`oot_spirv_ssa`) link dependency; `RawWriteProofExports.cs` is likewise excluded under
  `TotkXlateLib=true`.
- Every change of its code is answered in `tools/translator_changes.json` (why, whether necessary, evidence).
