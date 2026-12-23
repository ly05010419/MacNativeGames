"""打包器回归测试：只用合成文件，不依赖密钥或游戏数据。"""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import package_app as app


class PackageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def put(self, relative, data=b'test'):
        p = self.root / relative
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        return p

    def fixture(self):
        exefs = {}
        for name in (*app.MODULES, 'rtld', 'main.npdm'):
            p = self.put('extracted/base/exefs/' + name, name.encode())
            exefs[name] = app.digest(p)
        rows = []
        for name in app.MODULES:
            p = self.put(f'rewritten/base/{name}.patched.bin', (name + '-patched').encode())
            rows.append(f'{{.name="{name}",.digest="{app.digest(p)}"}},')
        self.put('build/runtime_tables.h', '\n'.join(rows).encode())
        image = self.put('extracted/base/romfs/romfs.bin', b'romfs')
        index = self.put('extracted/base/romfs/runtime-index.bin', b'index')
        self.put('build/romfs_config.h', (f'#define ROMFS_IMAGE_SHA256 "{app.digest(image)}"\n'
                                       f'#define ROMFS_INDEX_SHA256 "{app.digest(index)}"\n').encode())
        expected = {'version': 'v1.0.0.209', 'title_id': '010097F018538000',
                    'exefs': exefs, 'romfs_sha256': app.digest(image)}
        self.put('assets/expected-base.json', json.dumps(expected).encode())
        fonts = []
        for n in range(6):
            p = self.put(f'extracted/firmware/shared-fonts/{n}-font.bfttf', bytes([n]))
            fonts.append({'type': n, 'name': 'font', 'sha256': app.digest(p)})
        self.put('extracted/firmware/shared-fonts/manifest.json',
                 json.dumps({'status': 'pass', 'fonts': fonts}).encode())
        return expected

    def test_verified_allowlist_does_not_copy_secrets_or_tests(self):
        expected = self.fixture()
        self.put('prod.keys', b'not-a-real-key')
        self.put('build/runs/private.log')
        actual, parts = app.verified_parts(self.root)
        self.assertEqual(actual, expected)
        self.assertTrue(set(app.BINARIES).issubset(parts))
        self.assertFalse(any('.keys' in p or '/runs/' in p or '/exefs/' in p for p in parts))

    def test_tampered_runtime_image_and_romfs_are_rejected(self):
        self.fixture()
        image = self.root / 'rewritten/base/main.patched.bin'
        original = image.read_bytes()
        image.write_bytes(b'tampered')
        with self.assertRaisesRegex(app.PackageError, '重写映像'):
            app.verified_parts(self.root)
        image.write_bytes(original)
        (self.root / 'extracted/base/romfs/romfs.bin').write_bytes(b'tampered')
        with self.assertRaisesRegex(app.PackageError, 'RomFS'):
            app.verified_parts(self.root)

    def test_reject_symlinks_and_paths_outside_root(self):
        p = self.put('data.bin')
        (self.root / 'alias').symlink_to(p)
        self.assertEqual(app.regular_file(self.root, 'data.bin'), p)
        with self.assertRaises(app.PackageError):
            app.regular_file(self.root, 'alias')
        with self.assertRaises(app.PackageError):
            app.regular_file(self.root / 'subdir', '../data.bin')

    def test_existing_app_is_not_replaced(self):
        output = self.root / 'Existing.app'
        output.mkdir()
        with patch.object(app.subprocess, 'run') as run:
            with self.assertRaises(app.PackageError):
                app.package(self.root, output)
            run.assert_not_called()
        self.assertTrue(output.is_dir())

    def test_library_and_minimum_os_checks(self):
        with patch.object(app.subprocess, 'run'), patch.object(app.subprocess, 'check_output', side_effect=[
                'bin:\n\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0)\n',
                '    minos 27.2\n']):
            self.assertEqual(app.system_binary(Path('bin')), '27.2')
        with patch.object(app.subprocess, 'run'), patch.object(app.subprocess, 'check_output', return_value=
                'bin:\n\t/tmp/non-system/lib/libexample.dylib (compatibility version 1.0.0)\n'):
            with self.assertRaisesRegex(app.PackageError, '非系统库'):
                app.system_binary(Path('bin'))

    def test_launcher_uses_bundle_resources_and_external_user_data(self):
        script = app.launcher()
        self.assertNotRegex(script, r'/(Users|Volumes)/[^/]+/')
        self.assertIn('TOTK_ROMFS_PROOF_DIR="$DATA/romfs-proof"', script)
        self.assertIn('TOTK_SLOT_OWNER=user', script)
        self.assertIn('unset TOTK_INPUT_FILE TOTK_INPUT_SCRIPT', script)
        self.assertIn('exec "$GAME/build/dave-native"', script)
        self.assertNotIn('sleep ', script)

    def test_the_new_app_is_started_once_and_only_to_check(self):
        """整个启动器脚本的 --check 由 tests/test_first_start.py 实际运行；这里是打包器怎么问、怎么停。"""
        entry = self.put('Dave.app/Contents/MacOS/Dave', f'#!/bin/sh\necho "$@" >> "{self.root}/asked"\n'.encode())
        entry.chmod(0o755)
        with patch('builtins.print') as said:
            app.first_check(self.root / 'Dave.app')
        self.assertEqual((self.root / 'asked').read_text().splitlines(), ['--check'])
        self.assertIn('macOS', said.call_args.args[0])
        entry.write_text('#!/bin/sh\necho 缺少游戏程序\nexit 1\n')
        with patch('builtins.print'), self.assertRaisesRegex(app.PackageError, 'App 打不开：缺少游戏程序'):
            app.first_check(self.root / 'Dave.app')

    def test_a_new_app_that_does_not_open_is_not_left_there(self):
        """留在那里的话，下一次打包会因为“已存在”停下，玩家要自己去删。"""
        stage, output = self.root / '.dave-package-1.app', self.root / 'Dave.app'
        entry = self.put('.dave-package-1.app/Contents/MacOS/Dave', b'#!/bin/sh\nexit 1\n')
        entry.chmod(0o755)
        with patch('builtins.print'), self.assertRaisesRegex(app.PackageError, 'App 打不开'):
            app.publish(stage, output)
        self.assertFalse(output.exists())
        self.assertTrue(stage.is_dir())   # package() 的收尾会删掉它
        entry.write_text('#!/bin/sh\nexit 0\n')
        with patch('builtins.print'):
            app.publish(stage, output)
        self.assertTrue((output / 'Contents/MacOS/Dave').is_file())
        self.assertFalse(stage.exists())


if __name__ == '__main__':
    unittest.main()
