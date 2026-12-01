"""The spatial-capable runtime defaults to the official scalar mix when disabled."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

GAME = Path(__file__).resolve().parents[1] / "games/totk"


@unittest.skipUnless(sys.platform == "darwin", "requires Apple audio frameworks")
class SpatialSwitch(unittest.TestCase):
    def test_disabled_samples_and_saved_choice(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "probe"
            samples = Path(directory) / "samples.f32"
            subprocess.run([
                "xcrun", "clang", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-deprecated-declarations", "-DTOTK_APPLE_SPATIAL=1", "-fobjc-arc", "-fblocks",
                "-I" + str(GAME / "runtime"), str(GAME / "tests/spatial_switch/probe.c"),
                str(GAME / "runtime/audio_effects.c"), str(GAME / "runtime/audio_reverb.c"),
                str(GAME / "runtime/spatial_output.m"), "-framework", "AudioToolbox",
                "-framework", "AVFoundation", "-framework", "Foundation", "-o", str(binary),
            ], check=True, capture_output=True, timeout=120)
            subprocess.run([str(binary)], check=True, capture_output=True, timeout=30,
                           env={**os.environ, "AUDIO_ROUTING_DUMP": str(samples)})
            data = samples.read_bytes()
            self.assertEqual(len(data), 224 * 4)
            # Official main 6feba54e, the same four splitter/submix graphs and 5.1 graph.
            self.assertEqual(hashlib.sha256(data).hexdigest(),
                             "c9cf8defce7f025b9ce15a1017c3cdb093fdf13f96b5b454b19f5b3c71c07a04")
