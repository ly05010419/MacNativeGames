# Jamboree port notes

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
尚未覆盖完整棋盘、全部小游戏、多人和实体手柄，也未验证 iOS。部分 Metal 功能仍有差异。
