# Jamboree port notes

## 2026-12-28 · 2.3.0 · macOS

### Packed HDR copies in 选择砖块之路

- On Mega Wiggler's Tree Party, the 5c11acec app skipped a 1600 × 900 to
  800 × 450 linear copy between two packed HDR textures. The existing filter
  now accepts a pair of `RG11B10Float` textures. The Metal test downsamples
  sparse red, green and blue inputs and checks all four packed output pixels.
- To reproduce, open Minigame Bay, choose Free Play, then pick the seventh
  tile in the first row of All. Play through the results. The skipped-copy
  warning was absent in three Mac replays through the results screen.
- The board run had a 2,997.6 ms frame, including 2,535.1 ms to build 52
  pipelines and 67 libraries. In Free Play the frame with the same 88 initial
  texture uploads took 36.5 ms, 80.8 ms and 50.6 ms. None of those three
  frames built a pipeline or a library. Routes, opponents and system caches
  varied, so these single frames do not establish an average frame rate.
- Added 107 shader variants and 103 render pipelines for the minigame route,
  then three variants and 17 render pipelines found while retesting the
  balloon trip and Free Play. Only keys, bind states and pipeline descriptors
  are recorded. The last run started with an empty translation cache and
  logged no live shader translations from the opening through the results.

修复「选择砖块之路」缩小 HDR 贴图时漏掉的一次复制。在小游戏港进入自选模式，
选择「全部」第一行第七格。三次 Mac 复测均进入结算，未再出现该复制警告。
补入这段路线及热气球地图实测的 110 个着色器变体和 120 条渲染管线。
最后一次从空的翻译缓存启动，到结算为止未记录到运行时着色器翻译。

## 2026-12-23 · 2.3.0 · macOS

