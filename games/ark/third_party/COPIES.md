# Where copied files in `games/ark/` came from

Per CONTRIBUTING.md, `games/ark/` carries its own copy of the runtime, the NVN layer and the rewriter. Nothing it builds reads another game's folder.

## Base snapshot

Copied from this repository's `games/totk/` at commit `c1a7beca8b7d0392c9e0a50501a82fc3644dc1f0` (2026-12-08), then detached into `games/ark/`. Build products were not copied (`build/`, `extracted/`, `rewritten/`, `analysis/`, `logs/`).

The identity is `GAME_ARK` (`0100D4A00B284000`, 2.0.15 / update v1114112). `GAME_TOTK` stays unset, the same way `GAME_BOTW` is excluded. The three shared probe addresses are `0xffffffff`.

`assets/shader_list.tsv` is the shared 114,743-entry shader list ("the one list for every platform") copied with the runtime; it is a warm-cache corpus, not a verification of ARK. `prebuilt/macos-arm64/totk_xlate` is the translator binary the runtime starts; rebuilding it from `tools/totk_xlate` is the path if it has to change.

## Rewriter, not a copy of another port's output

`main` is 138 MiB with the bss included, so a patch area after the image is past the ±128 MiB reach of `B`. The rewriter puts a 32 MiB reserve in front of such a module (`PATCH_OFF` negative, `IMAGE_FILE_OFF` 0x2000000). `.eh_frame` also leaves a 32 MiB stretch with no function entry; region starts additionally come from every `bl` target and from relocated code pointers. Both are the same ideas Octopath Traveler 0 needed (`games/ot0/CHANGELOG.md`, 2026-10-25), written into this folder's `patch_nso.py`, `structck.py` and `equiv.py`. `sdk` and `subsdk0` stay in the old layout.

The nxnative build at `0100D4A00B284000_build` (rewrite `c60c5afd7313`, 2026-12-06) was read for addresses and original bytes only. Its patched binaries, `sites.tsv` and tools were not copied.
