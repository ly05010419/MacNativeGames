"""Ori and the Blind Forest: Definitive Edition in MNG Launcher (user 2026-12-01: "第一档 加入"): its files are recognised,
a base NSP without its 1.0.1 update and an add-on are refused before the build with the reason (a card image holding the
update needs none), the build runs games/ori/build.py, which copies games/ori into the work folder (build_ori.py writes
into the folder it is in) and runs scripts/build_ori.py there with the launcher's arguments, a --shared-fonts folder (MNG
Launcher's open-source fonts among them) is taken in place of --firmware, the new app takes the old one's place only when
complete, the app (signed with its bundle ID as the designated requirement, recording its work folder) is found by
org.macnativegames.ori, update_runtime.py answers a full build for it, and its pages are Storage and Saves (its data is in
Ori/)."""
import contextlib
import importlib.util
import io
import json
import os
import plistlib
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import games, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tabs  # noqa: E402

BASE, UPDATE = '010061D00DB74000', '010061D00DB74800'


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_build():
    return load(ROOT / 'games/ori/build.py', 'ori_build_test')


def font_folder(folder, broken=False):
    """Six fonts and their manifest, as tools/deps/open_fonts.py writes them (type, name, bfttf_bytes, font_bytes, sha256)."""
    folder.mkdir(parents=True)
    rows = []
    for kind, name in enumerate(('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional',
                                 'korean', 'nintendo-extension')):
        data = bytes(8 + 16 + kind)
        (folder / f'{kind}-{name}.bfttf').write_bytes(data)
        rows.append(dict(type=kind, name=name, bfttf_bytes=len(data), font_bytes=len(data) - 8 - (1 if broken else 0),
                         sha256='0' * 64))
    (folder / 'manifest.json').write_text(json.dumps(dict(status='pass', fonts=rows)))
    return folder


class Wiring(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def item(self, name, role, title, version):
        """A dropped file of this game (classify reads only its name and modification time here)."""
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game='ori', title=title, version=version)

    def plan(self, *items):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=True):   # Ori builds without it
            return classify._plan([*items, classify.Item('/fonts', 'fonts')])

    def test_titles_versions_and_refusals(self):
        self.assertEqual(repo.game_of_title(BASE), 'ori')
        self.assertEqual(repo.game_of_title(UPDATE), 'ori')
        self.assertIsNone(classify._supported('ori'))   # 1.0.1, checked by its ExeFS hashes in the build
        self.assertNotIn('ori', classify.METAL_GAMES)
        nsp = self.item('base.nsp', 'base', BASE, 0)
        card = self.item('card.xci', 'base', BASE, 0)
        update = self.item('update.nsp', 'update', UPDATE, 65536)
        for good in (self.plan(nsp, update), self.plan(card)):   # a card image holds the update
            self.assertFalse([b for b in good.blocks if 'Ori' in b or '奥日' in b], good.blocks)
        self.assertTrue(any('1.0.1 update' in b or '1.0.1 更新' in b for b in self.plan(nsp).blocks))
        dlc = self.item('dlc.nsp', 'dlc', '010061D00DB75001', 0)
        self.assertTrue(any('add-on' in b or '附加内容' in b for b in self.plan(nsp, update, dlc).blocks))

    def test_the_build_command(self):
        p = {'game': 'ori', 'base': '/g.nsp', 'update': '/u.nsp', 'keys': '/prod.keys', 'fonts': '/fonts', 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp), 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / 'games/ori/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'ori', 'Ori and the Blind Forest.app', '/g.nsp'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--update') + 1], '/u.nsp')
        self.assertEqual(argv[argv.index('--shared-fonts') + 1], '/fonts')
        self.assertEqual(argv[argv.index('--work') + 1], str(self.tmp / 'ori'))
        self.assertFalse(build_job.same_version(p, {'game': 'ori', 'version': 'v101'}))

    def test_app_identity_signature_record_and_pages(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['ori'])
        self.assertEqual(build.BUNDLE_ID, games.ORI.bundle_id)
        self.assertIn(build.BUNDLE_ID, installed.bundle_ids())
        script = load(ROOT / 'games/ori/scripts/build_ori.py', 'ori_script_test')
        self.assertEqual((script.APP_NAME, script.BUNDLE_ID), (build.APP_NAME, build.BUNDLE_ID))
        source = (ROOT / 'games/ori/scripts/build_ori.py').read_text()
        self.assertIn("f'-r=designated => identifier \"{BUNDLE_ID}\"'", source)
        self.assertEqual(script.update_record((None, None, None)), {})
        self.assertEqual(script.update_record((Path('/r'), Path('/w/ori'), Path('/py'))),
                         {'MNGSourceRepo': '/r', 'MNGWorkFolder': str(Path('/w/ori').resolve()), 'MNGBuildPython': '/py'})
        self.assertRegex(script.update_record((ROOT, Path('/w/ori'), None)).get('MNGSourceCommit', ''), r'^[0-9a-f]{7}$')
        self.assertEqual(games.ORI.data_folder, 'Ori')
        self.assertIn("DATA = Path.home() / 'Library/Application Support/MacNativeGames/Ori'", source)
        for name in ('TOTK_PROFILE_DIR={data}/profile', 'TOTK_SHADER_CACHE={data}/shader-cache'):
            self.assertIn(name, source)
        self.assertEqual(games.PAGES['ori'], ('storage', 'saves'))
        self.assertFalse((ROOT / 'games/ori/runtime/keyboard_map.h').exists())   # why no Controls page
        self.assertEqual(saves.PROFILE_ENV['ori'], 'TOTK_PROFILE_DIR')
        self.assertEqual(storage.SHADER_ENV['ori'], ('TOTK_SHADER_CACHE',))
        for version in games.ORI.versions:
            self.assertTrue((ROOT / games.ORI.assets_dir / version.manifest).is_file(), version)

    def test_the_pages_serve_its_app(self):
        app = self.tmp / 'Ori and the Blind Forest.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.ori'}))
        ctx = tabs.context(app, self.tmp / 'home')
        self.assertEqual(ctx.spec.id, 'ori')
        self.assertEqual(ctx.data_dir, self.tmp / 'home/Library/Application Support/MacNativeGames/Ori')
        self.assertFalse(tabs.call('controls', 'state', app, home=self.tmp / 'home')['ok'])   # no Controls page


