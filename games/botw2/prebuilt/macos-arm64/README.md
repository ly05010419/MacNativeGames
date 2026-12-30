# This game's shader translator

`totk_xlate` translates this game's shaders (build_app.py `NS2` `own_translator`, `game_translator`): the same program as
`games/totk/prebuilt/macos-arm64` (see its README: what it is, how it is built and checked, the licences of what is
compiled in), built with the patches `totk_xlate.patches` names. It is the game's own so that a fix only its shaders need
makes no other game's players translate theirs again (2026-12-11).

- Rebuild: `games/totk/tools/totk_xlate/publish_native.sh <dotnet> games/botw2/prebuilt/macos-arm64` (writes `totk_xlate`
  and `totk_xlate.sha256` here; `build_app.py` refuses to package another file).
- Every change of its code is answered in `tools/translator_changes.json` (why, whether necessary, evidence).
- Patches beyond `games/totk`'s: `0017` (a pixel shader's depth register after a partly written colour target: R(4 x
  targets + 1)), `0018` (Ampere 64-bit float arithmetic: F2F with a double side, DADD, DMUL, DFMA, lowered to single
  precision for Metal), `0019` (a diagnostic, off by default), `0020` (instruction 0x80d, the compiler's guard band cull
  in 2,447 of this game's 8,939 vertex shaders: no vertex leaves early), `0021` (64-bit integer conversions, the carries
  of IMAD and more deferred register writes: 5 compute shaders of its movie upscaler), `0024` (barriers around the
  matrix loads of shared memory: the cutscene upscaler on an M1 or M2) and `0025` (the parts of its matrices stay in
  registers: that upscaler without shared-memory scratch).
  `TensorMsl.cs` keeps register-resident matrix parts in SIMD-group registers (`InRegisters`) and halves the fallback
  matrix scratch of a shader over Metal's 32,768 bytes of threadgroup memory.
