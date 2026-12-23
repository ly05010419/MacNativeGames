"""Pokémon Legends: Arceus's one-command build for MNG Launcher (games/pla/build.py), without game files: the launcher's
arguments become the README's steps in order (extract_exefs.py --update, patch_nso.py for sdk / subsdk0 / subsdk1 /
main, the base ExeFS and RomFS, merge_romfs.py, the fonts, make shader-tools / prepare / runtime / app) with the work
folder given, each skipped when its verified output is there; a card image holding base and update and a base NSP with
its update NSP (merge_romfs.py --update-file) both build; add-ons, a base NSP without its update, a swapped or foreign
NSP and a bad font folder are refused with one ERROR line; the stage lines are the ones the Launcher reads ('N/6 name:
…'); the app is made as <name>.app.partial and takes the old app's place only when complete, signed with its bundle ID
as the designated requirement and recording its work folder; and nothing is written into games/pla (make's own outputs
land in WORK: checked on make -n)."""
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
GAME_DIR = ROOT / 'games/pla'
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases  # noqa: E402

BASE, UPDATE = '01001F5010DFA000', '01001F5010DFA800'
FONT_NAMES = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
              'nintendo-extension')


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load_build():
    return load(GAME_DIR / 'build.py', 'pla_build_test')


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


def nsp_with_tickets(path, *titles):
    """A PFS0 package holding one ticket per title (RSA-2048 with SHA-256, body at 0x140) whose rights ID names it."""
    tickets = []
    for title in titles:
        ticket = bytearray(0x140 + 0x180)
        struct.pack_into('<I', ticket, 0, 0x10004)
        ticket[0x140 + 0x160:0x140 + 0x168] = bytes.fromhex(title)
        tickets.append(bytes(ticket))
    names = b''.join(f'{i}.tik\0'.encode() for i in range(len(tickets)))
    head = b'PFS0' + struct.pack('<II', len(tickets), len(names)) + bytes(4)
    table, at = b'', 0
    for i, t in enumerate(tickets):
        table += struct.pack('<QQII', at, len(t), i * 6, 0)
        at += len(t)
    path.write_bytes(head + table + names + b''.join(tickets))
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
        nsp_with_tickets(self.game, BASE)
        nsp_with_tickets(self.update, UPDATE)
        self.card = self.tmp / 'card.xci'
        self.card.write_bytes(bytes(0x100) + b'HEAD')
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.work = self.tmp / 'work'
        self.out = self.tmp / 'apps/Pokemon Legends Arceus.app'

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(base or self.game), '-k', str(self.keys), *map(str, extra)])
        return code, text.getvalue()


class Refusals(Case):
    def test_add_ons_and_a_base_nsp_without_its_update_are_refused(self):
        code, text = self.run_build('--update', self.update, '--dlc', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Pokémon Legends: Arceus takes no add-on packages', text)
        code, text = self.run_build('--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: Pokémon Legends: Arceus is built as 1.1.1', text)
        self.assertIn('--update', text)
        self.assertFalse(self.work.exists())   # refused before the work folder was made

    def test_swapped_or_foreign_packages_are_refused_before_any_step(self):
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out, base=self.update)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is the update of Pokémon Legends: Arceus, not the base game', text)
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: base.nsp is the base game of Pokémon Legends: Arceus, not the update', text)
        other = nsp_with_tickets(self.tmp / 'other.nsp', '0100F2C0115B6000')
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=other)
        self.assertEqual(code, 1)
        self.assertIn(f'ERROR: other.nsp is not Pokémon Legends: Arceus ({BASE}): its tickets name 0100F2C0115B6000', text)
        code, text = self.run_build('--update', other, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn(f'ERROR: other.nsp is not the Pokémon Legends: Arceus update ({UPDATE})', text)
        self.assertFalse(self.work.exists())

    def test_a_bad_font_folder_or_missing_firmware_folder_is_refused(self):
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
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.work / 'A.app')
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the app must be outside the work folder', text)
        code, text = self.run_build('--update', self.update, '--work', ROOT / 'scratch-pla', '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the work folder must be outside the checkout', text)
        self.assertFalse((ROOT / 'scratch-pla').exists())


