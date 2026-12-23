"""Bayonetta 3's one-command build for MNG Launcher (games/by3/build.py), without game files: the launcher's arguments
become the README's steps in order (extract_code.py on the update, patch_nso.py for sdk, subsdk0 and main with the
build's variables, prepare_modules.py, merge_romfs.py, the shared fonts when there are any, make shader-tools / prepare,
the patches and mods of the folder the app reads, make runtime / app) with the work folder given, each skipped when its
verified output is there; a missing update, an add-on, a swapped NSP and an unusable font source are refused with one
ERROR line; the stage lines are the ones the Launcher reads ('N/6 name: …'); the app is made as <name>.app.partial and
takes the old app's place only when complete, signed with its bundle ID as the designated requirement and recording its
work folder (BY3WorkFolder for its launcher, MNGWorkFolder for the Launcher); and nothing is written into games/by3
(make's own outputs land in WORK: checked on make -n)."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
GAME_DIR = ROOT / 'games/by3'
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases  # noqa: E402

FONT_NAMES = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
              'nintendo-extension')
BASE, UPDATE = '01004A4010FEA000', '01004A4010FEA800'


def load_build():
    spec = importlib.util.spec_from_file_location('by3_build_test', GAME_DIR / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def digest(data):
    return hashlib.sha256(data).hexdigest()


def font_folder(folder, broken=False):
    """Six fonts and their manifest, as scripts/extract_shared_fonts.py and tools/deps/open_fonts.py write them."""
    folder.mkdir(parents=True)
    rows = []
    for kind, name in enumerate(FONT_NAMES):
        data = bytes(8 + 16 + kind)
        (folder / f'{kind}-{name}.bfttf').write_bytes(data)
        rows.append(dict(type=kind, name=name, bfttf_bytes=len(data), font_bytes=len(data) - 8 - (1 if broken else 0),
                         sha256='0' * 64))
    (folder / 'manifest.json').write_text(json.dumps(dict(status='pass', fonts=rows)))
    return folder


def nsp_with_ticket(path, title):
    """A PFS0 package holding one ticket (RSA-2048 with SHA-256, body at 0x140) whose rights ID names title."""
    ticket = bytearray(0x140 + 0x180)
    struct.pack_into('<I', ticket, 0, 0x10004)
    ticket[0x140 + 0x160:0x140 + 0x168] = bytes.fromhex(title)
    names = b'x.tik\0'
    head = b'PFS0' + struct.pack('<II', 1, len(names)) + bytes(4) + struct.pack('<QQII', 0, len(ticket), 0, 0)
    path.write_bytes(head + names + bytes(ticket))
    return path


def tree_state(folder):
    """Every file of folder (bytecode caches left out) with its size and modification time."""
    return {p.relative_to(folder).as_posix(): (p.stat().st_size, p.stat().st_mtime_ns)
            for p in sorted(folder.rglob('*')) if p.is_file() and '__pycache__' not in p.parts}


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = load_build()
        self.game, self.update = self.tmp / 'base.nsp', self.tmp / 'update.nsp'
        nsp_with_ticket(self.game, BASE)
        nsp_with_ticket(self.update, UPDATE)
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.work = self.tmp / 'games/by3'
        self.out = self.tmp / 'apps/Bayonetta 3.app'

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(base or self.game), '-k', str(self.keys), *map(str, extra)])
        return code, text.getvalue()


class Refusals(Case):
    def test_a_build_without_the_update_or_with_add_ons_is_refused(self):
        code, text = self.run_build('--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Bayonetta 3 is built as 1.2.0', text)
        self.assertIn(f'({UPDATE}) with --update', text)
        code, text = self.run_build('--update', self.update, '--dlc', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Bayonetta 3 takes no add-on packages', text)
        self.assertFalse(self.work.exists())   # refused before the work folder was made

    def test_swapped_or_foreign_packages_are_refused_before_any_step(self):
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out, base=self.update)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is the update of Bayonetta 3, not the base game: give it with --update', text)
        other = nsp_with_ticket(self.tmp / 'other.nsp', '0100F2C0115B6000')
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=other)
        self.assertEqual(code, 1)
        self.assertIn(f'ERROR: other.nsp is not Bayonetta 3 ({BASE}): its tickets name 0100F2C0115B6000', text)
        self.assertFalse(self.work.exists())

    def test_an_unusable_font_source_is_refused(self):
        broken = font_folder(self.tmp / 'broken', broken=True)
        code, text = self.run_build('--update', self.update, '--shared-fonts', broken, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('expected the six shared fonts with their manifest.json', text)
        code, text = self.run_build('--update', self.update, '--firmware', self.tmp / 'nowhere', '--work', self.work,
                                    '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: no such folder', text)

    def test_missing_files_and_a_bad_output_are_refused(self):
        code, text = self.run_build('--update', self.tmp / 'missing.nsp', '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: no such file', text)
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.tmp / 'app')
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the output must end in .app', text)

    def test_the_work_folder_may_not_be_this_checkout(self):
        code, text = self.run_build('--update', self.update, '--work', GAME_DIR / 'BY3_build', '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the work folder must be outside the checkout', text)


class StandIns(Case):
    """A stand-in for every step's tool (build.run): it records each command and writes what the real one would; the
    pinned hashes are those of the stand-ins' outputs. Signing is real (codesign on a small bundle)."""

    def setUp(self):
        super().setUp()
        self.calls = []
        self.fail = None
        self.exefs = {n: f'{n} 1.2.0'.encode() for n in ('main', 'main.npdm', 'rtld', 'sdk', 'subsdk0')}
        self.rewritten = {m: f'{m} rewritten'.encode() for m in ('main', 'sdk', 'subsdk0')}
        self.romfs = b'romfs 1.2.0'
        pinned = {'exefs_sha256': {n: digest(d) for n, d in self.exefs.items()},
                  'rewritten_sha256': {f'{m}.patched.bin': digest(d) for m, d in self.rewritten.items()},
                  'romfs': {**self.build.EXPECTED['romfs'], 'size': len(self.romfs), 'sha256': digest(self.romfs)}}
        patches = [mock.patch.dict(self.build.EXPECTED, pinned),
                   mock.patch.object(self.build, 'run', side_effect=self.fake_run),
                   mock.patch.object(self.build, 'python_env', side_effect=lambda w: Path(w) / 'venv/bin/python'),
                   mock.patch.object(self.build, 'deps', return_value={'opus': '/deps/opus', 'libvpx': '/deps/libvpx'}),
                   mock.patch.object(self.build, 'toolchain'),
                   mock.patch.object(self.build.bundle, 'register')]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        self.fonts = font_folder(self.tmp / 'open-fonts')

    def fake_run(self, cmd, work, name, env=None):
        cmd = [str(c) for c in cmd]
        self.calls.append((name, cmd, env))
        if name == self.fail:
            raise ValueError(f'{name} failed (full output: {work}/logs/{name}.log)')
        work = Path(work)
        if name == 'extract-code':
            exefs = Path(cmd[cmd.index('--output') + 1])
            self.assertFalse(exefs.exists())   # extract_code.py refuses an existing output
            exefs.mkdir(parents=True)
            for n, data in self.exefs.items():
                (exefs / n).write_bytes(data)
            source = Path(cmd[3])
            (exefs.parent / 'extraction-manifest.json').write_text(json.dumps(
                {'source': str(source), 'source_size': source.stat().st_size}))
        elif name.startswith('rewrite-'):
            folder, module = Path(cmd[4]), cmd[5]
            folder.mkdir(parents=True, exist_ok=True)
            (folder / f'{module}.patched.bin').write_bytes(self.rewritten[module])
        elif name == 'modules':
            folder = Path(cmd[cmd.index('--output') + 1])
            folder.mkdir(parents=True, exist_ok=True)
            (folder / 'modules.json').write_text('{}')
        elif name == 'romfs':
            romfs = Path(cmd[cmd.index('--output') + 1])
            self.assertFalse(romfs.exists())   # merge_romfs.py refuses an existing output
            romfs.mkdir(parents=True)
            (romfs / 'romfs.bin').write_bytes(self.romfs)
            base, update = Path(cmd[3]), Path(cmd[4])
            (romfs / 'index.json').write_text(json.dumps({
                'status': 'pass', 'romfs_sha256': self.build.EXPECTED['romfs']['sha256'],
                'base': {'source': str(base), 'source_size': base.stat().st_size},
                'update': {'source': str(update), 'source_size': update.stat().st_size}}))
        elif name == 'shared-fonts':
            font_folder(Path(cmd[cmd.index('--output') + 1]))
        elif name == 'app':
            given = dict(c.split('=', 1) for c in cmd if '=' in c and c.split('=', 1)[0].isupper())
            app = Path(given['APP'])
            shutil.rmtree(app, ignore_errors=True)
            (app / 'Contents/MacOS').mkdir(parents=True)
            shutil.copyfile('/usr/bin/true', app / 'Contents/MacOS/Bayonetta 3')   # copy2 would copy its system flags
            (app / 'Contents/MacOS/Bayonetta 3').chmod(0o755)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleExecutable': 'Bayonetta 3', 'CFBundleIdentifier': 'org.macnativegames.by3',
                'CFBundleName': 'Bayonetta 3', 'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': '1.2.0',
                'BY3WorkFolder': given['WORK']}))

    def names(self):
        return [name for name, _, _ in self.calls]

    def command(self, name):
        return next(cmd for n, cmd, _ in self.calls if n == name)


