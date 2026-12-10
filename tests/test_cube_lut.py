"""The colour filter's .cube reader (games/totk/third_party/d2r_gfx/gfx/nvn/cube_lut.h; Breath of the Wild 1.9.0's
colour filter, botw_finish.h). A tiny C program built against the header reads a table from stdin and prints what it
read; a broken file must be refused with its reason, never reach the picture."""
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER_DIR = os.path.join(ROOT, "games", "totk", "third_party", "d2r_gfx", "gfx", "nvn")
HARNESS = r"""
#include "cube_lut.h"
int main(void) {
    static char buf[1 << 20]; size_t n = fread(buf, 1, sizeof buf, stdin);
    cube_lut l; char err[256];
    if (!cube_parse(buf, n, &l, err, sizeof err)) { printf("err %s\n", err); return 0; }
    size_t cells = (size_t)l.size * l.size * l.size;
    printf("ok %d %g %g %g %g %g %g\n", l.size, l.dmin[0], l.dmin[1], l.dmin[2], l.dmax[0], l.dmax[1], l.dmax[2]);
    for (size_t i = 0; i < cells; i++) printf("%g %g %g\n", l.rgb[i * 3], l.rgb[i * 3 + 1], l.rgb[i * 3 + 2]);
    free(l.rgb); return 0;
}
"""


def identity(n):
    rows = []
    for b in range(n):
        for g in range(n):
            for r in range(n):
                rows.append(f"{r / (n - 1):g} {g / (n - 1):g} {b / (n - 1):g}")
    return rows


@unittest.skipUnless(shutil.which("clang") or shutil.which("xcrun"), "needs clang")
class CubeLutParse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        src = os.path.join(cls.tmp.name, "h.c")
        cls.exe = os.path.join(cls.tmp.name, "h")
        with open(src, "w") as f:
            f.write(HARNESS)
        cc = ["clang"] if shutil.which("clang") else ["xcrun", "clang"]
        subprocess.run(cc + ["-std=c11", "-Wall", "-Werror", "-I", HEADER_DIR, src, "-o", cls.exe], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def read(self, text):
        out = subprocess.run([self.exe], input=text.encode(), capture_output=True, check=True).stdout.decode()
        return out.splitlines()

    def test_identity_in_file_order(self):
        text = "\n".join(['TITLE "x"', "# a comment", "LUT_3D_SIZE 3", ""] + identity(3)) + "\n"
        lines = self.read(text)
        self.assertEqual(lines[0], "ok 3 0 0 0 1 1 1")
        self.assertEqual(lines[1:], identity(3))   # red fastest, then green, then blue: the 3D texture's order

    def test_domain_and_crlf(self):
        text = "\r\n".join(["LUT_3D_SIZE 2", "DOMAIN_MIN 0 0 0", "DOMAIN_MAX 2 2 2"] + identity(2))
        self.assertEqual(self.read(text)[0], "ok 2 0 0 0 2 2 2")

    def test_refused(self):
        good = identity(2)
        cases = {
            "1D": ["LUT_1D_SIZE 2", "0 0 0", "1 1 1"],
            "no size": good,
            "short": ["LUT_3D_SIZE 2"] + good[:-1],
            "long": ["LUT_3D_SIZE 2"] + good + ["1 1 1"],
            "nan": ["LUT_3D_SIZE 2"] + good[:-1] + ["nan 0 0"],
            "two numbers": ["LUT_3D_SIZE 2"] + good[:-1] + ["0 0"],
            "four numbers": ["LUT_3D_SIZE 2"] + good[:-1] + ["0 0 0 0"],
            "size 1": ["LUT_3D_SIZE 1", "0 0 0"],
            "size 200": ["LUT_3D_SIZE 200"],
            "bad domain": ["LUT_3D_SIZE 2", "DOMAIN_MIN 1 1 1", "DOMAIN_MAX 1 1 1"] + good,
            "unknown keyword": ["LUT_3D_SIZE 2", "FOO 1"] + good,
        }
        for name, rows in cases.items():
            with self.subTest(name):
                self.assertTrue(self.read("\n".join(rows) + "\n")[0].startswith("err "), name)


if __name__ == "__main__":
    unittest.main()