class StandIns(Case):
    """A stand-in for every step's tool (build.run): it records each command and writes what the real one would; the
    pinned hashes are those of the stand-ins' outputs. Signing is real (codesign on a small bundle)."""

    def setUp(self):
        super().setUp()
        self.calls = []
        self.fail = None
        self.exefs = {n: f'{n} 1.1.1'.encode() for n in ('main', 'main.npdm', 'rtld', 'sdk', 'subsdk0', 'subsdk1')}
        self.base_main = b'main 1.0.0'
        self.rewritten = {f'{n}.patched.bin': f'{n} rewritten'.encode() for n in ('main', 'sdk', 'subsdk0', 'subsdk1')}
        self.romfs = b'romfs 1.1.1'
        pinned = {'exefs_sha256': {n: digest(d) for n, d in self.exefs.items()},
                  'base_exefs_sha256': {'main': digest(self.base_main)},
                  'rewritten_sha256': {n: digest(d) for n, d in self.rewritten.items()},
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

    @staticmethod
    def arg(cmd, flag):
        return cmd[cmd.index(flag) + 1]

    def fake_run(self, cmd, work, name, env=None):
        cmd = [str(c) for c in cmd]
        self.calls.append((name, cmd, env))
        if name == self.fail:
            raise ValueError(f'{name} failed (full output: {work}/logs/{name}.log)')
        work = Path(work)
        if name in ('extract-code', 'extract-base'):
            exefs = Path(self.arg(cmd, '--output'))
            exefs.mkdir(parents=True)
            files = self.exefs if name == 'extract-code' else {**self.exefs, 'main': self.base_main}
            for n, data in files.items():
                (exefs / n).write_bytes(data)
            source = Path(cmd[3])
            (exefs.parent / 'extraction-manifest.json').write_text(json.dumps(
                {'source': str(source), 'source_size': source.stat().st_size}))
        elif name.startswith('rewrite-'):
            module = cmd[-1]
            Path(cmd[-2], f'{module}.patched.bin').write_bytes(self.rewritten[f'{module}.patched.bin'])
        elif name == 'romfs-base':
            out = Path(self.arg(cmd, '--output'))
            out.mkdir(parents=True)
            (out / 'romfs.bin').write_bytes(b'base romfs')
            (out / 'index.json').write_text(json.dumps({'status': 'pass'}))
        elif name == 'romfs':
            out = Path(self.arg(cmd, '--output'))
            out.mkdir(parents=True)
            (out / 'romfs.bin').write_bytes(self.romfs)
            game = Path(cmd[3])
            update = Path(self.arg(cmd, '--update-file')) if '--update-file' in cmd else game
            (out / 'index.json').write_text(json.dumps({
                'status': 'pass', 'romfs_sha256': self.build.EXPECTED['romfs']['sha256'],
                'romfs_size': self.build.EXPECTED['romfs']['size'],   # as the real index (game_data.index_sha256)
                'game': {'source': str(game), 'source_size': game.stat().st_size},
                'update': {'source': str(update), 'source_size': update.stat().st_size}}))
        elif name == 'shared-fonts':
            font_folder(Path(self.arg(cmd, '--output')))
        elif name == 'app':
            app = Path(next(c for c in cmd if c.startswith('APP='))[4:])
            shutil.rmtree(app, ignore_errors=True)
            (app / 'Contents/MacOS').mkdir(parents=True)
            shutil.copyfile('/usr/bin/true', app / 'Contents/MacOS/Pokemon Legends Arceus')
            (app / 'Contents/MacOS/Pokemon Legends Arceus').chmod(0o755)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleExecutable': 'Pokemon Legends Arceus', 'CFBundleIdentifier': 'org.macnativegames.pla',
                'CFBundleName': 'Pokemon Legends Arceus', 'CFBundlePackageType': 'APPL',
                'CFBundleShortVersionString': '1.1.1', 'PLAWorkFolder': 'Work'}))

    def names(self):
        return [name for name, _, _ in self.calls]

    def command(self, name):
        return next(cmd for n, cmd, _ in self.calls if n == name)