class Update(UpdateCases, StandIns):
    GAME, VERSION = 'by3', 'v120'
    STEPS = ('shader-tools', 'prepare', 'patches', 'res-patch', 'runtime', 'app')
    IMAGE = 'extracted/v120/romfs/romfs.bin'
    PINNED = ('extracted/v120/exefs/main', 'extracted/v120/extraction-manifest.json', IMAGE,
              'extracted/v120/romfs/index.json')
    NEEDED = ('extracted/v120/exefs/sdk', *PINNED)
    REWRITTEN, REWRITE = 'rewritten/v120/main.patched.bin', 'rewrite-main'

    def test_an_app_made_without_system_fonts_is_updated_too(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        for path in self.game_files():
            path.unlink()
        self.forget()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))


class Steps(StandIns):
    def test_the_steps_run_in_order_with_the_launchers_arguments(self):
        game_dir_before = tree_state(GAME_DIR)
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['extract-code', 'rewrite-sdk', 'rewrite-subsdk0', 'rewrite-main', 'modules', 'romfs',
                                        'shader-tools', 'prepare', 'patches', 'res-patch', 'runtime', 'app'])
        work, py = self.work.resolve(), str(self.work.resolve() / 'venv/bin/python')
        keys, update, game = str(self.keys.resolve()), str(self.update.resolve()), str(self.game.resolve())
        exefs = str(work / 'extracted/v120/exefs')
        self.assertEqual(self.command('extract-code'), [py, '-B', 'scripts/extract_code.py', update, '--keys', keys,
                                                        '--output', exefs])
        for module in ('sdk', 'subsdk0', 'main'):
            self.assertEqual(self.command(f'rewrite-{module}'), [py, '-B', 'third_party/d2r/patch_nso.py',
                                                                 f'{exefs}/{module}', str(work / 'rewritten/v120'), module])
            env = next(e for n, _, e in self.calls if n == f'rewrite-{module}')
            self.assertEqual((env['DM_RULESET'], env['DM_PRIVATE_GATES']), ('native', '0'))   # README; never the defaults
        self.assertEqual(self.command('modules'), [py, '-B', 'scripts/prepare_modules.py', exefs, '--output',
                                                   str(work / 'extracted/v120/elf')])
        self.assertEqual(self.command('romfs'), [py, '-B', 'scripts/merge_romfs.py', game, update, '--keys', keys,
                                                 '--output', str(work / 'extracted/v120/romfs')])
        common = [f'WORK={work}', f'PY={py}', 'OPUS_PREFIX=/deps/opus', 'VPX_PREFIX=/deps/libvpx']
        self.assertEqual(self.command('shader-tools'), ['make', 'shader-tools', *common])
        self.assertEqual(self.command('prepare'), ['make', 'prepare', *common])
        mods = work.parent / 'mods'   # app/launcher.m mods_folder(): <work>/../mods
        self.assertEqual(self.command('patches'), [py, '-B', 'scripts/prepare_patches.py', str(mods / '1.2.0'),
                                                   '--work', str(work)])
        self.assertEqual(self.command('res-patch'), [py, '-B', 'scripts/make_res_patch.py', '1600', '900', '--work',
                                                     str(work)])
        self.assertEqual(self.command('runtime'), ['make', f'-j{os.cpu_count() or 4}', 'runtime', *common])
        partial = self.out.resolve().with_name('Bayonetta 3.app.partial')
        self.assertEqual(self.command('app'), ['make', 'app', *common, f'APP={partial}', f'GAME={update}', f'KEYS={keys}'])
        for number, name in enumerate(('tools', 'code', 'data', 'shaders', 'runtime', 'app'), 1):
            self.assertRegex(text, rf'(?m)^\[[0-9]{{2}}:[0-9]{{2}}:[0-9]{{2}}\] {number}/6 {name}: ', name)   # the time before it: tools/builder/progress.py
        self.assertIn('3/6 data: shared fonts from', text)
        self.assertEqual(sorted(p.name for p in (work / 'extracted/firmware/shared-fonts').iterdir()),
                         sorted(p.name for p in self.fonts.iterdir()))
        self.assertEqual(tree_state(GAME_DIR), game_dir_before)   # nothing written into games/by3

    def test_the_app_is_signed_by_bundle_id_and_records_its_work_folder(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['MNGWorkFolder'], str(self.work.resolve()))
        self.assertEqual(info['BY3WorkFolder'], str(self.work.resolve()))   # what app/launcher.m runs the game from
        self.assertEqual(info['MNGSourceRepo'], str(ROOT))
        self.assertEqual(info['MNGBuildPython'], sys.executable)
        self.assertEqual(info['CFBundleShortVersionString'], '1.2.0')   # make app's own keys are kept
        shown = subprocess.run(['codesign', '-d', '-r-', str(self.out)], capture_output=True, text=True)
        self.assertIn('designated => identifier "org.macnativegames.by3"', shown.stdout + shown.stderr)
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.build.bundle.register.assert_called_once_with(self.out.resolve())

    def test_a_work_folder_with_a_space_reaches_make_as_a_link_and_the_app_records_the_real_one(self):
        work = self.tmp / 'Mac Games/by3'
        code, text = self.run_build('--update', self.update, '--work', work, '-o', self.out)
        self.assertEqual(code, 0, text)
        seen = Path(next(c for c in self.command('app') if c.startswith('WORK='))[5:])
        self.assertNotIn(' ', str(seen))
        self.assertEqual(seen.resolve(), work.resolve())
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['BY3WorkFolder'], str(work.resolve()))
        self.assertEqual(info['MNGWorkFolder'], str(work.resolve()))
        seen.unlink()

    def test_without_fonts_the_build_goes_on_and_says_so(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertNotIn('shared-fonts', self.names())
        self.assertIn('3/6 data: no system fonts given; the game uses its own', text)

    def test_firmware_fonts_are_extracted_and_a_card_tries_its_own(self):
        firmware = self.tmp / 'firmware'
        firmware.mkdir()
        code, text = self.run_build('--update', self.update, '--firmware', firmware, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        cmd = self.command('shared-fonts')
        self.assertEqual(cmd[1:7], ['-B', 'scripts/extract_shared_fonts.py', '--keys', str(self.keys.resolve()),
                                    '--firmware', str(firmware.resolve())])
        self.assertEqual(cmd[-2:], ['--output', str(self.work.resolve() / 'extracted/firmware/shared-fonts')])
        card = self.tmp / 'base.xci'
        card.write_bytes(b'HEAD')
        self.calls.clear()
        shutil.rmtree(self.work)
        shutil.rmtree(self.out)
        self.fail = 'shared-fonts'   # a card image without its update partition: the game does without
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=card)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.command('shared-fonts')[5:7], ['--xci', str(card.resolve())])
        self.assertIn('WARNING: base.xci holds no system fonts', text)
        self.assertFalse((self.work / 'extracted/firmware/shared-fonts').exists())

    def test_a_second_build_reuses_every_verified_step(self):
        self.assertEqual(self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work,
                                        '-o', self.out)[0], 0)
        self.calls.clear()
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)   # fonts kept
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['shader-tools', 'prepare', 'patches', 'res-patch', 'runtime', 'app'])
        self.assertIn('2/6 code: the 1.2.0 code is already extracted and verified', text)
        self.assertIn('2/6 code: the rewritten modules are already verified', text)
        self.assertIn('3/6 data: the RomFS is already merged and verified', text)
        self.assertIn('3/6 data: the shared fonts are already in the work folder', text)
        # another update file: the code and the RomFS come from it again; the rewrite still matches its pin
        other = nsp_with_ticket(self.tmp / 'update-again.nsp', UPDATE)
        self.calls.clear()
        self.assertEqual(self.run_build('--update', other, '--work', self.work, '-o', self.out)[0], 0)
        self.assertEqual(self.names()[:3], ['extract-code', 'modules', 'romfs'])
        # one rewritten module lost: only that one is made again
        (self.work / 'rewritten/v120/main.patched.bin').unlink()
        self.calls.clear()
        self.assertEqual(self.run_build('--update', other, '--work', self.work, '-o', self.out)[0], 0)
        self.assertEqual(self.names()[:2], ['rewrite-main', 'modules'])

    def test_the_players_mods_next_to_the_work_folder_are_prepared(self):
        mods = self.work.parent / 'mods'
        (mods / '1.2.0/60fps/exefs').mkdir(parents=True)
        (mods / '1.2.0/60fps/exefs/60fps.pchtxt').write_text('@nsobid-x\n')
        (mods / 'Interface/romfs').mkdir(parents=True)
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.command('mod-Interface'), [str(self.work.resolve() / 'venv/bin/python'), '-B',
                                                         'scripts/make_mod_manifest.py', str(mods.resolve() / 'Interface/romfs'),
                                                         '--romfs', str(self.work.resolve() / 'extracted/v120/romfs')])
        self.assertLess(self.names().index('prepare'), self.names().index('mod-Interface'))   # it reads runtime-index.bin
        self.assertIn('5/6 runtime: patches 60fps from', text)
        self.assertIn('RomFS mods Interface from', text)

    def test_a_failed_step_leaves_the_installed_app_and_ends_with_its_error(self):
        (self.out / 'Contents').mkdir(parents=True)
        (self.out / 'Contents/old').write_text('old')
        self.fail = 'app'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertRegex(text.strip().splitlines()[-1], r'^ERROR: app failed')
        self.assertTrue((self.out / 'Contents/old').is_file())   # the installed app is as it was
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.fail = None
        self.calls.clear()
        self.assertEqual(self.run_build('--update', self.update, '--work', self.work, '-o', self.out)[0], 0)
        self.assertFalse((self.out / 'Contents/old').exists())
        self.assertTrue((self.out / 'Contents/MacOS/Bayonetta 3').is_file())

    def test_an_update_that_is_not_1_2_0_is_named(self):
        self.exefs['main'] = b'main 1.1.0'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is not the 1.2.0 update: its code matches none of assets/expected-v1.2.0.json',
                      text)
        self.assertEqual(self.names(), ['extract-code'])

    def test_a_rewrite_unlike_the_reference_stops_the_build(self):
        self.rewritten['main'] = b'another rewrite'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the rewritten main differs from the reference rewrite', text)
        self.assertNotIn('app', self.names())

    def test_a_romfs_unlike_the_reference_stops_the_build(self):
        self.romfs = b'another romfs'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the RomFS differs from the reference 1.2.0', text)
        self.assertNotIn('app', self.names())


