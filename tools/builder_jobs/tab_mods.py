"""The Mods tab of MNG Launcher: the player's own mods for the latest version of the game (tools/builder's
controller_mods, mod_library, mod_add, mod_applied, unchanged), what the old window's Mods tab showed,
in English or Chinese.

Actions (each answers the tab's state as the view below, besides apply and after_build):
  state(full=True)                 the full read imports a hand-copied folder and checks the mods and the load folder
                                   again (on opening the page and after Apply); a change reads the library quickly
  add(path, pick=None)             a mod folder or an archive (.zip, .7z, .rar); 'status' says what was added or why not;
                                   pick: which of contents' names to add, in that order (the later wins on a shared path)
  live(outfits=False)              the quick state with 'live': {mod id: {'files', 'in_game'}} (controller_mods.live: how
                                   many of each mod's paths the folder the game reads lists); outfits adds 'wear', the
                                   page's line of what to wear to see it (mod_outfits, from the player's game text)
  contents(path)                   {'mods': [names]} to choose from, nothing added ([''] when it is one mod), or
                                   {'mods': [], 'status'} saying why none is usable
  enable(mod, on) · code(mod, on) · move(mod, step) · remove(mod) · remove_backups(names)
  apply()                          {'ok', 'message', 'lines', 'state'}: through mod_applied.apply_and_record
  clarity(preset, caves=True)      the 画面清晰度 page's choice (preset subtle / balanced / crystal, or null for 原版): the
                                   clarity mod made or taken out (controller_mods.clarity), then Apply; as apply's answer,
                                   with 'clarity' {'preset', 'caves'} now in force and 'report' (palettes changed per pack)
  clarity_state()                  {'clarity': {'preset', 'caves'} or null}
  after_build(ok, error='')        {'note'}: the done panel's line after a build (the mods no longer fit, or a code
                                   patch stopped it)

Rules kept from the old window (docs/builder.md): library.json has one writer at a time, so every action holds
Builder/mods-tab.lock and a second one is refused in words; every Apply goes through apply_and_record. The models
find the game's mod folder through the home folder (mod_folder.mods_folder, mod_tools.supported), so each action runs
with HOME set to the context's home: with MNG_HOME, nothing outside it is read or written."""
from contextlib import contextmanager
import fcntl
import os
from pathlib import Path

from tools.builder import controller_mods, mod_find, mod_library, mod_tkmm, mod_tools
from tools.builder.ports import CommandRunner, RealClock
from tools.builder_jobs.tabs import TabError
from tools.builder_jobs.text import t

LATEST = controller_mods.LATEST
LOCK = 'mods-tab.lock'