class Update(UpdateCases, StandIns):
    GAME, VERSION = 'pla', 'v1101'
    IMAGE = 'extracted/v1101/romfs/romfs.bin'
    PINNED = ('extracted/v1101/exefs/main', 'extracted/v1101/extraction-manifest.json', IMAGE,
              'extracted/v1101/romfs/index.json')
    NEEDED = ('extracted/v1101/exefs/subsdk1', *PINNED)
    REWRITTEN, REWRITE = 'rewritten/v1101/main.patched.bin', 'rewrite-main'

    def test_a_card_image_s_app_is_updated_too_and_one_without_fonts(self):
        """The base game and its update came from one file, and the game draws with macOS's Arial Unicode."""
        code, text = self.run_build('--work', self.work, '-o', self.out, base=self.card)
        self.assertEqual(code, 0, text)
        self.card.unlink()
        self.forget()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))
        self.assertIn('no shared fonts given', text)


class Steps(StandIns):
    def test_the_steps_run_in_order_with_the_launchers_arguments(self):
        game_dir_before = tree_state(GAME_DIR)
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['extract-code', 'rewrite-sdk', 'rewrite-subsdk0', 'rewrite-subsdk1', 'rewrite-main',
                                        'extract-base', 'romfs-base', 'romfs', 'shader-tools', 'prepare', 'runtime', 'app'])
        work, py = self.work.resolve(), str(self.work.resolve() / 'venv/bin/python')
        keys, game, update = str(self.keys.resolve()), str(self.game.resolve()), str(self.update.resolve())
        titles = ['--title', BASE, '--update-title', UPDATE]
        self.assertEqual(self.command('extract-code'), [py, '-B', 'scripts/extract_exefs.py', update, '--keys', keys,
                                                        *titles, '--update', '--output', f'{work}/extracted/v1101/exefs'])
        for module in ('sdk', 'subsdk0', 'subsdk1', 'main'):
            self.assertEqual(self.command(f'rewrite-{module}'),
                             [py, '-B', 'third_party/d2r/patch_nso.py', f'{work}/extracted/v1101/exefs/{module}',
                              f'{work}/rewritten/v1101', module])
        self.assertTrue(all(env == {'DM_RULESET': 'native', 'DM_PRIVATE_GATES': '0'}
                            for name, _, env in self.calls if name.startswith('rewrite-')))
        self.assertEqual(self.command('extract-base'), [py, '-B', 'scripts/extract_exefs.py', game, '--keys', keys,
                                                        *titles, '--output', f'{work}/base/exefs'])
        self.assertEqual(self.command('romfs-base'), [py, '-B', 'scripts/extract_romfs.py', '--keys', keys, *titles,
                                                      '--manifest', f'{work}/base/extraction-manifest.json',
                                                      '--output', f'{work}/base/romfs'])
        self.assertEqual(self.command('romfs'), [py, '-B', 'scripts/merge_romfs.py', game, '--keys', keys, *titles,
                                                 '--update-file', update, '--base-romfs', f'{work}/base/romfs/romfs.bin',
                                                 '--output', f'{work}/extracted/v1101/romfs'])
        self.assertFalse((work / 'base/romfs').exists())   # the 6 GB base RomFS goes once the merged one checks out
        common = [f'WORK={work}', f'PY={py}', 'OPUS_PREFIX=/deps/opus', 'VPX_PREFIX=/deps/libvpx']
        self.assertEqual(self.command('shader-tools'), ['make', 'shader-tools', *common])
        self.assertEqual(self.command('prepare'), ['make', 'prepare', *common])
        self.assertEqual(self.command('runtime'), ['make', f'-j{os.cpu_count() or 4}', 'runtime', *common])
        partial = self.out.resolve().with_name('Pokemon Legends Arceus.app.partial')
        self.assertEqual(self.command('app'), ['make', 'app', *common, f'APP={partial}', f'GAME={game}', f'KEYS={keys}',
                                               'SIGN=0'])
        for number, name in enumerate(('tools', 'code', 'data', 'shaders', 'runtime', 'app'), 1):
            self.assertRegex(text, rf'(?m)^\[[0-9]{{2}}:[0-9]{{2}}:[0-9]{{2}}\] {number}/6 {name}: ', name)   # the time before it: tools/builder/progress.py
        self.assertIn('3/6 data: shared fonts from', text)
        self.assertEqual(sorted(p.name for p in (work / 'extracted/firmware/shared-fonts').iterdir()),
                         sorted(p.name for p in self.fonts.iterdir()))
        self.assertEqual(tree_state(GAME_DIR), game_dir_before)   # nothing written into games/pla

    def test_a_card_image_holding_both_needs_no_update_and_no_fonts(self):
        code, text = self.run_build('--work', self.work, '-o', self.out, base=self.card)
        self.assertEqual(code, 0, text)
        card = str(self.card.resolve())
        self.assertEqual(self.command('extract-code')[3], card)
        self.assertEqual(self.command('extract-base')[3], card)
        self.assertNotIn('--update-file', self.command('romfs'))
        self.assertNotIn('shared-fonts', self.names())
        self.assertIn("3/6 data: no shared fonts given: the game uses macOS's Arial Unicode", text)

    def test_the_app_is_signed_by_bundle_id_and_records_its_work_folder(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['MNGWorkFolder'], str(self.work.resolve()))
        self.assertEqual(info['MNGSourceRepo'], str(ROOT))
        self.assertEqual(info['MNGBuildPython'], sys.executable)
        self.assertEqual(info['PLAWorkFolder'], 'Work')   # make app's own keys are kept
        shown = subprocess.run(['codesign', '-d', '-r-', str(self.out)], capture_output=True, text=True)
        self.assertIn('designated => identifier "org.macnativegames.pla"', shown.stdout + shown.stderr)
        self.assertEqual(subprocess.run(['codesign', '--verify', '--strict', str(self.out)]).returncode, 0)
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.build.bundle.register.assert_called_once_with(self.out.resolve())

    def test_a_second_build_reuses_every_verified_step(self):
        self.assertEqual(self.run_build('--update', self.update, '--firmware', self.tmp, '--work', self.work,
                                        '-o', self.out)[0], 0)
        self.assertEqual(self.command('shared-fonts')[1:7], ['-B', 'scripts/extract_shared_fonts.py', '--keys',
                                                             str(self.keys.resolve()), '--firmware', str(self.tmp.resolve())])
        self.calls.clear()
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)   # fonts kept
        self.assertEqual(code, 0, text)
        self.assertEqual(self.names(), ['shader-tools', 'prepare', 'runtime', 'app'])
        self.assertIn('2/6 code: the 1.1.1 code is already extracted and verified', text)
        self.assertIn('2/6 code: the rewritten modules are already verified', text)
        self.assertIn('3/6 data: the RomFS is already merged and verified', text)
        self.assertIn('3/6 data: the shared fonts are already in the work folder', text)
        # another update file: the code and the RomFS come from it again (the base ExeFS is kept)
        other = nsp_with_tickets(self.tmp / 'update-again.nsp', UPDATE)
        self.calls.clear()
        self.assertEqual(self.run_build('--update', other, '--work', self.work, '-o', self.out)[0], 0)
        self.assertEqual(self.names()[:3], ['extract-code', 'romfs-base', 'romfs'])   # the rewrite still matches its pin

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
        self.assertTrue((self.out / 'Contents/MacOS/Pokemon Legends Arceus').is_file())

    def test_another_version_is_named(self):
        self.exefs['main'] = b'main 1.0.2'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the code in update.nsp is not the 1.1.1 update', text)
        self.assertEqual(self.names(), ['extract-code'])

    def test_a_card_without_the_update_is_named(self):
        def no_update(cmd, work, name, env=None):
            raise ValueError('extract-code failed (full output: x)\nValueError: Expected one update (BKTR) Program NCA')
        self.build.run.side_effect = no_update
        code, text = self.run_build('--work', self.work, '-o', self.out, base=self.card)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: card.xci holds no update of Pokémon Legends: Arceus.', text)

    def test_a_base_other_than_1_0_0_stops_the_build(self):
        self.base_main = b'main 1.0.1'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: base.nsp is not the 1.0.0 base game the 1.1.1 update patches', text)
        self.assertNotIn('romfs', self.names())

    def test_a_rewrite_unlike_the_reference_stops_the_build(self):
        self.rewritten['main.patched.bin'] = b'another rewrite'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: the rewritten main.patched.bin differs from the reference rewrite', text)
        self.assertNotIn('app', self.names())


