# The shader translator, ready-made

`fefw_xlate` is the program Fire Emblem: Fortune's Weave starts to translate its shaders (`fefw_xlate --service`): the
Ryujinx shader translator (`vendor/ryujinx`, MIT) with the patches in `games/fefw/tools/fefw_xlate/patches` and the
service (`games/fefw/tools/fefw_xlate/Service.cs`: Ampere code -> SPIR-V -> SPIRV-Cross -> Metal Shading Language and
its reflection file), compiled ahead of time with .NET NativeAOT for arm64 macOS, with SPIRV-Cross compiled in
(`spirv_cross_inproc.cpp`, the commit `build_app.py` `SPIRV_CROSS` pins). Building the app needs no .NET.

This game has a translator of its own (user 2026-11-30: "火焰纹章 准许使用 单独的 翻译器"), so its changes never make
the players of the games of `games/totk` translate their shaders again. Its record is
`tools/translator_changes.json` (`tests/test_translator_changes.py` fails when this program's code is not the recorded
one).

- Patches `0001`-`0016` are byte for byte those of `games/totk/tools/totk_xlate/patches`.
- `0017`, added for this game by its contributor, decodes more Ampere instructions (64-bit F2I / I2F, BREV and others); `0018` handles
  bindless texture arrays and table handles. They change the output of some Switch 2 shaders of other games too
  (below), which is why they are here and not in the shared translator.
- Built with `games/fefw/tools/fefw_xlate/publish_native.sh` and .NET SDK 10.0.401 (2026-12-04, PR #2471 merge). The
  contributor's own build of the same sources was replaced by this one after both were replayed
  (`keep/tools/xlate-rebuild/replay.py` on the maintainer's Mac) and gave byte-identical MSL, SPIR-V and reflection
  files: Tears of the Kingdom cache 4,356 requests (17,424 files), Pokopia 183 (732), Ocarina of Time 1,040 (3,900; the
  Switch 2 caches as Ampere requests). Against the shared `games/totk` translator the same Pokopia replay differs in 6
  files and the Ocarina of Time one in 81, with 588 more files only this translator produces. No Fortune's Weave shader
  was replayed (the maintainer has none).
- NativeAOT builds are not byte for byte reproducible across folders (paths end up in the binary): a rebuild gets
  another file hash. Check one by replaying shaders through both builds as above. `fefw_xlate.sha256` is this file's
  SHA-256; `games/fefw/build.py` refuses to package a different file.

## Licences of what is compiled in

`fefw_xlate` contains, besides this repository's own MIT code and Ryujinx's shader recompiler (MIT; see
`THIRD_PARTY_NOTICES.md` at the repository root):

- SPIRV-Cross (Apache-2.0): `SPIRV-Cross.LICENSE` in this folder.
- The .NET runtime of the NativeAOT build (MIT): `dotnet-runtime.LICENSE` in this folder.
