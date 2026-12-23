"""The packaging standards every game must meet (CLAUDE.md, "每个游戏都要满足的标准"), checked in the sources.

Each game's packaging is its own copy of the code, so an optimization made for one game does not reach the others by itself.
A new games/<name>/build.py fails here until it is added to PATHS. A standard a path does not meet must be listed in its gaps
with the reason; a gap that has been closed must be removed, so the table stays true.
"""
import functools
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]


def read(*names):
    return '\n'.join(game_text(ROOT / n) for n in names if (ROOT / n).is_file())


@functools.cache
def staged_keeps_the_folder():
    """tools/port_app/bundle.staged, tried in a temporary folder rather than read: the installed .app folder (its inode)
    stays when a new app goes in, and holds only the new app's files."""
    sys.path.insert(0, str(ROOT))
    from tools.port_app import bundle
    with tempfile.TemporaryDirectory() as tmp, mock.patch.object(bundle, 'remove_in_background', shutil.rmtree):
        out = Path(tmp) / 'G.app'
        (out / 'Contents').mkdir(parents=True)
        (out / 'Contents/old').write_text('old')
        folder = out.stat().st_ino
        with bundle.staged(out) as stage:
            (stage / 'Contents').mkdir(parents=True)
            (stage / 'Contents/new').write_text('new')
        return out.stat().st_ino == folder and sorted(p.name for p in (out / 'Contents').iterdir()) == ['new']


def seed_identity_ignores_runtime(text):
    """The translation cache's identity must not contain the runtime binary's hash."""
    body = re.search(r'def translation_context\(.*?\n    return ', text, re.S)
    return body is None or 'sha256(binary)' not in body.group(0)


STANDARDS = {
    # tools/port_app/shader_data.py: the ports' packaging makes and places it as build_app.py shader_bundle does
    # (tests/test_port_shader_data.py; 2026-12-09)
    'shader data in its own signed bundle': lambda t: 'ShaderData-' in t or 'shader_data.place(' in t,
    # build_app.data_bundle: the RomFS image signed once in a bundle of its own (Contents/Helpers/GameData-<version>.bundle),
    # kept while the image is the same, and the app checked without --deep, so a packaging does not hash the image again;
    # tools/port_app/game_data.py makes and places it for the ports (tests/test_port_game_data.py; 2026-12-10)
    'game data in its own signed bundle': lambda t: 'GameData-' in t or 'game_data.place(' in t or 'game_data.carry(' in t,
    # tools/port_app/pipelines.mac_archive: the ports' packaging runs the runtime's pipeline-archive mode as build_app.py
    # mac_pipelines does (tests/test_port_pipelines.py; 2026-12-09)
    'pipeline archive built while packaging': lambda t: 'pipeline-archive' in t or 'mac_pipelines' in t or 'pipelines.mac_archive(' in t,
    # the seed's startup shaders compiled into .metallib libraries named by the SHA-256 of their source, which go into the app
    # (build_app.step_shader_libs; nvn_mtl.m shader_lib_prebuilt): Metal's own cache of the shaders compiled at launch does not
    # follow the app to another folder. Animal Crossing's app carried none and compiled 801 at its start (2026-12-12; user
    # 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！")
    'startup shaders compiled into the app': lambda t: re.search(
        r"step_shader_libs\(|build_shader_libs|precompile_cached_shaders|make_shader_libs\(|'make', 'shader-libs'", t) is not None,
    # every game comes to the title once the warm-up is done, archive complete or not (user 2026-11-11: "所有塞尔达 都是 预热玩
    # 进标题！", "所有游戏都是"); the Mac shortcut that skipped the wait with a complete archive (2026-10-29) is gone
    # Odyssey's runtime waits for its warm-up lists (the title's and the recorded pipelines) before the first frame:
    # ODYSSEY_WARM_BEFORE_PLAY, nvn_mtl.m (its opening movie starts from the title, with no later loading screen to wait at)
    'title after the warm-up': lambda t: ('TOTK_WARM_BEFORE_TITLE' in t or 'setenv("DM_PSO_PREPARE", "1", 1)' in t
                                          or 'ODYSSEY_WARM_BEFORE_PLAY' in t) and '标题不等预热读完' not in t,
    # tools/port_app/bundle.staged assembles the app without running anything in it, unless the port asks the new app's
    # launcher for --check (bundle.check_launcher)
    'no program runs inside a new app': lambda t: re.search(r"run_outside_bundle|work/'build/(?:oot|fefw|cp77)-native'|mac_pipelines\(build/'tools/dmhost'", t) is not None
                                                  or ('bundle.staged(' in t and 'check_launcher' not in t),
    'seed and library digests are reused': lambda t: ('seed_digests' in t or 'record_verified' in t or 'class Digests:' in t
                                                      or 'shader_data.check_seed(' in t),   # tools/port_app/shader_data.py
    # tools/port_app/bundle.staged keeps it as well since 2026-12-09 (its install_app also keeps the files the new app has
    # unchanged): the ports packed through it meet this standard by trying it
    'repackaging keeps the .app folder': lambda t: ('install_app(' in t and re.search(r'(partial|temporary)\.rename\(out\)', t) is None)
                                                   or ('bundle.staged(' in t and staged_keeps_the_folder()),
    'a runtime change can update quickly': lambda t: 'place_runtime' in t or 'update_ocarina' in t or 'update_fefw' in t or 'update_cp77' in t or 'def update(app, work):' in t,
    'a runtime change keeps the translations': seed_identity_ignores_runtime,
    # the runtime's warm-up, its contribution filter and the launcher's prune read pso_title.tsv / pso_manifest.tsv beside the
    # shader map (build/): Ocarina of Time's were only in the seed, so every pipeline it drew was contributed (2026-11-10)
    'warm-up lists beside the shader map': lambda t: 'pipelines.warm_lists(' in t or "'build/pso_manifest.tsv'" in t or '"build/pso_manifest.tsv"' in t or "check_archive_lists(resources/'pipeline-archive', resources/'build')" in t or "check_archive_lists(resources/'pipeline-archive', resources)" in t,
    # the pipeline archive is built from those same build/ lists: Ocarina of Time's fast update built it from the seed's
    # older list, 2,957 of the App's 7,516 render pipelines, and 4,559 were compiled at the first start (2026-11-11)
    'pipeline archive built from the App\'s lists': lambda t: (
        'check_archive_lists(' in t or "lists = [p for p in (build / 'pso_title.tsv', build / 'pso_manifest.tsv'" in t
        or 'pipelines.mac_archive(' in t),   # its lists are those in the app's build folder it is given (tools/port_app)
}

