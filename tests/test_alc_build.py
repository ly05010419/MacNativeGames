"""Astral Chain's one-command build for MNG Launcher (games/alc/build.py), without game files: the launcher's arguments
become the README's steps in order (extract_exefs.py on the update, make rewrite, the base RomFS, merge_romfs.py, the
shared fonts, make shader-tools / prepare / patches / runtime / app) with the work folder given, each skipped when its
verified output is there; a card image holding the update and a base NSP with a separate update NSP both build; add-ons, a
swapped NSP, a base NSP without its update and a build without fonts are refused with one ERROR line; the stage lines are
the ones the Launcher reads ('N/6 name: …'); the app is made as <name>.app.partial and takes the old app's place only when
complete, signed with its bundle ID as the designated requirement and recording its work folder; nothing is written into
games/alc (make's own outputs land in WORK: checked on make -n). The merge itself runs for real on a small synthetic base
and update (real NCA headers, AES-CTR, a BKTR indirect / AES-CTR-Ex section and six IVFC levels), as one file and as two."""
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
GAME_DIR = ROOT / 'games/alc'
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases  # noqa: E402

BASE, UPDATE = '01007300020FA000', '01007300020FA800'
FONT_NAMES = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
              'nintendo-extension')


def load_build():
    spec = importlib.util.spec_from_file_location('alc_build_test', GAME_DIR / 'build.py')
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


def pfs0(path, files):
    """A PFS0 package (NSP) of (name, bytes)."""
    names = b''.join(n.encode() + b'\0' for n, _ in files)
    table, at, name_at = b'', 0, 0
    for name, data in files:
        table += struct.pack('<QQII', at, len(data), name_at, 0)
        at += len(data)
        name_at += len(name) + 1
    path.write_bytes(b'PFS0' + struct.pack('<II', len(files), len(names)) + bytes(4) + table + names
                     + b''.join(d for _, d in files))
    return path


def ticket(title):
    """A common ticket (RSA-2048 with SHA-256, body at 0x140) whose rights ID names title."""
    data = bytearray(0x140 + 0x180)
    struct.pack_into('<I', data, 0, 0x10004)
    data[0x140 + 0x160:0x140 + 0x168] = bytes.fromhex(title)
    return bytes(data)


def nsp_with_ticket(path, *titles):
    return pfs0(path, [(f'{t}.tik', ticket(t)) for t in titles])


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
        self.card = self.tmp / 'card.xci'
        self.card.write_bytes(b'\0' * 0x100 + b'HEAD')
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.work = self.tmp / 'work'
        self.out = self.tmp / 'apps/Astral Chain.app'

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(base or self.game), '-k', str(self.keys), *map(str, extra)])
        return code, text.getvalue()


class Refusals(Case):
    def test_a_base_nsp_without_its_update_and_add_ons_are_refused(self):
        code, text = self.run_build('--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Astral Chain is built as 1.0.1', text)
        self.assertIn('--update', text)
        code, text = self.run_build('--update', self.update, '--dlc', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Astral Chain has no add-on content', text)
        self.assertFalse(self.work.exists())   # refused before the work folder was made

    def test_an_nsp_holding_base_and_update_needs_no_update_file(self):
        both = nsp_with_ticket(self.tmp / 'both.nsp', BASE, UPDATE)
        self.build.check_package(both, BASE, update_given=False)   # no ValueError

    def test_swapped_or_foreign_packages_are_refused_before_any_step(self):
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out, base=self.update)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is the update of Astral Chain, not the base game: give it with --update', text)
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: base.nsp is the base game of Astral Chain, not the update: give it as the first file', text)
        other = nsp_with_ticket(self.tmp / 'other.nsp', '0100F2C0115B6000')
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=other)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: other.nsp is not Astral Chain (01007300020FA000): its tickets name 0100F2C0115B6000', text)
        self.assertFalse(self.work.exists())

    def test_a_build_without_fonts_or_with_a_bad_font_folder_is_refused(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Astral Chain loads the system shared fonts: give --firmware', text)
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

    def test_help_names_the_launchers_arguments(self):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), self.assertRaises(SystemExit):
            self.build.build(['--help'])
        for flag in ('-k', '--update', '--dlc', '--firmware', '--shared-fonts', '--work', '-o'):
            self.assertIn(flag, text.getvalue())


