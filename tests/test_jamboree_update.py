"""The express update of Super Mario Party Jamboree (update_runtime.py): scripts/build_jamboree.py's own steps on the work
folder of an earlier build, without the game files. No game file is used: the game data is made up, with pins of its own, and
the readers of game files, the rewriter, the compiler and the translator are stand-ins. The checks of the extraction, the
packing (scripts/package_app.py) and codesign are the real ones."""
import hashlib
import json
from pathlib import Path
import plistlib
import shutil
import struct
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT)]
from port_update_cases import ScriptCases  # noqa: E402
from tools.port_app import bundle  # noqa: E402

SCRIPTS = ROOT / 'games/jamboree/scripts'
OWN = ('inputs', 'prepare_runtime', 'prepare_shaders', 'package_app', 'shader_inventory', 'vertex_compaction', 'relr')
TREE = 'jamboree'
LOCAL = f'{TREE}/extracted/local'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def registration(title_id, modules):
    """An NRR naming these modules (scripts/inputs.py registered_modules)."""
    blob = bytearray(0x350 + 32 * len(modules))
    blob[:4] = b'NRR0'
    struct.pack_into('<QI', blob, 0x330, int(title_id, 16), len(blob))
    struct.pack_into('<II', blob, 0x340, 0x350, len(modules))
    for at, module in enumerate(modules):
        blob[0x350 + 32 * at:0x370 + 32 * at] = hashlib.sha256(module).digest()
    return bytes(blob)


