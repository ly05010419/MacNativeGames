#!/usr/bin/env python3
"""MacNativeGames: put a new build of the runtime into an app that build_app.py made, without its game files.

    python3 update_runtime.py "<the app>" [--work <folder>] [--seed | --shader-libs]

An app has two parts. The runtime is made from this repository alone: the game binary (games/totk/runtime and the graphics
layer), the launcher, the shader tools (SPIRV-Cross, the shader translator) and the warm-up lists exported from the shared
shader list. Everything else comes from the player's own game files: the rewritten code modules, the RomFS and its overlays,
the shared fonts, the startup shader seed and the game data folder the runtime reads at start (build/game-data/<version>:
module tables and hashes, games/totk/runtime/game_data.h). This builds the first part and puts it into the app in place of
the old one. The other files are kept, except for optional 4K/5K canvas resources described below; it needs no new game
container or keys and takes a few minutes instead of a full build. The game and its version are those of the app.

Tears of the Kingdom 1.4.3 and Breath of the Wild 1.6.0 / 1.9.0 include a 5K choice by default on 32 GB-plus Macs when the work folder holds matching,
verified game files. An explicit --native-5k / --no-native-5k choice is saved in the app; it also honors one recorded by
build_app.py. With no choice, an existing 5K app keeps its resources on a smaller Mac. A missing cache or modded heap
overlays keep the installed canvas during an automatic update, with a rebuild message. No saved resolution is changed.

The startup shaders are game files too, but they must be of the runtime's shader translation chain: when a new runtime
changes the chain, the app is refused unless --seed is given, which makes them again from the work folder's RomFS and
modules (checked to be the app's) as build_app.py does, still without the game file or keys.

Each startup shader is compiled ahead into a library the game loads instead of compiling it from source at a cold start
(build_app.step_shader_libs; Xcode's Metal toolchain: without it a new seed's shaders get none, a warning that --plan
gives first). An express update on a Mac with the toolchain completes the libraries of the seed the app already has
when some are missing (missing_shader_libs), and --shader-libs does only that (an error without the toolchain): the
seed and its libraries are taken into the work folder (APFS clones), only the shaders without a library are compiled,
and the shader data bundle and the Mac's pipeline archive are made again. It needs no RomFS or modules in the work
folder; the seed must be of the runtime's chain (else --seed).

The code modules are game files as well, rewritten by the build's patch_nso.py, and a runtime can rely on what the
rewriter puts into them (gates, fixes moved from the runtime into the code). Modules that are the rewrites this
repository pins (expected-<version>.json) are accepted; others (a --mod build) only when the game data's record of their
rewriter (rewriter.txt, from build_src.sha256) is this repository's patch_nso.py. Otherwise the app needs build_app.py.

An app made before the game data folder existed (its game binary had the tables compiled in) gets the folder once, made
from the files the build that made the app extracted into its work folder (--work; default the TOTK_build or BotW_build
folder next to the app). Whatever the folder comes from, it is checked against the app's own modules, RomFS index and
fonts before anything is replaced.

The new app is assembled next to the installed one (an APFS clone, no extra space), its runtime is run against its game
files (the loader probe: the game data read, the modules mapped, checked, linked and called across, with no window, GPU or
writes), it is sealed and checked, and then takes the installed app's place as a build's does (build_app.install_app):
the installed game data is kept, so the first start does not verify the 16 GB again, and macOS keeps its first check of
the app folder. If the installed app then fails its --check, the replaced one is put back. A running game is waited for,
not closed.
"""
import os, sys
# no bytecode from this command or a Python it starts: build_app.py says why
sys.dont_write_bytecode, os.environ['PYTHONDONTWRITEBYTECODE'] = True, '1'
import argparse, json, plistlib, re, struct, subprocess, time, traceback
from pathlib import Path

import build_app
from build_app import APPS, VERSIONS, BuildError, clone, macos_refused, run, say, sha256


# The ports whose games/<game>/build.py updates an installed app without its game files: blocker(app, work) says why it
# cannot, update(app, work) does it (Kirby joined 2026-12-10, user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"; the ones
# after it on 2026-12-23: a fix reaches players as new code and an express update, no longer with a new MNG Launcher).
BUILD_PY_PORTS = ('acnh', 'eow', 'odyssey', 'mk8dx', 'kirby', 'pokesv', 'pla', 'unicorn', 'by3', 'alc', 'lm3',
                  'mvdk', 'wonder', 'ssbu', 'ot0', 'ori', 'p5r', 'xc3', 'ark', 'jamboree')
STANDALONE = {'org.macnativegames.dread': 'dread', 'org.macnativegames.tmnt.private': 'tmnt',
              **{f'org.macnativegames.{game}': game for game in BUILD_PY_PORTS}}


def standalone_game(app):
    try:
        return STANDALONE.get(plistlib.loads((Path(app)/'Contents/Info.plist').read_bytes()).get('CFBundleIdentifier'))
    except (OSError, ValueError):
        return None


# What a port's app says of its version (CFBundleShortVersionString, the display version) as plan() names it: the title
# version, 'v<title version>'. Per game, as two games can share a display version (Mario vs. Donkey Kong's and Ori's 1.0.1
# are different updates). Smash and Ori pin no title version, so their own version folders (runtime/game_version.h
# TOTK_GAME_DIR); Octopath Traveler 0 its title versions (assets/expected-v1.0.*.json 'version'). The third batch: each
# its one version folder (games/<game>/build.py VERSION, runtime/game_version.h TOTK_GAME_DIR); Persona 5 Royal's folder is
# 'local', so its title version (assets/expected-1.0.2.json version_raw).
PORT_VERSIONS = {'acnh': {'1.2.1': 'v458752', '3.0.1': 'v2097152', '3.0.3': 'v2228224'}, 'eow': {'1.1.0': 'v196608'},
                 'odyssey': {'1.3.0': 'v262144'}, 'mk8dx': {'4.0.1': 'v1507328'},
                 'xc3': {'2.2.1': 'v720896', '1.0.0': 'v0'}, 'mvdk': {'1.0.1': 'v65536'},
                 'wonder': {'1.2.1': 'v327680', '1.0.0': 'v0'}, 'ssbu': {'13.0.2': 'v1302', '13.0.5': 'v1305'},
                 'ot0': {'1.0.3': 'v196608', '1.0.4': 'v262144', '1.0.5': 'v327680'}, 'ori': {'1.0.1': 'v101'},
                 'pokesv': {'4.0.0': 'v400'}, 'pla': {'1.1.1': 'v1101'}, 'unicorn': {'1.05': 'v262144'},
                 'by3': {'1.2.0': 'v120'}, 'alc': {'1.0.1': 'v101'}, 'lm3': {'1.2.0': 'v120', '1.4.0': 'v140'}, 'p5r': {'1.0.2': 'v65536'},
                 'ark': {'2.0.15': 'v1114112'}, 'jamboree': {'2.3.0': 'v458752'}}


def standalone_module(game):
    import importlib.util
    folder = build_app.REPO/f'games/{game}'
    scripts = folder/'scripts'
    if str(scripts) not in sys.path: sys.path.insert(0, str(scripts))
    file = folder/'build.py' if game in ('dread', *BUILD_PY_PORTS) else scripts/f'{game}_update.py'
    name = f'mng_update_{game}'
    spec = importlib.util.spec_from_file_location(name, file)
    module = importlib.util.module_from_spec(spec); sys.modules[name] = module; spec.loader.exec_module(module)
    return module




def _app_executable(app):
    try:
        return plistlib.loads((Path(app) / 'Contents/Info.plist').read_bytes()).get('CFBundleExecutable')
    except (OSError, ValueError):
        return None


def ocarina_app(app):
    return _app_executable(app) == 'OcarinaOfTime'


def fefw_app(app):
    return _app_executable(app) == 'FortunesWeave'


def cp77_app(app):
    return _app_executable(app) == 'Cyberpunk2077'


