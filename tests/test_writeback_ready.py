"""A write-back list whose renderings are all in completed stages skips the replay section (production wb_write_list);
a later copy, clear or storage write makes a stage stale (production wb_stage_stale_locked)."""
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / "games/totk/third_party/d2r_gfx/gfx/nvn"


def production_code(pattern: str, what: str) -> str:
    found = re.search(pattern, (NVN / "nvn_mtl.m").read_text(), re.S)
    if not found:
        raise AssertionError(f"nvn_mtl.m: {what} not found")
    return found.group()


def production_ready_code() -> str:
    return production_code(r"static _Atomic uint64_t g_wb_ready;\n.*?\nstatic void wb_write_list\(wb_ent \*\*list, int nl, int force\) \{.*?\n}\n",
                           "g_wb_ready .. wb_write_list")


def production_stale_code() -> str:
    return production_code(r"static _Atomic uint64_t g_wb_stage_stale;\nstatic void wb_stage_stale_locked\(uint64_t k\) \{.*?\n}\n",
                           "wb_stage_stale_locked")


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64", "Apple clang")
class WritebackReady(unittest.TestCase):
    def test_ready_lists_skip_the_replay_section(self):
        code, stale = production_ready_code(), production_stale_code()
        fixture = (ROOT / "tests/writeback_ready_probe.m").read_text()
        # Every game this layer builds: Tears of the Kingdom, Breath of the Wild (Switch 1 and NS2), the other Switch 2 games.
        for defines in ([], ["-DGAME_BOTW=1"], ["-DGAME_BOTW=1", "-DGAME_BOTW190=1"], ["-DGAME_NS2=1"], ["-DGAME_BOTW2=1", "-DGAME_NS2=1"]):
            with self.subTest(defines=defines), tempfile.TemporaryDirectory() as folder:
                probe = Path(folder) / "probe.m"
                probe.write_text(fixture.replace("/* PRODUCTION_READY */", code).replace("/* PRODUCTION_STALE */", stale))
                binary = str(Path(folder) / "probe")
                result = subprocess.run([
                    "xcrun", "clang", "-x", "objective-c", "-fobjc-arc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", *defines,
                    "-I" + str(ROOT / "games/totk/runtime"), "-I" + str(NVN), "-I" + str(NVN / "include"),
                    str(probe), "-o", binary,
                ], capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                run = subprocess.run([binary], capture_output=True, text=True, timeout=15)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
