"""Unicorn Overlord's one-command build for MNG Launcher (games/unicorn/build.py), without game files: the launcher's
arguments become the README's steps in order (extract_exefs.py --update, patch_nso.py and structck.py for main and sdk,
merge_romfs.py, the shared fonts, extract_addons.py, make shader-tools / prepare / runtime / app) with the work folder
given, each skipped when its verified output is there; a missing update, another region's or a swapped file, an unknown
add-on and a bad font folder are refused with one ERROR line; the stage lines are the ones the Launcher reads
('N/6 name: …'); the app is made as <name>.app.partial and takes the old app's place only when complete, signed with its
bundle ID as the designated requirement and recording its work folder; and nothing is written into games/unicorn
(make's own outputs land in WORK or the app: checked on make -n)."""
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
GAME_DIR = ROOT / 'games/unicorn'
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases  # noqa: E402

BASE, UPDATE, DLC1, DLC2 = '010054B01AD92000', '010054B01AD92800', '010054B01AD93001', '010054B01AD93002'
FONT_NAMES = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
              'nintendo-extension')


def load_build():
    spec = importlib.util.spec_from_file_location('unicorn_build_test', GAME_DIR / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def digest(data):
    return hashlib.sha256(data).hexdigest()


def font_folder(folder, broken=False):
    """Six fonts and their manifest, as scripts/extract_shared_fonts.py writes them."""
    folder.mkdir(parents=True)
    rows = []
    for kind, name in enumerate(FONT_NAMES):
        data = bytes(8 + 16 + kind)
        (folder / f'{kind}-{name}.bfttf').write_bytes(data)
        rows.append(dict(type=kind, name=name, bfttf_bytes=len(data), font_bytes=len(data) - 8 - (1 if broken else 0),
                         sha256='0' * 64))
    (folder / 'manifest.json').write_text(json.dumps(dict(status='pass', fonts=rows)))
    return folder


def nsp_with_ticket(path, title, filler=b''):
    """A PFS0 package holding one ticket (RSA-2048 with SHA-256, body at 0x140) whose rights ID names title."""
    ticket = bytearray(0x140 + 0x180)
    struct.pack_into('<I', ticket, 0, 0x10004)
    ticket[0x140 + 0x160:0x140 + 0x168] = bytes.fromhex(title)
    names = b'x.tik\0'
    head = b'PFS0' + struct.pack('<II', 1, len(names)) + bytes(4) + struct.pack('<QQII', 0, len(ticket), 0, 0)
    path.write_bytes(head + names + bytes(ticket) + filler)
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
        self.game = nsp_with_ticket(self.tmp / 'base.nsp', BASE)
        self.update = nsp_with_ticket(self.tmp / 'update.nsp', UPDATE)
        self.dlc1 = nsp_with_ticket(self.tmp / 'dlc1.nsp', DLC1, b'one')
        self.dlc2 = nsp_with_ticket(self.tmp / 'dlc2.nsp', DLC2, b'two')
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.work = self.tmp / 'work'
        self.out = self.tmp / 'apps/Unicorn Overlord.app'
        aoc = {i: {**pin, 'package_sha256': digest(p.read_bytes())}
               for (i, pin), p in zip(sorted(self.build.EXPECTED['aoc'].items()), (self.dlc1, self.dlc2))}
        patch = mock.patch.dict(self.build.EXPECTED, {'aoc': aoc})
        patch.start()
        self.addCleanup(patch.stop)

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(base or self.game), '-k', str(self.keys), *map(str, extra)])
        return code, text.getvalue()

    def with_update(self, *extra):
        return self.run_build('--update', self.update, *extra, '--work', self.work, '-o', self.out)