# What the old window said (its gui.mods.* texts, removed with the Tk window 2026-11-12), and in Chinese.
TEXT = {
    # OoT Character Select with one click (user 2026-12-07; tools/builder_jobs/character_select.py, a job of its own)
    'offer.title': ('OoT Character Select (community mod by snaildev99, MIT)', 'OoT Character Select（snaildev99 的社区模组，MIT）'),
    'offer.text': ('115 characters to play as, picked on the game\'s 模型选择 settings page. One click downloads it from '
                   'GitHub (138 MB), makes its models from your game, adds it here with its code, and updates the app '
                   '(about 5 minutes); start the game again afterwards.',
                   '115 个可以扮演的角色，在游戏设置的“模型选择”页切换。点一下：从 GitHub 下载（138 MB）、用你的游戏'
                   '生成模型、加进这里并打开代码、更新 App（约 5 分钟），之后重新打开游戏就生效。'),
    'offer.button': ('Install with one click', '一键安装'),
    'note': ('You add the mods; the builder ships none. Only a valid mod can be switched on: its paths fit this version '
             'and it replaces a file of the game; code patches go in through a build. That does not test it in play.',
             '模组都由你自己添加，这里不带任何模组。只有有效的模组才能打开：路径符合这个版本，并且替换了游戏的至少一个文件；'
             '代码补丁要打包时合进去。有效不等于在游戏里试过。'),
    'add': ('Add mod...', '添加模组…'),
    'add_archive': ('Add archive...', '添加压缩包…'),
    'adding': ('Copying and checking the mod...', '正在复制并检查模组…'),
    'added': ('Added.', '已添加。'),
    'added_pack': ('Added {n} mods from {name}: switch on the ones you want.', '从 {name} 添加了 {n} 个模组：打开你要的那些。'),
    'switched_off': ('Switched off: {mods}. Made for another version, they cannot be switched on for 1.4.3, and the next '
                     'Apply mods takes all of each out of the game, its player pack too.',
                     '已关闭：{mods}。它们是为别的版本做的，1.4.3 上不能打开；下次“应用模组”会把它们整个从游戏里拿掉，包括玩家包。'),
    'empty': ("No mods yet. Add a mod as it came: its folder (romfs/, exefs/, or the game's own folders such as Pack/ or "
              'UI/, at most 4 levels down) or its archive (.zip, .7z, .rar).',
              '还没有模组。按下载时的样子添加：它的文件夹（romfs/、exefs/，或游戏自己的文件夹如 Pack/、UI/，最多往下 4 层），'
              '或它的压缩包（.zip、.7z、.rar）。'),
    'changed': ('The app changed since the mods were applied: Apply mods again before playing.',
                '应用模组之后 App 变了：玩之前再“应用模组”一次。'),
    # Tears of the Kingdom (and its Switch 2 Edition) has a texture pack beside the mods (docs/mods.md, "Large texture packs"), merged with their size table
    'changed.totk': ('The app or the texture pack changed since the mods were applied: Apply mods again before playing.',
                     '应用模组之后，App 或材质包变了：玩之前再“应用模组”一次。'),
    'changed.tk2': ('The app or the texture pack changed since the mods were applied: Apply mods again before playing.',
                    '应用模组之后，App 或材质包变了：玩之前再“应用模组”一次。'),
    'not_applied': ('Not applied: the game holds the mods of the last Apply, not these. Apply mods again.',
                    '还没应用：游戏里是上次应用的模组，不是现在这些。再“应用模组”一次。'),
    'code_pending': ('This app was built with other code mods than the ones switched on: build it again to apply them.',
                     '这个 App 打包时合进的代码模组和现在打开的不一样：重新打包才会生效。'),
    'code_line': ('Code switched on: {names}. The next full build on the Build page with the 1.4.3 update file merges it '
                  '(an express update does not).',
                  '打开了代码的模组：{names}。下一次在打包页用 1.4.3 更新文件完整打包时会合进去（极速更新不会）。'),
    'code_other_build': ('These code mods are for 1.4.3: take their code out in the Mods tab, or build with the 1.4.3 '
                         'update.', '这些代码模组是给 1.4.3 的：在模组页关掉它们的代码，或用 1.4.3 更新文件打包。'),
    # Ocarina of Time (2026-12-04): its dump or .nup holds the update, so every full build merges the code switched on
    'code_line.oot': ('Code switched on: {names}. The next update of the app (an express update is enough) merges it; the '
                      'game takes it at its next start.',
                      '打开了代码的模组：{names}。下一次更新 App（极速更新就行）会合进去，游戏重启后生效。'),
    'code_other_build.oot': ('A code mod is for another version of the game (Ocarina of Time 1.1.1 is supported): take '
                             'its code out on the Mods page.',
                             '有代码模组是给游戏别的版本的（这里支持时之笛 1.1.1）：在模组页关掉它的代码。'),
    'code.ok.oot': ('Code patches for 1.1.1: switch on "its code" and build again to merge them; the game stops at start, '
                    'naming the patch, when one changes code this app patches itself.',
                    '有给 1.1.1 的代码补丁：打开“代码合进下次打包”，再打包才会合进去；它要是改到 App 自己也改的代码，'
                    '游戏启动时会停下并说明是哪个补丁。'),
    # The Nintendo Switch 2 Edition (2026-12-13): its dump holds the update; a full build merges the code switched on
    # (build_app.step_code_ns2, as 1.4.3's), an express update keeps the app's code. Its main is not the Switch 1 game's.
    'code_line.tk2': ('Code switched on: {names}. The next full build on the Build page merges it (an express update '
                      'does not).', '打开了代码的模组：{names}。下一次在打包页完整打包时会合进去（极速更新不会）。'),
    'code_other_build.tk2': ("A code mod is for another program (patches for the Switch 1 game's 1.4.3 do not fit the "
                             'Nintendo Switch 2 Edition): take its code out on the Mods page.',
                             '有代码模组是给别的程序的（给 Switch 1 版 1.4.3 的补丁不适用于 NS2 版）：在模组页关掉它的代码。'),
    'code.ok.tk2': ('Code patches for the Nintendo Switch 2 Edition: switch on "its code" and build again to merge them.',
                    '有给 NS2 版的代码补丁：打开“代码合进下次打包”，再打包才会合进去。'),
    'code.other_build.tk2': ("Code patches for another program (the Switch 1 game's 1.4.3, or another version): not usable "
                             'here; the Nintendo Switch 2 Edition is another program.',
                             '代码补丁是给别的程序的（Switch 1 版 1.4.3 或别的版本）：这里用不了；NS2 版是另一个程序。'),
    'code.unchecked.oot': ('Code patches (an .ips) whose version cannot be checked here: the build checks them when it '
                           'merges them.', '代码补丁（.ips）在这里查不出是给哪个版本的：打包合进去时会检查。'),
    'after_build': ('Your applied mods no longer fit this app: open the Mods tab and Apply mods again before playing, '
                    'or the game may stop at start.',
                    '已应用的模组和这个 App 对不上了：玩之前到模组页再“应用模组”一次，否则游戏可能一开就停。'),
    'valid': ('Valid: replaces {replaced} files, adds {added}.', '有效：替换 {replaced} 个文件，新增 {added} 个。'),
    'invalid.misspelt': ('Not valid: paths with the wrong upper or lower case: {paths}.', '无效：这些路径的大小写不对：{paths}。'),
    'invalid.only_adds': ('Not valid: it replaces no file of the game, it only adds files (is its folder one level off, '
                          'or is it for another game?).',
                          '无效：它没有替换游戏的任何文件，只是新增文件（是不是文件夹差了一层，或者是别的游戏的？）。'),
    'invalid.all_unread': ("Not valid here: every file it changes is the Switch 1 game's version of one the Nintendo Switch 2 "
                           'Edition reads its own version of.', '这里无效：它改的文件都是 Switch 1 版的，NS2 版读的是这些文件它自己的版本。'),
    'invalid.all_taken': ('Not valid here: everything it changes the app already replaces; it needs a build with this '
                          'mod (build_app.py --mod).',
                          '这里无效：它改的文件 App 自己都已替换；要带这个模组打包（build_app.py --mod）。'),
    'invalid.no_romfs': ('No RomFS part (romfs/) to apply: it has code patches only (exefs/).',
                         '没有可以应用的 RomFS 部分（romfs/）：它只有代码补丁（exefs/）。'),
    'invalid.no_app_romfs': ('Not checked: the app has no RomFS index for this version.', '没检查：App 里没有这个版本的 RomFS 索引。'),
    'invalid.unchecked': ('Not checked yet.', '还没检查。'),
    'invalid.other_version': ('Made for TOTK {versions}, not 1.4.3: the game would ignore its game data and size tables. '
                              'Convert it with TKMM (export for 1.4.3) and add the exported folder.',
                              '这是给王国之泪 {versions} 做的，不是 1.4.3：游戏会忽略它的游戏数据和尺寸表。'
                              '用 TKMM 转换（导出为 1.4.3），再添加导出的文件夹。'),
    'other_ignored': ('It also holds files for other versions of the game, which the game ignores.',
                      '它还带着给游戏其他版本的文件，游戏会忽略它们。'),
    'taken': ('The app replaces these itself (they need a build with this mod): {paths}',
              'App 自己替换了这些文件（要带这个模组打包）：{paths}'),
    'code.ok': ('Code patches for 1.4.3: switch on "its code" and build again to merge them.',
                '有给 1.4.3 的代码补丁：打开“代码合进下次打包”，再打包才会合进去。'),
    'code.other_build': ('Code patches for another build of the game: not usable here.', '代码补丁是给游戏另一个版本的：这里用不了。'),
    'code.not_for_game': ('Code patches (exefs/) are not supported for Breath of the Wild or Animal Crossing: only the romfs/ part is used.',
                          '旷野之息和动物森友会不支持代码补丁（exefs/）：只用 romfs/ 部分。'),
    'unread': ('The game reads its own version of these files, not these: {paths}', '游戏读的是这些文件它自己的版本，不读这些：{paths}'),
    'unread.tk2': ("The Nintendo Switch 2 Edition reads its own version of these files, not the Switch 1 game's: they do nothing "
                   'there: {paths}', 'NS2 版读的是这些文件它自己的版本，不读 Switch 1 版的：在这里不起作用：{paths}'),
    'code.unchecked': ('Code patches (an .ips) whose build cannot be checked here: build_app.py checks them when it '
                       'merges them.', '代码补丁（.ips）在这里查不出是给哪个版本的：build_app.py 合进去时会检查。'),
    'code.whole_module': ('A whole replacement main (exefs/main): it cannot be merged, a patch is needed (.pchtxt or .ips).',
                          '整个替换的 main（exefs/main）：合不进去，要补丁格式（.pchtxt 或 .ips）。'),
    'code_toggle': ('Its code in the next build', '代码合进下次打包'),
    'notes.tkmm_imported': ("Read as TKMM reads a mod: merged with your game files, its size table made for your version "
                            "(a mod made for an older version plays this way).",
                            '已按 TKMM 的做法读入：和你的游戏文件合并，尺寸表按你的游戏版本重新生成（为旧版本做的模组这样也能玩）。'),
    'notes.tkmm_not_imported': ("Could not be read as TKMM reads a mod, so it is used as it came: if it was made for another "
                                "version of the game, it may not start.",
                                '没能按 TKMM 的做法读入，按原样使用：如果它是为别的游戏版本做的，游戏可能打不开。'),
    'notes.tkmm_no_tables': ("Could not be read as TKMM reads a mod: TKMM's tables it needs (made from the game, downloaded "
                             "from GitHub onto this Mac) could not be downloaded, so it is used as it came. Switching it "
                             "on tries again.",
                             '没能按 TKMM 的做法读入：要用的 TKMM 版本表（从 GitHub 下载到这台 Mac）没下载到，按原样使用；'
                             '打开它时会再试。'),
    'notes.tkmm_failed': ("Could not be read as TKMM reads a mod, so it is used as it came: if it was made for another "
                          "version of the game, it may not start.",
                          '没能按 TKMM 的做法读入，按原样使用：如果它是为别的游戏版本做的，游戏可能打不开。'),
    'why.retry': ('Made for TOTK {versions}: Use converts it for 1.4.3 (with TKMM\'s tables, downloaded from GitHub).',
                  '给游戏 {versions} 做的：点“使用”会用 TKMM 的版本表（从 GitHub 下载）转换成 1.4.3'),
    'why.no_tables': ("Made for TOTK {versions}: converting it needs TKMM's tables, which could not be downloaded (GitHub). "
                      "Use it again when online.",
                      '给游戏 {versions} 做的：转换要用 TKMM 的版本表，没下载到（连不上 GitHub），联网后再点“使用”'),
    'why.other_version': ('Made for TOTK {versions} and could not be converted for 1.4.3: it cannot be used.',
                          '给游戏 {versions} 做的，没能转换成 1.4.3：用不了'),
    'notes.bnp_merged': ('A BCML package, merged with your game files here: what it changes in packs, parameters, text '
                         '(every language gets its nearest one), actor info, game data, events, maps and shops written '
                         'into your own files, the size table made for your version.',
                         'BCML 包，已在这里和你的游戏文件合并：它对包、参数、文字（每种语言用它最接近的那种）、角色信息、游戏数据、'
                         '事件、地图和商店的改动写进你自己的文件，尺寸表按你的游戏版本生成。'),
    'notes.bnp_options': ("It has optional parts: the author's defaults are installed.",
                          '它有可选部分：装的是作者设的默认选项。'),
    'notes.dlc_skipped': ("Its part for the DLC is left out: the app has no DLC.", '它给 DLC 的部分没装：这个 App 没有 DLC。'),
    'notes.botw_imported': ("Merged with your game files: packs keep your version's other files, its sizes go into your "
                            "version's size table (a mod made for an older version plays this way).",
                            '已和你的游戏文件合并：包里保留你这个版本的其他文件，它的尺寸写进你这个版本的尺寸表（为旧版本做的模组这样也能玩）。'),
    'notes.botw_not_imported': ("Could not be merged with your game files, so it is used as it came: if it was made for "
                                "another version of the game, it may not start.",
                                '没能和你的游戏文件合并，按原样使用：如果它是为别的游戏版本做的，游戏可能打不开。'),
    'notes.case_fixed': ("Some of its file names differ from the game's only in upper / lower case: renamed to the game's "
                         "(a console's SD card or a PC finds them either way).",
                         '有的文件名和游戏的只差大小写：已按游戏的写法改好（主机的 SD 卡和电脑上不分大小写，同样读得到）。'),
    'notes.cheats_ignored': ('Its cheats/ folder is not used: MacNativeGames does not run cheat files.',
                             '它的 cheats/ 文件夹不会用：MacNativeGames 不运行金手指文件。'),
    'icons_outdated': ("Out of date: the saved controls or another mod's size table changed. Update it in the Controls tab.",
                       '过期了：保存的按键或别的模组的尺寸表变了。到按键页更新它。'),
    'conflicts': ('{n} files also replaced by another mod; the one lower in the list wins: {paths}',
                  '{n} 个文件别的模组也替换了，列表里靠下的那个生效：{paths}'),
    'refused.other_game': ('Not added: it is for another game ({detail}).', '没添加：它是别的游戏的（{detail}）。'),
    'refused.bcml_package': ('Not added: {detail} is a BCML package (.bnp), which is merged for Breath of the Wild only.',
                             '没添加：{detail} 是 BCML 包（.bnp），只有旷野之息能合并它。'),
    'refused.bnp_not_yet': ('Not added: the BCML package also changes what is not merged here yet ({detail}).',
                            '没添加：这个 BCML 包还改了这里暂时合并不了的内容（{detail}）。'),
    'refused.bnp_failed': ('Not added: the BCML package could not be merged with your game files: {detail}.',
                           '没添加：这个 BCML 包没能和你的游戏文件合并：{detail}。'),
    'refused.tkmm_package': ('Not added: {detail} is a TKMM package, which is merged for Tears of the Kingdom only.',
                             '没添加：{detail} 是 TKMM 包，只有王国之泪能合并它。'),
    'refused.tkmm_failed': ('Not added: the TKMM package could not be merged with your game files ({detail}).',
                            '没添加：这个 TKMM 包没能和你的游戏文件合并（{detail}）。'),
    'refused.several': ('Not added: it holds several mods ({detail}). Add the folder of the one you want.',
                        '没添加：里面有好几个模组（{detail}）。添加你要的那个的文件夹。'),
    'refused.not_there': ('Not added: {detail} is not one of its mods.', '没添加：{detail} 不是它里面的模组。'),
    'refused.too_big': ("Not added: the folder is too big to search. Pick the mod's own folder.",
                        '没添加：文件夹太大，搜不过来。选模组自己的文件夹。'),
    'refused.cheats_only': ('Not added: it only holds cheat files, which MacNativeGames does not run.',
                            '没添加：里面只有金手指文件，MacNativeGames 不运行它们。'),
    'refused.nothing': ("Not added: no romfs/ or exefs/ folder within 4 levels, and its folders are not the game's own "
                        '(Pack/, UI/...).', '没添加：往下 4 层内没有 romfs/ 或 exefs/，它的文件夹也不是游戏自己的（Pack/、UI/…）。'),
    'refused.links': ('Not added: it holds symbolic links ({detail}); copy the real files in.',
                      '没添加：里面有符号链接（{detail}）；把真正的文件复制进去。'),
    'refused.archive_kind': ('Not added: only .zip, .7z and .rar archives are read here ({detail}); extract it first.',
                             '没添加：这里只读 .zip、.7z 和 .rar（{detail}）；先解开。'),
    'refused.zip_entries': ('Not added: the archive has too many entries ({detail}).', '没添加：压缩包里的条目太多（{detail}）。'),
    'refused.zip_path': ('Not added: the archive has a path outside itself, or a file named like a folder ({detail}).',
                         '没添加：压缩包里有指向外面的路径，或和文件夹同名的文件（{detail}）。'),
    'refused.zip_link': ('Not added: the archive holds a link ({detail}).', '没添加：压缩包里有链接（{detail}）。'),
    'refused.zip_case': ('Not added: two entries have one name on a Mac disk (they differ only in upper or lower case, '
                         'or in how an accent is written): {detail}.',
                         '没添加：有两个条目在 Mac 磁盘上是同一个名字（只差大小写或重音写法）：{detail}。'),
    'refused.zip_space': ('Not added: not enough free disk space to extract {detail}.', '没添加：磁盘空间不够解开 {detail}。'),
    'refused.zip_big': ('Not added: {detail} extracts to more than 64 GB.', '没添加：{detail} 解开后超过 64 GB。'),
    'refused.zip_bad': ('Not added: the archive cannot be read ({detail}).', '没添加：压缩包读不了（{detail}）。'),
    'refused.cancelled': ('Not added: the extraction was cancelled.', '没添加：解压被取消了。'),
    'remove': ('Remove', '移除'),
    'confirm_remove': ('Remove "{name}" from the list? Only the builder\'s copy is deleted; your folder stays.',
                       '把“{name}”从列表里移除？只删这里的副本，你自己的文件夹不动。'),
    'backups': ('{n} backups of your own mod folder are kept next to it.', '你自己的模组文件夹旁边留着 {n} 个备份。'),
    'remove_backups': ('Remove them', '删掉它们'),
    'confirm_backups': ('Delete the {n} backups of your own mod folder? This cannot be undone.',
                        '删掉你自己模组文件夹的 {n} 个备份？删了就找不回来。'),
    'apply': ('Apply mods', '应用模组'),
    'applying': ('Applying the mods...', '正在应用模组…'),
    'why_not': ('Choose a built app of the latest version', '选一个最新版本的、打好的 App'),
    'applied.ok': ('Mods applied correctly.', '模组已正确应用。'),
    'applied.nothing': ('No mod is on: the mod folder was set aside, the game starts without mods.',
                        '没有打开的模组：模组文件夹已移到一边，游戏不带模组启动。'),
    'applied.set_aside': ('The mods on load nothing: the mod folder was set aside.', '打开的模组不会加载任何文件：模组文件夹已移到一边。'),
    'applied.staged': ('The mods are ready: they go in when the game is closed.', '模组已准备好：关掉游戏后放进去。'),
    'applied.running': ('The game is running: close it, then Apply mods.', '游戏开着：先关掉游戏，再应用模组。'),
    'applied.no_space': ('Not enough free disk space to apply these mods.', '磁盘空间不够，应用不了这些模组。'),
    'applied.install_failed': ('The mods could not be applied:', '模组没能应用：'),
    'applied.tkmm_failed': ('The TKMM mods could not be merged together:', '几个 TKMM 模组没能合并到一起：'),
    'applied.botw_failed': ('The mods could not be merged together:', '几个模组没能合并到一起：'),
    'applied.table_failed': ("The mods' resource size tables could not be merged:", '几个模组的资源大小表没能合并：'),
    'reason.no_game_file': ('No app chosen.', '没有选 App。'),
    'reason.no_app': ('No built app here: build it first.', '这里没有打好的 App：先打包。'),
    'reason.not_latest': ('Mods here are for {name} {version} only: build that version to use them.',
                          '这里的模组只支持{name} {version}：打包这个版本才能用。'),
    'reason.not_supported': ("Mods for {name} {version} come when MacNativeGames' mod tools support it.",
                             '{name} {version} 的模组要等 MacNativeGames 的模组工具支持它。'),
    'clarity.not_supported': ('Clarity is for Tears of the Kingdom 1.4.3 and its Nintendo Switch 2 Edition.',
                              '画面清晰度只支持王国之泪 1.4.3 和 Nintendo Switch 2 Edition。'),
    'clarity.running': ('The game is running: close it first.', '游戏开着：先关掉游戏。'),
    'clarity.invalid': ('The clarity mod made from your game files is not valid for this app.', '用你的游戏文件做出的清晰度模组对这个 App 无效。'),
    'clarity.build': ('The clarity mod could not be made:', '清晰度模组没能做出来：'),
    'busy': ('Another mods change is still running: try again when it ends.', '另一个模组操作还没做完：做完再试。'),
    'no_mod': ('There is no mod {mod} in the list (read the page again).', '列表里没有模组 {mod}（重新读一下这一页）。'),
    'no_path': ('{path} does not exist.', '{path} 不存在。'),
}
ARCHIVES = ('zip', '7z', 'rar')