STANDARDS |= {
    # MNGSourceCommit in Info.plist: a crash report and the HUD name the code the app was built from, and MNG Launcher
    # shows the update button blue only while the app is of an older one (user 2026-12-08). Ten ports wrote none, the others
    # none when the Launcher built them (2026-12-22); tests/test_port_app.py checks what the two functions write
    'the app names its commit': lambda t: re.search(r'\brecord_update_source\(|bundle\.update_record\(|\bMNG_COMMIT=', t) is not None,
}

GFX = 'games/{}/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'

# name -> (the sources of that packaging path, {standard not met: why})
PATHS = {
    'totk': (['build_app.py', 'update_runtime.py', 'games/totk/scripts/prepare_shader_seed.py', GFX.format('totk')], {}),
    'switch 2 dumps (Bananza, Pokopia)': (
        ['build_app.py', 'update_runtime.py', 'games/totk/scripts/prepare_ns2_seed.py', GFX.format('totk')], {}),
    'oot': (['games/oot/build.py', 'update_runtime.py', 'games/oot/scripts/prepare_ns2_seed.py', GFX.format('oot')], {}),
    'fefw': (['games/fefw/build.py', 'update_runtime.py', 'games/fefw/scripts/prepare_ns2_seed.py', GFX.format('fefw')], {}),
    'cp77': (['games/cp77/build.py', 'update_runtime.py', 'games/cp77/scripts/prepare_ns2_seed.py', GFX.format('cp77')], {}),
    # TMNT (PR #2125) also builds its pipeline archive anew on every update, where Tears of the Kingdom's keeps the files whose
    # descriptions did not change (TOTK_PAR_RECHECK, "极速更新"); no check here tells that apart by the sources' words (its own
    # copy of nvn_mtl.m has them), so it is noted, not tested (after PR #2125)
    'tmnt': (['games/tmnt/build.py', 'games/tmnt/scripts/build_private_bundle.py', 'games/tmnt/scripts/package_private.py',
              'games/tmnt/scripts/tmnt_bundle.py', 'games/tmnt/scripts/tmnt_update.py', 'games/tmnt/scripts/tmnt_pipelines.py',
              GFX.format('tmnt')], {
        'startup shaders compiled into the app': 'its seed goes into the ShaderData bundle without libraries (package_private.py pack); not added: there are no '
                 'TMNT game files on the maintainer\'s Mac to run its packaging once',
    }),
    'dread': (['games/dread/build.py', 'games/dread/scripts/package_dread.py', 'games/dread/scripts/dread_bundle.py',
               'games/dread/scripts/dread_pipelines.py', 'games/dread/app/launcher.m'], {}),
    # MNG Launcher builds these three since 2026-11-17 (13427402, 3f3e58b2, 803c6b22), each with tools/port_app; their gaps
    # were checked in the sources on 2026-11-18
    'acnh': (['games/acnh/build.py', 'games/acnh/build_host.py', 'games/acnh/prepare.py', 'games/acnh/tools/prepare_shader_seed.py',
              'games/acnh/scripts/package_native_app.py', 'games/acnh/scripts/precompile_cached_shaders.py',
              'games/acnh/scripts/acnh_app_launcher.c', GFX.format('acnh')], {
        # since 2026-12-10: the GameData and ShaderData bundles, the app signed without --deep, the inputs and the seed read
        # by their recorded digests (build_host.py too), nothing run inside the new app; the warm-up lists from its shader
        # list (games/acnh/assets/shader_list.tsv) and the Mac's pipeline archive made from them while packaging, the title
        # after the whole warm-up (tests/test_acnh_app_bundles.py)
    }),
    'eow': (['games/eow/build.py', 'games/eow/scripts/package_app.py', 'games/eow/scripts/prepare_shader_seed.py',
             'games/eow/scripts/build_shader_libs.py', 'games/eow/scripts/prepare_runtime.py', 'games/eow/app/launcher.c',
             GFX.format('eow')], {
        'shader data in its own signed bundle': 'the shader libraries and seed go into the app beside the game (package_app.py)',
        'pipeline archive built while packaging': 'packaging builds .metallib libraries only (build_shader_libs.py)',
        'title after the warm-up': 'its one list (every pipeline collected) is waited for at most DM_WARM_TITLE_WAIT_MS, 1,500 ms (nvn_mtl.m)',
        'no program runs inside a new app': "bundle.check_launcher runs the new app's launcher with --check (package_app.py)",
        'seed and library digests are reused': 'package_app.verify hashes every input again at each packaging; nothing is recorded',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list; the runtime reads the seed\'s shader-seed/pso_manifest.tsv',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    # games/xc3/build.py since 2026-11-18 (ly05010419/MacNativeGames#2269): make prepare, shader-prepare, shader-seed,
    # shader-libs and app; its gaps were checked in the sources on 2026-11-18
    'xc3': (['games/xc3/build.py', 'games/xc3/Makefile', 'games/xc3/scripts/translate_shaders.py',
             'games/xc3/scripts/prepare_shader_seed.py', 'games/xc3/scripts/build_shader_libs.py', 'games/xc3/app/launcher.m',
             GFX.format('xc3')], {
        'shader data in its own signed bundle': 'the shader seed and libraries go to Resources/game/build beside the game (Makefile app)',
        'pipeline archive built while packaging': 'packaging builds .metallib libraries only (build_shader_libs.py)',
        'title after the warm-up': 'packaging writes no pso_title.tsv, so the first frame waits for no warm-up list (nvn_mtl.m)',
        'seed and library digests are reused': 'the seed is prepared again at each build; a library is kept by compiler identity, not by a recorded digest',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again, which reuses the work folder but packs the app anew',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list beside the shader map',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'odyssey': (['games/odyssey/build.py', 'games/odyssey/scripts/build_odyssey.py', 'games/odyssey/scripts/package_native_app.py',
                 'games/odyssey/scripts/prepare_runtime.py', 'games/odyssey/scripts/app_launcher.h', GFX.format('odyssey')], {
        # none since 2026-12-09: the ShaderData bundle and the seed checked by its recorded digests
        # (tools/port_app/shader_data.py), the lists resolved and the archive made from them (tools/port_app/pipelines.py)
    }),
    # Mario Kart 8 Deluxe (2026-12-09): Odyssey's route (its seed tool and library precompiler, tools/port_app), checked in
    # these sources the same day
    'mk8dx': (['games/mk8dx/build.py', 'games/mk8dx/scripts/build_mk8dx.py', 'games/mk8dx/scripts/package_app.py',
               'games/mk8dx/app/launcher.c', 'games/mk8dx/scripts/prepare_mk8dx_shader_seed.py', GFX.format('mk8dx')], {
        # none since 2026-12-09: the ShaderData bundle and the seed checked by its recorded digests (tools/port_app/shader_data.py)
    }),
    # MNG Launcher builds these three since 2026-12-01 (user: "加入 建议第一批"), each through games/<game>/build.py and the
    # game's own one-command script; their gaps were checked in the sources on 2026-12-01
    'kirby': (['games/kirby/build.py', 'games/kirby/scripts/build_kirby.py', 'games/kirby/scripts/package_native_app.py',
               'games/kirby/scripts/prepare_shader_seed.py', 'games/kirby/scripts/precompile_cached_shaders.py',
               'games/kirby/scripts/kirby_app_launcher.c', GFX.format('kirby')], {
        # none since 2026-12-10 (user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): Odyssey's runtime with the
        # seed read in place, the ShaderData bundle, the lists and the archive made from them (tools/port_app), the app
        # replaced in place (bundle.staged) and build.py's update (build_kirby.py --update)
    }),
    'mvdk': (['games/mvdk/build.py', 'games/mvdk/scripts/build_mvdk.py', 'games/mvdk/app/launcher.m', GFX.format('mvdk')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it, then cached (build_mvdk.py)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'no program runs inside a new app': "build_mvdk.py runs the installed app's launcher with --check",
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    # Wonder's packaging builds no pipeline archive either, as Mario vs. Donkey Kong's (the same script): its copy of
    # nvn_mtl.m names one only in a probe (probe-gpu-pipeline-archive), which the check reads as met; noted, not tested
    'wonder': (['games/wonder/build.py', 'games/wonder/scripts/build_wonder.py', 'games/wonder/app/launcher.m',
                GFX.format('wonder')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it, then cached (build_wonder.py)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'no program runs inside a new app': "build_wonder.py runs the installed app's launcher with --check",
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    # MNG Launcher builds these three since 2026-12-01 too (user: "第一档 加入"), each through games/<game>/build.py and the
    # game's own script; their gaps were checked in the sources on 2026-12-01
    'ssbu': (['games/ssbu/build.py', 'games/ssbu/scripts/build_ssbu.py', 'games/ssbu/scripts/prepare_shader_seed.py',
              'games/ssbu/scripts/build_shader_libs.py', 'games/ssbu/app/launcher.m', GFX.format('ssbu')], {
        'shader data in its own signed bundle': 'the shader seed and libraries go to Resources/totk/build beside the game (build_ssbu.py step_app); only the game data is a signed bundle',
        'pipeline archive built while packaging': 'packaging compiles .metallib libraries only (make shader-libs, build_shader_libs.py)',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'no program runs inside a new app': "build_ssbu.py runs the installed app's launcher with --check",
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'ot0': (['games/ot0/build.py', 'games/ot0/scripts/build_ot0.py', 'games/ot0/Makefile', 'games/ot0/app/launcher.m',
             GFX.format('ot0')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it, then cached (Makefile app)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'no program runs inside a new app': 'met in fact (make app copies, writes Info.plist and signs; nothing is run in the app), '
                                            'but not in the words this check reads (run_outside_bundle, bundle.staged)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'ori': (['games/ori/build.py', 'games/ori/scripts/build_ori.py', GFX.format('ori')], {
        'shader data in its own signed bundle': "the seed made from the player's own shader cache and its libraries go to Resources/game/build (build_ori.py make_app)",
        'pipeline archive built while packaging': 'packaging precompiles .metallib libraries only, when the Metal toolchain is there (make_shader_libs)',
        'title after the warm-up': 'the first frame waits for the first 1,000 warm-list rows only (build_ori.py TITLE_ROWS, pso_title.tsv)',
        'no program runs inside a new app': 'met in fact (make_app copies, writes Info.plist and signs; nothing is run in the app), '
                                            'but not in the words this check reads (run_outside_bundle, bundle.staged)',
        'seed and library digests are reused': 'make_seed hashes every seed file again at each packaging; nothing is recorded',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'pso_manifest.tsv stays in build/shader-seed (make_seed); only pso_title.tsv is in build/',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),

    # MNG Launcher builds these seven too since 2026-12-01 (the third batch), each through games/<game>/build.py and the
    # README's steps; their gaps were checked in the sources on 2026-12-01. Arceus's and Persona 5 Royal's Makefiles are left
    # out: they name the pipeline-archive mode only in a comment about the iPhone build (no Mac build makes one). Persona 5
    # Royal's nvn_mtl.m has the wait for the warm-up before the title, with no warm-up list to wait for.
    'pokesv': (['games/pokesv/build.py', 'games/pokesv/Makefile', 'games/pokesv/app/launcher.m', GFX.format('pokesv')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it and kept in PSV/shader-cache (build.py step 4)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'pla': (['games/pla/build.py', 'games/pla/app/launcher.m', GFX.format('pla')], {
        'shader data in its own signed bundle': 'no startup shaders on the Mac: each is translated when first drawn, into the shader cache inside the app (Resources/Work/build/shader-cache)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'unicorn': (['games/unicorn/build.py', 'games/unicorn/Makefile', 'games/unicorn/app/launcher.m', GFX.format('unicorn')], {
        'game data in its own signed bundle': 'the app carries no game data: the RomFS stays in the work folder the app records (UnicornWorkFolder, Makefile app)',
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it and kept in the work folder the app runs from',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'by3': (['games/by3/build.py', 'games/by3/Makefile', 'games/by3/app/launcher.m', GFX.format('by3')], {
        'game data in its own signed bundle': 'the app carries no game data: the RomFS stays in the work folder the app records (BY3WorkFolder, Makefile app)',
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it and kept in <work>/build/shader-cache',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'alc': (['games/alc/build.py', 'games/alc/Makefile', 'games/alc/app/launcher.m', GFX.format('alc')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated when first drawn, into ALC/shader-cache (make app carries a shader-seed folder only after a hand-run make shader-seed, which build.py does not run)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'lm3': (['games/lm3/build.py', 'games/lm3/Makefile', GFX.format('lm3')], {
        'shader data in its own signed bundle': 'no startup shaders: each is translated the first time the game draws it and kept in LM3/shader-cache',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'title after the warm-up': 'its nvn_mtl.m has no wait for the warm-up before the title (no TOTK_WARM_BEFORE_TITLE)',
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'p5r': (['games/p5r/build.py', 'games/p5r/scripts/build_p5r.py', 'games/p5r/scripts/package_app.py', 'games/p5r/app/launcher.c',
             GFX.format('p5r')], {
        'shader data in its own signed bundle': 'no shader seed: the Mac app carries none; each shader is translated when first drawn, into P5R/shader-cache (build.py step 5)',
        'startup shaders compiled into the app': 'no startup seed to compile: each shader is translated the first time the game draws it',
        'pipeline archive built while packaging': 'no shaders or pipelines are prepared while packaging',
        'no program runs inside a new app': "package_app.py runs the new app's launcher with --check (bundle.check_launcher)",
        'seed and library digests are reused': 'no startup seed or shader libraries are made',
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files, which reuses the work folder',
        'warm-up lists beside the shader map': 'packaging writes no warm-up list',
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),
    'ark': (['games/ark/build.py', 'games/ark/scripts/package_app.py', 'games/ark/Makefile', 'games/ark/app/launcher.m',
             GFX.format('ark')], {
        'game data in its own signed bundle': 'met in fact (package_app.py seals game data in Contents/Helpers/ARKData-2.0.15.bundle), not in the words this check reads (GameData-, game_data.place, game_data.carry)',
        'startup shaders compiled into the app': 'clean checkouts only carry shader_list.tsv (no prebuilt shader-seed/shader-libs in git yet); package_app.py copies prepared build/shader-libs when present rather than compiling shaders during build.py',
        'no program runs inside a new app': 'met in fact (package_app.py checks the bundle layout and codesign without running a binary), not written with bundle.staged',
        'seed and library digests are reused': 'package_app.py fingerprints inputs (_tree_stamp) and reuses sealed Helper bundles (ARKData / ShaderData) rather than seed_digests',
        'repackaging keeps the .app folder': 'package_app.py assembles <output>.partial, then removes the old app and replaces it with partial',
        'a runtime change can update quickly': 'no express update: build.py blocker returns FULL_BUILD and re-runs build.py with the work folder (update() uses type annotations)',
        "pipeline archive built from the App's lists": 'clean checkouts carry no build/shader-libs, and package_app.py copies prepared caches when present instead of running check_archive_lists',
    }),
    # Super Mario Party Jamboree (PR #2604; in the Launcher since 2026-12-21): its gaps were checked in the sources that day.
    # Nobody here has the game, so a library or pipeline step could not be run once; they are to be made when it can
    'jamboree': (['games/jamboree/build.py', 'games/jamboree/scripts/build_jamboree.py', 'games/jamboree/scripts/package_app.py',
                  'games/jamboree/scripts/prepare_shaders.py', 'games/jamboree/app/launcher.c', GFX.format('jamboree')], {
        'startup shaders compiled into the app': 'the seed goes into the ShaderData bundle as Metal source, without libraries (package_app.py shader_bundle(seed, []))',
        'pipeline archive built while packaging': 'no archive: the pipelines of its list are made at the first start, before the title',
        'no program runs inside a new app': "package_app.py runs the new app's launcher with --check (bundle.check_launcher)",
        'a runtime change can update quickly': 'no update path: a runtime change runs build.py again with the game files',
        'warm-up lists beside the shader map': "the runtime reads the seed's own list (prepare_shaders.py)",
        "pipeline archive built from the App's lists": 'no pipeline archive is built while packaging',
    }),}

BUILD_SCRIPTS = {'games/tmnt/build.py': 'tmnt', 'games/oot/build.py': 'oot', 'games/fefw/build.py': 'fefw',
                 'games/cp77/build.py': 'cp77',
                 'games/dread/build.py': 'dread',
                 'games/acnh/build.py': 'acnh', 'games/eow/build.py': 'eow',
                 'games/odyssey/build.py': 'odyssey', 'games/xc3/build.py': 'xc3', 'games/kirby/build.py': 'kirby',
                 'games/mvdk/build.py': 'mvdk', 'games/wonder/build.py': 'wonder', 'games/ssbu/build.py': 'ssbu',
                 'games/ot0/build.py': 'ot0', 'games/ori/build.py': 'ori', 'games/pokesv/build.py': 'pokesv',
                 'games/pla/build.py': 'pla', 'games/unicorn/build.py': 'unicorn', 'games/by3/build.py': 'by3',
                 'games/alc/build.py': 'alc', 'games/lm3/build.py': 'lm3', 'games/p5r/build.py': 'p5r',
                 'games/mk8dx/build.py': 'mk8dx',
                 'games/ark/build.py': 'ark', 'games/jamboree/build.py': 'jamboree'}


class PackagingStandard(unittest.TestCase):
    def test_every_game_with_its_own_build_is_checked(self):
        found = {str(p.relative_to(ROOT)) for p in (ROOT / 'games').glob('*/build.py')}
        unknown = sorted(found - set(BUILD_SCRIPTS))
        self.assertEqual(unknown, [], 'a game with its own build.py: add it to PATHS and BUILD_SCRIPTS, and check it against the standards')

    def test_paths_meet_the_standards(self):
        for name, (sources, gaps) in PATHS.items():
            if not (ROOT / sources[0]).is_file():   # a branch without this game
                continue
            text = read(*sources)
            for standard, check in STANDARDS.items():
                with self.subTest(path=name, standard=standard):
                    met = bool(check(text))
                    if standard in gaps:
                        self.assertFalse(met, f'{name} now meets this standard: remove it from the gaps')
                    else:
                        self.assertTrue(met, f'{name} does not meet this standard; meet it, or list it in the gaps with the reason')

    def test_every_switch_2_game_is_planned_for_the_express_update(self):
        # "a runtime change can update quickly" passed for Bananza and Pokopia by its word in update_runtime.py (Tears of the
        # Kingdom's place_runtime) while update_runtime.plan answered "only the normal update" for both (user 2026-11-12:
        # "为什么要完整打包？"); asked of the plan itself, for each game, with its checks passing
        import plistlib
        import sys
        import tempfile
        from unittest import mock
        sys.path.insert(0, str(ROOT))
        import build_app
        import update_runtime
        for g in build_app.NS2.values():
            version = g['version']
            with self.subTest(game=version), tempfile.TemporaryDirectory() as tmp, \
                    mock.patch.object(update_runtime, 'check_game_data'), mock.patch.object(update_runtime, 'check_rewriter'), \
                    mock.patch.object(update_runtime, 'check_seed_chain', return_value=False):
                work = Path(tmp) / 'work'
                work.mkdir()
                app = Path(tmp) / f'{build_app.APPS[version][0]}.app'
                (app / f'Contents/Resources/totk/rewritten/{version}').mkdir(parents=True)
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(
                    {'CFBundleExecutable': build_app.APPS[version][2], 'MNGWorkFolder': str(work)}))
                data = app / f'Contents/Resources/totk/build/game-data/{version}'
                data.mkdir(parents=True)
                for name in build_app.game_data_files(version):
                    (data / name).write_text('x')
                self.assertEqual(update_runtime.plan(app)['kind'], 'express')

    def test_gaps_name_real_standards_and_reasons(self):
        for name, (_, gaps) in PATHS.items():
            for standard, why in gaps.items():
                self.assertIn(standard, STANDARDS, name)
                self.assertTrue(why.strip(), name)


class DevicePipelineArchive(unittest.TestCase):
    """Every game's iOS device pipeline archive is merged into a few files (user 2026-11-13: "统一 都做 … 保证 以后都这样"):
    one file per pipeline used up the iPad's vnodes, as a pipeline made from an archive keeps its file mapped (Ocarina of
    Time, 19,750 files: jetsam vnode-limit with 7,098 mapped regions; Breath of the Wild's iPhone build had 15,770 files).
    nxnative bundles one archive per GPU. Every copy of the tool is the same file, so a fix reaches every game."""
    COPIES = sorted((ROOT / 'games').glob('*/ios/tools/device_pipelines.py'))

    def test_every_copy_merges(self):
        self.assertTrue(self.COPIES, 'no device_pipelines.py found')
        for path in self.COPIES:
            with self.subTest(path=str(path.relative_to(ROOT))):
                text = path.read_text()
                groups = re.search(r'^GROUPS = (\d+)', text, re.M)
                self.assertIsNotNone(groups, 'GROUPS is set')
                self.assertGreater(int(groups.group(1)), 0, 'merged by default, never one file per pipeline')
                self.assertIn('def plan_groups(', text)

    def test_every_copy_is_the_same_file(self):
        texts = {path.read_bytes() for path in self.COPIES}
        self.assertEqual(len(texts), 1, 'copies of device_pipelines.py differ: '
                         + ', '.join(str(p.relative_to(ROOT)) for p in self.COPIES))


class IosMacPipelineCache(unittest.TestCase):
    """Every iOS build that makes the device's pipelines on the Mac keeps that cache when the runtime changes and has the
    run check it (device_pipelines.mac_cache, TOTK_PAR_RECHECK), as the Mac build does (build_app.mac_pipelines). User
    2026-11-13: "根治，写测试 以后保证这样": the OOT iPad build threw both caches away for a runtime change, 240 s + 228 s
    of pipelines made again from scratch, and every metal-tt group compiled again."""
    BUILDS = [p for p in sorted((ROOT / 'games').glob('*/ios/tools/build_ipa.py')) if "'pipeline-archive'" in p.read_text()]

    def test_every_build_checks_instead_of_throwing_away(self):
        self.assertTrue(self.BUILDS, 'no iOS build makes pipelines on the Mac')
        for path in self.BUILDS:
            with self.subTest(path=str(path.relative_to(ROOT))):
                text = path.read_text()
                self.assertIn('mac_cache(folder,want)', text)
                self.assertIn('**recheck', text, 'the run gets TOTK_PAR_RECHECK')
                self.assertNotRegex(text, r'rmtree\(folder\b', 'the cache folder is never thrown away')

    def test_the_shared_steps_check_instead_of_throwing_away(self):
        # Tears of the Kingdom's build_ipa.py and the ports' build_port_ipa.py run the steps of device_pipelines.make
        # (user 2026-11-21: "统一 … 用测试保证"), which therefore keeps and checks the cache as the builds above do
        tools = ROOT / 'games/totk/ios/tools'
        text = (tools / 'device_pipelines.py').read_text()
        text = text[text.index('def make('):].split('\ndef ')[0].replace(' ', '')
        self.assertIn("'pipeline-archive'", text)
        self.assertIn('mac_cache(folder,want)', text)
        self.assertIn('**recheck', text, 'the run gets TOTK_PAR_RECHECK')
        self.assertNotRegex(text, r'rmtree\(folder\b', 'the cache folder is never thrown away')
        for build in ('build_ipa.py', 'build_port_ipa.py'):
            self.assertIn('make as make_device_pipelines', (tools / build).read_text(), build)


if __name__ == '__main__':
    unittest.main()