class Refusals(Case):
    def test_a_build_without_the_update_is_refused(self):
        code, text = self.run_build('--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Unicorn Overlord is built as 1.05 (Asia, 010054B01AD92000', text)
        self.assertIn('--update', text)
        self.assertFalse(self.work.exists())

    def test_another_region_or_a_swapped_file_is_refused_before_any_step(self):
        other = nsp_with_ticket(self.tmp / 'other-region.nsp', '01000A10189B4000')
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=other)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: other-region.nsp is not Unicorn Overlord (Asia, 010054B01AD92000): its tickets name '
                      '01000A10189B4000; only the Asia version 1.05 is supported', text)
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out, base=self.update)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is the update of Unicorn Overlord, not the base game: give it with --update', text)
        code, text = self.with_update('--dlc', self.game)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: base.nsp is the base game of Unicorn Overlord, not add-on 1: give it as the first file', text)
        self.assertFalse(self.work.exists())   # refused before the work folder was made

    def test_unknown_add_ons_are_refused(self):
        foreign = nsp_with_ticket(self.tmp / 'foreign.nsp', '0100F2C0115B7001')
        code, text = self.with_update('--dlc', foreign)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: foreign.nsp is not an add-on of Unicorn Overlord (Asia, 010054B01AD92000)', text)
        repacked = nsp_with_ticket(self.tmp / 'repacked.nsp', DLC1, b'repacked')
        code, text = self.with_update('--dlc', repacked)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: repacked.nsp is not one of the two add-ons of Unicorn Overlord 1.05', text)
        self.assertFalse(self.work.exists())

    def test_xcz_missing_files_a_bad_output_and_bad_fonts_are_refused(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out,
                                    base=self.tmp / 'game.xcz')
        self.assertEqual(code, 1)
        self.assertIn('ERROR: game.xcz is an XCZ: convert it to an XCI first', text)
        code, text = self.run_build('--update', self.tmp / 'missing.nsp', '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: no such file', text)
        code, text = self.with_update('--dlc', self.tmp / 'missing-dlc.nsp')
        self.assertIn('ERROR: no such file', text)
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.tmp / 'app')
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the output must end in .app', text)
        broken = font_folder(self.tmp / 'broken', broken=True)
        code, text = self.with_update('--shared-fonts', broken)
        self.assertEqual(code, 1)
        self.assertIn('expected the six shared fonts with their manifest.json', text)
        code, text = self.with_update('--firmware', self.tmp / 'nowhere')
        self.assertIn('ERROR: no such folder', text)