class Jamboree(ScriptCases, unittest.TestCase):
    GAME, VERSION, SCRIPT = 'jamboree', 'v458752', 'games/jamboree/scripts/build_jamboree.py'
    MODULES = (b'the first module', b'the second module')
    STEPS, BEFORE, FAILING = ('prepare-runtime', 'make', 'prepare-shaders', 'app'), 0, 'make'
    FAILED = r'(?m)^ERROR: build_jamboree\.py stopped: make failed'
    NEEDED = (f'{LOCAL}/exefs/main', f'{LOCAL}/exefs/subsdk0', f'{LOCAL}/exefs/sdk', f'{LOCAL}/romfs/index.json',
              f'{LOCAL}/romfs/romfs.bin', f'{LOCAL}/nro/manifest.json',
              f'{TREE}/extracted/firmware/shared-fonts/manifest.json')
    PINNED = (f'{LOCAL}/exefs/main', f'{LOCAL}/exefs/sdk', f'{LOCAL}/romfs/index.json', f'{LOCAL}/romfs/romfs.bin',
              f'{LOCAL}/nro/manifest.json', f'{LOCAL}/nro/{sha(MODULES[1])}.nro',
              f'{TREE}/extracted/firmware/shared-fonts/manifest.json')
    IMAGE, REWRITTEN = f'{LOCAL}/romfs/romfs.bin', f'{TREE}/rewritten/local/main.patched.bin'
    SHARED_FONTS = ('standard', 'simplified-chinese', 'simplified-extension', 'traditional-chinese', 'korean-font', 'nintendo-extension')

    def setUp(self):
        for patcher in (mock.patch.dict(sys.modules), mock.patch.object(sys, 'path', [str(SCRIPTS), *sys.path])):
            patcher.start()
            self.addCleanup(patcher.stop)
        for name in OWN:   # another game's
            sys.modules.pop(name, None)
        self.addCleanup(lambda: [sys.modules.pop(name, None) for name in OWN])
        super().setUp()

    # --- made-up game data and the pins of it ----------------------------------------------------------------------------

    def files(self):
        title = self.script.EXPECTED['title_id']
        return {'a/first.bin': b'the first file', 'nro/one.nro': self.MODULES[0], 'nro/two.nro': self.MODULES[1],
                '.nrr/all.nrr': registration(title, self.MODULES), 'z.bin': b'the last file' * 50}

    def rewrites(self):
        """What rewrite_nros.py leaves of each module."""
        return {f'{sha(module)}.{part}': b'' if part == 'gates.tsv' else f'{part} of '.encode() + module
                for module in self.MODULES for part in self.inputs.NRO_PARTS}

    def pins(self):
        files, expected = self.files(), self.script.EXPECTED
        whole = b''.join(files[name] for name in sorted(files, key=str.encode))
        table = ''.join(f'nro/{name} {sha(data)}\n' for name, data in sorted(
            self.rewrites().items(), key=lambda row: (row[0].split('.')[0], self.inputs.NRO_PARTS.index(row[0].split('.', 1)[1]))))
        return dict(exefs_sha256={name: sha(f'{name} of the update'.encode()) for name in expected['exefs_sha256']},
                    rewritten_sha256={name: sha(f'{name} rewritten'.encode()) for name in expected['rewritten_sha256']},
                    romfs_files=len(files), romfs_size=len(whole), romfs_sha256=sha(whole), nro_count=len(self.MODULES),
                    nrr_sha256=sha(files['.nrr/all.nrr']), nro_table_sha256=sha(table.encode()),
                    runtime_index_sha256=sha(b'the runtime\'s index'))

    def stand_ins(self):
        self.inputs = sys.modules['inputs']
        pins = mock.patch.dict(self.script.EXPECTED, self.pins())
        pins.start()
        self.addCleanup(pins.stop)
        prefix = self.tmp / 'deps'
        for name in ('libopus.a', 'libvpx.a'):
            self.write(prefix / 'lib' / name, b'!<arch>')
        self.cross = self.tmp / 'SPIRV-Cross'
        self.cross.mkdir()
        packages = dict(line.split('==') for line in (ROOT / 'games/jamboree/requirements.txt').read_text().splitlines()
                        if line and not line.startswith('#'))
        self.patch(self.script, 'version', packages.__getitem__)
        self.patch(self.script, 'cross_source', lambda source, dest: self.write(dest / 'main.cpp', b'int main() {}'))
        self.patch(self.script.prepare_runtime, 'prepare', self.prepare_runtime)
        self.patch(self.script.prepare_shaders, 'prepare', self.prepare_shaders)
        self.patch(self.build, 'deps_env', lambda: {})
        environment = mock.patch.dict('os.environ', OPUS_PREFIX=str(prefix), VPX_PREFIX=str(prefix))
        environment.start()
        self.addCleanup(environment.stop)
        self.patch(self.build, 'spirv_cross', lambda work: self.cross)
        self.patch(self.build, 'check_space', lambda work: None)
        self.patch(self.build.adapter, 'python_for', lambda work, **_: Path(sys.executable))
        self.patch(self.build.adapter, 'run_logged', self.read_game)
        self.patch(bundle, 'register', lambda app: self.registered.append(str(app)))
        self.patch(bundle, 'remove_in_background', shutil.rmtree)
        self.patch(bundle, 'compile_launcher', self.launcher)
        self.patch(bundle, 'check_launcher', lambda program: None)
        self.icon = b'icns' + b'the game\'s icon'

    # --- the steps' stand-ins --------------------------------------------------------------------------------------------

    def read_game(self, cmd, work, name, **_):
        """build.py's readers of the game files, which write into <work>/input."""
        words = [str(c) for c in cmd]
        self.calls.append((name, words))
        out = self.after(words, '--output')
        if name == 'extract-exefs':
            for file in self.script.EXPECTED['exefs_sha256']:
                self.write(out / file, f'{file} of the update'.encode())
        elif name == 'merge-romfs':
            image, rows = b'HEADER', []
            for path, data in self.files().items():
                rows.append(dict(path=path, offset=len(image), size=len(data)))
                image += data
            self.write(out / 'romfs.bin', image)
            self.write(out / 'index.json', json.dumps(dict(files=rows)).encode())
        elif self.icon:
            self.write(out, self.icon)
        else:
            raise ValueError('app-icon failed (full output: x)')

    def tool(self, name, words):
        tree = self.work / TREE
        if name == 'rewrite-nros':
            for file, data in self.rewrites().items():
                self.write(self.after(words, '--output') / file, data)
        elif name.startswith('rewrite-'):
            module = words[-1]
            for file in self.script.EXPECTED['rewritten_sha256']:
                if file.split('.')[0] == module:
                    self.write(Path(words[-2]) / file, f'{file} rewritten'.encode())
        else:
            self.assertEqual(name, 'make')
            self.program(tree / 'build/jamboree-native')
            self.program(tree / 'build/spirv-cross/spirv-cross')
            (tree / 'build/shader-service').mkdir(parents=True, exist_ok=True)
            shutil.copyfile(self.script.TRANSLATOR, tree / 'build/shader-service/totk_xlate')

    def prepare_runtime(self, work):
        self.calls.append(('prepare-runtime', []))
        for name in ('runtime_tables.h', 'nro_digests.h', 'shared_fonts_config.h', 'romfs_config.h'):
            self.write(work / 'build' / name, b'/* the tables */')
        self.write(work / 'extracted/local/romfs/runtime-index.bin', b'the runtime\'s index')
        return {}

    def prepare_shaders(self, work, jobs):
        """The seed's own decision to stay is tested in games/jamboree/tests/test_build.py."""
        self.calls.append(('prepare-shaders', []))
        seed, files = work / 'build/shader-seed', {'one.metal': b'// msl', 'pso_manifest.tsv': b''}
        for name, data in files.items():
            self.write(seed / name, data)
        self.write(seed / 'seed-manifest.json', json.dumps(dict(
            schema=1, chain=self.script.prepare_shaders.CHAIN, shaders=1, variants=1,
            files={name: sha(data) for name, data in files.items()})).encode())

    def launcher(self, source, program, **_):
        self.calls.append(('app', [str(source)]))
        self.program(program)

    def relay(self, cmd, **_):
        """The script ends with its ERROR line as the message of its exit."""
        cmd = [str(c) for c in cmd]
        self.assertEqual(cmd[1], str(self.ran_from()))
        self.ran = cmd
        try:
            self.script.main(cmd[2:])
        except SystemExit as ended:
            self.assertRegex(str(ended.code), '^ERROR: ')
            raise ValueError(f'{Path(cmd[1]).name} stopped: {str(ended.code)[7:]}') from None

    def run_tool(self, cmd, log, *_, **__):
        name = Path(log).stem
        if name == self.failing:
            self.calls.append((name, [str(c) for c in cmd]))
            raise ValueError(f'{name} failed (full output: {log})\nthe tool said why')
        super().run_tool(cmd, log)

    # --- what is this game's own -----------------------------------------------------------------------------------------

    def test_the_game_s_icon_stays(self):
        """The work folder does not keep the icon: a build deletes what it read once the app is made."""
        self.installed()
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual((self.out / 'Contents/Resources/AppIcon.icns').read_bytes(), self.icon)
        self.assertEqual(plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())['CFBundleIconFile'], 'AppIcon')

    def test_an_app_made_without_an_icon_stays_without_one(self):
        self.icon = None
        self.installed()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertNotIn('CFBundleIconFile', plistlib.loads((self.out / 'Contents/Info.plist').read_bytes()))

    def test_the_rewritten_code_and_the_image_are_not_made_again(self):
        self.installed()
        image = next((self.out / 'Contents/Helpers').glob('GameData-*.bundle')) / 'Contents/Resources/romfs.bin'
        kept = [image, self.work / self.REWRITTEN, self.work / TREE / f'rewritten/local/nro/{sha(self.MODULES[0])}.patched.bin']
        before = [(path.stat().st_ino, path.stat().st_ctime_ns) for path in kept]
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual([(path.stat().st_ino, path.stat().st_ctime_ns) for path in kept], before)

    def test_a_damaged_module_is_rewritten_too(self):
        self.installed()
        path = self.work / TREE / f'rewritten/local/nro/{sha(self.MODULES[1])}.fixups.tsv'
        path.write_bytes(b'cut')
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertIn('rewrite-nros', self.step_names())
        self.assertEqual(path.read_bytes(), self.rewrites()[path.name])

    def test_the_steps_are_the_launcher_s(self):
        self.installed()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertRegex(text, r'\[[0-9:]{8}\] 1/6 tools: ')
        self.assertIn('--from-work', self.ran)
        self.assertEqual(self.ran[self.ran.index('--from-work') + 1], '2.3.0')

    def test_a_full_build_after_an_update_reads_the_game_files_again(self):
        self.installed()
        self.assertEqual(self.make_again()[0], 0)
        for path in self.game_files():
            path.write_bytes(b'PFS0' + path.name.encode())
        self.forget()
        code, text = self.full_build()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names()[:2], ['extract-exefs', 'merge-romfs'])

    def test_the_command_names_the_script_in_an_error(self):
        """'python -B script' was reported as '-B stopped: …' (tools/port_app/adapter.relay names the second word)."""
        self.failing = 'make'
        code, text = self.full_build()
        self.assertEqual(code, 1)
        self.assertRegex(text, r'(?m)^ERROR: build_jamboree\.py stopped: make failed')


if __name__ == '__main__':
    unittest.main()
