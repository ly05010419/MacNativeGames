# Hyrule Warriors: Definitive Edition (hwdex) source provenance

**2026-12-11: no longer a copy (after PR #2526).** This port is built on `games/aocx`'s code the way Breath of the Wild
is built on `games/totk`'s: its Makefile's `GAME_DEFINE` is `-DGAME_HWDEX=1 -DGAME_AOCX=1`, so every Age of Calamity
branch applies to it, and its runtime and graphics files are links to the files Age of Calamity links (`shared/runtime`,
`shared/third_party/d2r_gfx`, `games/totk`). What this port changed sits in those files behind `defined(GAME_HWDEX)`
(nine files, about 200 lines: `frontend.m`, `gfx_bridge.c`, `gpu_path_probe.m`, `loader.c`, `hle_nvn.c`, `nvn_mtl.h`,
`nvn_mtl.m`, `totk_contrib_upload.h` and games/totk's `nvn_dirty.c`, where this port keeps `NVN_DIRTY_SPLIT` off as it
came). Every source this port compiles preprocesses to the same bytes as the copy did, and every other game's too.
Its own files are only what is really its own: `runtime/game_version.h`, `runtime/game_info.plist`, `dmsh_chain.h`,
`nvn_shader_upload_probe.h`, `third_party/d2r/patch_nso.py`, `scripts/prepare_runtime.py`, `scripts/pack_romfs_image.py`,
assets, tests and docs. The Age of Calamity build scripts it carried (`build_aocx.py`, `prepare_aocx_shader_seed.py`, ...)
are links to games/aocx's; this game's own build path from a player's files is still to be written. The text below is
the state before this change.

**Incomplete, 2026-12-07.** Everything below this block is still `games/aocx`'s own statement, copied with the files
and **not yet rewritten for this port**: read it as the donor's, not as this port's. What is true of this port so far:

* The initial copy is `games/aocx` at MacNativeGames commit `df507d0d`, with its symlinks into `shared/runtime`,
  `shared/third_party/d2r_gfx` and `games/totk` preserved. That is upstream's own code, not nxnative's.
* No file comes from `games/hwde` (the nxnative-derived port of this same game). Its measurements and findings are
  read and cited; its implementation is not copied. The module build IDs it measured from the owner's cartridge are
  re-measured here and pinned in this port's own `assets/expected-1.0.1.json` (written 2026-12-07, CHANGELOG section 4;
  read by `scripts/prepare_runtime.py`, checked by `tests/test_aocx.py`). Its rewritten-module SHA-256 are this port's
  own. The donor's `assets/expected-1.4.1.json` and `assets/expected-dlc.json` are still Age of Calamity's and are not
  read by this port.
* What this folder actually changed from the donor, measured with `git diff --name-status df507d0d:games/aocx
  HEAD:games/hwdex` (docs aside): `runtime/frontend.m`, `runtime/game_info.plist`, `runtime/game_version.h`,
  `runtime/gfx_bridge.c`, `runtime/gpu_path_probe.m`, `runtime/loader.c`, `scripts/prepare_runtime.py`,
  `tests/test_aocx.py`, `third_party/d2r/patch_nso.py`, `third_party/d2r_gfx/gfx/nvn/hle_nvn.c`, `nvn_mtl.h`,
  `nvn_mtl.m`, `nvn_pso_skey.h`, `totk_contrib_upload.h`, `totk_shader_contrib.h`, `totk_shader_rt.h` and
  `totk_shader_rt.m` changed;
  `assets/expected-1.0.1.json`, `scripts/pack_romfs_image.py`,
  `tests/test_d2r_jump_tables.py`, `tests/test_depth_mode.py`, `tests/test_nv_meminfo.py`,
  `tests/test_shader_upload.py` and `third_party/d2r_gfx/gfx/nvn/nvn_shader_upload_probe.h` are new;
  `ios/` and `runtime/frontend_ios.m` were removed. The reason for each is in [CHANGELOG.md](../CHANGELOG.md)
  (sections 1, 4, 5, 7-14), except for one part of `runtime/loader.c` and of `nvn_mtl.m` and the whole of
  `totk_shader_contrib.h`, `totk_shader_rt.h` and `totk_shader_rt.m`: that is the donor's own commit `95aa036c` (the
  sealed seed read where it is, `TOTK_SEED_OVERLAY`, and the loader's per-10,000 relocation counter dropped), brought
  over on 2026-12-10 after main was merged, because this folder was copied before it and was left the only game outside
  that family. The whole of `pso_key_norm` in `third_party/d2r_gfx/gfx/nvn/nvn_pso_skey.h`, the call that ends
  `pso_skey_parse` there and the one that ends `pso_key_fill` in `nvn_mtl.m` are the donor's own commit `5179ff88` (one
  pipeline, one key: the state a pipeline does not use cleared before it is keyed), brought over on 2026-12-11 for the
  same reason, since that commit reached the other twenty ports of this graphics layer and not this folder
  (`tests/test_pipeline_key_norm.py` measures every one of them). Two changes are this folder's identity alone:
  `third_party/d2r_gfx/gfx/nvn/totk_contrib_upload.h` has `GAME_INBOX_ID "hwdex"` instead of the donor's `"aocx"`,
  and `runtime/game_version.h` defines `GAME_HWDEX`.
* `ios/` and `runtime/frontend_ios.m` were removed (2026-12-09): they were Age of Calamity's iPhone profile and front
  end, unadapted, and declared that game's identity. This port has no iPhone / iPad app.

---

# Where this folder's code comes from