class StandIns(Case):
    """A stand-in for every step's tool (build.run): it records each command and writes what the real one would; the
    pinned hashes are those of the stand-ins' outputs. Signing is real (codesign on a small bundle)."""

    def setUp(self):
        super().setUp()
        self.calls = []
        self.failing = None
        self.exefs = {n: f'{n} 1.05'.encode() for n in ('main', 'main.npdm', 'rtld', 'sdk')}
        self.rewritten = {m: f'{m} rewritten'.encode() for m in ('main', 'sdk')}
        self.romfs = b'romfs 1.05'
        self.images = {'1': b'aoc one', '2': b'aoc two'}
        ex = self.build.EXPECTED
        pinned = {'exefs_sha256': {n: digest(d) for n, d in self.exefs.items()},
                  'rewritten_sha256': {f'{m}.patched.bin': digest(d) for m, d in self.rewritten.items()},
                  'romfs': {'size': len(self.romfs), 'sha256': digest(self.romfs)},
                  'aoc': {i: {**pin, 'sha256': digest(self.images[i]), 'size': len(self.images[i])}
                          for i, pin in ex['aoc'].items()}}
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
        self.calls.append((name, cmd))
        if name == self.failing:
            raise ValueError(f'{name} failed (full output: {work}/logs/{name}.log)')
        work = Path(work)
        if name == 'extract-exefs':
            out = Path(cmd[cmd.index('--output') + 1])
            out.mkdir(parents=True)
            for n, data in self.exefs.items():
                (out / n).write_bytes(data)
            source = Path(cmd[3])
            (out.parent / 'extraction-manifest.json').write_text(json.dumps(
                {'source': str(source), 'source_size': source.stat().st_size}))
        elif name.startswith('rewrite-'):
            out, module = Path(cmd[4]), cmd[5]
            (out / f'{module}.patched.bin').write_bytes(self.rewritten[module])
            for table in ('fixups', 'gates'):
                (out / f'{module}.{table}.tsv').write_text('')
        elif name == 'romfs':
            romfs = Path(cmd[cmd.index('--output') + 1])
            romfs.mkdir(parents=True)
            (romfs / 'romfs.bin').write_bytes(self.romfs)
            base, update = Path(cmd[3]), Path(cmd[4])
            (romfs / 'index.json').write_text(json.dumps({
                'status': 'pass', 'romfs_sha256': self.build.EXPECTED['romfs']['sha256'],
                'base': {'source': str(base), 'source_size': base.stat().st_size},
                'update': {'source': str(update), 'source_size': update.stat().st_size}}))
        elif name == 'addons':
            folder = Path(cmd[cmd.index('--output') + 1])
            for package in cmd[3:cmd.index('--keys')]:
                index = self.build.addon_index(Path(package))
                (folder / index).mkdir(parents=True)
                (folder / index / 'romfs.bin').write_bytes(self.images[index])
                (folder / index / 'index.json').write_text(json.dumps({'status': 'pass', 'source': package}))
        elif name == 'shared-fonts':
            font_folder(Path(cmd[cmd.index('--output') + 1]))
        elif name.startswith('nsz-'):
            folder, source = Path(cmd[cmd.index('-o') + 1]), Path(cmd[-1])
            data = self.dlc1.read_bytes() if 'dlc' in name else b'decompressed ' + source.read_bytes()
            (folder / f'{source.stem}.nsp').write_bytes(data)
        elif name == 'app-icon':
            Path(cmd[cmd.index('--output') + 1]).write_bytes(b'icns from the control data')
        elif name == 'app':
            app = Path(next(c for c in cmd if c.startswith('APP='))[4:])
            shutil.rmtree(app, ignore_errors=True)
            (app / 'Contents/MacOS').mkdir(parents=True)
            shutil.copyfile('/usr/bin/true', app / 'Contents/MacOS/Unicorn Overlord')   # copy2 would copy its system flags
            (app / 'Contents/MacOS/Unicorn Overlord').chmod(0o755)
            seen = next(c for c in cmd if c.startswith('WORK='))[5:]
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleExecutable': 'Unicorn Overlord', 'CFBundleIdentifier': 'org.macnativegames.unicorn',
                'CFBundleName': '圣兽之王', 'CFBundlePackageType': 'APPL', 'CFBundleVersion': '262144',
                'CFBundleShortVersionString': '1.05',
                'UnicornWorkFolder': seen}))

    def names(self):
        return [name for name, _ in self.calls]

    def command(self, name):
        return next(cmd for n, cmd in self.calls if n == name)


class Update(UpdateCases, StandIns):
    GAME, VERSION = 'unicorn', 'v262144'
    IMAGE = 'extracted/v262144/romfs/romfs.bin'
    PINNED = ('extracted/v262144/exefs/main', 'extracted/v262144/extraction-manifest.json', IMAGE,
              'extracted/v262144/romfs/index.json', 'extracted/v262144/aoc/2/romfs.bin')
    NEEDED = ('extracted/v262144/exefs/sdk', *PINNED[:-1])
    REWRITTEN, REWRITE = 'rewritten/v262144/main.patched.bin', 'rewrite-main'

    def full_build(self):
        return self.with_update('--dlc', self.dlc1, '--dlc', self.dlc2, '--shared-fonts', self.fonts)

    def game_files(self):
        return self.game, self.update, self.keys, self.dlc1, self.dlc2

    def fail_at(self, step):
        self.failing = step

    def test_the_add_ons_of_the_last_build_stay(self):
        self.installed()
        self.assertEqual(self.make_again()[0], 0)
        aoc = self.work / 'extracted/v262144/aoc'
        self.assertEqual({p.name: (p / 'romfs.bin').read_bytes() for p in aoc.iterdir()}, self.images)

    def test_an_app_without_add_ons_fonts_or_an_icon_is_updated_too(self):
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        for path in self.game_files():
            path.unlink()
        (self.work / 'build/AppIcon.icns').unlink()
        self.forget()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))
        self.assertFalse((self.work / 'extracted/v262144/aoc').exists())