- The 2.3.0 update's RomFS is behind a compression layer
  ([#2628](https://github.com/ly05010419/MacNativeGames/pull/2628)), and the build
  stopped at "RomFS table bounds". `games/wonder/scripts/merge_romfs.py`, which this port uses,
  now reads the layer through `tools/port_app/compressed_romfs.py`. Super Mario Bros.
  Wonder, Echoes of Wisdom and Metroid Dread read it there too.
- The translator is checked by its code. The file's own digest is another one in
  every MNG Launcher release, because the release signs the program again, so a
  check against it refused each release but the one it was written for.
- Checked: the pull request's author built from the compressed update with the code
  of the pull request. The shared reader gives the same bytes as that code on
  synthetic layers. A build from the game's own files has not been repeated with it.

## 2026-12-20 · 2.3.0 · macOS

The [original contribution](https://github.com/ly05010419/MacNativeGames/pull/684)
was squashed into 2be215a. The [December 7 cleanup](https://github.com/ly05010419/MacNativeGames/commit/e2cbf295153978dfadd95cbd0d90346ae48bec0c)
removed seven ports with a different runtime. This implementation follows the
[maintainer's shared-code guidance](https://github.com/ly05010419/MacNativeGames/pull/2545#issuecomment-7678988759).

### Changes

- Build from a verified, merged extraction. Pin the original images, RomFS contents
  and index, the NRR, three startup rewrites and a digest of all 417 NRO products.
  The shared host checks dynamically loaded products and tracks their data-page
  permissions. The Mac app uses the common launcher, settings and save layout.
- Support this SDK's startup ABI, mount lifetime, IPC alias addresses, controller
  queries, movie texture client and reverb mode 4. The latter fixed a failure when
  entering a minigame.
- Keep vertex processing active when rasterization is disabled. Character deformation
  writes positions through a storage buffer consumed by later draws. Skipping
  the draw stretched polygons across the frame. Supply the base instance, expand
  combined texture/sampler arrays, and reserve distinct Metal slots for all 16
  streams and the absent-input constant. Previously the predictor could ask Metal
  for slot 31 when entering Minigame Bay.
- Handle the observed 2D downsampling cases, including HDR mip levels, partial
  sRGB-to-float copies and point-filtered RGBA. Build the local shader seed and
  warm-up manifest from the player's own files.

### Verification

- Apple silicon, macOS 27.3, arm64, deployment target 26.0. A clean build ran with
  network access denied after dependency preparation, using the project's open
  fonts. The game tests include malformed inputs, NRR membership, NRO layout,
  shader keys, pipeline references, the audio effect and synthetic Metal draws
  and copies. See [README](README.md) for the commands.
- Keyboard play during development covered the Chinese opening, character selection,
  plaza, balloon, Minigame Bay, practice and results. The minigames exercised
  through results include 危险桥梁, 奇诺比奥马戏团 and 弹珠竞赛. The menu was
  opened in the Mac app. A separate AppKit probe exercised changing output size,
  controller type, filters and MetalFX options and restoring them in a new process.
- A traced first visit to a minigame spent 11,115.7 ms creating 129 pipelines and
  133 shader libraries in one frame. With an earlier seed a separate run at that
  transition recorded one pipeline and no new libraries in 2.7 ms. Both frames
  uploaded 218 new textures. These single frames illustrate work moved into
  startup. They are not a benchmark or a guarantee of uninterrupted transitions.

### Additional warm-up coverage

A clean app run still needed nine shader translations between the plaza and
Minigame Bay. The two slowest frames there spent 357.5 and 597.7 ms compiling
libraries and pipelines. The follow-up list includes those nine variants and
other states from the map, bay and minigames, adding 35 variants and 47 render
pipelines in total. In a separate run with an empty translation cache, all 1,078
variants and 998 pipelines warmed successfully. The route to the Minigame Bay
welcome dialog added no translated shaders to the cache. Metal's system cache
can differ between runs, so compare the translation counts across these runs.

A second pass adds 31 variants and 76 render pipelines from the opening,
character selection and plaza. A keyboard-only test cycled through all 20 unlocked
character previews twice, starting each run with an empty translation cache.
The previous list needed eight live translations. The expanded list needed none.
Two character slots were locked in this save.

### First board and vertex allocation

- Entering Mega Wiggler's Tree Party used to exit when SPIRV-Cross encountered
  subgroup operations in a vertex function. Testing one default binding per key
  locally found the same failure in three of 8,140 vertex shaders. All 17,501
  fragment and 35 compute shaders translated with those test bindings. This
  survey checks translation only. It does not cover every binding or Metal draw.
- Each affected pass reserves a block with an atomic and assigns a slot to every
  surviving vertex. With a subgroup size of one, the same atomic returns the
  destination slot directly. This can issue more atomics and change reservation
  order within a bucket. All three inputs are checked against both the game key
  and the pinned translator's SPIR-V digest. The service runs SPIRV-Cross in a
  separate process just for these inputs during the build. The resulting variants
  have no binding dependencies. No extra tool runs in the app.
- The Metal probe checked 63 draws across the three programs, including mixed
  buckets, rejected vertices, nonzero counter bases and sizes around 32 vertices.
  A local negative control doubling the increment failed the counter check.
- Using a keyboard-only test build with three CPU opponents and motion minigames
  off, the first turn reached a shop, a four-player minigame, rewards and turn two.
  The first successful visit still had a 5,471.5 ms frame with 4,590.1 ms spent
  creating 83 pipelines and 106 libraries. With the board entries added, a separate
  visit had a 110.9 ms frame with no pipeline or library creation. Both uploaded
  148 new textures. Opponents and system caches can differ. The list also includes
  the subsequent minigame and return trip. Together the board update adds 427
  variants, 387 render pipelines and three compute pipelines. Warm-up takes longer.

### Limitations and next tests

- Only the stated game version and a standalone Mac app have been tested.
  Full boards, all minigames, multiplayer, physical controllers, motion-only
  activities and iOS remain unverified. The IR camera is reported as disconnected.
- The shared renderer reports conservative rasterization and depth bounds as
  unavailable, plus occasional unbound resource warnings and a CPU upload fallback.
  The seed covers observed bind states. Cold starts and unseen scenes can still pause.
- Future testing should include more boards and controllers, and compare the
  warnings with visible frame differences before extending the graphics layer.
  Only add validated shader keys and bind states to the list.

### 中文记录

旧版随七个使用另一套运行时的移植一同移除。本版接入项目共享运行时、Metal 图形层和翻译器。
修正了角色变形时的多边形拉伸、进港时管线预测越界和小游戏混响参数导致的退出。
中文开场、选角、广场、热气球、小游戏港、练习与结算已实测，设置面板可以保存和恢复画面选项。
在同一份存档中轮流预览 20 个已解锁角色，清空翻译缓存后，现场翻译从 8 个减至 0 个。
修复进入首张棋盘时顶点着色器翻译失败导致的退出，已验证掷骰、购物、小游戏结算和返回第二回合。
尚未完成整局棋盘或全部小游戏。多人、实体手柄操作与 iOS 未充分验证。部分 Metal 功能仍有差异。
