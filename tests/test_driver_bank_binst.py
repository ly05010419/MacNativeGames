"""Vertex c0+0x644 holds the draw's base instance (production driver_bank_fill / driver_bank_same / driver_bank_keep /
driver_bank_binst in games/totk nvn_mtl.m, run in tests/driver_bank_binst_probe.m), and the replay passes the draw's
base instance to them: Pokopia's 8 instanced vertex shaders index their per-instance data by
(gl_InstanceIndex - gl_BaseInstance) + c0[0x644] and were refused until 2026-12-11."""
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / "games/totk/third_party/d2r_gfx/gfx/nvn"


def source() -> str:
    return (NVN / "nvn_mtl.m").read_text()


def production_code(pattern: str, what: str) -> str:
    found = re.search(pattern, source(), re.S)
    if not found:
        raise AssertionError(f"nvn_mtl.m: {what} not found")
    return found.group()


class Wiring(unittest.TestCase):
    """The draw's base instance reaches the bank and an argument block is reused only for the one it holds."""

    def test_draw_sets_the_base_instance_before_its_stages_are_encoded(self):
        body = production_code(r"static void draw_inner\(const p_draw \*dw, const p_draw_idx \*di\) \{\n.*?\n\}\n", "draw_inner")
        at = body.find("g_draw_binst = (uint32_t)(dw ? dw->base_instance : di ? di->base_instance : 0);")
        self.assertGreater(at, 0, "draw_inner does not set g_draw_binst from the draw")
        first_encode = body.find("encode_args(")
        self.assertGreater(first_encode, at, "a stage is encoded before the draw's base instance is set")
        self.assertIn("RED_ONCE(212,", body, "an indirect draw whose vertex shader reads the base instance is not named")

    def test_bank_and_block_follow_the_base_instance(self):
        args = production_code(r"static int encode_args\(id<MTLCommandEncoder> en, NvShader \*sh, int nvn_stage, int metal_vertex\) \{\n.*?\n\}\n",
                               "encode_args")
        reuse = re.search(r"int reuse = .*?;\n", args, re.S)
        self.assertIsNotNone(reuse)
        self.assertIn("sh->ab_binst == driver_bank_binst(sh, 0, nvn_stage)", reuse.group(),
                      "an argument block is reused for a draw at another base instance")
        self.assertEqual(args.count("sh->ab_binst = driver_bank_binst(sh, 0, nvn_stage)"), 2,
                         "a recorded argument block does not record its base instance")
        self.assertIn("driver_bank_gpu(bank, nvn_stage, driver_bank_binst(sh, bank, nvn_stage), &db)", args,
                      "the driver bank is not given the shader's base instance")

    def test_load_time_scan_marks_readers(self):
        scan = production_code(r"static int drv_scan\(NvShader \*o, NSString \*src\) \{.*?\n\}\n", "drv_scan")
        self.assertIn("if (bank == 0 && (dyn || idx == NVN_C0_BASE_INSTANCE / 16)) o->rf.drv_binst = 1;", scan)


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64", "Apple clang")
class DriverBank(unittest.TestCase):
    def test_vertex_c0_holds_the_base_instance(self):
        cache = production_code(r"typedef struct \{\n    uint64_t epoch, gpu;\n.*?\} driver_bank_cache;\n", "driver_bank_cache")
        bank = production_code(r"/\* g_draw_binst: .*?\nstatic uint32_t driver_bank_binst\(NvShader \*sh, int bank, int nvn_stage\) \{.*?\n\}\n",
                               "g_draw_binst .. driver_bank_binst")
        fixture = (ROOT / "tests/driver_bank_binst_probe.m").read_text()
        for defines in ([], ["-DGAME_BOTW=1"], ["-DGAME_NS2=1"]):
            with self.subTest(defines=defines), tempfile.TemporaryDirectory() as folder:
                probe = Path(folder) / "probe.m"
                probe.write_text(fixture.replace("/* PRODUCTION_CACHE */", cache).replace("/* PRODUCTION_BANK */", bank))
                binary = str(Path(folder) / "probe")
                result = subprocess.run([
                    "xcrun", "clang", "-x", "objective-c", "-fobjc-arc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", *defines,
                    "-I" + str(ROOT / "games/totk/runtime"), "-I" + str(NVN), "-I" + str(NVN / "include"),
                    str(probe), "-framework", "Foundation", "-framework", "Metal", "-o", binary,
                ], capture_output=True, text=True, timeout=60)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                run = subprocess.run([binary], capture_output=True, text=True, timeout=15)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn("driver bank base-instance checks", run.stdout)


if __name__ == "__main__":
    unittest.main()
