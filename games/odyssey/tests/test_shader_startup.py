"""Odyssey audio smoothing, HUD modes and packaged render-pipeline warm-up regressions."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

GAME = Path(__file__).resolve().parents[1]
NVN = GAME / "third_party/d2r_gfx/gfx/nvn"


class WarmLists(unittest.TestCase):
    def test_packaged_pipeline_recipes_name_the_seed_s_variants(self):
        """The app carries the warm-up lists beside the executable (nvn_mtl.m exe_rel: Contents/MacOS), the title's rows in
        pso_title.tsv, and every variant named as the app's seed serves its bind state: shader_list.py resolve, as Tears of
        the Kingdom's build_app.resolve_lists, which replaced export plus the seed's alias rename on 2026-12-09 (a shader the
        seed folds into another's translation is named after that one). Shader libraries alone leave render pipelines to
        compile during play. tests/test_port_pipelines.py Odyssey checks the archive made from these lists."""
        sys.path.insert(0, str(GAME.parents[1]))
        sys.path.insert(0, str(GAME.parents[1] / "games/totk/scripts"))
        from prepare_shader_seed import SUFFIX
        from tools.port_app import pipelines
        from unittest import mock
        spec = importlib.util.spec_from_file_location("odyssey_packager", GAME / "scripts/package_native_app.py")
        package = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(package)
        first, twin, other = "a" * 64, "c" * 64, "d" * 64   # twin: translated as first (one index for both)

        def key(vs, fs):
            return (f"{vs}-{SUFFIX}_b".encode().ljust(80, b"\0") + f"{fs}-{SUFFIX}_b".encode().ljust(80, b"\0")
                    + b"\x07" * 40).hex()

        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            package.BUILD = root / "work"
            seed = package.BUILD / "build/shader-seed"
            seed.mkdir(parents=True)
            (seed / "seed-manifest.json").write_text("{}")
            for name, served in ((first, first), (twin, first), (other, other)):
                (seed / f"{name}.variants").write_text(json.dumps([{"variant": f"{served}-{SUFFIX}", "deps": {}}]))
            source = root / "game"
            (source / "assets").mkdir(parents=True)
            (source / "assets/shader_list.tsv").write_text(f"R\t{key(twin, twin)}\tt\nR\t{key(other, first)}\tm\n")
            app = root / "Odyssey.app"
            macos, game = app / "Contents/MacOS", app / "Contents/Resources/game"
            macos.mkdir(parents=True)
            with mock.patch.object(package, "GAME", source), mock.patch.object(pipelines, "mac_archive", return_value=None):
                package.place_pipelines(app, package.BUILD / "build/odyssey-native", macos, game)
            for name, want in (("pso_title.tsv", key(first, first)), ("pso_manifest.tsv", key(other, first))):
                linked = macos / name
                self.assertTrue(linked.is_file(), f"runtime cannot find {name} beside executable")
                self.assertEqual([line for line in linked.read_text().splitlines() if line.startswith("R\t")], [f"R\t{want}"])
            self.assertFalse(os.path.lexists(macos / "pipelines"), "no archive was made")


if __name__ == "__main__":
    unittest.main()
