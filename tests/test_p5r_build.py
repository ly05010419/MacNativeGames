"""Persona 5 Royal's MNG Launcher build (games/p5r/build.py), without game data: the launcher's arguments reach
scripts/build_p5r.py and scripts/package_app.py (fake scripts here) in the work folder's Python; the two releases are told
by the NSPs' tickets and a swapped, foreign, mixed, compressed or incomplete set is refused with one ERROR line before any
step; the steps come out as MNG Launcher's stage lines and a failure as its ERROR line; the Mac build makes no shader
seed (scripts/prepare_p5r_shader_seed.py, the iPhone / iPad one, is not written yet) and forces no DEVELOPER_DIR; the app
is assembled beside the old one and takes its place only when complete, signed with its bundle ID as the designated
requirement; nothing is written into games/p5r."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / 'games/p5r'
sys.path.insert(0, str(ROOT))

from answering_app import answering  # noqa: E402
from tools.builder import progress  # noqa: E402

ASIA, ASIA_UPDATE = '01004B10157F2000', '01004B10157F2800'
US, US_UPDATE = '01005CA01580E000', '01005CA01580E800'


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode, before = True, sys.dont_write_bytecode
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = before
    return module


def snapshot(folder):
    return {str(p.relative_to(folder)): (p.stat().st_mtime_ns, p.stat().st_size) for p in folder.rglob('*')
            if not p.is_dir()}


FAKE_BUILD = textwrap.dedent('''\
    import json, os, sys
    from pathlib import Path
    work = Path(sys.argv[sys.argv.index('--work') + 1])
    (work / 'build-args.json').write_text(json.dumps({'argv': sys.argv[1:], 'python': sys.executable,
                                                       'cwd': os.getcwd(), 'env': {k: os.environ.get(k) for k in
                                                       ('OPUS_PREFIX', 'VPX_PREFIX', 'PYTHONDONTWRITEBYTECODE')}}))
    print('[12:00:01] 1. code: extracting the 1.0.2 ExeFS', flush=True)
    print('   $ some command', flush=True)
    print('[12:00:02] 2. data: merging', flush=True)
    print('[12:00:03] 3. rewrite: rewriting main', flush=True)
    print('[12:00:04] 4. runtime: make', flush=True)
    if os.environ.get('FAKE_FAIL'):
        print('ERROR: ' + os.environ['FAKE_FAIL'], file=sys.stderr, flush=True)
        sys.exit(1)
    print('[12:00:05] 5. icon: done', flush=True)
''')

FAKE_PACKAGE = textwrap.dedent('''\
    import json, os, plistlib, sys
    from pathlib import Path
    args = sys.argv[1:]
    out = Path(args[args.index('--output') + 1])
    work = Path(args[args.index('--work') + 1])
    (work / 'package-args.json').write_text(json.dumps({'argv': args, 'python': sys.executable}))
    if os.environ.get('FAKE_PACKAGE_FAIL'):
        print('ERROR: packaging failed: ' + os.environ['FAKE_PACKAGE_FAIL'], file=sys.stderr, flush=True)
        sys.exit(1)
    (out / 'Contents').mkdir(parents=True, exist_ok=True)
    (out / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.p5r',
                                                              'MNGBuildPython': sys.executable}))
    print('Packaged: ' + str(out), flush=True)
''')


class Wrapper(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = load(GAME / 'build.py', 'p5r_build_test')
        (self.tmp / 'fake').mkdir()
        self.fake_build = self.tmp / 'fake/build_p5r.py'
        self.fake_build.write_text(FAKE_BUILD)
        self.fake_package = self.tmp / 'fake/package_app.py'
        self.fake_package.write_text(FAKE_PACKAGE)
        self.base = self.tmp / 'P5R base.nsp'
        self.update = self.tmp / 'P5R 1.0.2.nsp'
        self.keys = self.tmp / 'prod.keys'
        for f in (self.base, self.update, self.keys):
            f.write_bytes(b'PFS0')
        self.work = self.tmp / 'work'
        self.out = self.tmp / 'apps/Persona 5 Royal.app'
        self.tickets = {self.base: [ASIA], self.update: [ASIA_UPDATE]}
        for name, value in (('BUILD_SCRIPT', self.fake_build), ('PACKAGE_SCRIPT', self.fake_package)):
            patcher = mock.patch.object(self.build, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        for name, value in (('python_env', lambda work: Path(sys.executable)),
                            ('deps_env', lambda: {'OPUS_PREFIX': '/deps/opus', 'VPX_PREFIX': '/deps/libvpx'}),
                            ('toolchain', lambda: None), ('check_space', lambda work, out: None),
                            ('tickets', lambda path: self.tickets.get(path, []))):
            patcher = mock.patch.object(self.build, name, side_effect=value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def argv(self, *extra, update=True):
        return [str(self.base), '-k', str(self.keys), *(['--update', str(self.update)] if update else []),
                '--work', str(self.work), '-o', str(self.out), *extra]

    def run_main(self, argv, env=None):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.dict(os.environ, env or {}), contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = self.build.main(argv)
        return code, out.getvalue(), err.getvalue()

    def test_the_arguments_reach_both_scripts_in_order(self):
        code, out, err = self.run_main(self.argv('--shared-fonts', str(self.tmp)))
        self.assertEqual(code, 0, err)
        b = json.loads((self.work / 'build-args.json').read_text())
        p = json.loads((self.work / 'package-args.json').read_text())
        argv = b['argv']
        self.assertEqual(argv[0], '--work')
        for flag, value in (('--work', self.work), ('--base', self.base), ('--update', self.update), ('--keys', self.keys),
                            ('--title', ASIA), ('--update-title', ASIA_UPDATE)):
            self.assertEqual(argv[argv.index(flag) + 1], str(value), flag)
        self.assertNotIn('--developer-dir', argv)   # no forced /Applications/Xcode.app
        self.assertEqual(Path(b['cwd']).resolve(), self.work.resolve())   # run in the work folder
        self.assertEqual(b['env'], {'OPUS_PREFIX': '/deps/opus', 'VPX_PREFIX': '/deps/libvpx', 'PYTHONDONTWRITEBYTECODE': '1'})
        self.assertEqual(p['argv'], ['--work', str(self.work), '--output', str(self.out), '--record-work', str(self.work)])
        self.assertEqual(b['python'], p['python'])   # the work folder's Python (python_env) for both
        self.assertIn('fonts given are not used', out)
        self.assertTrue((self.out / 'Contents/Info.plist').is_file())

    def test_the_american_release_is_told_by_its_tickets(self):
        self.tickets = {self.base: [US], self.update: [US_UPDATE]}
        self.assertEqual(self.run_main(self.argv())[0], 0)
        argv = json.loads((self.work / 'build-args.json').read_text())['argv']
        self.assertEqual((argv[argv.index('--title') + 1], argv[argv.index('--update-title') + 1]), (US, US_UPDATE))

    def test_a_card_image_takes_the_update_s_release(self):
        self.base = self.base.rename(self.tmp / 'P5R.xci')
        self.tickets = {self.update: [US_UPDATE]}   # an XCI has no tickets
        self.assertEqual(self.run_main(self.argv())[0], 0)
        argv = json.loads((self.work / 'build-args.json').read_text())['argv']
        self.assertEqual(argv[argv.index('--title') + 1], US)

    def refused(self, argv, words):
        code, out, err = self.run_main(argv)
        self.assertEqual(code, 1)
        lines = [l for l in err.splitlines() if l.startswith('ERROR: ')]
        self.assertEqual(len(lines), 1, err)
        self.assertIn(words, lines[0])
        self.assertFalse((self.work / 'build-args.json').exists(), 'refused before any step')
        return lines[0]

    def test_refusals(self):
        self.refused(self.argv(update=False), 'give its 1.0.2 update NSP')
        self.refused(self.argv('--dlc', str(self.keys)), 'no add-on packages')
        self.tickets = {self.base: [ASIA_UPDATE], self.update: [ASIA_UPDATE]}
        self.refused(self.argv(), 'not the base game')
        self.tickets = {self.base: [ASIA], self.update: [ASIA]}
        self.refused(self.argv(), 'not its update')
        self.tickets = {self.base: ['0100000000010000'], self.update: [ASIA_UPDATE]}
        self.refused(self.argv(), 'is not Persona 5 Royal')
        self.tickets = {self.base: [ASIA], self.update: ['0100000000010800']}
        self.refused(self.argv(), 'is not a Persona 5 Royal update')
        self.tickets = {self.base: [ASIA], self.update: [US_UPDATE]}
        self.refused(self.argv(), 'of the same release')
        self.tickets = {self.base: [ASIA], self.update: [ASIA_UPDATE]}
        nsz = self.tmp / 'P5R 1.0.2.nsz'
        nsz.write_bytes(b'PFS0')
        self.refused([str(self.base), '-k', str(self.keys), '--update', str(nsz), '--work', str(self.work), '-o', str(self.out)],
                     'compressed packages')
        self.refused([str(self.base), '-k', str(self.keys), '--update', str(self.tmp / 'gone.nsp'), '--work', str(self.work),
                      '-o', str(self.out)], 'no such file')
        self.refused([str(self.base), '-k', str(self.keys), '--update', str(self.update), '--work', str(ROOT / 'x'),
                      '-o', str(self.out)], 'outside the checkout')
        self.refused(self.argv()[:-1] + [str(self.tmp / 'Persona 5 Royal')], 'must end in .app')

    def test_an_update_without_an_earlier_build_is_refused(self):
        """What it does with one: tests/test_p5r_update.py."""
        code, _, err = self.run_main(['--update-app', str(self.out), str(self.work)])
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the app has no readable Info.plist: a full build is required', err)

    def test_progress_comes_out_as_the_launcher_s_stages(self):
        code, out, err = self.run_main(self.argv())
        self.assertEqual(code, 0, err)
        stages = [e for e in map(progress.parse_line, out.splitlines()) if isinstance(e, progress.Stage)]
        self.assertEqual(sorted({(s.index, s.name) for s in stages}),
                         [(1, 'code'), (2, 'data'), (3, 'rewrite'), (4, 'runtime'), (5, 'icon'), (6, 'app')])
        self.assertTrue(all(s.total == 6 for s in stages))
        self.assertIn('   $ some command', out.splitlines())   # every other line passed on as it is

    def test_a_failed_step_ends_with_its_error_and_the_old_app_stays(self):
        (self.out / 'Contents').mkdir(parents=True)
        (self.out / 'Contents/Info.plist').write_bytes(plistlib.dumps({'old': True}))
        code, out, err = self.run_main(self.argv(), env={'FAKE_FAIL': 'the merged RomFS did not check out'})
        self.assertEqual(code, 1)
        self.assertIn('ERROR: build_p5r.py stopped: the merged RomFS did not check out', err)
        self.assertFalse((self.work / 'package-args.json').exists(), 'no packaging after a failed step')
        self.assertTrue(plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())['old'])
        code, out, err = self.run_main(self.argv(), env={'FAKE_PACKAGE_FAIL': 'unverified rewrite'})
        self.assertEqual(code, 1)
        self.assertIn('ERROR: package_app.py stopped: packaging failed: unverified rewrite', err)

    def test_nothing_is_written_into_the_game_folder(self):
        before = snapshot(GAME)
        self.assertEqual(self.run_main(self.argv())[0], 0)
        self.run_main(self.argv(update=False))
        self.assertEqual(snapshot(GAME), before)

    def test_help(self):
        with self.assertRaises(SystemExit) as done, contextlib.redirect_stdout(io.StringIO()) as out:
            self.build.main(['--help'])
        self.assertEqual(done.exception.code, 0)
        for words in ('--update', '--keys', '--dlc', '--firmware', '--shared-fonts', '--work', '--out'):
            self.assertIn(words, out.getvalue())

    def test_space_is_checked_for_the_romfs(self):
        build = load(GAME / 'build.py', 'p5r_build_space_test')
        self.work.mkdir()
        with mock.patch.object(build, 'free_gb', return_value=10.0):
            with self.assertRaisesRegex(ValueError, 'needs about 17 GB free for the work folder'):
                build.check_space(self.work, self.out)
            (self.work / 'extracted/local/romfs').mkdir(parents=True)
            (self.work / 'extracted/local/romfs/index.json').write_text('{}')
            build.check_space(self.work, self.out)   # the RomFS made: 2 GB will do


class TheMissingSeed(unittest.TestCase):
    """The Mac build makes no shader seed: the Mac app carries none and the runtime goes on without one; the iPhone /
    iPad build (ios/tools/build_ipa.py) still stops on its absence."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.script = load(GAME / 'scripts/build_p5r.py', 'p5r_script_test')

    def test_the_seed_tool_is_not_written_and_not_run(self):
        self.assertFalse((GAME / 'scripts/prepare_p5r_shader_seed.py').exists())
        self.assertNotIn("'scripts/prepare_p5r_shader_seed.py'", (GAME / 'scripts/build_p5r.py').read_text())
        self.assertNotIn('shader-seed', (GAME / 'scripts/package_app.py').read_text())   # the Mac app carries none
        self.assertIn("L.seed / 'seed-manifest.json'", (GAME / 'ios/tools/build_ipa.py').read_text())
        seeds = (ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/totk_shader_seed_ports.h').read_text()
        self.assertIn('if (![fm fileExistsAtPath:manifestPath]) return @{@"available": @NO};', seeds)

    def run_script(self, *extra):
        files = []
        for name in ('base.nsp', 'update.nsp', 'prod.keys'):
            (self.tmp / name).write_bytes(b'x')
            files.append(self.tmp / name)
        commands = []
        out, err = io.StringIO(), io.StringIO()
        s = self.script
        with mock.patch.object(s, 'run', side_effect=lambda cmd, what, env=None, cwd=None: commands.append((cmd, env))), \
                mock.patch.object(s, 'exefs_problem', return_value=''), \
                mock.patch.object(s, 'romfs_made_from', side_effect=[False, True]), \
                mock.patch.object(s, 'rewritten_wrong', side_effect=[['main'], []]), \
                mock.patch.object(s, 'spirv_cross'), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = s.main(['--work', str(self.tmp / 'work'), '--base', str(files[0]), '--update', str(files[1]),
                           '--keys', str(files[2]), *extra])
        return code, commands, out.getvalue()

    def test_the_steps_and_their_lines(self):
        code, commands, out = self.run_script('--title', US)
        self.assertEqual(code, 0)
        names = [c[0][0] if c[0][0] == 'make' else Path(str(c[0][2])).name for c in commands]
        self.assertEqual(names, ['extract_exefs.py', 'merge_romfs.py', 'patch_nso.py', 'prepare_runtime.py', 'make',
                                 'extract_app_icon.py'])
        self.assertFalse([c for c in commands if any('shader_seed' in str(a) for a in c[0])])
        exefs = [str(a) for a in commands[0][0]]
        self.assertEqual(exefs[exefs.index('--update-title') + 1], US_UPDATE)   # derived from --title
        make_env = commands[4][1]
        self.assertEqual(make_env, {})   # DEVELOPER_DIR as xcode-select names it
        self.assertIn('the shader seed for the iPhone / iPad is not made', out)
        from tools.port_app import adapter
        stamped = [l for l in out.splitlines() if l.startswith('[')]
        self.assertTrue(stamped and all(adapter._SCRIPT_STEP.fullmatch(l) for l in stamped))
        self.assertEqual(sorted({int(adapter._SCRIPT_STEP.fullmatch(l).group(2)) for l in stamped}), [1, 2, 3, 4, 5])

    def test_a_developer_folder_is_used_only_when_given(self):
        code, commands, _ = self.run_script('--developer-dir', '/X/Developer')
        self.assertEqual(code, 0)
        self.assertEqual(commands[4][1], {'DEVELOPER_DIR': '/X/Developer'})

    def test_a_failure_is_an_error_line(self):
        s = self.script
        err = io.StringIO()
        with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            code = s.main(['--work', str(self.tmp / 'w'), '--base', str(self.tmp / 'gone.nsp'), '--update',
                           str(self.tmp / 'gone2.nsp'), '--keys', str(self.tmp / 'k')])
        self.assertEqual(code, 1)
        self.assertRegex(err.getvalue(), r'^ERROR: not found: ')

    def test_the_pinned_spirv_cross_is_the_one_the_offline_store_carries(self):
        from tools.deps import offline_pack
        self.assertIn(self.script.SPIRV_CROSS, offline_pack.git_pins())
        make = (GAME / 'Makefile').read_text()
        self.assertIn(f'SPIRV_CROSS_COMMIT := {self.script.SPIRV_CROSS[1]}', make)

    def test_spirv_cross_comes_through_the_shared_fetch(self):
        from tools.deps import core
        with mock.patch.object(core, 'git_fetch') as fetch:
            self.script.spirv_cross(self.tmp / 'work')
            fetch.assert_called_once_with(*self.script.SPIRV_CROSS, self.tmp / 'work/src/SPIRV-Cross')
            fetch.side_effect = core.DepsError('no such commit')
            with self.assertRaisesRegex(self.script.Stop, 'no such commit'):
                self.script.spirv_cross(self.tmp / 'work')

    def test_the_requirements_are_carried_pins(self):
        wanted = [l.split('#')[0].strip() for l in (GAME / 'requirements.txt').read_text().splitlines() if l.split('#')[0].strip()]
        carried = {l.split('#')[0].strip() for l in (ROOT / 'games/ori/requirements.txt').read_text().splitlines()}
        self.assertEqual(sorted(wanted), ['capstone==5.0.9', 'cryptography==50.0.2', 'lz4==4.4.5'])
        self.assertTrue(set(wanted) <= carried)


class TheApp(unittest.TestCase):
    """scripts/package_app.py: assembled as <name>.app.partial, which replaces the app only when complete; signed with its
    bundle ID as the designated requirement; the work folder, checkout and Python recorded."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.package = load(GAME / 'scripts/package_app.py', 'p5r_package_test')
        self.work, self.out = self.tmp / 'work', self.tmp / 'apps/Persona 5 Royal.app'
        self.work.mkdir()
        (self.out / 'Contents').mkdir(parents=True)
        (self.out / 'Contents/old').write_text('old')

    def package_with(self, assemble):
        with mock.patch.object(self.package, 'verify', return_value={}), \
                mock.patch.object(self.package, 'assemble', side_effect=assemble), \
                mock.patch.object(self.package.bundle, 'register'), contextlib.redirect_stdout(io.StringIO()):
            return self.package.package(self.work, self.out)

    def test_partial_then_swap(self):
        seen = []

        def assemble(stage, files, icon, record, work):
            seen.append((stage.name, (self.out / 'Contents/old').is_file()))
            answering(stage)
            (stage / 'Contents/new').write_text('new')
        self.package_with(assemble)
        self.assertEqual(seen, [('Persona 5 Royal.app.partial', True)])   # the old app there while the new one is made
        self.assertTrue((self.out / 'Contents/new').is_file())
        self.assertFalse((self.out / 'Contents/old').exists())
        self.assertFalse(self.out.with_name('Persona 5 Royal.app.partial').exists())

    def test_a_failed_assembly_leaves_the_old_app(self):
        def assemble(stage, files, icon, record, work):
            (stage / 'Contents').mkdir(parents=True)
            raise ValueError('no runtime')
        with self.assertRaises(ValueError):
            self.package_with(assemble)
        self.assertTrue((self.out / 'Contents/old').is_file())
        self.assertFalse(self.out.with_name('Persona 5 Royal.app.partial').exists())

    def test_identity_signature_and_record(self):
        build = load(GAME / 'build.py', 'p5r_build_identity_test')
        self.assertEqual((build.APP_NAME, build.BUNDLE_ID), (self.package.NAME, self.package.BUNDLE_ID))
        self.assertEqual(build.BUNDLE_ID, 'org.macnativegames.p5r')
        source = (GAME / 'scripts/package_app.py').read_text()
        # without --deep: the GameData bundle keeps its own signature, sealed by its cdhash (tools/port_app/game_data.py)
        self.assertIn('bundle.sign(stage, BUNDLE_ID, deep=False)', source)
        self.assertIn('with bundle.staged(output) as stage:', source)
        from tools.port_app import bundle
        calls = []
        with mock.patch.object(bundle.subprocess, 'run', side_effect=lambda cmd, **kw: calls.append(cmd) or
                               mock.Mock(returncode=0)):
            bundle.sign(self.out, build.BUNDLE_ID, deep=False)
        self.assertIn('-r=designated => identifier "org.macnativegames.p5r"', calls[0])
        record = bundle.update_record(self.work, ROOT, '/work/venv/bin/python')
        number = bundle.code_number.number_of(ROOT)
        self.assertEqual(record, {'MNGSourceRepo': str(ROOT), 'MNGWorkFolder': str(self.work),
                                  'MNGBuildPython': '/work/venv/bin/python', 'MNGSourceCommit': bundle.source_commit(ROOT),
                                  # none in a clone without the whole history (GitHub's)
                                  **({'MNGCodeNumber': str(number)} if number else {})})


if __name__ == '__main__':
    unittest.main()