class Steps(StandIns):
    def test_the_steps_run_in_order_with_the_launchers_arguments(self):
        game_dir_before = tree_state(GAME_DIR)
        code, text = self.with_update('--dlc', self.dlc2, '--dlc', self.dlc1, '--shared-fonts', self.fonts)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['extract-exefs', 'rewrite-main', 'structck-main', 'rewrite-sdk', 'structck-sdk',
                                        'romfs', 'addons', 'shader-tools', 'prepare', 'runtime', 'app-icon', 'app'])
        work, py, keys = self.work.resolve(), str(self.work.resolve() / 'venv/bin/python'), str(self.keys.resolve())
        exefs, rewritten = work / 'extracted/v262144/exefs', work / 'rewritten/v262144'
        self.assertEqual(self.command('extract-exefs'), [py, '-B', 'scripts/extract_exefs.py', str(self.update.resolve()),
                                                         '--update', '--keys', keys, '--output', str(exefs)])
        self.assertEqual(self.command('rewrite-main'), [py, '-B', 'third_party/d2r/patch_nso.py', str(exefs / 'main'),
                                                        str(rewritten), 'main'])
        self.assertEqual(self.command('structck-sdk'), [py, '-B', 'third_party/d2r/structck.py', str(rewritten), 'sdk',
                                                        str(exefs / 'sdk')])
        self.assertEqual(self.command('romfs'), [py, '-B', 'scripts/merge_romfs.py', str(self.game.resolve()),
                                                 str(self.update.resolve()), '--keys', keys, '--output',
                                                 str(work / 'extracted/v262144/romfs')])
        self.assertEqual(self.command('addons'), [py, '-B', 'scripts/extract_addons.py', str(self.dlc1.resolve()),
                                                  str(self.dlc2.resolve()), '--keys', keys, '--output',
                                                  str(work / 'extracted/v262144/aoc')])
        common = [f'WORK={work}', f'PY={py}', 'OPUS_PREFIX=/deps/opus', 'VPX_PREFIX=/deps/libvpx']
        self.assertEqual(self.command('shader-tools'), ['make', 'shader-tools', *common])
        self.assertEqual(self.command('prepare'), ['make', 'prepare', *common])
        self.assertEqual(self.command('runtime'), ['make', f'-j{os.cpu_count() or 4}', 'runtime', *common])
        self.assertEqual(self.command('app-icon'), [py, '-B', 'scripts/extract_app_icon.py', str(self.game.resolve()),
                                                    '--keys', keys, '--title', self.build.TITLE, '--output',
                                                    str(work / 'build/AppIcon.icns')])
        partial = self.out.resolve().with_name('Unicorn Overlord.app.partial')
        self.assertEqual(self.command('app'), ['make', 'app', *common, f'APP={partial}'])
        for number, name in enumerate(('tools', 'code', 'data', 'shaders', 'runtime', 'app'), 1):
            self.assertRegex(text, rf'(?m)^\[[0-9]{{2}}:[0-9]{{2}}:[0-9]{{2}}\] {number}/6 {name}: ', name)   # the time before it: tools/builder/progress.py
        self.assertIn('3/6 data: shared fonts from', text)
        self.assertIn('3/6 data: extracting and verifying add-on 1, 2', text)
        self.assertEqual(sorted(p.name for p in (work / 'extracted/firmware/shared-fonts').iterdir()),
                         sorted(p.name for p in self.fonts.iterdir()))
        inputs = (work / 'build-inputs.sha256').read_text()
        self.assertIn('  Makefile\n', inputs)
        self.assertIn('  assets/expected-v1.05.json\n', inputs)
        self.assertIn('  scripts/prepare_runtime.py\n', inputs)
        self.assertEqual(tree_state(GAME_DIR), game_dir_before)   # nothing written into games/unicorn

    def test_steps_run_in_the_game_folder_with_the_work_folder_as_dm_root(self):
        fresh = load_build()   # its run is not the stand-in
        with mock.patch.object(fresh.adapter, 'run_logged') as logged:
            fresh.run(['true'], self.work, 'x')
        self.assertEqual(logged.call_args.args, (['true'], self.work, 'x'))
        self.assertEqual(logged.call_args.kwargs['cwd'], GAME_DIR)
        self.assertEqual(logged.call_args.kwargs['env']['DM_ROOT'], str(self.work))

    def test_the_app_is_signed_by_bundle_id_and_records_its_work_folder(self):
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['UnicornWorkFolder'], str(self.work.resolve()))   # what app/launcher.m runs from
        self.assertEqual(info['MNGWorkFolder'], str(self.work.resolve()))
        self.assertEqual(info['MNGSourceRepo'], str(ROOT))
        self.assertEqual(info['MNGBuildPython'], sys.executable)
        self.assertEqual(info['CFBundleVersion'], '262144')   # make app's own keys are kept
        shown = subprocess.run(['codesign', '-d', '-r-', str(self.out)], capture_output=True, text=True)
        self.assertIn('designated => identifier "org.macnativegames.unicorn"', shown.stdout + shown.stderr)
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.build.bundle.register.assert_called_once_with(self.out.resolve())
        self.assertIn('3/6 data: no system shared fonts (the game draws with its own)', text)
        self.assertIn('3/6 data: no add-ons', text)

    def test_the_app_carries_the_icon_from_the_players_game_file(self):
        # MNG Launcher draws the case from the app's icon (launcher/ HomePage.swift picturePath): CFBundleIconFile in
        # Contents/Resources; no game art is in the repository (tests/test_no_game_art.py)
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIconFile'], 'AppIcon')
        self.assertEqual((self.out / 'Contents/Resources/AppIcon.icns').read_bytes(), b'icns from the control data')
        verified = subprocess.run(['codesign', '--verify', '--strict', str(self.out)], capture_output=True, text=True)
        self.assertEqual(verified.returncode, 0, verified.stderr)   # signed after the icon went in

    def test_an_icon_that_cannot_be_read_leaves_the_default_one(self):
        self.failing = 'app-icon'
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        self.assertIn('6/6 app: no icon from the game file, the app gets the default one', text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertNotIn('CFBundleIconFile', info)
        self.assertFalse((self.out / 'Contents/Resources/AppIcon.icns').exists())

    def test_an_nsz_base_gives_its_icon_from_the_decompressed_nsp(self):
        game_nsz = nsp_with_ticket(self.tmp / 'base.nsz', BASE)
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=game_nsz)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.command('app-icon')[3], str(self.work.resolve() / 'containers/base/base.nsp'))

    def test_a_work_folder_with_a_space_is_given_to_make_as_a_link_and_recorded_as_it_is(self):
        self.work = self.tmp / 'work folder'
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        seen = next(c for c in self.command('prepare') if c.startswith('WORK='))[5:]
        self.assertNotIn(' ', seen)
        self.assertEqual(Path(seen).resolve(), self.work.resolve())
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['UnicornWorkFolder'], str(self.work.resolve()))

    def test_a_second_build_reuses_every_verified_step_and_follows_the_add_ons_given(self):
        self.assertEqual(self.with_update('--dlc', self.dlc1, '--shared-fonts', self.fonts)[0], 0)
        self.calls.clear()
        code, text = self.with_update('--dlc', self.dlc1)   # fonts kept
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['shader-tools', 'prepare', 'runtime', 'app'])   # the icon is kept too
        self.assertIn('2/6 code: the 1.05 code is already extracted and verified', text)
        self.assertIn('2/6 code: the rewritten modules are already verified', text)
        self.assertIn('3/6 data: the RomFS is already merged and verified', text)
        self.assertIn('3/6 data: the shared fonts are already in the work folder', text)
        self.assertIn('3/6 data: add-on 1 already extracted and verified', text)
        aoc = self.work / 'extracted/v262144/aoc'
        self.calls.clear()
        self.assertEqual(self.with_update('--dlc', self.dlc1, '--dlc', self.dlc2)[0], 0)
        self.assertEqual(self.names()[0], 'addons')
        self.assertEqual(sorted(p.name for p in aoc.iterdir()), ['1', '2'])
        self.calls.clear()
        code, text = self.with_update()   # no add-on given: the app reports none
        self.assertEqual(code, 0, text)
        self.assertFalse(aoc.exists())
        self.assertIn('3/6 data: no add-ons (the ones an earlier build extracted are removed)', text)
        # another update file: the code and the RomFS come from it again, the rewrite still matches its pin
        other = nsp_with_ticket(self.tmp / 'update-again.nsp', UPDATE, b'again')
        self.calls.clear()
        self.assertEqual(self.run_build('--update', other, '--work', self.work, '-o', self.out)[0], 0)
        self.assertEqual(self.names()[:2], ['extract-exefs', 'romfs'])

    def test_firmware_fonts_are_extracted(self):
        firmware = self.tmp / 'firmware'
        firmware.mkdir()
        code, text = self.with_update('--firmware', firmware)
        self.assertEqual(code, 0, text)
        cmd = self.command('shared-fonts')
        self.assertEqual(cmd[1:7], ['-B', 'scripts/extract_shared_fonts.py', '--keys', str(self.keys.resolve()),
                                    '--firmware', str(firmware.resolve())])
        self.assertEqual(cmd[-2:], ['--output', str(self.work.resolve() / 'extracted/firmware/shared-fonts')])

    def test_nsz_files_are_decompressed_into_the_work_folder_once(self):
        game_nsz = nsp_with_ticket(self.tmp / 'base.nsz', BASE)
        dlc_nsz = nsp_with_ticket(self.tmp / 'dlc1.nsz', DLC1, b'compressed')
        code, text = self.run_build('--update', self.update, '--dlc', dlc_nsz, '--work', self.work, '-o', self.out,
                                    base=game_nsz)
        self.assertEqual(code, 0, text)
        work = self.work.resolve()
        self.assertEqual(self.command('nsz-base-base'), [str(work / 'venv/bin/nsz'), '-D', '--keys', str(self.keys.resolve()),
                                                         '-o', str(work / 'containers/base'), str(game_nsz.resolve())])
        self.assertEqual(self.command('romfs')[3], str(work / 'containers/base/base.nsp'))
        self.assertEqual(self.command('addons')[3], str(work / 'containers/dlc/dlc1.nsp'))
        self.calls.clear()
        self.assertEqual(self.run_build('--update', self.update, '--dlc', dlc_nsz, '--work', self.work, '-o', self.out,
                                        base=game_nsz)[0], 0)
        self.assertFalse([n for n in self.names() if n.startswith('nsz-')])   # reused

    def test_the_same_add_on_twice_is_refused(self):
        code, text = self.with_update('--dlc', self.dlc1, '--dlc', self.dlc1)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: dlc1.nsp is add-on 1 again: give each add-on once', text)

    def test_a_failed_step_leaves_the_installed_app_and_ends_with_its_error(self):
        (self.out / 'Contents').mkdir(parents=True)
        (self.out / 'Contents/old').write_text('old')
        self.failing = 'app'
        code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertRegex(text.strip().splitlines()[-1], r'^ERROR: app failed')
        self.assertTrue((self.out / 'Contents/old').is_file())   # the installed app is as it was
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.failing = None
        self.assertEqual(self.with_update()[0], 0)
        self.assertFalse((self.out / 'Contents/old').exists())
        self.assertTrue((self.out / 'Contents/MacOS/Unicorn Overlord').is_file())

    def test_an_update_that_is_not_1_05_is_named(self):
        self.exefs['main'] = b'main 1.04'
        code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is not the 1.05 update (v262144): its code matches none of '
                      'assets/expected-v1.05.json; only the Asia version 1.05 is supported', text)
        self.assertEqual(self.names(), ['extract-exefs'])

    def test_a_rewrite_unlike_the_reference_or_another_base_stops_the_build(self):
        self.rewritten['main'] = b'another rewrite'
        code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the rewritten main differs from the reference rewrite', text)
        self.assertNotIn('romfs', self.names())
        self.rewritten['main'] = b'main rewritten'
        self.romfs = b'another romfs'
        code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the merged RomFS differs from the reference 1.05', text)
        self.assertNotIn('app', self.names())


