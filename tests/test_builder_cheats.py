"""Builder support for installing only the player cheat file matching a supported Mac build."""
import contextlib
import io
import sys
import tempfile
import types
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402


class PlayerCheats(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.build_id = bytes(range(20)).hex().upper()
        self.cheat_name = f'{self.build_id[:16]}.txt'
        self.cheat_bytes = b'[Sample]\n04000000 00000000 00000001\n[Heading]\n'
        self.cheat_file = self.root / self.cheat_name
        self.cheat_file.write_bytes(self.cheat_bytes)
        self.main = self.root / 'main'
        self.main.write_bytes(bytes(0x40) + bytes(range(20)))

    def test_selects_case_insensitive_build_id_from_folder(self):
        folder = self.root / 'cheats'
        folder.mkdir()
        selected = folder / self.cheat_name.lower()
        selected.write_bytes(self.cheat_bytes)
        path, count = build_app.select_player_cheats(folder, self.build_id)
        self.assertEqual(path, selected)
        self.assertEqual(count, 2)

    def test_rejects_cheat_file_for_another_build(self):
        wrong = self.root / '0123456789ABCDEF.txt'
        wrong.write_bytes(self.cheat_bytes)
        with self.assertRaisesRegex(build_app.BuildError, 'not for this game version'):
            build_app.select_player_cheats(wrong, self.build_id)

    def test_requires_at_least_one_cheat_section(self):
        empty = self.root / self.cheat_name
        empty.write_text('no sections here\n')
        with self.assertRaisesRegex(build_app.BuildError, 'no \\[cheat name\\] sections'):
            build_app.select_player_cheats(empty, self.build_id)

    def test_installs_to_per_game_storage_and_preserves_replaced_file(self):
        home = self.root / 'home'
        expected = (home / 'Library/Application Support/MacNativeGames/TOTK/cheats' / self.cheat_name)
        with contextlib.redirect_stdout(io.StringIO()):
            installed = build_app.install_player_cheats(self.cheat_file, self.main, 'totk', home)
        self.assertEqual(installed, expected)
        self.assertEqual(installed.read_bytes(), self.cheat_bytes)

        with contextlib.redirect_stdout(io.StringIO()):
            build_app.install_player_cheats(self.cheat_file, self.main, 'totk', home)
        self.assertEqual(list(installed.parent.glob(f'{self.cheat_name}.before-build-*')), [])

        replacement = b'[Replacement]\n04000000 00000000 00000002\n'
        self.cheat_file.write_bytes(replacement)
        with contextlib.redirect_stdout(io.StringIO()):
            build_app.install_player_cheats(self.cheat_file, self.main, 'totk', home)
        self.assertEqual(installed.read_bytes(), replacement)
        backups = list(installed.parent.glob(f'{self.cheat_name}.before-build-*'))
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_bytes(), self.cheat_bytes)

    def test_installs_ocarina_cheats_to_ocarinas_data_folder(self):
        home = self.root / 'home'
        expected = home / 'Library/Application Support/MacNativeGames/OcarinaOfTime/cheats' / self.cheat_name
        build_app.validate_player_cheats_target(self.cheat_file, 'oot', 'oot', 'macos')
        with contextlib.redirect_stdout(io.StringIO()):
            installed = build_app.install_player_cheats(self.cheat_file, self.main, 'oot', home)
        self.assertEqual(installed, expected)
        self.assertEqual(installed.read_bytes(), self.cheat_bytes)

    def test_rejects_unsupported_and_device_targets(self):
        for game, version in (('totk', 'v0'), ('totk', 'v121'), ('totk', 'v143'),
                              ('botw', 'botw160'), ('botw', 'botw190'), ('tk2', 'tk2'), ('oot', 'oot')):
            build_app.validate_player_cheats_target(self.cheat_file, game, version, 'macos')
        with self.assertRaisesRegex(build_app.BuildError, 'no compatible cheat runtime'):
            build_app.validate_player_cheats_target(self.cheat_file, 'bw2', 'bw2', 'macos')
        with self.assertRaisesRegex(build_app.BuildError, 'only supported for Mac'):
            build_app.validate_player_cheats_target(self.cheat_file, 'totk', 'v143', 'ios')

    def test_standalone_builder_installs_cheats_for_the_built_game(self):
        out, tree = self.root/'Ocarina.app', self.root/'work/oot'
        module = types.SimpleNamespace(
            shader_mode=lambda: 'none',
            build=lambda args, source: (out, tree, {}, 'shader-chain'),
        )
        loader = types.SimpleNamespace(exec_module=lambda _module: None)
        spec = types.SimpleNamespace(loader=loader)
        args = types.SimpleNamespace(platform='macos', cheats=self.cheat_file)
        with mock.patch('importlib.util.spec_from_file_location', return_value=spec), \
                mock.patch('importlib.util.module_from_spec', return_value=module), \
                mock.patch.object(build_app, 'codec_libraries'), \
                mock.patch.object(build_app, 'port_errors', return_value=contextlib.nullcontext()), \
                mock.patch.object(build_app, 'record_ns2_device_build'), \
                mock.patch.object(build_app, 'install_player_cheats') as install:
            build_app._build_standalone_ns2(args, self.root/'game.nup', 'oot', 'OcarinaOfTime', 'runtime-device-state')
        install.assert_called_once_with(self.cheat_file, tree/'extracted/oot/exefs/main', 'oot')