class StandIns(Case):
    """A stand-in for every step's tool (build.run): it records each command and writes what the real one would; the
    pinned hashes are those of the stand-ins' outputs. Signing is real (codesign on a small bundle)."""

    def setUp(self):
        super().setUp()
        self.calls = []
        self.fail = None
        self.exefs = {n: f'{n} 1.0.1'.encode() for n in ('main', 'main.npdm', 'rtld', 'sdk')}
        self.rewritten = {n: f'{n} rewritten'.encode() for n in self.build.EXPECTED['rewritten_sha256']}
        self.base_romfs, self.romfs = b'romfs 1.0.0', b'romfs 1.0.1'
        pinned = {'exefs_sha256': {n: digest(d) for n, d in self.exefs.items()},
                  'rewritten_sha256': {n: digest(d) for n, d in self.rewritten.items()},
                  'romfs_base': {**self.build.EXPECTED['romfs_base'], 'size': len(self.base_romfs),
                                 'sha256': digest(self.base_romfs)},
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
        self.calls.append((name, cmd))
        if name == self.fail:
            raise ValueError(f'{name} failed (full output: {work}/logs/{name}.log)')
        work = Path(work)
        if name in ('extract-code', 'extract-base'):
            exefs = Path(cmd[cmd.index('--output') + 1])
            exefs.mkdir(parents=True)
            for n, data in self.exefs.items():
                (exefs / n).write_bytes(data if name == 'extract-code' else b'1.0.0 ' + data)
            (exefs.parent / 'extraction-manifest.json').write_text(json.dumps({'source': cmd[3]}))
        elif name == 'rewrite':
            folder = work / 'rewritten/v101'
            folder.mkdir(parents=True, exist_ok=True)
            for n, data in self.rewritten.items():
                (folder / n).write_bytes(data)
        elif name in ('romfs-base', 'romfs'):
            romfs = Path(cmd[cmd.index('--output') + 1])
            romfs.mkdir(parents=True)
            data = self.base_romfs if name == 'romfs-base' else self.romfs
            (romfs / 'romfs.bin').write_bytes(data)
            # as scripts/extract_romfs.py and merge_romfs.py write it: the image's SHA-256 and size, which the app's
            # GameData bundle is checked against (tools/port_app/game_data.py index_sha256)
            (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': digest(data),
                                                          'romfs_size': len(data)}))
        elif name == 'shared-fonts':
            font_folder(Path(cmd[cmd.index('--output') + 1]))
        elif name == 'icon':
            Path(cmd[cmd.index('--output') + 1]).write_bytes(b'icns')
        elif name == 'app':
            app = Path(next(c for c in cmd if c.startswith('APP='))[4:])
            shutil.rmtree(app, ignore_errors=True)
            (app / 'Contents/MacOS').mkdir(parents=True)
            shutil.copyfile('/usr/bin/true', app / 'Contents/MacOS/Astral Chain')   # copy2 would copy its system flags
            (app / 'Contents/MacOS/Astral Chain').chmod(0o755)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleExecutable': 'Astral Chain', 'CFBundleIdentifier': 'org.macnativegames.alc',
                'CFBundleName': 'Astral Chain', 'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': '1.0.1',
                'ALCWorkFolder': next(c for c in cmd if c.startswith('WORK='))[5:]}))

    def names(self):
        return [name for name, _ in self.calls]

    def command(self, name):
        return next(cmd for n, cmd in self.calls if n == name)