class Makefile(unittest.TestCase):
    """The real Makefile, run as build.py runs it (make -n: printed, nothing made): every file it makes is in WORK or
    the app, and the app is signed with its bundle ID."""

    def setUp(self):
        if not shutil.which('make'):
            self.skipTest('no make')
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.work = self.tmp / 'w'

    def test_every_output_lands_in_the_work_folder_or_the_app(self):
        app = self.tmp / 'A B.app.partial'
        common = [f'WORK={self.work}', f'PY={self.work}/venv/bin/python', 'OPUS_PREFIX=/deps/opus',
                  'VPX_PREFIX=/deps/libvpx', f'APP={app}']
        done = subprocess.run(['make', '-n', 'prepare', 'runtime', 'shader-tools', 'app', *common], cwd=GAME_DIR,
                              capture_output=True, text=True, env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1'})
        self.assertEqual(done.returncode, 0, done.stderr)
        text = done.stdout
        self.assertNotIn('../../tools/deps', text)   # opus and libvpx are given, never asked for again
        found = re.findall(r'-o "([^"\n]+)"', text)
        found += [p for line in re.findall(r'^[ \t]*mkdir -p (.*)$', text, re.M) for p in re.findall(r'"([^"\n]+)"', line)]
        found += re.findall(r'^[ \t]*cp [^\n]*"([^"\n]+)"$', text, re.M)
        self.assertGreater(len(found), 20)
        for path in found:
            self.assertTrue(path.startswith((str(self.work), str(app))), path)
        self.assertIn(f'scripts/prepare_runtime.py --work "{self.work}"', text)
        self.assertIn('-I/deps/opus/include/opus -I/deps/libvpx/include', text)
        self.assertIn(f'''-r='designated => identifier "org.macnativegames.unicorn"' "{app}"''', text)

    def test_every_signing_line_names_the_bundle_id(self):
        source = (GAME_DIR / 'Makefile').read_text()
        lines = [l for l in source.splitlines() if 'codesign' in l and '--sign' in l]
        self.assertTrue(lines)
        for line in lines:
            self.assertIn('designated => identifier "org.macnativegames.unicorn"', line)
        self.assertIn('<string>org.macnativegames.unicorn</string>', (GAME_DIR / 'app/Info.plist').read_text())
        self.assertEqual(load_build().BUNDLE_ID, 'org.macnativegames.unicorn')


class Downloads(unittest.TestCase):
    def test_python_packages_are_the_ones_the_offline_store_carries(self):
        """requirements.txt holds only what the Launcher's offline store carries (the same pins as games/totk's, which
        it resolves); unicorn, for third_party/d2r/equiv.py only, is in requirements-dev.txt."""
        names = [re.split(r'[=<>~ ]', l.strip(), maxsplit=1)[0].lower() for l in (GAME_DIR / 'requirements.txt').read_text().splitlines()
                 if l.strip() and not l.lstrip().startswith(('#', '-r'))]
        self.assertTrue(names)
        self.assertLessEqual(set(names), {'cryptography', 'lz4', 'capstone', 'nsz'})
        pins = lambda p: sorted(l.split('#')[0].strip() for l in p.read_text().splitlines() if l.split('#')[0].strip())
        self.assertEqual(pins(GAME_DIR / 'requirements.txt'), pins(ROOT / 'games/totk/requirements.txt'))
        self.assertIn('unicorn==', (GAME_DIR / 'requirements-dev.txt').read_text())

    def test_the_makefile_fetches_nothing(self):
        make = (GAME_DIR / 'Makefile').read_text()
        for word in ('git clone', 'curl ', 'pip install', 'wget '):
            self.assertNotIn(word, make)


if __name__ == '__main__':
    unittest.main()