def say(key, **values):
    return t(*TEXT[key]).format(**values)


def version_span(versions):
    """'1.1.0', or '1.1.0-1.2.1' (as the removed Tk window wrote it)."""
    return versions[0] if len(versions) == 1 else f'{versions[0]}-{versions[-1]}'


@contextmanager
def _session(ctx):
    """One writer at a time (a lock beside the old window's files), with HOME at the context's home (see above)."""
    ctx.builder_dir.mkdir(parents=True, exist_ok=True)
    fd = os.open(ctx.builder_dir / LOCK, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
    home = os.environ.get('HOME')
    try:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise TabError(say('busy')) from None
        os.environ['HOME'] = str(ctx.home)
        yield
    finally:
        if home is None:
            os.environ.pop('HOME', None)
        else:
            os.environ['HOME'] = home
        os.close(fd)                                # closing drops the lock


def _support(ctx):
    """What controller_mods calls data_dir: the folder that holds TOTK/, BotW/ and Builder/."""
    return ctx.data_dir.parent


def _for(key, game):
    """A game's own wording of a text where it has one (key.<game>), else the text."""
    return f'{key}.{game}' if f'{key}.{game}' in TEXT else key


def _details(mod, outdated, game=''):
    v = mod.validation
    lines = [say('valid', replaced=v.replaced, added=v.added) if v.valid else
             say(f'invalid.{v.reason}', paths=', '.join(v.misspelt[:3]),
                 versions=version_span(v.versions) if v.versions else '')]
    if v.other_ignored:
        lines.append(say('other_ignored'))
    if v.taken:
        lines.append(say('taken', paths=', '.join(v.taken[:3])))
    if v.unread:
        lines.append(say(_for('unread', game), paths=', '.join(v.unread[:3])))
    if v.code != 'none':
        lines.append(say(_for(f'code.{v.code}', game)))
    lines += [say(f'notes.{n}') for n in mod.notes]
    if mod.id in outdated:
        lines.append(say('icons_outdated'))
    if mod.conflicts:
        lines.append(say('conflicts', n=len(mod.conflicts), paths=', '.join(mod.conflicts[:2])))
    return lines


def _why(mod, details):
    """A page's one line for a mod that cannot be switched on ('' for one that can), and whether switching it on tries
    again (a plain mod TKMM could not read without its tables: mod_add.reimport)."""
    v = mod.validation
    if v.valid:
        return '', False
    retry = [n for n in mod.notes if n in mod_tkmm.RETRY]
    if v.reason != 'other_version':
        return details[0], bool(retry)
    key = 'why.no_tables' if 'tkmm_no_tables' in retry else 'why.retry' if retry else 'why.other_version'
    return say(key, versions=version_span(v.versions)), bool(retry)


def _mod(mod, outdated, game=''):
    includable = mod.validation.code in ('ok', 'unchecked')        # mod_code.INCLUDABLE: a build merges it
    details = _details(mod, outdated, game)
    why, retry = _why(mod, details)
    return {'id': mod.id, 'name': mod.name, 'enabled': mod.enabled, 'valid': mod.validation.valid,
            'why': why, 'retry': retry, 'code': mod.code if includable else None, 'details': details,
            'bad': not (mod.validation.valid or includable), 'confirm_remove': say('confirm_remove', name=mod.name)}


def view(state):
    """The page as the old tab drew it: a reason instead of the list when the mods cannot be used here."""
    reason = state.reason and say(f'reason.{state.reason}', name=state.name, version=state.version_label)
    switched = ', '.join(f'{name} ({version_span(v)})' if v else name for name, v in state.switched_off)
    return {
        'game': state.game, 'name': state.name, 'version': state.version_label,
        'app': str(state.app) if state.app else '', 'reason': reason or '', 'checked': state.checked,
        'note': say('note'), 'empty': say('empty'),
        'changed': say(_for('changed', state.game)) if state.changed else '',
        'code_pending': say('code_pending') if state.code_pending else '',
        'not_applied': say('not_applied') if state.not_applied else '',
        'switched_off': say('switched_off', mods=switched) if switched else '',
        'code_line': say(_for('code_line', state.game), names=', '.join(state.code_next)) if state.code_next else '',
        'mods': [] if reason else [_mod(m, state.outdated, state.game) for m in state.mods],
        'backups': {'names': list(state.player_backups), 'text': say('backups', n=len(state.player_backups)),
                    'confirm': say('confirm_backups', n=len(state.player_backups))} if state.player_backups and not reason
        else None,
        'labels': {k: say(k) for k in ('add', 'add_archive', 'adding', 'remove', 'remove_backups', 'code_toggle',
                                       'apply', 'applying', 'why_not')},
        'archives': list(ARCHIVES),
        'offer': None if reason else _offer(state),
    }


def _offer(state):
    """OoT Character Select's one-click install (Ocarina of Time, while it is not on the page): its texts and the job's
    request ({install: 'character-select'}), or None."""
    from tools.builder_jobs.character_select import MOD_NAME
    if state.game != 'oot' or any(m.name == MOD_NAME for m in state.mods):
        return None
    return {'title': say('offer.title'), 'text': say('offer.text'), 'button': say('offer.button'),
            'install': 'character-select'}


def _read(ctx, full):
    return controller_mods.read_state(ctx.repo, ctx.spec, ctx.app, _support(ctx), full=full)


def _ready(ctx):
    """The quick state, refused in words when the mods cannot be used with this app (the old tab showed no list)."""
    state = _read(ctx, False)
    if state.reason:
        raise TabError(say(f'reason.{state.reason}', name=state.name, version=state.version_label))
    return state


def _known(state, mod):
    if not isinstance(mod, str) or not any(m.id == mod for m in state.mods):
        raise TabError(say('no_mod', mod=mod))


def _flag(value, name):
    if not isinstance(value, bool):
        raise TabError(f'{name} must be true or false')
    return value


def _change(ctx, action, *args):
    return controller_mods.change(ctx.repo, ctx.spec, ctx.app, _support(ctx), action, *args)


def state(ctx, full=True):
    with _session(ctx):
        return view(_read(ctx, _flag(full, 'full')))


def _picked(pick):
    if pick is None:
        return None
    if not isinstance(pick, list) or not pick or not all(isinstance(name, str) for name in pick):
        raise TabError('pick must be a list of the names contents gave')
    return list(pick)


def live(ctx, outfits=False):
    outfits = _flag(outfits, 'outfits')
    with _session(ctx):
        state = _ready(ctx)
        return {**view(state), 'live': controller_mods.live(ctx.repo, ctx.spec, ctx.app, _support(ctx), outfits)}


def contents(ctx, path):
    """The mods in a folder or an archive the player picked, for the player to choose which go in (nothing added)."""
    source = Path(str(path)).expanduser()
    if not str(path) or not source.exists():
        raise TabError(say('no_path', path=path))
    with _session(ctx):
        _ready(ctx)
        try:
            return {'mods': controller_mods.contents(ctx.repo, ctx.spec, ctx.app, _support(ctx), source)}
        except mod_find.Refused as refused:
            return {'mods': [], 'status': {'ok': False, 'text': say(f'refused.{refused.reason}', detail=refused.detail)}}


def add(ctx, path, pick=None):
    """A folder or an archive the player picked; the answer's status says what was added, or why not."""
    source = Path(str(path)).expanduser()
    if not str(path) or not source.exists():
        raise TabError(say('no_path', path=path))
    pick = _picked(pick)
    with _session(ctx):
        _ready(ctx)
        changed = _change(ctx, 'add', CommandRunner(RealClock()), source, None, *([pick] if pick else []))
    if changed.refused:
        status = {'ok': False, 'text': say(f'refused.{changed.refused[0]}', detail=changed.refused[1])}
    elif changed.added and changed.added[1] > 1:
        status = {'ok': True, 'text': say('added_pack', n=changed.added[1], name=changed.added[0])}
    else:
        status = {'ok': True, 'text': say('added')}
    return {**view(changed), 'status': status}


def _one(ctx, action, mod, *args):
    with _session(ctx):
        _known(_ready(ctx), mod)
        return view(_change(ctx, action, mod, *args))


def enable(ctx, mod, on):
    """A mod switched on or off; one that cannot be switched on is refused in the page's words (_why), not the model's."""
    on = _flag(on, 'on')
    with _session(ctx):
        _known(_ready(ctx), mod)
        try:
            return view(_change(ctx, 'enable', mod, on))
        except ValueError:
            state = _read(ctx, False)
            found = next((m for m in state.mods if m.id == mod), None)
            if found is None or found.validation.valid:
                raise
            raise TabError(_why(found, _details(found, state.outdated, state.game))[0]) from None


def code(ctx, mod, on):
    return _one(ctx, 'code', mod, _flag(on, 'on'))


def move(ctx, mod, step):
    if step not in (-1, 1) or isinstance(step, bool):
        raise TabError('step must be -1 (up) or 1 (down)')
    return _one(ctx, 'move', mod, step)


def remove(ctx, mod):
    return _one(ctx, 'remove', mod)


def remove_backups(ctx, names):
    """Only the player's own backups the page listed (mod_library.remove_backups never removes another folder)."""
    if not isinstance(names, list) or not all(isinstance(n, str) for n in names):
        raise TabError('names must be a list of backup folder names')
    with _session(ctx):
        _ready(ctx)
        return view(_change(ctx, 'remove_backups', tuple(names)))


def apply(ctx, read=True, stage=False):
    """Apply mods (controller_mods.apply: mod_applied.apply_and_record), then the full read, as the old tab did.
    read=False: no read after it (state null; the in-game install, which has no page to show it on, 2026-12-07: 12 s).
    stage: only the work before the swap, while the game plays (controller_mods.stage_apply)."""
    with _session(ctx):
        _ready(ctx)
        if _flag(stage, 'stage'):
            result = controller_mods.stage_apply(ctx.repo, ctx.spec, ctx.app, _support(ctx))
        else:
            result = controller_mods.apply(ctx.repo, ctx.spec, ctx.app, _support(ctx))
        after = view(_read(ctx, True)) if _flag(read, 'read') else None
    message = say(f'applied.{result.reason or "ok"}')
    return {'ok': result.ok, 'message': message, 'lines': [] if result.ok else list(result.lines[-3:]), 'state': after,
            'reason': result.reason}


def after_build(ctx, ok, error=''):
    """The done panel's line after a build of this app: a code patch for another build of main stopped it, or (after a
    success) the applied mods no longer fit the new app. '' when there is nothing to say."""
    if not _flag(ok, 'ok'):
        return {'note': say(_for('code_other_build', ctx.spec.id)) if 'for another build of main' in str(error or '') else ''}
    with _session(ctx):
        now = _read(ctx, True)
    return {'note': say('after_build') if not now.reason and now.changed else ''}


def clarity(ctx, preset, caves=True):
    """The 画面清晰度 page's choice, then Apply (the settings page runs it after the game closed, then reopens the game)."""
    from tools.builder import clarity_mod
    if preset is not None and preset not in clarity_mod.PRESETS:
        raise TabError(f'preset must be null or one of {", ".join(clarity_mod.PRESETS)}')
    with _session(ctx):
        _ready(ctx)
        result = controller_mods.clarity(ctx.repo, ctx.spec, ctx.app, _support(ctx), preset, _flag(caves, 'caves'))
        now = controller_mods.clarity_state(ctx.repo, ctx.spec, ctx.app, _support(ctx))
        after = view(_read(ctx, True))
    if result.reason.startswith(('not_supported', 'running', 'invalid', 'build')) and not result.applied:
        message = ' '.join(filter(None, (say(f'clarity.{result.reason}'), result.detail)))
        lines = [result.detail] if result.detail else []
    else:
        message = say(f'applied.{result.reason or "ok"}')
        lines = [] if result.ok else list(result.applied.lines[-3:])
    return {'ok': result.ok, 'message': message, 'lines': lines, 'state': after, 'clarity': now,
            'report': result.report}


def clarity_state(ctx):
    with _session(ctx):
        _ready(ctx)
        return {'clarity': controller_mods.clarity_state(ctx.repo, ctx.spec, ctx.app, _support(ctx))}


ACTIONS = {'state': state, 'add': add, 'contents': contents, 'live': live, 'enable': enable, 'code': code, 'move': move, 'remove': remove,
           'remove_backups': remove_backups, 'apply': apply, 'after_build': after_build, 'clarity': clarity,
           'clarity_state': clarity_state}