class Update(UpdateCases, StandIns):
    GAME, VERSION = 'alc', 'v101'
    STEPS = ('shader-tools', 'prepare', 'patches', 'runtime', 'app')
    IMAGE = 'extracted/v101/romfs/romfs.bin'
    PINNED = ('extracted/v101/exefs/main', IMAGE, 'extracted/v101/romfs/index.json',
              'extracted/firmware/shared-fonts/manifest.json')
    NEEDED = ('extracted/v101/exefs/sdk', *PINNED)
    REWRITTEN = 'rewritten/v101/main.patched.bin'

    def test_an_app_without_an_icon_stays_without_one(self):
        """The icon is read from the game file once; an update has none to read and asks nothing for it."""
        self.installed()
        (self.work / 'build/AppIcon.icns').unlink()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))


class Steps(StandIns):
    def common(self):
        work = self.work.resolve()
        return [f'WORK={work}', f'PY={work / "venv/bin/python"}', 'OPUS_PREFIX=/deps/opus', 'VPX_PREFIX=/deps/libvpx']

    def test_a_base_and_a_separate_update_run_every_step_in_order(self):
        game_dir_before = tree_state(GAME_DIR)
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['extract-code', 'rewrite', 'extract-base', 'romfs-base', 'romfs', 'shader-tools',
                                        'prepare', 'patches', 'runtime', 'icon', 'app'])
        work, py, keys = self.work.resolve(), str(self.work.resolve() / 'venv/bin/python'), str(self.keys.resolve())
        titles = ['--title', BASE, '--update-title', UPDATE]
        self.assertEqual(self.command('extract-code'), [py, '-B', 'scripts/extract_exefs.py', str(self.update.resolve()),
                                                        '--keys', keys, *titles, '--update', '--output',
                                                        str(work / 'extracted/v101/exefs')])
        self.assertEqual(self.command('extract-base'), [py, '-B', 'scripts/extract_exefs.py', str(self.game.resolve()),
                                                        '--keys', keys, *titles, '--output', str(work / 'extracted/v100/exefs')])
        self.assertEqual(self.command('romfs-base'), [py, '-B', 'scripts/extract_romfs.py', '--keys', keys, *titles,
                                                      '--manifest', str(work / 'extracted/v100/extraction-manifest.json'),
                                                      '--output', str(work / 'extracted/v100/romfs')])
        self.assertEqual(self.command('romfs'), [py, '-B', 'scripts/merge_romfs.py', str(self.game.resolve()),
                                                 str(self.update.resolve()), '--keys', keys, *titles, '--base-romfs',
                                                 str(work / 'extracted/v100/romfs/romfs.bin'), '--output',
                                                 str(work / 'extracted/v101/romfs')])
        self.assertEqual(self.command('rewrite'), ['make', 'rewrite', *self.common()])
        self.assertEqual(self.command('shader-tools'), ['make', 'shader-tools', *self.common()])
        self.assertEqual(self.command('prepare'), ['make', 'prepare', *self.common()])
        self.assertEqual(self.command('patches'), ['make', 'patches', *self.common()])
        self.assertEqual(self.command('runtime'), ['make', f'-j{os.cpu_count() or 4}', 'runtime', *self.common()])
        self.assertEqual(self.command('icon'), [py, '-B', 'scripts/extract_app_icon.py', str(self.game.resolve()), '--keys',
                                                keys, '--title', BASE.lower(), '--output', str(work / 'build/AppIcon.icns')])
        partial = self.out.resolve().with_name('Astral Chain.app.partial')
        self.assertEqual(self.command('app'), ['make', 'app', *self.common(), f'APP={partial}', 'GAME=', 'KEYS=',
                                               'SELF_CONTAINED=1', 'SIGN=0'])
        for number, name in enumerate(('tools', 'code', 'data', 'shaders', 'runtime', 'app'), 1):
            self.assertRegex(text, rf'(?m)^\[[0-9]{{2}}:[0-9]{{2}}:[0-9]{{2}}\] {number}/6 {name}: ', name)   # adapter.say stamps them (progress.py parse_line)
        self.assertIn('3/6 data: shared fonts from', text)
        self.assertFalse((work / 'extracted/v100/romfs/romfs.bin').exists())   # the base image goes once merged
        self.assertTrue((work / 'extracted/v101/romfs/romfs.bin').is_file())
        self.assertEqual(sorted(p.name for p in (work / 'extracted/firmware/shared-fonts').iterdir()),
                         sorted(p.name for p in self.fonts.iterdir()))
        self.assertEqual(tree_state(GAME_DIR), game_dir_before)   # nothing written into games/alc

    def test_a_card_image_gives_the_update_and_its_own_fonts(self):
        code, text = self.run_build('--work', self.work, '-o', self.out, base=self.card)
        self.assertEqual(code, 0, text)
        card = str(self.card.resolve())
        self.assertEqual(self.command('extract-code')[3], card)
        self.assertEqual(self.command('extract-base')[3], card)
        merge = self.command('romfs')
        self.assertEqual(merge[3:5], [card, '--keys'])   # one file: the merge takes base and update from it
        fonts = self.command('shared-fonts')
        self.assertEqual(fonts[1:7], ['-B', 'scripts/extract_shared_fonts.py', '--keys', str(self.keys.resolve()), '--xci',
                                      card])
        self.assertEqual(fonts[-2:], ['--output', str(self.work.resolve() / 'extracted/firmware/shared-fonts')])

    def test_a_card_without_the_update_is_named(self):
        def no_update(cmd, work, name, env=None):
            self.calls.append((name, cmd))
            raise ValueError('extract-code failed (full output: x)\nValueError: Expected one update (BKTR) Program NCA')
        self.build.run.side_effect = no_update
        code, text = self.run_build('--work', self.work, '-o', self.out, base=self.card)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: card.xci holds no 1.0.1 update. Astral Chain is built as 1.0.1', text)

    def test_the_app_is_signed_by_bundle_id_and_records_its_work_folder(self):
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['MNGWorkFolder'], str(self.work.resolve()))
        self.assertEqual(info['ALCWorkFolder'], str(self.work.resolve()))
        self.assertEqual(info['MNGSourceRepo'], str(ROOT))
        self.assertEqual(info['MNGBuildPython'], sys.executable)
        self.assertEqual(info['CFBundleIdentifier'], 'org.macnativegames.alc')   # make app's own keys are kept
        shown = subprocess.run(['codesign', '-d', '-r-', str(self.out)], capture_output=True, text=True)
        self.assertIn('designated => identifier "org.macnativegames.alc"', shown.stdout + shown.stderr)
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.build.bundle.register.assert_called_once_with(self.out.resolve())

    def test_a_second_build_reuses_every_verified_step(self):
        self.assertEqual(self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work,
                                        '-o', self.out)[0], 0)
        self.calls.clear()
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)   # fonts kept
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['shader-tools', 'prepare', 'patches', 'runtime', 'app'])   # icon kept too
        self.assertIn('2/6 code: the 1.0.1 code is already extracted and verified', text)
        self.assertIn('2/6 code: the rewritten modules are already verified', text)
        self.assertIn('3/6 data: the RomFS is already merged and verified', text)
        self.assertIn('3/6 data: the shared fonts are already in the work folder', text)

    def test_firmware_fonts_are_extracted(self):
        firmware = self.tmp / 'firmware'
        firmware.mkdir()
        code, text = self.run_build('--update', self.update, '--firmware', firmware, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.command('shared-fonts')[5:7], ['--firmware', str(firmware.resolve())])

    def test_a_failed_step_leaves_the_installed_app_and_ends_with_its_error(self):
        (self.out / 'Contents').mkdir(parents=True)
        (self.out / 'Contents/old').write_text('old')
        self.fail = 'app'
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertRegex(text.strip().splitlines()[-1], r'^ERROR: app failed')
        self.assertTrue((self.out / 'Contents/old').is_file())   # the installed app is as it was
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.fail = None
        self.calls.clear()
        self.assertEqual(self.run_build('--update', self.update, '--work', self.work, '-o', self.out)[0], 0)
        self.assertFalse((self.out / 'Contents/old').exists())
        self.assertTrue((self.out / 'Contents/MacOS/Astral Chain').is_file())

    def test_an_icon_that_cannot_be_read_does_not_stop_the_build(self):
        self.fail = 'icon'
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertIn('6/6 app: no icon (icon failed', text)

    def test_code_or_a_rewrite_unlike_the_reference_stops_the_build(self):
        self.rewritten['main.patched.bin'] = b'another rewrite'
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the rewritten main.patched.bin differs from the reference rewrite', text)
        self.assertNotIn('app', self.names())
        shutil.rmtree(self.work)
        self.exefs['main'] = b'main 1.0.0'
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the code in update.nsp is not 1.0.1', text)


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
        return done.stdout

    def test_every_output_lands_in_the_work_folder_or_the_app(self):
        before = tree_state(GAME_DIR)
        app = self.tmp / 'A B.app.partial'
        text = self.dry_run('rewrite', 'prepare', 'patches', 'runtime', 'shader-tools', 'app',
                            extra=[f'APP={app}', 'GAME=', 'KEYS=', 'SELF_CONTAINED=1', 'SIGN=0'])
        text = text.replace('$W', f'{app}/Contents/Resources/work')   # the self-contained copy's shell variable
        found = re.findall(r'-o "([^"]+)"', text) + re.findall(r'--output "([^"]+)"', text)
        found += [p for line in re.findall(r'^\s*mkdir -p (.*)$', text, re.M) for p in re.findall(r'"([^"]+)"', line)]
        found += re.findall(r'cp (?:-\S+ )?"[^"]+" "([^"]+)"', text)
        self.assertGreater(len(found), 20)
        for path in found:
            self.assertTrue(path.startswith((str(self.work), str(app))), path)
        self.assertIn(f'--work "{self.work}"', text)   # make prepare / patches
        self.assertIn(f'git -C "{self.work}/src/SPIRV-Cross" checkout -q aa217aeb6c9f0ace7a0ab233b28807edf45eb165', text)
        self.assertIn('-I/deps/opus/include/opus -I/deps/libvpx/include', text)   # the prefixes build.py gives
        self.assertTrue('if [ "0" = "1" ]; then codesign' in text, 'SIGN=0 still signs')   # SIGN=0: build.py signs after adding its keys
        self.assertIn('if [ -n "" ] && [ -n "" ]; then cd scripts', text)   # GAME= empty: build.py makes the icon itself
        self.assertEqual(tree_state(GAME_DIR), before)

    def test_the_rewrite_writes_into_the_work_folder(self):
        text = self.dry_run('rewrite')
        self.assertIn(f'DM_RULESET=native DM_PRIVATE_GATES=0 "{self.work}/venv/bin/python" -B third_party/d2r/patch_nso.py '
                      f'"{self.work}/extracted/v101/exefs/$m" "{self.work}/rewritten/v101" $m', text)
        self.assertIn('for m in sdk main', text)

    def test_the_app_is_signed_with_its_bundle_id(self):
        source = (GAME_DIR / 'Makefile').read_text()
        lines = [l for l in source.splitlines() if 'codesign' in l and '--sign' in l]
        self.assertTrue(lines)
        for line in lines:
            self.assertIn('designated => identifier "org.macnativegames.alc"', line)
        self.assertIn('<string>org.macnativegames.alc</string>', source)
        self.assertEqual(load_build().BUNDLE_ID, 'org.macnativegames.alc')
        self.assertIn('SIGN ?= 1', source)   # make app by hand still signs


