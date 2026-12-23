"""Package only the validated files used by the Mac host into a private signed app."""
import json
import os
import sys

from inputs import EXPECTED, GAME, MODULES, check, font_rows, nro_digests, sha
from prepare_shaders import CHAIN

sys.path.insert(0, str(GAME.parents[1]))
from tools.port_app import bundle, game_data, shader_data
from tools.translator_code import code_sha256

NAME = 'Super Mario Party Jamboree'
BUNDLE_ID = 'org.macnativegames.jamboree'
VERSION = EXPECTED['version']
PROGRAMS = ('jamboree-native', 'shader-service/totk_xlate', 'spirv-cross/spirv-cross')


def package(work, output, icon=None, *, replace=False, record_work=None):
    os.environ["MACOSX_DEPLOYMENT_TARGET"] = "26.0"
    build = work / 'build'
    report = json.loads((build / 'build-report.json').read_text())
    for name in (*PROGRAMS, 'shader-seed/seed-manifest.json'):
        check(sha(build / name) == report['products'][name], f'product changed: {name}')
    check(code_sha256(build / PROGRAMS[1]) == EXPECTED['translator_code_sha256'], 'unknown translator')
    rewritten = work / 'rewritten/local'
    parts = nro_digests(rewritten / 'nro')
    romfs = work / 'extracted/local/romfs'
    pin = dict(size=EXPECTED['romfs_size'], sha256=EXPECTED['romfs_sha256'])
    check(sha(romfs / 'runtime-index.bin') == EXPECTED['runtime_index_sha256'], 'index mismatch')
    seed = build / 'shader-seed'
    shader_data.check_seed(seed, CHAIN)
    check(not output.is_symlink() and (replace or not output.exists()), 'choose an unused output path')
    output.parent.mkdir(parents=True, exist_ok=True)
    with bundle.staged(output) as stage:
        contents = stage / 'Contents'
        game = contents / 'Resources/game'
        launcher = contents / 'MacOS/Jamboree'
        launcher.parent.mkdir(parents=True)
        for name in PROGRAMS:
            bundle.clone_file(build / name, game / 'build' / name)
        for module in MODULES:
            name = module + '.patched.bin'
            check(sha(rewritten / name) == EXPECTED['rewritten_sha256'][name], f'changed module {module}')
            bundle.clone_file(rewritten / name, game / 'rewritten/local' / name)
        for name in parts:
            bundle.clone_file(rewritten / name, game / 'rewritten/local' / name)
        for name in ('runtime-index.bin', 'index.json'):
            bundle.clone_file(romfs / name, game / 'romfs' / name)
        game_data.carry(stage, romfs, game / 'romfs/romfs.bin', VERSION, BUNDLE_ID, work, pin)
        fonts = work / 'extracted/firmware/shared-fonts'
        for path, _ in font_rows(fonts):
            bundle.clone_file(path, game / 'fonts' / path.name)
        if (fonts / 'OFL.txt').is_file():
            bundle.clone_file(fonts / 'OFL.txt', game / 'fonts/OFL.txt')
        helper = shader_data.shader_bundle(seed, [], build / 'shader-bundles', VERSION, BUNDLE_ID, work / 'logs')
        shader_data.place(helper, stage, game / 'build')
        bundle.compile_launcher(GAME / 'app/launcher.c', launcher, frameworks=('CoreFoundation',),
                                defines=('GAME_JAMBOREE=1', 'GAME_AOCX=1'))
        icon_file = bundle.icon(icon, contents / 'Resources', 'AppIcon')
        info = bundle.bundle_info(executable=launcher.name, bundle_id=BUNDLE_ID, name=NAME, display_name=NAME,
                                  version=VERSION, build='1', minimum_system='26.0', icon_file=icon_file)
        commit = bundle.source_commit()
        if commit:
            info['MNGSourceCommit'] = commit
        if record_work:   # MNG Launcher finds the build's folder again (tools/builder_jobs)
            info.update(bundle.update_record(record_work))
        bundle.write_info(stage, info)
        bundle.sign(stage, BUNDLE_ID, deep=False)
        bundle.verify_signature(stage)
    bundle.register(output)
    print(f'Private app: {output}', flush=True)