class SharedFonts(unittest.TestCase):
    """build_ori.py --shared-fonts: a verified folder becomes extracted/firmware/shared-fonts (the six rows its
    prepare_shared_fonts.py checks), in place of extracting them from a firmware."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.script = load(ROOT / 'games/ori/scripts/build_ori.py', 'ori_script_fonts_test')
        self.script.ORI = self.tmp / 'ori'

    def test_a_verified_folder_is_taken_and_kept(self):
        given = font_folder(self.tmp / 'open-fonts')
        with contextlib.redirect_stdout(io.StringIO()):
            self.script.take_fonts(given)
        fonts = self.tmp / 'ori/extracted/firmware/shared-fonts'
        self.assertEqual(sorted(p.name for p in fonts.iterdir()), sorted(p.name for p in given.iterdir()))
        marker = fonts / 'kept'
        marker.write_text('')
        with contextlib.redirect_stdout(io.StringIO()):
            self.script.take_fonts(given)   # the same manifest: left as it is
        self.assertTrue(marker.is_file())

    def test_a_folder_that_does_not_check_out_is_refused(self):
        with self.assertRaises(self.script.BuildError):
            self.script.take_fonts(font_folder(self.tmp / 'broken', broken=True))
        with self.assertRaises(self.script.BuildError):
            self.script.take_fonts(self.tmp / 'missing')

    def test_the_open_source_fonts_check_out(self):
        """MNG Launcher gives an NSP without fonts its open-source ones (build_job.with_open_fonts): their manifest has
        the rows take_fonts and prepare_shared_fonts.py read."""
        source = (ROOT / 'tools/deps/open_fonts.py').read_text()
        self.assertIn('bfttf_bytes=len(data), font_bytes=len(data) - 8', source)


class Adapter(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.game, self.update, self.keys = self.tmp / 'base.nsp', self.tmp / 'update.nsp', self.tmp / 'prod.keys'
        for path in (self.game, self.update):
            path.write_bytes(b'PFS0')
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.build = load_build()

    def run_build(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = self.build.main([str(self.game), '-k', str(self.keys), *extra])
        return code, out.getvalue()

    def test_what_it_does_not_build_is_refused_with_the_reason(self):
        code, text = self.run_build('--update', str(self.update))
        self.assertEqual(code, 1)
        self.assertIn('ERROR: an NSP holds no system fonts', text)
        code, text = self.run_build('--dlc', str(self.update))
        self.assertEqual(code, 1)
        self.assertIn('takes no add-on packages', text)

    def test_the_arguments_reach_build_ori(self):
        tree = self.tmp / 'w/ori'
        cmd = self.build.command(tree, self.game, self.keys, self.tmp / 'w', self.tmp / 'A.partial', self.update,
                                 shared_fonts=self.tmp / 'fonts', python='py')
        self.assertEqual([str(c) for c in cmd],
                         ['py', str(tree / 'scripts/build_ori.py'), '--game', str(self.game), '-k', str(self.keys),
                          '--out', str(self.tmp / 'A.partial'), '--record-repo', str(ROOT), '--record-work',
                          str(self.tmp / 'w'), '--record-python', 'py', '--update', str(self.update), '--shared-fonts',
                          str(self.tmp / 'fonts')])
        script = load(ROOT / 'games/ori/scripts/build_ori.py', 'ori_script_args_test')
        with mock.patch.object(script, 'venv', side_effect=SystemExit('parsed')):   # stop right after the arguments
            with self.assertRaises(SystemExit):
                script.main([str(c) for c in cmd[2:]])

    def test_the_copy_leaves_the_build_outputs_and_takes_changes(self):
        source = self.tmp / 'src'
        (source / 'scripts').mkdir(parents=True)
        (source / 'scripts/build_ori.py').write_text('v1')
        (source / 'build').mkdir()
        (source / 'build/stale').write_text('from the checkout')
        work = self.tmp / 'work'
        tree = self.build.copy_tree(work, source)
        self.assertEqual(tree, work / 'ori')
        self.assertEqual((tree / 'scripts/build_ori.py').read_text(), 'v1')
        self.assertFalse((tree / 'build/stale').exists())   # the checkout's outputs are not copied
        (tree / 'extracted').mkdir()
        (tree / 'extracted/kept').write_text('a finished step')
        (source / 'scripts/build_ori.py').write_text('v2')
        self.build.copy_tree(work, source)
        self.assertEqual((tree / 'scripts/build_ori.py').read_text(), 'v2')
        self.assertTrue((tree / 'extracted/kept').is_file())   # the last build's outputs stay for reuse

    def test_the_new_app_replaces_the_old_one_only_when_complete(self):
        """A stand-in for build_ori.py in the copy: it writes '<--out>/Ori and the Blind Forest.app' and prints its 'i/4'
        steps; the old app stays when it fails. tools/deps is not asked (its prefixes are given). The new app goes into
        the installed .app folder, as Tears of the Kingdom's does (bundle.install_app: the folder stays)."""
        out = self.tmp / 'apps/Ori and the Blind Forest.app'
        (out / 'Contents/Resources').mkdir(parents=True)
        (out / 'Contents/Resources/old').write_text('old')
        source = self.tmp / 'src'
        (source / 'scripts').mkdir(parents=True)
        (source / 'scripts/build_ori.py').write_text(
            'import sys, os\nfrom pathlib import Path\n'
            'a = sys.argv; app = Path(a[a.index("--out") + 1]) / "Ori and the Blind Forest.app"\n'
            'assert Path.cwd() == Path(__file__).resolve().parents[1], Path.cwd()\n'
            'assert os.environ["OPUS_PREFIX"] == "/opus", os.environ.get("OPUS_PREFIX")\n'
            'print("[12:00:00] 1/4 code: extracting the 1.0.1 ExeFS", flush=True)\n'
            'if os.environ.get("FAIL"):\n'
            '    print("\\nERROR: main is not Ori 1.0.1", file=sys.stderr, flush=True)\n'
            '    sys.exit(1)\n'
            'print("[12:00:01] 4/4 app: assembling", app, flush=True)\n'
            '(app / "Contents/Resources").mkdir(parents=True); (app / "Contents/Resources/new").write_text("new")\n'
            'import plistlib; (app / "Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "org.example.test", "CFBundlePackageType": "APPL"}))\n'
            'import subprocess; subprocess.run(["codesign", "--force", "--sign", "-", str(app)], check=True)\n')
        work = self.tmp / 'work'
        real_copy = self.build.copy_tree
        folder = os.stat(out).st_ino
        with mock.patch.object(self.build, 'copy_tree', side_effect=lambda w: real_copy(w, source)), \
                mock.patch.object(self.build, 'deps_env', return_value={'OPUS_PREFIX': '/opus', 'VPX_PREFIX': '/vpx'}), \
                mock.patch.object(self.build.bundle, 'register') as register, \
                mock.patch.object(self.build.bundle, 'remove_in_background', side_effect=shutil.rmtree):
            with mock.patch.dict(os.environ, {'FAIL': '1'}):
                code, text = self.run_build('--update', str(self.update), '--firmware', str(self.tmp), '--work', str(work),
                                            '-o', str(out))
            self.assertEqual(code, 1)
            self.assertIn('[12:00:00] 1/4 code: extracting the 1.0.1 ExeFS', text)
            self.assertIn('ERROR: build_ori.py stopped: main is not Ori 1.0.1', text)
            self.assertTrue((out / 'Contents/Resources/old').is_file())   # the installed app is left as it was
            self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # no .partial left
            code, text = self.run_build('--update', str(self.update), '--firmware', str(self.tmp), '--work', str(work),
                                        '-o', str(out))
        self.assertEqual(code, 0, text)
        self.assertEqual(os.stat(out).st_ino, folder, 'the installed .app folder stays')
        self.assertTrue((out / 'Contents/Resources/new').is_file())
        self.assertFalse((out / 'Contents/Resources/old').exists())
        self.assertEqual(sorted(p.name for p in out.parent.iterdir()), [out.name])   # no .partial or .replaced-N left
        self.assertTrue((work / 'ori/scripts/build_ori.py').is_file())   # it ran in the copy, not in the checkout
        register.assert_called_once_with(out.resolve())


class Update(unittest.TestCase):
    def test_update_runtime_answers_a_full_build(self):
        import update_runtime
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Ori and the Blind Forest.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleIdentifier': 'org.macnativegames.ori', 'CFBundleShortVersionString': '1.0.1',
                'MNGWorkFolder': str(Path(tmp) / 'work')}))
            answer = update_runtime.plan(app)
            self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', 'ori', 'v101'))
            self.assertEqual(answer['work'], str(Path(tmp) / 'work'))
            with self.assertRaises(update_runtime.BuildError) as refused:
                update_runtime.main([str(app)])
            self.assertIn('no update without its game files', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
