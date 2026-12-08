# ARK: Survival Evolved — port plan

NS1. Copied from `games/totk` at `c1a7beca`. Identity is `GAME_ARK`. Engine: Unreal 4.26.2 (62 GB engine region, `FMallocBinned3`), not 4.18.

| Stage | Gate | State |
|---|---|---|
| 0 identity | `GAME_ARK` on every line that builds this binary; `GAME_TOTK` unset | done |
| 0 survey | ExeFS hashes, 64-bit npdm, build ids, engine string | done, see CHANGELOG |
| 1 rewrite | structck 0, equiv 0 missed, two rewrites byte-identical, sites vs census | in progress |
| 2 nnMain | headless boot, heap check, address-region check | not started |
| 3 first frame | `first presented frame`, shot not black | not started |

Memory candidates, not applied: `sys_resource 0x5000000`, 5 GB reserve, alias `0x118000000`. `depth_mode` stays at the host default until a frame exists; the reference build recorded `zero`.

Do not apply the reference cuts until the host side exists: `FMallocBinned3` at main+0x11a40c4, `nvn.NumBufferedFrames` at main+0x3403b88, and the five `sdk` alignment words. Original bytes are checked in the changelog.