class MergeUpdateFile(unittest.TestCase):
    """scripts/merge_romfs.py --update-file: the update's Program NCA and its tickets come from the second file; without
    it both come from the game file, as before (p5r, w3 and mj2013 do not call it; the card-image flow is unchanged)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        sys.path.insert(0, str(GAME_DIR / 'scripts'))
        self.addCleanup(sys.path.remove, str(GAME_DIR / 'scripts'))
        try:
            self.merge = load(GAME_DIR / 'scripts/merge_romfs.py', 'pla_merge_romfs_test')
        except ImportError as e:   # cryptography: in the build's Python
            self.skipTest(str(e))
        self.game, self.update = self.tmp / 'base.nsp', self.tmp / 'update.nsp'
        self.game.write_bytes(b'game')
        self.update.write_bytes(b'update file')
        self.base_romfs = self.tmp / 'romfs.bin'
        self.base_romfs.write_bytes(b'base')
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = 00\n')

    @staticmethod
    def header():
        """An NCA header whose first section is a RomFS (hash type 3) with a correct FS header hash."""
        hdr = bytearray(0xc00)
        struct.pack_into('<II', hdr, 0x240, 1, 2)
        fs = bytearray(0x200)
        fs[3] = 3
        hdr[0x400:0x600] = fs
        hdr[0x280:0x2a0] = hashlib.sha256(bytes(fs)).digest()
        return bytes(hdr)

    def run_merge(self, *extra):
        seen = {}
        inventory = lambda f, entries, keys: [f.name]
        tickets = lambda f, entries: {'from': f.name}
        def program(records, update=False, **_):
            seen['update' if update else 'base'] = records
            return {'nca_offset': 0, 'size': 0, 'name': 'x'}, self.header()
        def ctr(f, offset, size, key):
            seen.setdefault('ctr', []).append(f.name)
            return object()
        def ivfc(fs, total, read, image):
            image.write_bytes(b'merged')
            return [1], 6, 'sha'
        argv = ['merge_romfs.py', str(self.game), '--keys', str(self.keys), '--title', BASE, '--update-title', UPDATE,
                '--base-romfs', str(self.base_romfs), '--output', str(self.tmp / 'out'), *extra]
        with mock.patch.multiple(self.merge, container_entries=lambda f, size: ('nsp', []), common_tickets=tickets,
                                 nca_inventory=inventory, program_nca=program, nca_ctr_key=lambda h, k, t: t['from'],
                                 Ctr=ctr, BaseImage=mock.Mock(), Patched=mock.Mock(return_value=mock.Mock(total=6, from_base=4, from_update=2)), verify_ivfc=ivfc, index_romfs=lambda p: []), \
                mock.patch.object(sys, 'argv', argv), contextlib.redirect_stdout(io.StringIO()):
            self.merge.main()
        return seen, json.loads((self.tmp / 'out/index.json').read_text())

    def test_the_update_comes_from_its_own_file(self):
        seen, index = self.run_merge('--update-file', str(self.update))
        self.assertEqual(seen['base'], [str(self.game)])
        self.assertEqual(seen['update'], [str(self.update)])
        self.assertEqual(seen['ctr'], [str(self.update), str(self.game)])   # update NCA, then base NCA
        self.assertEqual(index['update'], {'source': str(self.update.resolve()), 'source_size': len(b'update file')})
        self.assertEqual(index['game']['source'], str(self.game.resolve()))

    def test_without_it_both_come_from_the_game_file(self):
        seen, index = self.run_merge()
        self.assertEqual(seen['base'], [str(self.game)])
        self.assertEqual(seen['update'], [str(self.game)])
        self.assertEqual(seen['ctr'], [str(self.game), str(self.game)])
        self.assertEqual(index['update']['source'], str(self.game.resolve()))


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
        text = self.dry_run('prepare', 'runtime', 'shader-tools', 'app',
                            extra=[f'APP={app}', 'GAME=/g.nsp', 'KEYS=/k', 'SIGN=0'])
        found = self.outputs(text)
        self.assertGreater(len(found), 20)
        for path in found:
            self.assertTrue(path.startswith((str(self.work), str(app))), path)
        self.assertIn(f'scripts/prepare_runtime.py --work "{self.work}"', text)
        self.assertIn(f'git -C "{self.work}/src/SPIRV-Cross" checkout -q aa217aeb6c9f0ace7a0ab233b28807edf45eb165', text)
        self.assertIn('-I/deps/opus/include/opus -I/deps/libvpx/include', text)   # the prefixes build.py gives
        self.assertIn('if [ "0" != 0 ]; then', text)   # SIGN=0: build.py signs after adding its keys

    def test_the_app_is_signed_with_its_bundle_id(self):
        source = (GAME_DIR / 'Makefile').read_text()
        lines = [l for l in source.splitlines() if 'codesign' in l and '--sign' in l]
        self.assertTrue(lines)
        for line in lines:
            self.assertIn('designated => identifier "org.macnativegames.pla"', line)
        self.assertIn('<string>org.macnativegames.pla</string>', source)
        self.assertEqual(load_build().BUNDLE_ID, 'org.macnativegames.pla')
        self.assertIn('SIGN ?= 1', source)   # make app on its own still signs


class Downloads(unittest.TestCase):
    def test_python_packages_and_git_commits_are_in_the_offline_store(self):
        """requirements.txt holds only what the Launcher's offline store carries (unicorn, for equiv.py only, is in
        requirements-dev.txt); SPIRV-Cross is fetched at a commit the store carries."""
        names = [re.split(r'[=<>~ ]', l.strip(), maxsplit=1)[0].lower() for l in (GAME_DIR / 'requirements.txt').read_text().splitlines()
                 if l.strip() and not l.lstrip().startswith(('#', '-r'))]
        self.assertEqual(sorted(names), ['capstone', 'cryptography', 'lz4', 'nsz'])
        self.assertIn('unicorn', (GAME_DIR / 'requirements-dev.txt').read_text())
        make = (GAME_DIR / 'Makefile').read_text()
        url = re.search(r'git clone -q (https://\S+/SPIRV-Cross\.git)', make).group(1)
        commit = re.search(r'^SPIRV_CROSS_COMMIT\s*:?=\s*([0-9a-f]{40})', make, re.M).group(1)
        from tools.deps import offline_pack
        self.assertIn((url, commit), offline_pack.git_pins())


if __name__ == '__main__':
    unittest.main()
