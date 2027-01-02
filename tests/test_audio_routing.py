"""Submix dependency ordering includes active splitter destinations."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / "games/totk"


@unittest.skipUnless(sys.platform == "darwin", "production audio mixer uses AudioToolbox")
class AudioRouting(unittest.TestCase):
    def test_splitter_submix_dependencies(self):
        self.check_graphs(["-DGAME_TOTK_RT=1", "-DMNG_AUDIO_SPATIAL=1"], spatial=True)

    def test_botw_stream_boundaries(self):
        # BotW keeps spatial audio compiled out even when -DMNG_AUDIO_SPATIAL=1 is passed.
        self.check_graphs(["-DGAME_TOTK_RT=1", "-DGAME_BOTW=1", "-DMNG_AUDIO_SPATIAL=1"], spatial=False)

    def test_non_spatial_mixer_and_legacy_vr_tap(self):
        # Compile and run audio_mixer.c without MNG_AUDIO_SPATIAL, without CoreAudio, and from games/ark/runtime
        # (where audio_route.h / audio_spatial.h do not exist), verifying strict header/symbol isolation under UBSan.
        self.check_graphs(["-DGAME_ARK=1"], spatial=False, include_dir=ROOT / "games/ark/runtime")

    def test_cross_game_and_ios_compile_isolation(self):
        cases = [
            ("ark", False, ["-DGAME_ARK=1"], ROOT / "games/ark/runtime", ("audio_mixer.c", "audio_renderer.c")),
            ("fefw", False, ["-DGAME_FEFW=1", "-DGAME_NS2=1"], ROOT / "games/fefw/runtime", ("audio_mixer.c", "audio_renderer.c")),
            ("oot", False, ["-DGAME_OOT=1", "-DGAME_NS2=1"], ROOT / "games/oot/runtime", ("audio_mixer.c", "audio_renderer.c")),
            ("botw", False, ["-DGAME_TOTK_RT=1", "-DGAME_BOTW=1", "-DGAME_BOTW190=1", "-DMNG_AUDIO_SPATIAL=1"],
             GAME / "runtime", ("audio_mixer.c", "audio_renderer.c", "audio_spatial.m")),
            ("totk_ns1", True, ["-DGAME_TOTK_RT=1", "-DTOTK_GAME_V143=1", "-DMNG_AUDIO_SPATIAL=1"],
             GAME / "runtime", ("audio_mixer.c", "audio_renderer.c", "audio_spatial.m")),
            ("totk_ns2", False, ["-DGAME_TOTK_RT=1", "-DGAME_TOTK2=1", "-DGAME_NS2=1", "-DMNG_AUDIO_SPATIAL=1"],
             GAME / "runtime", ("audio_mixer.c", "audio_renderer.c", "audio_spatial.m")),
            ("botw_ns2", False, ["-DGAME_TOTK_RT=1", "-DGAME_BOTW2=1", "-DGAME_NS2=1", "-DMNG_AUDIO_SPATIAL=1"],
             GAME / "runtime", ("audio_mixer.c", "audio_renderer.c", "audio_spatial.m")),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            for label, has_spatial, flags, rt_dir, srcs in cases:
                for src in srcs:
                    with self.subTest(target=label, source=src):
                        dep_file = Path(tmp) / f"{label}_{src}.d"
                        lang_flags = ["-fobjc-arc"] if src.endswith(".m") else []
                        res = subprocess.run([
                            "xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations",
                            "-MD", "-MF", str(dep_file),
                            *lang_flags, *flags, "-I" + str(rt_dir), "-fsyntax-only", str(rt_dir / src),
                        ], capture_output=True, text=True, timeout=60)
                        self.assertEqual(res.returncode, 0, f"{label} {src}:\n{res.stdout}{res.stderr}")
                        deps = dep_file.read_text()
                        if not has_spatial and src != "audio_spatial.m":
                            self.assertNotIn("audio_route.h", deps)
                            self.assertNotIn("audio_spatial.h", deps)
                            self.assertNotIn("audio_ios_route.h", deps)
                        elif has_spatial and src == "audio_mixer.c":
                            self.assertIn("audio_route.h", deps)
                            self.assertIn("audio_spatial.h", deps)

            # VR compositor atomic tap publication syntax check.
            vr_res = subprocess.run([
                "xcrun", "clang", "-std=gnu11", "-Wno-error", "-Wno-unused-function", "-Wno-unused-parameter",
                "-fobjc-arc", "-DGAME_TOTK_RT=1", "-DTOTK_GAME_V143=1",
                "-I" + str(GAME / "third_party/d2r_gfx/gfx/nvn/include"), "-I" + str(GAME / "runtime"),
                "-fsyntax-only", str(ROOT / "zeldaVR/gfx/totk_vr.m"),
            ], capture_output=True, text=True, timeout=60)
            self.assertEqual(vr_res.returncode, 0, vr_res.stdout + vr_res.stderr)

            # iOS SDK syntax check (TARGET_OS_IPHONE=1, without MNG_AUDIO_SPATIAL) when iphoneos SDK is installed.
            ios_sdk = subprocess.run(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], capture_output=True, text=True)
            if ios_sdk.returncode == 0 and ios_sdk.stdout.strip():
                for src in ("audio_mixer.c", "audio_renderer.c", "audio_spatial.m"):
                    with self.subTest(target="ios", source=src):
                        dep_file = Path(tmp) / f"ios_{src}.d"
                        lang_flags = ["-fobjc-arc"] if src.endswith(".m") else []
                        res = subprocess.run([
                            "xcrun", "--sdk", "iphoneos", "clang", "-arch", "arm64", "-miphoneos-version-min=26.0",
                            "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations",
                            "-MD", "-MF", str(dep_file),
                            *lang_flags, "-DGAME_TOTK_RT=1", "-I" + str(GAME / "runtime"),
                            "-fsyntax-only", str(GAME / "runtime" / src),
                        ], capture_output=True, text=True, timeout=60)
                        self.assertEqual(res.returncode, 0, f"ios {src}:\n{res.stdout}{res.stderr}")
                        deps = dep_file.read_text()
                        self.assertNotIn("audio_route.h", deps)
                        self.assertNotIn("audio_spatial.h", deps)
                        self.assertNotIn("audio_ios_route.h", deps)

    def test_ios_spatial_compile_isolation(self):
        ios_sdk = subprocess.run(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], capture_output=True, text=True)
        if ios_sdk.returncode != 0 or not ios_sdk.stdout.strip():
            self.skipTest("iphoneos SDK is not installed")
        ios_cases = [
            ("ios_spatial_default", ["-DGAME_TOTK_RT=1", "-DMNG_AUDIO_SPATIAL=1"]),
            ("ios_spatial_botw", ["-DGAME_TOTK_RT=1", "-DGAME_BOTW=1", "-DGAME_BOTW190=1", "-DMNG_AUDIO_SPATIAL=1"]),
            ("ios_spatial_totk2", ["-DGAME_TOTK_RT=1", "-DGAME_TOTK2=1", "-DGAME_NS2=1", "-DMNG_AUDIO_SPATIAL=1"]),
            ("ios_spatial_botw2", ["-DGAME_TOTK_RT=1", "-DGAME_BOTW2=1", "-DGAME_NS2=1", "-DMNG_AUDIO_SPATIAL=1"]),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            for label, flags in ios_cases:
                for src in ("audio_mixer.c", "audio_spatial.m", "audio_ios_route.m", "ns2_host.c"):
                    with self.subTest(target=label, source=src):
                        dep_file = Path(tmp) / f"{label}_{src}.d"
                        lang_flags = ["-fobjc-arc"] if src.endswith(".m") else []
                        res = subprocess.run([
                            "xcrun", "--sdk", "iphoneos", "clang", "-arch", "arm64", "-miphoneos-version-min=26.0",
                            "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations",
                            "-MD", "-MF", str(dep_file),
                            *lang_flags, *flags, "-I" + str(GAME / "runtime"),
                            "-fsyntax-only", str(GAME / "runtime" / src),
                        ], capture_output=True, text=True, timeout=60)
                        self.assertEqual(res.returncode, 0, f"{label} {src}:\n{res.stdout}{res.stderr}")
                        if src == "audio_mixer.c":
                            deps = dep_file.read_text()
                            self.assertIn("audio_route.h", deps)
                            self.assertIn("audio_spatial.h", deps)
                            self.assertIn("audio_ios_route.h", deps)

    def check_graphs(self, defines, *, spatial=True, include_dir=GAME / "runtime"):
        frameworks = ["-framework", "AudioToolbox"]
        if spatial:
            frameworks += ["-framework", "CoreAudio", "-framework", "CoreFoundation"]
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / "audio-routing-probe"
            build = subprocess.run([
                "xcrun", "clang", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=undefined", "-fno-sanitize-recover=all", *defines, "-I" + str(include_dir),
                str(GAME / "tests/audio_routing/probe.c"), str(GAME / "runtime/audio_effects.c"),
                str(GAME / "runtime/audio_reverb.c"), *frameworks, "-o", str(binary)
            ], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("4 audio routing graphs", result.stdout)
            self.assertIn("4 EOS sample paths", result.stdout)
            self.assertIn("legacy VR tap (2ch/6ch retain+mute) and consumer handoff serialization passed", result.stdout)
            if spatial:
                self.assertIn("audio_mixer_active_channels: 2 when off, 6 when auto", result.stdout)
                self.assertIn("spatial output: stereo fold, 5.1 copy, device pacing, route safety and VR tap passed", result.stdout)


if __name__ == "__main__":
    unittest.main()
