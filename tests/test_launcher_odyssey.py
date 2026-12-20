"""Super Mario Odyssey in MNG Launcher (user 2026-11-17: "继续", after Animal Crossing and Echoes of Wisdom): its card or
NSPs are recognised, the build runs games/odyssey/build.py (scripts/build_odyssey.py behind it) with the app path the
launcher chose, the installed app is found by its bundle ID and updated by the same script, and its pages are those the
Swift app shows."""
import plistlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder import games  # noqa: E402
from tools.builder.gui_controls_table import NAMES  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo  # noqa: E402


def load_build():
    import importlib.util
    spec = importlib.util.spec_from_file_location('odyssey_build_test', ROOT / 'games/odyssey/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Wiring(unittest.TestCase):
    def test_titles_and_the_build_command(self):
        for title in ('0100000000010000', '0100000000010800'):
            self.assertEqual(repo.game_of_title(title), 'odyssey')
        self.assertIsNone(classify._supported('odyssey'))   # 1.3.0 / 1.4.1 are checked by hash in the build
        with tempfile.TemporaryDirectory() as tmp:
            plan = {'game': 'odyssey', 'base': '/g.xci', 'keys': '/prod.keys', 'firmware': '/fw', 'blocks': []}
            script, argv, work, out, kind, game = build_job.command({'plan': plan, 'output_dir': tmp, 'work_root': tmp})
        self.assertEqual(script, ROOT / 'games/odyssey/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', 'odyssey', 'Super Mario Odyssey.app', '/g.xci'))
        self.assertEqual(argv[argv.index('--firmware') + 1], '/fw')

    def test_app_identity_pages_and_buttons(self):
        build = load_build()
        self.assertEqual(build.APP_NAME, repo.GAMES['odyssey'])
        self.assertEqual(build.BUNDLE_ID, games.ODYSSEY.bundle_id)
        self.assertIn(games.ODYSSEY.bundle_id, installed.bundle_ids())
        packager = (ROOT / 'games/odyssey/scripts/package_native_app.py').read_text()
        self.assertIn(f'BUNDLE_ID = "{games.ODYSSEY.bundle_id}"', packager)
        self.assertIn('MacNativeGames/Odyssey', packager)
        self.assertIn('"Odyssey")', (ROOT / 'games/odyssey/scripts/odyssey_app_launcher.c').read_text())
        self.assertEqual(games.PAGES['odyssey'], ('controls', 'storage', 'saves'))
        self.assertEqual(NAMES['odyssey']['a'], 'Jump / Confirm')
        # a case on both Launchers (GameCatalog): checked in launcher/tests/test_porting_contract.py

    def test_update_blocker(self):
        build = load_build()
        with tempfile.TemporaryDirectory() as tmp:
            app, work = Path(tmp) / 'S.app', Path(tmp) / 'work'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'local.projectidea.odyssey'}))
            self.assertIn('before MNG Launcher', build.blocker(app, work))
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': build.BUNDLE_ID}))
            self.assertIn('full build', build.blocker(app, work))
            files = [work / 'venv/bin/python', work / 'extracted/local/romfs/index.json',
                     work / 'extracted/extraction-manifest.json', work / 'app-assets/OdysseyIcon.jpg',
                     *(work / f'rewritten/{m}.patched.bin' for m in build.MODULES),
                     *(work / f'extracted/firmware/shared-fonts/{i}.bfttf' for i in range(6))]
            for path in files:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('')
            self.assertEqual(build.blocker(app, work), '')



class UpdateTakesTheReleasesSpirvCross(unittest.TestCase):
    """A player's express update stopped at step 6 with "No rule to make target .../spirv-cross/obj/main.cpp.o"
    (2026-12-14). The full build (scripts/build_odyssey.py step 6) puts the release's spirv-cross in place and fetches no
    SPIRV-Cross sources; the update ran make alone, without PREBUILT_SPIRV_CROSS=1, so make looked for those sources. The
    update now takes the full build's step: the release's program, else the pinned sources."""

    def update_calls(self, placed):
        build = load_build()
        calls = []
        script = types.SimpleNamespace(spirv_cross=lambda work: calls.append(('spirv_cross', work)) or placed,
                                       shader_seed=lambda *a, **k: calls.append(('seed',)))

        def run(cmd, **kw):
            calls.append([str(c) for c in cmd])
            return subprocess.CompletedProcess(cmd, 0)
        with tempfile.TemporaryDirectory() as tmp:
            app, work = Path(tmp) / 'S.app', Path(tmp) / 'work'
            with mock.patch.object(build.adapter, 'update_in_venv', return_value=(app, work, sys.executable)), \
                    mock.patch.object(build, 'build_script', return_value=script), \
                    mock.patch.object(build.adapter, 'xcode_env', return_value={}), \
                    mock.patch.object(build.adapter, 'stage'), mock.patch.object(build, 'say'), \
                    mock.patch.object(build.subprocess, 'run', side_effect=run):
                build.update(app, work)
        return calls

    def make_of(self, calls):
        return next(c for c in calls if isinstance(c, list) and c[0] == 'make')

    def test_the_releases_program_goes_in_before_make(self):
        calls = self.update_calls(placed=True)
        make = self.make_of(calls)
        self.assertIn('PREBUILT_SPIRV_CROSS=1', make)
        placed = next(i for i, c in enumerate(calls) if isinstance(c, tuple) and c[0] == 'spirv_cross')
        self.assertLess(placed, calls.index(make))

    def test_a_source_without_it_builds_the_pinned_sources(self):
        self.assertNotIn('PREBUILT_SPIRV_CROSS=1', self.make_of(self.update_calls(placed=False)))

    def test_the_full_builds_step_places_it_and_fetches_nothing(self):
        with mock.patch.object(sys, 'path', list(sys.path)):   # the script puts the repository first: not for later tests
            module = load_build().build_script()
            with tempfile.TemporaryDirectory() as tmp, \
                    mock.patch('tools.prebuilt.keep_placed', return_value=True) as keep, \
                    mock.patch.object(module, 'run') as run:
                self.assertTrue(module.spirv_cross(Path(tmp)))
        self.assertEqual(keep.call_args.args[1:], ('spirv-cross', Path(tmp) / 'build/spirv-cross/spirv-cross'))
        run.assert_not_called()

    @unittest.skipUnless(sys.platform == 'darwin' and shutil.which('make'), 'runs make')
    def test_make_needs_the_flag_when_the_sources_are_not_there(self):
        """The player's work folder: the release's spirv-cross, no SPIRV-Cross sources (make -n, nothing is built)."""
        with tempfile.TemporaryDirectory() as tmp:
            program = Path(tmp) / 'build/spirv-cross/spirv-cross'
            program.parent.mkdir(parents=True)
            program.write_text('')
            program.chmod(0o755)
            make = ['make', '-n', '-C', str(ROOT / 'games/odyssey'), str(program), f'WORK={tmp}',
                    'OPUS_PREFIX=/none', 'VPX_PREFIX=/none']
            alone = subprocess.run(make, capture_output=True, text=True)
            self.assertNotEqual(alone.returncode, 0)
            self.assertIn('No rule to make target', alone.stderr)
            self.assertIn('spirv-cross/obj/main.cpp.o', alone.stderr)
            flagged = subprocess.run([*make, 'PREBUILT_SPIRV_CROSS=1'], capture_output=True, text=True)
            self.assertEqual(flagged.returncode, 0, flagged.stderr)


if __name__ == '__main__':
    unittest.main()
