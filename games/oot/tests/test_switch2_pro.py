"""Run the Pro Controller protocol and BLE adapter tests without radio or game data."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


class Switch2Pro(unittest.TestCase):
    def compile_and_run(self, name, options):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            str(HERE / name), *options, "-o", str(exe)], check=True, timeout=90)
            subprocess.run([str(exe)], check=True, timeout=20)

    @unittest.skipUnless(shutil.which("cc"), "needs a C compiler")
    def test_protocol(self):
        self.compile_and_run("test_switch2_proto.c", ["-lm"])

    @unittest.skipUnless(sys.platform == "darwin", "needs Apple Bluetooth frameworks")
    def test_transport(self):
        self.compile_and_run("test_switch2_pro.m", [
            "-DGAME_OOT=1", "-DGAME_NS2=1", "-DMNG_SWITCH2_PRO=1", "-fobjc-arc",
            "-Wno-deprecated-declarations", "-framework", "Foundation",
            "-framework", "CoreBluetooth", "-framework", "IOBluetooth"])


if __name__ == "__main__":
    unittest.main()