class Downloads(unittest.TestCase):
    def test_python_packages_and_git_commits_are_in_the_offline_store(self):
        """requirements.txt holds only what the Launcher's offline store carries (unicorn, for the rewrite's equivalence
        check only, is in requirements-dev.txt); SPIRV-Cross is fetched at a commit the store carries."""
        lines = [l.split('#')[0].strip() for l in (GAME_DIR / 'requirements.txt').read_text().splitlines()]
        pins = [l for l in lines if l and not l.startswith('-r')]
        self.assertEqual(sorted(p.split('==')[0] for p in pins), ['capstone', 'cryptography', 'lz4', 'nsz'])
        carried = set()
        for folder in ('games/totk', 'games/ori', 'games/ot0', 'games/ssbu'):
            carried |= {l.split('#')[0].strip() for l in (ROOT / folder / 'requirements.txt').read_text().splitlines()}
        self.assertLessEqual(set(pins), carried)   # the same pins as games the store already carries
        self.assertIn('unicorn', (GAME_DIR / 'requirements-dev.txt').read_text())
        make = (GAME_DIR / 'Makefile').read_text()
        url = re.search(r'git clone -q (https://\S+/SPIRV-Cross\.git)', make).group(1)
        commit = re.search(r'^SPIRV_CROSS_COMMIT\s*:?=\s*([0-9a-f]{40})', make, re.M).group(1)
        from tools.deps import offline_pack
        self.assertIn((url, commit), offline_pack.git_pins())
        self.assertNotRegex(make, r'brew |dotnet|cmake|glslang|xcodegen|curl |wget ')


