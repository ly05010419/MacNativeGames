"""When the 60 lock's pictures go straight to the display: the line of waiting pictures (nvn_present_line.h)."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class PresentLine(unittest.TestCase):
    def test_probe(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
            subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-o", str(exe), str(ROOT / "tests/present_line_probe.c")], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual((out.returncode, out.stdout), (0, "ok\n"))


if __name__ == "__main__":
    unittest.main()
