"""build_app.py app_modules: an app carries the rewritten modules its version's verified values name, never a fixed list
(2026-11-12: Bananza has no subsdk0, and its app build stopped at copying one)."""
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('build_app', ROOT / 'build_app.py')
build_app = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_app)


class AppModules(unittest.TestCase):
    def test_bananza_has_no_subsdk0(self):
        self.assertEqual(build_app.app_modules('dkb'), ['rewritten/dkb/main.patched.bin', 'rewritten/dkb/sdk.patched.bin'])

    def test_every_version_carries_what_its_values_name(self):
        """Its rewritten modules, and the rewrites of the NRO modules it loads through nn::ro, which its values name too
        (expected-*.json nro.modules: Tears of the Kingdom NS2's porter NRO, scripts/prepare_nro.py)."""
        for version, expected in build_app.VERSIONS.items():
            with self.subTest(version=version):
                nro = expected.get('nro', {}).get('modules', {})
                self.assertEqual(sorted(build_app.app_modules(version)),
                                 sorted([f'rewritten/{version}/{n}' for n in expected['rewritten_sha256']] +
                                        [f'rewritten/{version}/nro/{d}.{s}' for d in nro for s in nro[d]['rewritten_sha256']]))

    def test_the_ns2_edition_carries_its_nro(self):
        """Tears of the Kingdom NS2 maps the porter NRO's verified rewrite at its nn::ro load (runtime/ro_host.c): without it
        in the app the game stops at boot."""
        names = [m.rsplit('/', 1)[1] for m in build_app.app_modules('tk2')]
        self.assertEqual(names[:3], ['main.patched.bin', 'sdk.patched.bin', 'subsdk0.patched.bin'])
        self.assertEqual(sorted(n.split('.', 1)[1] for n in names[3:]), ['fixups.tsv', 'gates.tsv', 'patched.bin'])

    def test_tears_of_the_kingdom_keeps_its_three(self):
        self.assertEqual([m.rsplit('/', 1)[1] for m in build_app.app_modules('v143')],
                         ['main.patched.bin', 'sdk.patched.bin', 'subsdk0.patched.bin'])


if __name__ == '__main__':
    unittest.main()