# --- a real merge of a synthetic base and update ----------------------------------------------------------------------

BLOCK, NODE = 0x1000, 0x4000


def encrypt(key, mode, data):
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms
    ctx = Cipher(algorithms.AES(key), mode).encryptor()
    return ctx.update(data) + ctx.finalize()


def ctr(key, upper, absolute, data):
    from cryptography.hazmat.primitives.ciphers import modes
    return encrypt(key, modes.CTR(upper + (absolute // 16).to_bytes(8, 'big')), data)


def padded(data, size=BLOCK):
    return data + bytes(-len(data) % size)


def romfs_image(name, content, size):
    """A RomFS of one file: header, one root directory, one file entry, the file's data at data_off."""
    dirs = struct.pack('<6I', 0, 0xffffffff, 0xffffffff, 0, 0xffffffff, 0)
    entry = padded(struct.pack('<IIQQII', 0, 0xffffffff, 0, len(content), 0xffffffff, len(name)) + name.encode(), 4)
    data_off = 0x2000
    header = struct.pack('<10Q', 80, 0x100, 0, 0x100, len(dirs), 0x200, 0, 0x200, len(entry), data_off)
    image = bytearray(size)
    image[:80], image[0x100:0x100 + len(dirs)], image[0x200:0x200 + len(entry)] = header, dirs, entry
    image[data_off:data_off + len(content)] = content
    return bytes(image), data_off


def bucket(total, rows, entry_size):
    """A one-set bucket tree: the L1 node, then the entry set (rows already packed)."""
    l1 = padded(struct.pack('<iiq', 0, 1, total), NODE)
    node = padded(struct.pack('<iiq', 0, len(rows), total) + b''.join(rows), NODE)
    assert len(rows) * entry_size <= NODE - 16
    return l1 + node


class Nca:
    """NCA3 headers encrypted with a made-up header key, the section key in the key area (application, generation 0)."""

    def __init__(self):
        self.header_key = os.urandom(32)
        self.kaek = os.urandom(16)
        self.key = os.urandom(16)

    def keys_text(self):
        return f'header_key = {self.header_key.hex()}\nkey_area_key_application_00 = {self.kaek.hex()}\n'

    def make(self, content_type, title, sections=()):
        """sections: [(FS header, body as stored)], laid out from 0xc00."""
        from cryptography.hazmat.primitives.ciphers import modes
        hdr = bytearray(0xc00)
        hdr[0x200:0x204] = b'NCA3'
        hdr[0x205] = content_type
        struct.pack_into('<Q', hdr, 0x210, int(title, 16))
        area = bytearray(64)
        area[32:48] = self.key
        hdr[0x300:0x340] = encrypt(self.kaek, modes.ECB(), bytes(area))
        body, at = b'', 0xc00
        for i, (fs, data) in enumerate(sections):
            data = padded(data, 512)
            struct.pack_into('<II', hdr, 0x240 + 16 * i, at // 512, (at + len(data)) // 512)
            hdr[0x400 + 512 * i:0x600 + 512 * i] = fs
            hdr[0x280 + 32 * i:0x2a0 + 32 * i] = hashlib.sha256(fs).digest()
            body += data
            at += len(data)
        struct.pack_into('<Q', hdr, 0x208, 0xc00 + len(body))
        raw = b''.join(encrypt(self.header_key, modes.XTS(i.to_bytes(16, 'big')), bytes(hdr[i * 512:(i + 1) * 512]))
                       for i in range(6))
        return raw + body


def synthetic_game(nca, base_l5=0x6000):
    """(base program NCA, base meta NCA, update program NCA, update meta NCA, base RomFS image, expected merged RomFS).
    The merged level 5 takes its first block from the base image and the rest (the file's data) from the update; the
    hash levels 0-4 come from the update; all six levels are real SHA-256 trees (block 4 KiB)."""
    size5 = 3 * BLOCK
    merged, data_off = romfs_image('chapter01.dat', b'Astral Chain 1.0.1 data', size5)
    from_base = BLOCK
    base_image = merged[:from_base] + b'\xee' * (size5 - from_base)   # the base's own (older) data after it
    levels, data = [merged], merged
    for _ in range(5):   # level 4 hashes level 5's blocks ... level 0 hashes level 1
        data = b''.join(hashlib.sha256(padded(data[i:i + BLOCK])).digest() for i in range(0, len(data), BLOCK))
        levels.insert(0, data)
    master = hashlib.sha256(padded(levels[0])).digest()
    l5 = 5 * BLOCK
    total = l5 + size5
    hash_region = b''.join(padded(level) for level in levels[:5])
    tail = merged[from_base:]
    payload = hash_region + tail
    ind_off = len(padded(payload, 16))
    ind = bucket(total, [struct.pack('<qqi', 0, 0, 1), struct.pack('<qqi', l5, base_l5, 0),
                         struct.pack('<qqi', l5 + from_base, len(hash_region), 1)], 0x14)
    ex_off = ind_off + len(ind)
    gen0, generation, secure = 1, 2, 7
    upper = lambda g: struct.pack('>II', secure, g)
    ex = bucket(ex_off, [struct.pack('<qB3xi', 0, 0, generation)], 0x10)
    start = 0xc00
    body = (ctr(nca.key, upper(generation), start, padded(payload, 16) + ind)
            + ctr(nca.key, upper(gen0), start + ex_off, ex))
    fs = bytearray(512)
    fs[2:5] = bytes([0, 3, 4])
    fs[8:12] = b'IVFC'
    struct.pack_into('<III', fs, 12, 0x20000, 32, 7)
    offsets = [i * BLOCK for i in range(5)] + [l5]
    for j, (offset, level) in enumerate(zip(offsets, levels)):
        struct.pack_into('<QQII', fs, 0x18 + 24 * j, offset, len(level), 12, 0)
    fs[0xc8:0xe8] = master
    struct.pack_into('<QQ', fs, 0x100, ind_off, len(ind))
    struct.pack_into('<4sIi', fs, 0x110, b'BKTR', 1, 3)
    struct.pack_into('<QQ', fs, 0x120, ex_off, len(ex))
    struct.pack_into('<4sIi', fs, 0x130, b'BKTR', 1, 1)
    struct.pack_into('<II', fs, 0x140, gen0, secure)
    base_fs = bytearray(512)
    base_fs[2:5] = bytes([0, 3, 3])
    struct.pack_into('<QQII', base_fs, 0x18 + 5 * 24, base_l5, size5, 12, 0)
    return (nca.make(0, BASE, [(bytes(base_fs), bytes(512))]), nca.make(1, BASE),
            nca.make(0, BASE, [(bytes(fs), body)]), nca.make(1, UPDATE), base_image, merged, data_off)


@unittest.skipUnless(importlib.util.find_spec('cryptography'), 'the merge needs cryptography (games/alc/requirements.txt)')
class Merge(unittest.TestCase):
    """scripts/merge_romfs.py run for real (its own process: the game's scripts import each other by bare name)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.nca = Nca()
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text(self.nca.keys_text())
        (self.base_nca, self.base_meta, self.update_nca, self.update_meta, base_image, self.merged,
         self.data_off) = synthetic_game(self.nca)
        self.base_romfs = self.tmp / 'base-romfs.bin'
        self.base_romfs.write_bytes(base_image)
        self.base = pfs0(self.tmp / 'base.nsp', [('b0.nca', self.base_nca), ('b1.cnmt.nca', self.base_meta)])
        self.update = pfs0(self.tmp / 'update.nsp', [('u0.nca', self.update_nca), ('u1.cnmt.nca', self.update_meta)])
        self.both = pfs0(self.tmp / 'both.nsp', [('b0.nca', self.base_nca), ('b1.cnmt.nca', self.base_meta),
                                                ('u0.nca', self.update_nca), ('u1.cnmt.nca', self.update_meta)])

    def merge(self, *files, output='out'):
        before = tree_state(GAME_DIR)
        done = subprocess.run([sys.executable, '-B', str(GAME_DIR / 'scripts/merge_romfs.py'), *map(str, files),
                               '--keys', str(self.keys), '--title', BASE, '--update-title', UPDATE,
                               '--base-romfs', str(self.base_romfs), '--output', str(self.tmp / output)],
                              capture_output=True, text=True, env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1'})
        self.assertEqual(tree_state(GAME_DIR), before)   # nothing written into games/alc
        return done

    def check(self, done, output, update_file):
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn('IVFC level 5: 3 blocks verified', done.stdout)
        out = self.tmp / output
        self.assertEqual((out / 'romfs.bin').read_bytes(), self.merged)
        index = json.loads((out / 'index.json').read_text())
        self.assertEqual(index['status'], 'pass')
        self.assertEqual(index['romfs_sha256'], digest(self.merged))
        self.assertEqual(index['files'], [dict(path='chapter01.dat', offset=self.data_off, size=23)])
        self.assertEqual(index['bytes_from_base'], BLOCK)
        self.assertEqual(index['update']['source'], str(update_file.resolve()))
        self.assertEqual(index['base_romfs']['sha256'], digest(self.base_romfs.read_bytes()))

    def test_a_base_nsp_and_a_separate_update_nsp(self):
        self.check(self.merge(self.base, self.update, output='two'), 'two', self.update)

    def test_one_file_holding_base_and_update(self):
        self.check(self.merge(self.both, output='one'), 'one', self.both)
        self.check(self.merge(self.both, self.both, output='same'), 'same', self.both)   # the same file twice is one file

    def test_wrong_files_and_a_flipped_byte_are_refused(self):
        done = self.merge(self.base, output='no-update')
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('Expected one update (BKTR) Program NCA', done.stderr)
        done = self.merge(self.update, self.base, output='swapped')
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('Expected base game metadata', done.stderr)
        broken = bytearray(self.base_romfs.read_bytes())
        broken[0x100] ^= 1   # the root directory entry, inside the block the merge takes from the base
        self.base_romfs.write_bytes(bytes(broken))
        done = self.merge(self.base, self.update, output='flipped')
        self.assertNotEqual(done.returncode, 0)
        self.assertIn('IVFC level 5 block 0 failed', done.stderr)


if __name__ == '__main__':
    unittest.main()