class Makefile(unittest.TestCase):
    """The real Makefile, run as build.py runs it (make -n: printed, nothing made): every file it makes is in WORK or
    the app."""

    def setUp(self):
        if not shutil.which('make'):
            self.skipTest('no make')
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.work = self.tmp / 'w'

    def dry_run(self, *targets, extra=()):
        common = [f'WORK={self.work}', f'PY={self.work}/venv/bin/python', 'OPUS_PREFIX=/deps/opus',
                  'VPX_PREFIX=/deps/libvpx']
        done = subprocess.run(['make', '-n', *targets, *common, *extra], cwd=GAME_DIR, capture_output=True, text=True,
                              env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1'})
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertNotIn('../../tools/deps', done.stdout)   # opus and libvpx are given, never asked for again
        return done.stdout

    def outputs(self, text):
        found = re.findall(r'-o "([^"]+)"', text) + re.findall(r'--output "([^"]+)"', text)
        found += [p for line in re.findall(r'^\s*mkdir -p (.*)$', text, re.M) for p in re.findall(r'"([^"]+)"', line)]
        return found

    def test_every_output_lands_in_the_work_folder_or_the_app(self):
        app = self.tmp / 'A B.app.partial'
        text = self.dry_run('prepare', 'runtime', 'shader-tools', 'app', extra=[f'APP={app}', 'GAME=/g.nsp', 'KEYS=/k'])
        found = self.outputs(text)
        self.assertGreater(len(found), 20)
        for path in found:
            self.assertTrue(path.startswith((str(self.work), str(app))), path)
        self.assertIn(f'scripts/prepare_runtime.py --work "{self.work}"', text)
        self.assertIn(f'git -C "{self.work}/src/SPIRV-Cross" checkout -q aa217aeb6c9f0ace7a0ab233b28807edf45eb165', text)
        self.assertIn('-I/deps/opus/include/opus -I/deps/libvpx/include', text)   # the prefixes build.py gives
        self.assertIn(f'<string>{self.work}</string>', text)   # BY3WorkFolder, which build.py then sets to the real path

    def test_the_app_is_signed_with_its_bundle_id(self):
        source = (GAME_DIR / 'Makefile').read_text()
        lines = [l for l in source.splitlines() if 'codesign' in l and '--sign' in l]
        self.assertTrue(lines)
        for line in lines:
            self.assertIn('designated => identifier "org.macnativegames.by3"', line)
        self.assertIn('<string>org.macnativegames.by3</string>', source)
        self.assertEqual(load_build().BUNDLE_ID, 'org.macnativegames.by3')


class Downloads(unittest.TestCase):
    def test_python_packages_and_git_commits_are_in_the_offline_store(self):
        """requirements.txt holds only what the Launcher's offline store carries, at the versions games/totk pins
        (unicorn, for the rewrite check only, is in requirements-dev.txt); SPIRV-Cross is fetched at a commit the store
        carries; nothing asks for Homebrew."""
        def pins(path):
            return {l.split('#')[0].strip() for l in path.read_text().splitlines()
                    if l.split('#')[0].strip() and not l.lstrip().startswith('-r')}
        mine = pins(GAME_DIR / 'requirements.txt')
        self.assertTrue(mine)
        self.assertLessEqual(mine, pins(ROOT / 'games/totk/requirements.txt'))   # a set the offline store resolves
        self.assertIn('unicorn', (GAME_DIR / 'requirements-dev.txt').read_text())
        make = (GAME_DIR / 'Makefile').read_text()
        url = re.search(r'git clone -q (https://\S+/SPIRV-Cross\.git)', make).group(1)
        commit = re.search(r'^SPIRV_CROSS_COMMIT\s*:?=\s*([0-9a-f]{40})', make, re.M).group(1)
        from tools.deps import offline_pack
        self.assertIn((url, commit), offline_pack.git_pins())
        for path in (GAME_DIR / 'build.py', GAME_DIR / 'Makefile', *sorted((GAME_DIR / 'scripts').glob('*.py'))):
            self.assertNotRegex(path.read_text(), r'\bbrew (install|--prefix)|/opt/homebrew', path.name)


if __name__ == '__main__':
    unittest.main()