Hyrule Warriors: Age of Calamity runs on the Zelda-line runtime: the rewriter, loader, Horizon host and the NVN-on-Metal
graphics layer that Tears of the Kingdom, Animal Crossing, Super Mario Odyssey, Pokémon Legends: Arceus, Mario Kart 8
Deluxe and Red Dead Redemption use. It does **not** use nxnative code (the maintainer, 2026-11-21: "我们的项目不用 nxnative
代码，统一用塞尔达的代码，不维护两套"). `games/aoc` (this game on nxnative's runtime) and its notes were only read for
findings (versions, the system resource, the movie textures, the RDB / IDRK / GLSLC formats), never copied or built on.

The closest Zelda-line port is Red Dead Redemption (`games/rdr`, Mario Kart 8 Deluxe's runtime, the newest copy with the
offline console's answers, the load-order symbol binding and its other fixes); Mario Kart 8 Deluxe (`games/mk8dx`) has the
same three modules (main, the SDK's movie library subsdk0, sdk) and its movie path. Everything was taken from the working
tree of 2026-11-22 (after 4a194558) and then changed for this game:

| Here | From | Changed here |
|---|---|---|
| `runtime/` symlinks | `games/rdr/runtime` (the same links into `shared/runtime`) | `audio_out.c` linked to `shared/runtime/audio_out.c` (rdr's copy was the same file); `movie_host.c` and `movie_pace.h` linked to `shared/runtime` (Tears of the Kingdom's VP9 decoder: this game's movies are VP9 .webm) |
| `runtime/movie_host.h` | `games/totk/runtime/movie_host.h` (the header the shared `movie_host.c` builds with) | nothing |
| `runtime/` own files | `games/rdr/runtime` | `game_version.h` (AoC 1.4.1, `GAME_AOCX`), `game_info.plist` (bundle id); `loader.c` (SDK 9.6.0's four-argument `nn::init::Start`, as games/mk8dx); `services.c` and `runtime.h` (the movie decoder override back, as games/mk8dx; the system resource 0 as the NPDM says); `applet_host.c` (the screenshot copyright overlay, `nn::err::ShowError(ErrorCode)`); `input.c` (`GetNpadJoyHoldType`); `frontend.m` (its active players' id; a picture layer in no window for headless test runs) |
| `third_party/d2r/` (MIT) | `games/rdr/third_party/d2r` (its leading patch area; this game's modules keep the patch area after the image) | `patch_nso.py`: a byte jump table indexed through w30 (capstone names x30 `lr`; main+0x13847dc) |
| `third_party/d2r_gfx/` (MIT/BSD) | `games/rdr/third_party/d2r_gfx` (its links into `shared/` kept, the shared FPS panel `hud_panel.inc` included) | `hle_nvn.c`: `movie_host_tick` back, `nvnCommandBufferSetCopyImageStride` (games/totk's); `nvn_mtl.m`: the graphics and compute programs bound apart (games/totk's `S.prog` / `S.cprog` rule), a buffer-to-texture copy owns its texture (games/totk's `gpu_owned_mark`), the copy image stride, the concurrent-compilation switch for `GAME_AOCX`; `msl_loop_cap.h` linked from `shared/` (every translated MSL capped before it is compiled); a buffer texture in a slot of another type gets the dummy; the GPU hang guard (`TOTK_GPU_HANG_S`) and `mtl_quiesce`; `nvn_refl.{h,m}`: the c1 segment allocated (games/totk's form) and up to 64 KiB; `nvn_obj.h`: `p_copy_stride.image` |
| `third_party/smaa/`, `third_party/licenses/` | `games/rdr/third_party` | nothing |
| `prebuilt/macos-arm64/` | `games/rdr/prebuilt/macos-arm64` | `totk_xlate` links Tears of the Kingdom's current translator (`games/totk/prebuilt/macos-arm64`, with its SHA-256) instead of Odyssey's: combined texture handles get their slot's type (a73d65e2); the chain `aocx-native-v5-combined-handles` (`dmsh_chain.h`) |
| `scripts/prepare_runtime.py` | `games/rdr/scripts/prepare_runtime.py` | `assets/expected-1.4.1.json`; modules main, subsdk0, sdk |
| `scripts/merge_nsp_romfs.py` | new; imports `games/pla/scripts` (extract_exefs, extract_romfs, merge_romfs) as they are, and `scripts/nca_romfs_section.py` (`CardBase`, `romfs_section`: this folder's own copy since 2026-11-25) | the base from the base NSP, the patch from the update NSP |
| `scripts/extract_dlc.py` | new, as `games/xc3/scripts/extract_aoc.py` does it; imports games/pla's readers and `scripts/nca_romfs_section.py` | this game's add-on titles, the files straight in `extracted/aoc/<index>` (Mario Kart's layout), its pins |
| `scripts/ktgl_shaders.py` | new (KTGL's RDB / IDRK / GLSLC containers; the formats read from games/aoc's notes, no code taken) | — |
| `scripts/prepare_aocx_shader_seed.py` | `games/rdr/scripts/prepare_rdr_shader_seed.py` (runs Odyssey's copy of the Zelda line's seed tool) | this game's discovery |
| `scripts/build_aocx.py` | `games/rdr/scripts/build_rdr.py` | this game's steps (two NSPs, the add-ons, three modules) |
| `Makefile` | `games/rdr/Makefile` | names, `GAME_AOCX`, libvpx (the VP9 movies) |
| `ios/` | `games/rdr/ios` | this game's profile (the add-ons in GameData, libvpx) and answers |
| `tests/` | `games/rdr/tests` (the leading patch area's tests and `synthetic_nso.py`) | this game's tests |