def _standalone_ns2_module(game):
    import importlib.util
    spec = importlib.util.spec_from_file_location(f'{game}_build', build_app.REPO / f'games/{game}/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _update_standalone_ns2(game, app, work, remake=False, shared=None):
    os.environ['PATH'] = os.pathsep.join(build_app.TOOL_PATHS + [os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')])
    with build_app.port_errors():   # its ERROR line, as the build's (build_app._build_standalone_ns2)
        build_app.codec_libraries()
        _standalone_ns2_module(game).update_runtime(app, work, remake=remake, shared=shared)


def update_ocarina(app, work, remake=False, shared=None, code=False, mod=None, code_only=False, stage=False):
    """Ocarina of Time carries its own build, like build_app.build_oot. code: main made again with mod's code patches
    (None: the retail main), games/oot/build.py code_steps. code_only: only that, the App's code files replaced
    (games/oot/build.py update_code; the express update when the App is not the work folder's as it is). stage (with
    code_only): only the work folder's part, while the game plays; nothing when code only is not enough."""
    os.environ['PATH'] = os.pathsep.join(build_app.TOOL_PATHS + [os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')])
    module = _standalone_ns2_module('oot')
    with build_app.port_errors():   # its ERROR line, as the build's (build_app._build_standalone_ns2)
        if code_only:
            blocker = module.code_only_blocker(app, Path(work) / 'oot')
            if not blocker:
                return module.update_code(app, work, mod=mod, stage=stage)
            if stage:
                say(f'code only is not enough ({blocker}): nothing staged, the update after the game closed does it all')
                return
            say(f'code only is not enough ({blocker}): the express update with the code')
            code = True
        build_app.codec_libraries()
        module.update_runtime(app, work, remake=remake, shared=shared, code=code, mod=mod)


def update_fefw(app, work, remake=False, shared=None):
    """Fire Emblem: Fortune's Weave carries its own build, like build_app.build_fefw."""
    _update_standalone_ns2('fefw', app, work, remake=remake, shared=shared)


def update_cp77(app, work, remake=False, shared=None):
    """Cyberpunk 2077 carries its own build, like build_app.build_cp77. No shared shader list yet."""
    _update_standalone_ns2('cp77', app, work, remake=remake, shared=shared)


def app_identity(app):
    """(game, version) of an app build_app.py made: the game by its executable, the version by its one set of modules."""
    if (app / 'Info.plist').is_file():
        raise BuildError(f'{app}: an iPhone / iPad app; this updates the Mac app only (build the iOS app again with build_app.py --platform ios)')
    try:
        info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    except (OSError, ValueError):
        raise BuildError(f'{app}: not an app (no readable Contents/Info.plist)') from None
    game = next((g for g, (_, _, executable) in APPS.items() if executable == info.get('CFBundleExecutable')), None)
    rewritten = app / 'Contents/Resources/totk/rewritten'
    versions = sorted(p.name for p in rewritten.iterdir() if p.is_dir()) if rewritten.is_dir() else []
    if not game or len(versions) != 1 or versions[0] not in VERSIONS or versions[0].startswith('botw') != (game == 'botw'):
        raise BuildError(f'{app}: not an app build_app.py made (expected Contents/MacOS/'
                         f'{" or ".join(executable for _, _, executable in APPS.values())} and one version in '
                         f'Contents/Resources/totk/rewritten, found {info.get("CFBundleExecutable")} and {versions})')
    return game, versions[0]


def runtime_chain():
    """The translation chain of this repository's runtime (DMSH_CHAIN)."""
    text = (build_app.GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: totk\b', text).group(1)   # the shared layer's line for the games built with games/totk


def runtime_key_rule():
    """The Switch 2 shader key rule of this repository's runtime (nvn_ctl.h NVN2_KEY_RULE)."""
    text = (build_app.GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_ctl.h').read_text()
    return re.search(r'#define NVN2_KEY_RULE "([^"]+)"\s*/\* game: totk\b', text).group(1)   # the line of the games built with games/totk


def check_seed_chain(res, chain, *, remake=False, key_rule=None):
    """The runtime warms up from the app's startup shader seed only when the seed is of its own translation chain
    (totk_shader_rt.m, nvn_mtl.m); with another, the first start would translate every shader as it is met. A new chain
    changes the seed's shaders, so the app needs a new seed: --seed makes it from the work folder (remake=True), or
    build_app.py does. A Switch 2 game's seed also names its shaders by the runtime's key rule (nvn_ctl.h NVN2_KEY_RULE,
    recorded as shader_key_rule by prepare_ns2_seed.py): under another rule (or none recorded, a seed before 2026-11-12)
    its keys name no shader the runtime asks for, so it is made again as for another chain. And it is made again when the
    game's translator (build_app.game_translator, its code) is not the one the seed records: a game whose own translator
    took a fix gets it in its seed's shaders, not only in those translated in play (2026-12-11). Returns whether the seed
    must be made again."""
    try:
        manifest = json.loads((res / 'build/shader-seed/seed-manifest.json').read_text())
        found = manifest['chain']
    except (OSError, ValueError, KeyError, TypeError):
        if remake:
            return True
        raise BuildError(f'{res}: no readable startup shader seed manifest; pass --seed to make one from the work folder, '
                         f'or do a full rebuild with build_app.py') from None
    if found != chain and not remake:
        raise BuildError(f'the app\'s startup shaders are of translation chain {found}, the runtime of this repository uses '
                         f'{chain}: the shaders changed, so the app needs a new seed. Pass --seed to make it from the work '
                         f'folder of the app\'s build (a few minutes, no game file or keys), or do a full rebuild with '
                         f'build_app.py; the app was not changed')
    rule = translator = None
    version = str(manifest.get('version'))
    ns2 = build_app.ns2_game(version)
    if ns2:
        rule = key_rule or runtime_key_rule()
        if manifest.get('shader_key_rule') != rule and not remake:
            raise BuildError(f'the app\'s startup shaders are named by shader key rule {manifest.get("shader_key_rule") or "(none recorded)"}, '
                             f'the runtime of this repository uses {rule}: their keys would name no shader the game sets. '
                             f'Pass --seed to make them again from the work folder of the app\'s build (no game file or '
                             f'keys), or do a full rebuild with build_app.py; the app was not changed')
        translator = build_app.game_translator_code(version)
        if manifest.get('translator_code_sha256') != translator and not remake:
            raise BuildError(f'the app\'s startup shaders were translated by translator {(manifest.get("translator_code_sha256") or "(none recorded)")[:12]}, '
                             f'this repository translates the game\'s shaders with {translator[:12]} '
                             f'({build_app.game_translator(build_app.GAME, version).relative_to(build_app.REPO)}): its fixes reach the '
                             f'seed only when it is made again. Pass --seed to make it again from the work folder of the app\'s '
                             f'build (no game file or keys), or do a full rebuild with build_app.py; the app was not changed')
        # Early Splatoon builds used zero-based clip depth. The key rule and translator
        # can both match while every vertex shader lacks the game's near-plane conversion.
        if version == 'splr' and manifest.get('nvn_depth_mode') != ns2['depth_mode']:
            if remake:
                return True
            raise BuildError("Splatoon Raiders needs a new shader seed for its NVN depth mode. "
                             "Pass --seed or rebuild the app with build_app.py")
    return (found != chain or (rule is not None and manifest.get('shader_key_rule') != rule)
            or (translator is not None and manifest.get('translator_code_sha256') != translator))


def check_work_files(tree, data, version):
    """The work folder's modules and RomFS are the app's (the game data folder names both), so a seed made from them is
    the app's seed. The RomFS by the SHA-256 its extraction verified (index.json) and its size: it is not hashed again."""
    _, modules = tables_modules(data / 'runtime-tables.bin')
    for name, digest in sorted(modules.items()):
        image = tree / f'rewritten/{version}/{name}.patched.bin'
        if not image.is_file() or sha256(image) != digest:
            raise BuildError(f'{image}: not the app\'s {name} module, so the work folder {tree.parent} cannot make its '
                             f'startup shaders (pass --work <the work folder of the app\'s build>)')
    check_work_romfs(tree, data, version, 'its startup shaders')


def check_work_romfs(tree, data, version, what):
    """The work folder's RomFS is the app's: the SHA-256 its extraction verified (index.json) and its size, as the game
    data folder names them (not hashed again)."""
    romfs, want = tree / f'extracted/{version}/romfs', config(data / 'romfs-config.txt')
    try:
        index = json.loads((romfs / 'index.json').read_text())
        same = (index.get('status') == 'pass' and index.get('romfs_sha256') == want['ROMFS_IMAGE_SHA256']
                and (romfs / 'romfs.bin').stat().st_size == int(want['ROMFS_IMAGE_SIZE']))
    except (OSError, ValueError, KeyError):
        same = False
    if not same:
        raise BuildError(f'{romfs}: not the RomFS of the app (or not extracted there), so the work folder {tree.parent} '
                         f'cannot make {what} (pass --work <the work folder of the app\'s build>)')


def prepare_ns2_overlays(tree, data, res, version, logs, env):
    """A Switch 2 game's larger-canvas heap overlays (build_app.NS2_OUTPUT_OVERLAYS) that the app lacks or has from another
    make_output_res_overlay.py, made from the work folder's RomFS once it is checked to be the app's: an express update
    gives an app packed before them its larger canvases (the NS2 Edition's 4K resolution, games/totk/runtime/tk2_canvas.h),
    as a full build would. The folders to place in the staged app (place_ns2_overlays); none when the app has them all."""
    sizes = build_app.NS2_OUTPUT_OVERLAYS.get(version, ())
    stale = set(check_overlays(res, version))
    have = res / f'extracted/{version}/romfs-patches-out'
    wanted = [size for size in sizes if size in stale or not (have / size / 'manifest.tsv').is_file()]
    if not wanted:
        return []
    try:
        check_work_romfs(tree, data, version, 'its heap overlays')
    except BuildError as error:   # the runtime then offers what the app's own overlays hold (tk2: up to 2560x1440)
        say(f'   heap overlays of the larger canvases ({", ".join(wanted)}) not made: {error}; the app keeps what it has')
        return []
    for size in wanted:
        run([env.get('PY', tree / '.venv/bin/python'), 'scripts/make_output_res_overlay.py', size, '--version', version],
            logs / f'output_res_overlay-{version}-{size}.log', cwd=tree, env=env)
    say(f'   heap overlays of the larger canvases ({", ".join(wanted)}): made from the work folder\'s RomFS')
    return [tree / f'extracted/{version}/romfs-patches-out' / size for size in wanted]


def place_ns2_overlays(res, version, made):
    """prepare_ns2_overlays' folders in the staged app, each replacing the app's folder of that size."""
    for folder in made:
        target = res / f'extracted/{version}/romfs-patches-out' / folder.name
        if target.exists():
            build_app.remove_tree(target)
        build_app.copy_tree(folder, target)


def prepare_ns2_romfs_patches(tree, data, res, version, logs, env):
    """A Switch 2 game's default RomFS patches (build_app.NS2_ROMFS_PATCHES: quick-menu capture timing and game-over
    flow) when an existing app lacks romfs-patches/manifest.tsv: an express update gives an app packed before them its
    romfs-patches without overwriting an existing (or custom --aspect) romfs-patches folder."""
    if version not in build_app.NS2_ROMFS_PATCHES:
        return None
    if (res / f'extracted/{version}/romfs-patches/manifest.tsv').is_file():
        return None
    try:
        check_work_romfs(tree, data, version, 'its RomFS patches')
    except BuildError as error:
        say(f'   RomFS patches (romfs-patches) not made: {error}; the app keeps what it has')
        return None
    run([env.get('PY', tree / '.venv/bin/python'), 'scripts/make_romfs_patches.py', '--version', version],
        logs / f'romfs_patches-{version}.log', cwd=tree, env=env)
    say('   RomFS patches (quick-menu capture timing, game-over retry): made from the work folder\'s RomFS')
    return tree / f'extracted/{version}/romfs-patches'


def place_ns2_romfs_patches(res, version, made):
    """prepare_ns2_romfs_patches' folder in the staged app."""
    if not made:
        return
    target = res / f'extracted/{version}/romfs-patches'
    if target.exists():
        build_app.remove_tree(target)
    build_app.copy_tree(made, target)


def prepare_tall_layouts(tree, data, res, version, logs, env, app):
    """The 16:10 UI layouts (build_app.TALL_LAYOUTS) of an app packed before them, made from the work folder's RomFS once it
    is checked to be the app's, or from the one the app carries (build_app.adopt_game_data: a clone, for a work folder that
    has none); the folder to place in the staged app, or None. Without them the app squeezes the UI at 16:10 as before."""
    name = build_app.TALL_LAYOUTS
    if version not in build_app.TALL_LAYOUT_VERSIONS or (res / f'extracted/{version}/{name}/live.tsv').is_file():
        return None
    folder = tree / f'extracted/{version}/romfs'
    try:
        if not (folder / 'romfs.bin').is_file() and not build_app.ns2_game(version):
            build_app.adopt_game_data(tree, app, version, folder, logs)
        check_work_romfs(tree, data, version, 'its 16:10 UI layouts')
    except BuildError as error:
        say(f'   16:10 UI layouts not made: {error}; the app squeezes its UI at 16:10 as before')
        return None
    for i, (script, arguments) in enumerate([('make_romfs_patches.py', []), *build_app.tall_layout_steps(tree, version)]):
        run([env.get('PY', tree / '.venv/bin/python'), f'scripts/{script}', *arguments, '--version', version],
            logs / f'tall_layouts-{version}-{i}.log', cwd=tree, env=env)
    say('   16:10 UI layouts: made from the app\'s RomFS')
    return tree / f'extracted/{version}/{name}'


def old_work_name(game):
    """The work folder an app that records none used, next to it (build_app.py before 31 October 2026)."""
    return {'totk': 'TOTK_build', 'botw': 'BotW_build'}.get(game, f'{APPS[game][2]}_build')


def seed_after_runtime(game):
    """A Switch 2 game's seed is translated by its game binary (build_app.step_shaders_ns2), so the runtime is made first;
    Tears of the Kingdom's and Breath of the Wild's are made by the shader tools alone, before it."""
    return build_app.ns2_game(game) is not None


def make_seed(tree, work, game, version, logs, env, shader_list=None, *, app=None):
    """A new startup shader seed from the work folder's RomFS and modules, as build_app.py makes it (steps 3/4), the
    libraries compiled ahead for it, and the tool step_warm_metal compiles them into Metal's cache with when it cannot.
    shader_list: the shared list whose variants it carries (newest_shader_list), else the work folder's copy. The
    translations made before are reused (build_app.step_shaders), so a few new variants cost only their own.
    app: its compiled libraries go into a work folder that has none first (adopt_app_libs), so only new shaders compile.
    Without a Metal compiler the seed is made as a full build makes it, its new shaders without a library (a warning that
    plan() gives first); the next update on a Mac with a compiler completes them (missing_shader_libs)."""
    say('making the startup shaders from the work folder\'s game files (no game file or keys)')
    ns2 = build_app.ns2_game(version)
    if ns2:   # every shader the game ships, translated by its new binary (prepare_ns2_seed.py)
        build_app.step_shaders_ns2(tree, ns2, logs, shader_list=shader_list)
    elif game == 'botw':
        build_app.step_shaders_botw(tree, work / 'botw', logs, version=version, shader_list=shader_list)
    else:
        build_app.step_shaders(tree, logs, version=version, shader_list=shader_list)
    if app is not None:
        adopt_app_libs(tree, app)
    build_app.step_shader_libs(tree, logs, version=version)
    build_app.build_warm_tool(tree, logs, env)


def app_shader_folder(app, name):
    """The app's build/<name> (shader-seed, shader-libs): the folder of its ShaderData bundle the link names, or None."""
    folder = (app / 'Contents/Resources/totk/build' / name).resolve()
    return folder if folder.is_dir() else None


def adopt_app_libs(tree, app):
    """The app's compiled shader libraries into a work folder that has none: they are the ones the app runs now, each
    named by its source's SHA-256, so step_shader_libs compiles only the shaders that have none yet."""
    libs, found = tree / 'build/shader-libs', app_shader_folder(app, 'shader-libs')
    if found and not libs.exists():
        build_app.copy_tree(found, libs)
        say(f'   the app\'s {sum(1 for _ in libs.glob("*.metallib")):,} compiled shader libraries taken into the work folder ({libs})')


def adopt_app_seed(tree, app, version):
    """The app's own startup shader seed into the work folder (an APFS clone), in place of any seed there, with its
    compiled libraries (adopt_app_libs): --shader-libs completes the libraries of the seed the app runs without
    translating it again, so the work folder needs no RomFS or modules. The seed is checked as a build checks it
    (build_app.check_seed: its manifest, chain and every file's SHA-256) before the shader data bundle is made from it."""
    found = app_shader_folder(app, 'shader-seed')
    if not found or not (found / 'seed-manifest.json').is_file():
        raise BuildError(f'{app}: no startup shader seed to complete the libraries of (pass --seed to make one from the '
                         'work folder)')
    seed = tree / f'build/shader-seed/{version}'
    if seed.exists() or seed.is_symlink():
        seed.unlink() if seed.is_symlink() else build_app.remove_tree(seed)
    seed.with_name(seed.name + '.verified.json').unlink(missing_ok=True)   # the identities of the seed it replaces
    seed.parent.mkdir(parents=True, exist_ok=True)
    build_app.copy_tree(found, seed)
    say(f'   the app\'s startup shader seed taken into the work folder ({seed})')
    adopt_app_libs(tree, app)


def missing_shader_libs(app, refused=frozenset()):
    """How many startup shaders of the app's seed have no compiled library in the app (a library is named by the SHA-256
    its .metal has in seed-manifest.json, build_app.shader_libs_of), or None without a readable seed manifest. Read from
    the app alone, nothing hashed, so plan() asks it before every update. A seed made without a Metal compiler
    (build_app.step_shader_libs) has such gaps, and the game compiles those shaders from source at a cold start: an app
    updated that way had libraries for 1,890 of the 17,884 shaders its warm-up loads (PR #2297, 2026-11-18); the
    Tears of the Kingdom, Breath of the Wild 1.9, Bananza and Pokopia apps here had none missing (2026-11-19).
    refused: the digests this Mac's compiler did not compile (build_app.refused_shader_libs), not counted: trying them
    again would send every express update through the completion for nothing."""
    seed = app_shader_folder(app, 'shader-seed')
    if seed is None:
        return None
    try:
        files = json.loads((seed / 'seed-manifest.json').read_text())['files']
        named = [digest for name, digest in files.items() if name.endswith('.metal')]
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return None
    libs = app_shader_folder(app, 'shader-libs')
    have = {p.stem for p in libs.glob('*.metallib')} if libs else set()
    return sum(1 for digest in set(named) if digest not in have and digest not in refused)


def no_compiler_warning(gaps):
    """What an update says when startup shaders are left without a compiled library for want of a Metal compiler."""
    return (f'WARNING: {gaps:,} startup shaders have no compiled library, and the game compiles them from source at its first '
            f'cold start: {build_app.NO_METAL_COMPILER}. The next update made with it compiles them')


def shared_list_games():
    """The games with a shared shader list on GitHub (shader_update.LISTS: Tears of the Kingdom, Breath of the Wild,
    Ocarina of Time); the others keep their seed and lists as before."""
    import shader_update
    return set(shader_update.LISTS)


def newest_shader_list(game, work, given=None):
    """The shared shader list an update brings the app up to (user 2026-11-17: "极速更新也要补新着色器（包含 检查着色器的
    功能）"): the game's newest on GitHub, the one the Launcher's Check shaders reads (shader_update.download), so an
    express update leaves nothing for that check to find. In a released Launcher (no network needed), offline, or when
    the download fails, the list of this code, with the reason in the log (shader_update.newest); given (--list) a file
    instead. Returns (file, where it came from)."""
    import shader_update
    if given:
        return Path(given).expanduser().resolve(), 'given with --list'
    folder = work / 'shader-list'
    folder.mkdir(parents=True, exist_ok=True)
    return shader_update.newest(game, folder)


def work_files_from_app(tree, app, version, logs):
    """The game files a seed is made from, put into the work folder from the app when the work folder lacks them
    (2026-11-17: scratch/build/botw19 held only the sources, its extracted files cleaned away as scratch may be, so the
    express update could not translate the 7 new shaders the list named). Only verified copies: a rewritten module whose
    SHA-256 is the one the app's game data names, the RomFS image by build_app.adopt_game_data (its verified size and
    SHA-256, as a full build takes it). With no library folder in the work folder, the app's compiled shader libraries go
    there too: they are the ones the app runs now, each named by its source's SHA-256, so only new shaders are compiled."""
    res = app / 'Contents/Resources/totk'
    try:
        _, modules = tables_modules(res / f'build/game-data/{version}/runtime-tables.bin')
        for name, digest in sorted(modules.items()):
            image = tree / f'rewritten/{version}/{name}.patched.bin'
            if image.is_file() and sha256(image) == digest:
                continue
            source = res / f'rewritten/{version}/{name}.patched.bin'
            if not source.is_file() or sha256(source) != digest:
                return   # can_translate says why the work folder cannot be used
            image.parent.mkdir(parents=True, exist_ok=True)
            image.unlink(missing_ok=True)
            clone(source, image)
            say(f'   the {name} module taken from the app into the work folder (the SHA-256 its game data names)')
        folder = tree / f'extracted/{version}/romfs'
        if build_app.romfs_mismatch(folder, VERSIONS[version], need_pass=True):
            build_app.adopt_game_data(tree, app, version, folder, logs)
        adopt_app_libs(tree, app)
    except (OSError, BuildError) as e:
        say(f'   the work folder\'s game files were not taken from the app: {e}')


def list_adds_shaders(app, version, tree, listfile, logs):
    """Whether the list names shaders the app's seed has no variant for, and the work folder can translate them (as
    shader_update.py update decides: the build's game files and the app's translation chain; files it lacks are taken
    from the app first, work_files_from_app). What it adds is said."""
    import shader_update
    try:
        found = shader_update.check(app, listfile)
    except Exception as e:   # an app the check cannot read, a list this code cannot parse: its shaders stay
        say(f'   the shader list was not compared with the app ({e}); its startup shaders stay as they are')
        return False
    say(f'   the list adds {found["new_shaders"]} shaders and {found["new_pipelines"]} pipelines to the app'
        + (f' ({found["waiting"]} more pipelines need those shaders)' if found['waiting'] else ''))
    if not found['new_shaders']:
        return False
    work_files_from_app(tree, app, version, logs)
    why_not = shader_update.can_translate(app, version, tree)
    if why_not:
        say(f'   the new shaders are left out: {why_not}; only the new pipelines are made')
        return False
    return True


def seed_corpus_behind(res, version):
    """Whether a Switch 2 app's startup seed was made before this repository read all the game's shader files
    (games/totk/scripts/ns2_shader_corpus.py CORPUS_RULES; the seed's inputs name the rule it was made with, none is 1)."""
    if build_app.ns2_game(version) is None:
        return False
    scripts = str(build_app.GAME / 'scripts')
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    from ns2_shader_corpus import corpus_rule
    try:
        made = json.loads((res / 'build/shader-seed/seed-manifest.json').read_text()).get('inputs', {}).get('corpus_rule', 1)
    except (OSError, ValueError, AttributeError):
        return False   # check_seed_chain says what is wrong with such a seed
    return made < corpus_rule(version)


def corpus_adds_shaders(app, version, tree, logs):
    """Whether an express update makes the app's startup seed again because this repository finds more of the game's
    shaders than it was made with (#2570: the nine of the movie upscaler in Tears of the Kingdom NS2, compiled at the
    first movie after every update, 27 s on an M6, 45 s on an M4 Max), and the work folder can (files it lacks are taken from
    the app first, work_files_from_app). Nothing is refused for it: without the files the app keeps the seed it has."""
    if not seed_corpus_behind(app / 'Contents/Resources/totk', version):
        return False
    work_files_from_app(tree, app, version, logs)
    try:
        check_work_files(tree, app / f'Contents/Resources/totk/build/game-data/{version}', version)
        if not (tree / f'extracted/{version}/elf/main.elf').is_file():   # the shaders in the game's own modules are read there
            raise BuildError(f'{tree}: no extracted/{version}/elf/main.elf')
    except (BuildError, OSError) as e:
        say(f'   shaders of the game that this code finds and the app\'s startup seed lacks are left out: {e}; '
            'a full rebuild with build_app.py brings them')
        return False
    say('   this code finds shaders of the game that the app\'s startup seed lacks: the seed is made again with them')
    return True


def replace_seed(tree, tmp, version, game, logs, bundle_id):
    """The new seed and its libraries in the app being assembled (tmp), as its shader data bundle, in place of the old
    ones (moved out of it and deleted in the background: 128,000 files)."""
    new_res = tmp / 'Contents/Resources/totk'
    for old in (new_res / 'build/shader-seed', new_res / 'build/shader-libs', tmp / f'Contents/Helpers/ShaderData-{version}.bundle'):
        if old.is_symlink():
            old.unlink()
        elif old.exists():
            aside = tmp.with_name(f'{tmp.name}.{old.name}.old')
            if aside.exists():
                build_app.remove_tree(aside)
            old.rename(aside)
            build_app.remove_in_background(aside)
    build_app.place_seed(tree, tmp, new_res, version, logs, game=game, bundle_id=bundle_id)


def migrate_shader_data(tmp, version, logs, work, bundle_id):
    """An app made before the shader data bundle (build_app.shader_bundle): its own seed and libraries become one, once
    (signed in the work folder, about a minute); later updates move it from app to app."""
    res = tmp / 'Contents/Resources/totk/build'
    bundle = work / f'build/shader-bundles/migrated/ShaderData-{version}.bundle'
    build_app.seal_shader_bundle(bundle, res / 'shader-seed', sorted((res / 'shader-libs').glob('*.metallib')), version, logs, bundle_id)
    (tmp / 'Contents/Helpers').mkdir(parents=True, exist_ok=True)
    bundle.rename(tmp / 'Contents/Helpers' / bundle.name)   # the seed's pipelines-* stay out: mac_pipelines makes build/pipelines
    build_app.link_shader_data(tmp, tmp / 'Contents/Resources/totk', bundle.name)


def config(path):
    """A game data "KEY VALUE" file (games/totk/runtime/game_data.c)."""
    return dict(line.split(' ', 1) for line in path.read_text().splitlines() if line and not line.startswith('#'))


def tables_modules(path):
    """(version, {module: SHA-256}) from runtime-tables.bin (the layout of games/totk/runtime/loader.c load_tables)."""
    data = path.read_bytes()
    magic, version, count = struct.unpack_from('<8s8sI', data)
    if magic != b'TOTKTAB1':
        raise BuildError(f'{path}: not a runtime tables file')
    modules = {}
    for i in range(count):
        name, digest = struct.unpack_from('<16s72s', data, 64 + 208 * i)
        modules[name.rstrip(b'\0').decode()] = digest.rstrip(b'\0').decode()
    return version.rstrip(b'\0').decode(), modules


def check_game_data(data, res, version):
    """The game data folder describes the app's own game files: the tables name the SHA-256 of the app's modules, the
    RomFS (and add-on content) configuration that of the app's indexes, the fonts list that of the app's fonts. The runtime
    checks each at start; checked here too, so that a folder of another build stops this before the app is touched."""
    found, modules = tables_modules(data / 'runtime-tables.bin')
    if found != version:
        raise BuildError(f'{data}: game data of version {found}, the app is {version}')
    for name, digest in sorted(modules.items()):
        image = res / f'rewritten/{version}/{name}.patched.bin'
        if not image.is_file() or sha256(image) != digest:
            raise BuildError(f'{data}: made from other code modules than the app\'s ({name}); a full rebuild with '
                             f'build_app.py is required, which rewrites the game\'s code modules')
    if sha256(res / f'extracted/{version}/romfs/runtime-index.bin') != config(data / 'romfs-config.txt')['ROMFS_INDEX_SHA256']:
        raise BuildError(f'{data}: made for another RomFS index than the app\'s; a full rebuild with build_app.py is required')
    fonts = config(data / 'shared-fonts.txt')
    for i in range(6):
        font = res / 'extracted/firmware/shared-fonts' / fonts[f'FONT{i}_FILE']
        if not font.is_file() or sha256(font) != fonts[f'FONT{i}_SHA256']:
            raise BuildError(f'{data}: made for other shared fonts than the app\'s ({font.name}); a full rebuild with '
                             f'build_app.py is required')
    if version.startswith('botw') or (data / 'aoc-config.txt').is_file():   # Bananza's: only an app with add-ons has it
        aoc = config(data / 'aoc-config.txt')
        mask = int(aoc['AOC_PRESENT_MASK'])
        for index in (i + 1 for i in range(mask.bit_length()) if mask >> i & 1):
            if sha256(res / f'extracted/{version}/aoc/{index}/runtime-index.bin') != aoc[f'AOC{index}_INDEX_SHA256']:
                raise BuildError(f'{data}: made for other add-on content than the app\'s (volume {index}); a full rebuild '
                                 f'with build_app.py is required')


def check_overlays(res, version):
    """The picture-size RomFS overlays (romfs-patches-out/<size>/overlay.json) whose recorded script_sha256 is not this
    repository's make_output_res_overlay.py: those update_runtime.py cannot renew, only a full rebuild can (#1182)."""
    script = build_app.REPO / 'games/totk/scripts/make_output_res_overlay.py'
    want = sha256(script) if script.is_file() else None
    stale = []
    for record in sorted((res / f'extracted/{version}/romfs-patches-out').glob('*/overlay.json')):
        try:
            found = json.loads(record.read_text()).get('script_sha256')
        except (OSError, ValueError):
            found = None
        if want is None or found != want:
            stale.append(record.parent.name)
    return stale


def rewriter_sha256():
    """The SHA-256 of this repository's rewriter, as patch_nso.py records itself in build_src.sha256."""
    return sha256(build_app.GAME / 'third_party/d2r/patch_nso.py')


def check_rewriter(data, res, version, want):
    """The app's code modules are what this repository's rewriter makes. They are when they are the rewrites this
    repository pins (expected-<version>.json rewritten_sha256), whatever build_src.sha256 says: build_app.py does not run
    the rewriter again for modules that already match those, so its record can name an older patch_nso.py whose output for
    this version is byte for byte the same (a038e6b changed patch_nso.py for Breath of the Wild 1.9.0 only). Modules that
    are not the pinned ones (a --mod build) are judged by the rewriter that made them (rewriter.txt in the game data,
    written by prepare_runtime.py from build_src.sha256): another one may have put other gates into the code, or left out
    fixes that moved from the runtime into the rewriter (Breath of the Wild 1.9.0's job-queue spin wait, a038e6b /
    470aa5f), and this runtime would not know. Such an app needs build_app.py, which rewrites the modules."""
    pinned = VERSIONS[version].get('rewritten_sha256') or {}
    if pinned and all(sha256(res / f'rewritten/{version}/{name}') == digest for name, digest in pinned.items()):
        return
    try:
        found = config(data / 'rewriter.txt')['REWRITER_SHA256']
    except (OSError, ValueError, KeyError):
        raise BuildError(f'{data}: the app\'s code modules are not the rewrites this repository pins for '
                         f'{VERSIONS[version]["display_version"]}, and there is no record of the rewriter that made them '
                         f'(rewriter.txt); a full rebuild with build_app.py is required') from None
    if found != want:
        raise BuildError(f'the app\'s code modules are not the rewrites this repository pins for '
                         f'{VERSIONS[version]["display_version"]} (a build with a mod\'s code patches?), and another '
                         f'patch_nso.py ({found[:12]}…) than this repository\'s ({want[:12]}…) made them: this runtime may '
                         f'rely on gates or fixes those modules lack. A full rebuild with build_app.py is required, which '
                         f'rewrites the modules; the app was not changed')


def probe_runtime(tree, tmp, version, logs):
    """The new runtime against the app's own game files, before anything is replaced: the loader probe (loader.c probe)
    reads the game data, maps the modules and checks their SHA-256, links them and calls across them, with no window, GPU
    or file written. Run from outside the .partial bundle (build_app.run_outside_bundle): started inside it, macOS first
    checked the whole new bundle, 237 of the probe's 238 s and half of every update (2026-11-03)."""
    res, log = tmp / 'Contents/Resources/totk', logs / 'runtime-probe.log'
    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'DM_'))}
    with build_app.run_outside_bundle(res / 'build/totk-native', res / 'build/runtime-probe', tree / 'build/outside-bundle') as program:
        r = subprocess.run([program, f'rewritten/{version}', 'probe'], cwd=res, env=env, capture_output=True,
                           text=True, timeout=600)
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text(r.stdout + r.stderr)
    if r.returncode or '"status":"pass"' not in r.stdout:
        last = (r.stderr.strip().splitlines() or r.stdout.strip().splitlines() or ['no output'])[-1]
        raise BuildError(f'the new runtime does not load the app\'s game files ({last}; {log}); the app was not changed')


def staged_state(tmp):
    """What is there when the staged app has no Info.plist: whether it is, what its Contents holds, whether the installed
    app still has its Info.plist, and the other processes naming the app. A player's express update of Tears of the
    Kingdom NS2 (2026-12-14, Launcher 1.2.5) found it gone about a second after the clone, and nothing in its log said
    why."""
    app = tmp.with_name(tmp.name.removesuffix('.partial'))

    def entries(folder):
        try:
            return ', '.join(sorted(p.name for p in folder.iterdir())[:20]) or 'empty'
        except OSError as error:
            return f'unreadable ({error.strerror})'
    try:
        listed = subprocess.run(['/bin/ps', '-Ao', 'pid=,command='], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.TimeoutExpired):
        listed = ''
    others = [line.strip()[:240] for line in listed.splitlines()
              if app.name in line and line.split(None, 1)[0] != str(os.getpid())]
    contents = tmp / 'Contents'
    return (f'{tmp.name} {"is there" if tmp.is_dir() else "is gone"}; Contents: '
            f'{entries(contents) if contents.is_dir() else "none"}; the installed app\'s Info.plist '
            f'{"is there" if (app / "Contents/Info.plist").is_file() else "is gone too"}; other processes naming '
            f'{app.name}: {"; ".join(others) or "none"}')


def record_commit(tmp, work, *, native_5k=None, game=None, version=None):
    """The commit this runtime is built from, in the app's Info.plist: MNGSourceCommit (build_app.source_commit) for
    the HUD, which would otherwise keep showing the commit of the app's first build; and where the Update page's update
    finds the checkout, the work folder and the Python (build_app.record_update_source), so an app made before those were
    recorded updates itself from then on."""
    path = tmp / 'Contents/Info.plist'
    if not path.is_file():   # 2026-12-14, a player's express update: gone a second after the clone, the log said not why
        raise BuildError(f'{path} is missing right after the installed app was cloned there: {staged_state(tmp)}')
    info = plistlib.loads(path.read_bytes())
    commit = build_app.source_commit()
    if commit:
        info['MNGSourceCommit'] = commit
    else:
        info.pop('MNGSourceCommit', None)
    build_app.record_launcher_version(info)   # the Launcher of this update, beside the commit in the HUD's build line
    build_app.record_update_source(info, work)
    info['NSPrefersDisplaySafeAreaCompatibilityMode'] = False   # full screen around the notch (build_app.py's Info.plist; PR #2281)
    folder = os.environ.get('MNG_CONTRIB_FOLDER')   # build_app.contrib_folder: MNG Launcher keeps it outside its codes, which
    if folder and 'MNGContributionFolder' in info:   # come and go (launcher/bundled_job.py); the files go along with the update
        info['MNGContributionFolder'] = folder       # (tools/builder_jobs/old_sources.py bring)
    if native_5k is None:
        info.pop('MNGNative5K', None)
    else:
        info['MNGNative5K'] = native_5k
    if version is not None:
        info['CFBundleLocalizations'] = build_app.bundle_localizations(version)
    build_app.record_controller_access(info, game)
    path.write_bytes(build_app.app_info.dumps(info))


def renew_open_fonts(folder):
    """The open-source fonts of a work folder, or of the app being put together, made again when an older build made them
    without the button icons and too large for a game's font engine (tools/deps/open_fonts.py compact): an update takes the
    fonts it finds, so Mario Kart 8 Deluxe would go on ending at its start (the website's reports 434-439)."""
    from tools.deps import DepsError
    from tools.deps.open_fonts import renew
    try:
        if renew(folder):
            say('   the open-source system fonts were made again, with button icons')
    except (DepsError, OSError) as e:
        raise BuildError(f'the open-source system fonts could not be made again: {e}') from None


def game_data(tree, res, version, logs, env):
    """The app's game data folder, or else one made once from the work folder (an app made before the folder existed)."""
    installed = res / f'build/game-data/{version}'
    if all((installed / name).is_file() for name in build_app.game_data_files(version)):
        return installed
    say('the app has no game data folder yet (it was made before the game binary read one): making it from the work folder')
    try:
        build_app.make_game_data(tree, version, logs, env)   # make game-data-<version>'s steps, without make
    except BuildError as e:
        raise BuildError(f'the work folder {tree.parent} does not hold the files the build of this app extracted, so the game '
                         f'data folder cannot be made once (pass --work <the work folder of that build>, or do a full '
                         f'rebuild with build_app.py); make said: {str(e).splitlines()[0]}') from None
    return tree / f'build/game-data/{version}'


def prepare_vr_render_overlay(tree, res, data, version, logs, env):
    """Build the exact TotK eye-capacity heap from matching verified RomFS inputs."""
    if version != 'v143':
        raise BuildError('--vr updates currently require Tears of the Kingdom 1.4.3')
    romfs = tree / 'extracted/v143/romfs'
    try:
        index = json.loads((romfs / 'index.json').read_text())
        config_data = config(data / 'romfs-config.txt')
        valid = (index.get('status') == 'pass' and index.get('romfs_sha256') == config_data['ROMFS_IMAGE_SHA256']
                 and (romfs / 'romfs.bin').stat().st_size == int(config_data['ROMFS_IMAGE_SIZE']))
    except (OSError, ValueError, KeyError):
        valid = False
    if not valid:
        raise BuildError('--vr needs the matching verified RomFS index and image in the work folder; use the original build workspace')
    run([env.get('PY', tree / '.venv/bin/python'), 'scripts/make_output_res_overlay.py', '4096x4416',   # Python 3.14 (#2099)
         '--scene', '4096x4416', '--version', version], logs / 'vr-render-overlay.log', cwd=tree, env=env)
    return tree / 'extracted/v143/romfs-patches-out/4096x4416-scene-4096x4416'


def prepare_native_5k(tree, res, data, version, logs, preference):
    """Prepare a canvas upgrade from the matching cached game files, before touching the installed app.
    Existing 5K apps keep their capability on smaller Macs. A recorded or requested False takes priority."""
    if version in ('botw160', 'botw190', 'bw2'):   # bw2, the NS2 Edition: 4K always, 5K with the mark (bw2_canvas.h)
        folder = res / f'extracted/{version}'
        present = (folder / 'native-5k').is_file()
        enabled = preference if preference is not None else present or build_app.native_5k_default()
        if not enabled:
            return ('remove' if preference is False else 'keep'), None
        if present and (folder / 'native-4k').is_file():
            return 'keep', None
        # BotW's verified code owns these heaps; no RomFS heap overlays to generate.
        made = logs / 'native-5k-markers'
        made.mkdir(parents=True, exist_ok=True)
        (made / 'native-4k').write_text('3840x2160\n')
        (made / 'native-5k').write_text('5120x2880\n')
        say('   native 5K: enabling the code-owned 4K/5K canvases and heaps; saved resolution is kept')
        return 'add', made
    if version not in ('v143', 'tk2'):
        return 'keep', None
    overlays = res / f'extracted/{version}/romfs-patches-out'
    present = (overlays / ('5120x2880/manifest.tsv' if version == 'tk2' else '5120x2880-scene-5120x2880/manifest.tsv')).is_file()
    enabled = preference if preference is not None else present or build_app.native_5k_default()
    if not enabled:
        return ('remove' if preference is False else 'keep'), None
    if present:
        return 'keep', None
    try:
        if version == 'tk2':
            check_work_romfs(tree, data, version, 'native 5K')   # RomFS size and verified index must match this app
        else:
            check_work_files(tree, data, version)   # modules, RomFS size and the verified index must match this app
        for record in overlays.glob('*/overlay.json'):
            if json.loads(record.read_text()).get('heapdef'):
                raise BuildError('the app has modded heap overlays; rebuild with the same --mod and --native-5k')
    except (BuildError, OSError, ValueError, KeyError) as error:
        if preference is True:
            raise BuildError(f'cannot add native 5K from this work folder: {error}; rebuild with build_app.py --native-5k') from error
        say(f'   native 5K was not added: {error}; kept the installed canvas. Rebuild with build_app.py to add it')
        return 'keep', None
    made = logs / 'native-5k-overlays'
    if made.exists():
        build_app.remove_tree(made)
    overlay_args = [['5120x2880']] if version == 'tk2' else build_app.large_output_overlay_args(native_5k=True)
    for i, args in enumerate(overlay_args):
        run([tree / '.venv/bin/python', 'scripts/make_output_res_overlay.py', *args,
             '--version', version, '--output-root', made], logs / f'native-5k-overlay-{i}.log', cwd=tree)
    say('   native 5K: adding the ' + ('5K' if version == 'tk2' else '4K/5K')
        + ' canvas resources from the verified build cache; saved resolution is kept')
    return 'add', made


def replace_native_5k(res, action, made, version='v143'):
    """Only the staged app changes; explicit disabling drops 5K while retaining its 4K resources."""
    if version in ('botw160', 'botw190', 'bw2'):   # bw2, the NS2 Edition: 4K always, 5K with the mark (bw2_canvas.h)
        folder = res / f'extracted/{version}'
        if action == 'remove':
            (folder / 'native-5k').unlink(missing_ok=True)
        elif action == 'add':
            for name in ('native-4k', 'native-5k'):
                clone(made / name, folder / name)
        return
    overlays = res / f'extracted/{version}/romfs-patches-out'
    if action == 'remove':
        for folder in overlays.glob('5120x2880*'):
            build_app.remove_tree(folder)
    elif action == 'add':
        overlays.mkdir(parents=True, exist_ok=True)
        for folder in made.iterdir():
            target = overlays / folder.name
            if target.exists():
                build_app.remove_tree(target)
            build_app.copy_tree(folder, target)


def oot_update_blocker(folder, app=None, remake=False):
    """Why Ocarina of Time's update cannot run with this work folder ('' when it can)."""
    module = _standalone_ns2_module('oot')
    return module.update_blocker(folder, module.shader_mode(app) if app is not None else 'full', remake=remake, app=app)


def fefw_update_blocker(folder, app=None, remake=False):
    """Why Fire Emblem: Fortune's Weave's update cannot run with this work folder ('' when it can)."""
    module = _standalone_ns2_module('fefw')
    return module.update_blocker(folder, module.shader_mode(app) if app is not None else 'full', remake=remake, app=app)


def cp77_update_blocker(folder, app=None, remake=False):
    """Why Cyberpunk 2077's update cannot run with this work folder ('' when it can)."""
    module = _standalone_ns2_module('cp77')
    return module.update_blocker(folder, module.shader_mode(app) if app is not None else 'full', remake=remake)


def plan(app, work=None):
    """Which of the three updates the app needs, found by the checks main() makes before it touches anything, and nothing
    is changed (--plan; MNG Launcher runs the fastest that fits, user 2026-11-12: "不要用最慢的形式打包"):
      express  update_runtime.py "<app>"         no game files or keys
      fast     update_runtime.py "<app>" --seed  new startup shaders from the work folder's files
      full     build_app.py with the game files and keys
      error    the app records a work folder on a disk that is not connected, or an Ocarina of Time app on a Mac
               without Xcode's Metal compiler (reason says what to do)
    with the reason in words, the game, its version and the work folder."""
    app = Path(app).expanduser().resolve()
    def result(kind, reason, **extra):
        return {'app': str(app), 'kind': kind, 'reason': reason, **extra}
    try:
        info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    except (OSError, ValueError):
        return result('full', f'{app.name} is not a Mac app (no readable Contents/Info.plist)')
    def work_folder(name):
        return (Path(work).expanduser().resolve(), 'given') if work else build_app.recorded_work_folder(app, name)
    game = standalone_game(app)
    if game:
        folder, why = (Path(work).expanduser().resolve(), 'given') if work else build_app.default_work(app, game)
        module = standalone_module(game)
        if game == 'dread':
            from package_dread import blocker
            problem = blocker(app, folder)
            version = info.get('MNGDreadVersion', 'v210')
        elif game in BUILD_PY_PORTS:   # games/<game>/build.py: the work folder's prepared game data, fonts and Python
            problem = module.blocker(app, folder)
            if game == 'odyssey':   # the game's version is Resources/game-version.txt (scripts/extract_app_icon.py)
                try:
                    info['CFBundleShortVersionString'] = (app/'Contents/Resources/game-version.txt').read_text().strip()
                except OSError:
                    pass
            version = PORT_VERSIONS.get(game, {}).get(info.get('CFBundleShortVersionString'), 'v0')
        else:
            problem = module.blocker(app)
            version = 'v0'
        return result('full' if problem else 'express', problem or 'verified game and shader inputs match',
                      game=game, version=version, display_version=info.get('CFBundleShortVersionString'), work=str(folder), work_why=why)
    port_game = 'oot' if ocarina_app(app) else ('fefw' if fefw_app(app) else ('cp77' if cp77_app(app) else None))
    if port_game:
        port_info = {
            'oot': ('Ocarina of Time', 'OcarinaOfTime_build', oot_update_blocker),
            'fefw': ("Fire Emblem: Fortune's Weave", 'FortunesWeave_build', fefw_update_blocker),
            'cp77': ('Cyberpunk 2077', 'Cyberpunk2077_build', cp77_update_blocker),
        }[port_game]
        port_title, fallback_work, blocker_fn = port_info
        try:
            folder, why = work_folder(fallback_work)
        except BuildError as e:
            return result('error', str(e), game=port_game)
        # its update compiles shader libraries with Xcode's Metal compiler (build_shader_libs.py stops without it), which
        # the command line tools alone do not have: said here, so no update starts that would stop there (user 2026-11-17)
        if build_app.metal_compiler() is None:
            return result('error', f"{port_title} compiles its shaders with Xcode's Metal compiler: install the full Xcode "
                          'and its Metal toolchain (Xcode > Settings > Components > Metal Toolchain, or xcodebuild '
                          '-downloadComponent MetalToolchain)', game=port_game, work=str(folder), work_why=why)
        blocker = blocker_fn(folder, app)
        if blocker and not blocker_fn(folder, app, remake=True):
            return result('fast', f'{port_title}: the startup shaders are of another translation chain or translator: every shader '
                          'is translated again from the work folder (no game files or keys)', game=port_game, work=str(folder), work_why=why)
        if blocker:
            return result('full', f'{port_title}: {blocker}', game=port_game, work=str(folder), work_why=why)
        return result('express', f"{port_title}: its shaders are of this repository's translation chain and its modules this repository's rewrites",
                      game=port_game, work=str(folder), work_why=why)
    try:
        game, version = app_identity(app)
    except BuildError as e:
        return result('full', str(e))
    shown = dict(game=game, version=version, display_version=VERSIONS[version]['display_version'])
    try:
        folder, why = work_folder(old_work_name(game))
    except BuildError as e:
        return result('error', str(e), **shown)
    shown.update(work=str(folder), work_why=why)
    res = app / 'Contents/Resources/totk'
    data = res / f'build/game-data/{version}'
    if not all((data / name).is_file() for name in build_app.game_data_files(version)):
        if not (folder / f'totk/extracted/{version}').is_dir():
            return result('full', 'the app has no game data folder and its work folder holds no files of its build to make one', **shown)
        if check_seed_chain(res, runtime_chain(), remake=True):   # such an app is an old one: reports 2048 and 2049 (2026-12-28)
            return result('fast', 'the app has no game data folder yet and its startup shaders are of another translation chain: '
                                  'both are made from the work folder', **shown)
        return result('express', 'the app has no game data folder yet: the express update makes it once from the work folder', **shown)
    try:
        check_game_data(data, res, version)
        check_rewriter(data, res, version, rewriter_sha256())
    except BuildError as e:
        return result('full', str(e), **shown)
    if check_seed_chain(res, runtime_chain(), remake=True):
        try:
            check_work_files(folder / 'totk', data, version)
        except BuildError as e:
            return result('full', f'the startup shaders must be made again and the work folder cannot: {e}', **shown)
        reason = 'the startup shaders do not match the runtime’s translation settings and will be rebuilt from the work folder'
        if build_app.metal_compiler() is None:   # said before the update starts (the update itself only warns)
            reason += f'; without a Metal compiler their compiled libraries are left out ({build_app.NO_METAL_COMPILER})'
        return result('fast', reason, **shown)
    reason = 'the code modules, game data and startup shaders fit this repository: only the runtime is rebuilt'
    if seed_corpus_behind(res, version):
        reason += '; shaders of the game its startup seed lacks are added when the work folder has the game files'
    compiler = build_app.metal_compiler()
    gaps = missing_shader_libs(app, build_app.refused_shader_libs(folder / 'totk', compiler[1]) if compiler else frozenset())
    if gaps:   # main(): an express update completes them with a compiler at hand (after PR #2297)
        reason += (f'; {gaps:,} startup shaders have no compiled library, which it compiles' if compiler
                   else f'; {gaps:,} startup shaders have no compiled library and stay so: {build_app.NO_METAL_COMPILER}')
    return result('express', reason, **shown, shader_lib_gaps=gaps or 0)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('app', type=Path, help='the app build_app.py made (Tears of the Kingdom.app, Breath of the Wild.app)')
    ap.add_argument('--work', type=Path, help='work folder to build in (default: the one the app records, MNGWorkFolder; an app '
                                              'that records none: TOTK_build, BotW_build or OcarinaOfTime_build next to it); an '
                                              'app made before the game data folder existed, and --seed, need the one of its build')
    ap.add_argument('--plan', action='store_true', help='print which update the app needs (express, fast or full) as JSON, '
                                                        'and change nothing')
    ap.add_argument('--vr', action='store_true', help='prepare TotK 1.4.3 exact VR render targets from its verified build inputs')
    ap.add_argument('--seed', action='store_true', help='also make the startup shaders again from the work folder\'s RomFS and '
                                                        'modules (no game file or keys), as needed when the translation chain changed')
    ap.add_argument('--shader-libs', action='store_true',
                    help='complete the compiled shader libraries of the app\'s own startup seed: the seed and its libraries '
                         'are taken into the work folder, only the shaders without one are compiled (Xcode\'s Metal '
                         'toolchain; an error without it), and the shader data and the pipeline archive are made again. '
                         'Needs no RomFS or modules in the work folder; the seed must be of the runtime\'s chain (else --seed)')
    ap.add_argument('--list', type=Path, help='the shared shader list to bring the app up to (default: the game\'s newest on '
                                              'GitHub, else this repository\'s copy)')
    ap.add_argument('--native-5k', action=argparse.BooleanOptionalAction, default=None,
                    help='Mac TOTK 1.4.3 / NS2 and BotW 1.6.0 / 1.9.0 / NS2: include/omit 5K; without a recorded choice, include it on 32 GB-plus Macs '
                         'when the matching verified build cache is available. Saved resolution is not changed')
    ap.add_argument('--code-mod', type=Path, metavar='FOLDER',
                    help='Ocarina of Time: make main again with the code patches of FOLDER (its exefs/), as a full build '
                         'with --mod does; the rest is the express update (MNG Launcher: the code mods switched on changed)')
    ap.add_argument('--no-code-mod', action='store_true', help='Ocarina of Time: make main again from the retail module '
                                                               '(the code mods were switched off)')
    ap.add_argument('--code-only', action='store_true', help='with --code-mod / --no-code-mod: only main and the App files '
                                                             'that carry it (a few minutes, the game closed only for this); '
                                                             'the express update when the App is not the work folder\'s')
    ap.add_argument('--stage', action='store_true', help='with --code-only: only main rewritten and checked in the work '
                                                         'folder, while the game plays; the App is not touched')
    args = ap.parse_args(argv)
    if (args.code_mod or args.no_code_mod) and (args.plan or args.code_mod and args.no_code_mod):
        raise BuildError('--code-mod and --no-code-mod are an update of their own: one of them, without --plan')
    if args.plan:
        print(json.dumps(plan(args.app, args.work), ensure_ascii=False))
        return
    app = args.app.expanduser().resolve()
    if args.code_only and not (args.code_mod or args.no_code_mod):
        raise BuildError('--code-only goes with --code-mod or --no-code-mod')
    if args.stage and not args.code_only:
        raise BuildError('--stage goes with --code-only')
    if (args.code_mod or args.no_code_mod) and not ocarina_app(app):
        raise BuildError('--code-mod and --no-code-mod are for Ocarina of Time (its build is the one that merges code mods)')
    game = standalone_game(app)
    if game:
        if args.seed or args.shader_libs or args.vr or args.native_5k is not None:
            raise BuildError(f'{game}: these options require a full build')
        work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else build_app.default_work(app, game)
        say(f'work folder {work} ({why})')
        module = standalone_module(game)
        renew_open_fonts(work)
        try:
            with build_app.port_errors():   # its ERROR line, a failed command's too (TMNT's report 1181 named no reason)
                return module.update(app, work)
        except getattr(module, 'BuildError', BuildError) as error:   # Dread's own, which is not a ValueError
            raise BuildError(str(error)) from error
    port_game = 'oot' if ocarina_app(app) else ('fefw' if fefw_app(app) else ('cp77' if cp77_app(app) else None))
    if port_game:
        port_title, fallback_work = {
            'oot': ('Ocarina of Time', 'OcarinaOfTime_build'),
            'fefw': ("Fire Emblem: Fortune's Weave", 'FortunesWeave_build'),
            'cp77': ('Cyberpunk 2077', 'Cyberpunk2077_build'),
        }[port_game]
        if args.native_5k or args.shader_libs:
            raise BuildError(f'{port_title}: --native-5k and --shader-libs are not supported (its update compiles its shader '
                             'libraries itself)')
        work, why = (args.work.expanduser().resolve(), 'given with --work') if args.work else build_app.recorded_work_folder(app, fallback_work)
        say(f'work folder {work} ({why})')
        if port_game == 'oot' and args.code_only:   # no shaders and no network: only main and the App's code files
            return update_ocarina(app, work, mod=args.code_mod, code_only=True, stage=args.stage)
        renew_open_fonts(work)
        if port_game == 'cp77':   # no shared list yet (shader_update.LISTS); the build records an empty one
            return update_cp77(app, work, remake=args.seed, shared=args.list)
        listfile, where = newest_shader_list(port_game, work, args.list)
        say(f'shader list: {listfile} ({where})')
        if port_game == 'oot':
            return update_ocarina(app, work, remake=args.seed, shared=listfile,
                                  code=bool(args.code_mod or args.no_code_mod), mod=args.code_mod,
                                  code_only=args.code_only)
        return update_fefw(app, work, remake=args.seed, shared=listfile)
    game, version = app_identity(app)
    if args.native_5k is not None and version not in ('v143', 'tk2', 'botw160', 'botw190', 'bw2'):
        raise BuildError('--native-5k / --no-native-5k needs Tears of the Kingdom 1.4.3 / NS2 or Breath of the Wild 1.6.0 / 1.9.0 / NS2 on Mac')
    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    preference = args.native_5k if args.native_5k is not None else info.get('MNGNative5K')
    if preference is not None and type(preference) is not bool:
        raise BuildError('MNGNative5K must be a boolean (or absent for automatic selection)')
    if args.seed and args.shader_libs:
        raise BuildError('--seed already compiles the libraries of the seed it makes; pass one of --seed / --shader-libs')
    stale = check_seed_chain(app / 'Contents/Resources/totk', runtime_chain(), remake=args.seed)
    compiler = build_app.metal_compiler()
    if args.shader_libs and not compiler:   # before anything is built: the libraries are what it is for
        raise BuildError(f'{build_app.NO_METAL_COMPILER}; the app was not changed')
    work, why = ((args.work.expanduser().resolve(), 'given with --work') if args.work
                 else build_app.recorded_work_folder(app, old_work_name(game)))
    py = build_app.prerequisites(args)
    logs = work / 'logs'
    env = dict(os.environ, PATH=os.pathsep.join(build_app.TOOL_PATHS + [os.environ.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')]))
    if game == 'botw':   # the game's own shared shader list (build_app.py main)
        env['SHADER_LIST'] = '../botw/assets/shader_list.tsv'
    t0 = time.time()
    say(f'{APPS[game][0]} {VERSIONS[version]["display_version"]}: {app}; work folder {work} ({why})')
    tree = build_app.prepare_work(work, py, logs)
    res = app / 'Contents/Resources/totk'
    data = game_data(tree, res, version, logs, env)
    check_game_data(data, res, version)
    check_rewriter(data, res, version, rewriter_sha256())
    canvas_action, canvas_source = prepare_native_5k(tree, res, data, version, logs, preference)
    vr_overlay = prepare_vr_render_overlay(tree, res, data, version, logs, env) if args.vr else None
    stale_overlays = check_overlays(res, version)
    if canvas_action == 'add':   # renewed overlays are no longer stale; smaller overlays stay as they were
        renewed = {folder.name for folder in canvas_source.iterdir()} if canvas_source and canvas_source.is_dir() else set()
        stale_overlays = [name for name in stale_overlays if name not in renewed]
    elif canvas_action == 'remove':
        stale_overlays = [name for name in stale_overlays if not name.startswith('5120x2880')]
    ns2_overlays = prepare_ns2_overlays(tree, data, res, version, logs, env)   # a Switch 2 game's: made again here
    ns2_patches = prepare_ns2_romfs_patches(tree, data, res, version, logs, env)
    stale_overlays = [name for name in stale_overlays if name not in {folder.name for folder in ns2_overlays}]
    tall_layouts = prepare_tall_layouts(tree, data, res, version, logs, env, app)   # an app packed before the 16:10 UI layouts
    if stale_overlays:
        say(f'   the app\'s picture-size RomFS overlays ({", ".join(stale_overlays)}) were made by another '
            f'make_output_res_overlay.py than this repository\'s: the runtime is updated, but only a full rebuild with '
            f'build_app.py renews those overlays (after PR #1222)')
    else:
        say('   the app\'s code modules are this repository\'s rewrites, its game data matches its game files and its '
            'picture-size overlays its make_output_res_overlay.py: updating the runtime is enough for those. The other '
            'RomFS patches the build made (romfs-patches) keep no record to check here: after changes to them, rebuild')
    if args.seed:
        check_work_files(tree, data, version)
        if not stale:
            say('   the app\'s startup shaders are of this runtime\'s translation chain and key rule; making them again as asked (--seed)')
    # the newest shared list (what Check shaders compares with): its new shaders translated, its pipelines made
    listfile, where = newest_shader_list(game, work, args.list) if game in shared_list_games() else (None, '')
    if listfile:
        say(f'   shader list: {listfile} ({where})')
    # --shader-libs, or the gaps above with a compiler: the app's own seed with its libraries completed (a new shader data
    # bundle, as a new seed makes). A list with new shaders makes a new seed instead, which takes the app's libraries and
    # compiles every shader still without one (make_seed), gaps included.
    translate = args.seed or args.shader_libs or bool(listfile and list_adds_shaders(app, version, tree, listfile, logs))
    translate = translate or corpus_adds_shaders(app, version, tree, logs)   # more of a Switch 2 game's files read than its seed was made with
    # startup shaders of the app's seed without a compiled library (a seed made without a compiler), less those this
    # compiler refused before: an express update with a compiler completes them as --shader-libs does, so no player
    # needs to know that option (after PR #2297)
    refused = build_app.refused_shader_libs(tree, compiler[1]) if compiler else frozenset()
    gaps = None if (translate or stale) else missing_shader_libs(app, refused)
    complete = args.shader_libs or bool(gaps and compiler)
    if complete:
        say('completing the compiled shader libraries of the app\'s startup seed (only the shaders without one are compiled'
            + (f'; {gaps:,} have none)' if gaps else ')'))
        adopt_app_seed(tree, app, version)
        build_app.step_shader_libs(tree, logs, version=version, required=True)
        translate = True
    elif translate and not seed_after_runtime(game):
        make_seed(tree, work, game, version, logs, env, shader_list=listfile, app=app)
    say('building the runtime from this repository (the game binary with its launcher part, the shader tools)')
    build_app.make_runtime(tree, version, logs, env, data=False)   # make binary-<version>, or the release's prebuilt binary
    if translate and not complete and seed_after_runtime(game):
        make_seed(tree, work, game, version, logs, env, shader_list=listfile, app=app)
    if not (tree / 'build/spirv-cross/spirv-cross').exists():
        build_app.build_spirv_cross(tree, logs)
    build_app.check_translator(tree, version)
    say(f'assembling the updated app next to {app.name}')
    tmp = app.with_name(app.name + '.partial')
    if tmp.exists():
        build_app.remove_tree(tmp)
    build_app.app_strays.move_out(app)   # the copy is signed below, and codesign refuses an app with other files in it
    bundle_id = plistlib.loads((app / 'Contents/Info.plist').read_bytes()).get('CFBundleIdentifier') or APPS[game][1]
    shaders = None if translate else build_app.app_shader_bundle(app, version)
    pipes = build_app.app_pipeline_bundle(app, version)   # its pipeline archive (mac_pipelines places it again below)
    skips = [b for b in (shaders, pipes) if b]
    if skips:   # its shader data and pipeline archive stay where they are: read through links now, moved in at the end
        build_app.clone_app_except(app, tmp, skips)
    else:
        build_app.copy_tree(app, tmp)   # one APFS clone of the whole app
    try:
        new_res = tmp / 'Contents/Resources/totk'
        new_data = new_res / f'build/game-data/{version}'
        if data != res / f'build/game-data/{version}':
            for name in build_app.game_data_files(version) + tuple(n for n in build_app.game_data_optional(version) if (data / n).is_file()):
                clone(data / name, new_data / name)
        renew_open_fonts(new_res)
        if translate:
            replace_seed(tree, tmp, version, game, logs, bundle_id)
        elif not shaders:
            migrate_shader_data(tmp, version, logs, work, bundle_id)
        replace_native_5k(new_res, canvas_action, canvas_source, version)
        place_ns2_overlays(new_res, version, ns2_overlays)
        place_ns2_romfs_patches(new_res, version, ns2_patches)
        if tall_layouts:
            if (new_res / f'extracted/{version}' / tall_layouts.name).exists():
                build_app.remove_tree(new_res / f'extracted/{version}' / tall_layouts.name)
            build_app.copy_tree(tall_layouts, new_res / f'extracted/{version}' / tall_layouts.name)
        retail_main = tree / f'extracted/{version}/exefs/main'
        build_app.write_main_build_id(retail_main, new_res / f'extracted/{version}/exefs/main.build-id')   # an app packed before it had one
        build_app.write_rewritten_words(retail_main, new_res, version, game, tree / '.venv/bin/python', logs)   # runtime/cheats.c
        if vr_overlay:
            destination = new_res / f'extracted/{version}/romfs-patches-out' / vr_overlay.name
            if destination.exists():
                build_app.remove_tree(destination)
            build_app.copy_tree(vr_overlay, destination)
        lists = (new_res / 'build/shader-seed/shader-keys.json').is_file()   # the seed resolve names the rows by
        if not lists:
            say('   the app\'s startup shader seed predates its shader-keys.json, so the app keeps its warm-up lists (--seed makes a new one)')
        build_app.place_runtime(tree, tmp, version, logs, game=game, lists=lists, prompt_app=app, shared=listfile)
        record_commit(tmp, work, native_5k=preference, game=game, version=version)
        probe_runtime(tree, tmp, version, logs)
        build_app.mac_pipelines(tree, new_res, version, logs, installed=app)   # the new binary's pipeline keys, as a build makes them
        if shaders:
            build_app.shader_signature_only(tmp, shaders)
        if pipes and (tmp / 'Contents/Helpers' / pipes.name).is_symlink():   # the tool made none this time: the installed one stays
            build_app.shader_signature_only(tmp, pipes)
        build_app.bundle_loose_packs(tmp, version, logs, bundle_id=bundle_id)
        t = time.time(); build_app.sign_app(tmp, logs); say(f'   signed ({time.time() - t:.0f} s)')
        build_app.wait_until_closed(app)
        t = time.time()
        replaced = []   # the replaced Contents are deleted only once the updated app passes its check
        if build_app.install_app(tmp, app, remove=replaced.append):
            say('   the game data is unchanged; kept the installed copy, so the first start need not verify it again')
    finally:
        if tmp.exists():
            build_app.remove_tree(tmp)
    say(f'   installed, its seal checked ({time.time() - t:.0f} s)')
    build_app.check_installed(app, logs, replaced)
    if translate:
        build_app.step_warm_metal(tree, app, logs)
    say(f'done in {time.time() - t0:.0f} s: {app} has the runtime of this repository; '
        + ('its 4K/5K canvas resources were updated; ' if canvas_action != 'keep' else '')
        + ('its startup shaders were made again' if args.seed else
           'its startup shaders\' compiled libraries were completed' if complete else
           'the list\'s new shaders were added' if translate else '')
        + ('; ' if translate else '') + 'its other game files are unchanged')
    left = missing_shader_libs(app)
    if left:   # the last line, where the Launcher and a terminal show it: a seed made without a compiler, or shaders it refused
        say(no_compiler_warning(left) if not compiler else
            f'WARNING: {left:,} startup shaders did not compile ahead of time ({logs / "shader-libs.log"}); the game compiles '
            'them from source at its first cold start')


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except BuildError as e:
        print(f'\nERROR: {e}', file=sys.stderr)
        sys.exit(1)
    except PermissionError as e:   # its traceback stays in the log, then what the player can do
        words = macos_refused(e)
        if not words:
            raise
        traceback.print_exc()
        print(f'\nERROR: {words}', file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        sys.exit(130)
