"""The iPhone / iPad app's shader translator (2026-11-03, after PR #1468): the Mac's totk_xlate service as a NativeAOT
static library (games/totk/prebuilt/ios-arm64/libtotk_xlate.a, tools/totk_xlate/publish_ios_lib.sh), linked by
build_ipa.py with SPIRV-Cross that build_app.py builds for the device, and called by totk_shader_rt.m (DEVICE_XLATE)
instead of starting the service. Read, not run: the translation itself was replayed (Mac library, iOS simulator) against
the shipped totk_xlate, every file byte-identical (issues_lessons.md 2026-11-03)."""
from pathlib import Path
import hashlib
import json
import re
import sys
import tempfile
import types
import unittest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
import build_app  # noqa: E402

TOTK = REPO / 'games/totk'
XLATE = TOTK / 'tools/totk_xlate'
LIB = TOTK / 'prebuilt/ios-arm64/libtotk_xlate.a'


class DeviceTranslator(unittest.TestCase):
    def test_prebuilt_files_are_the_recorded_ones(self):
        libs = [LIB] + [g['folder'] / 'prebuilt/ios-arm64/libtotk_xlate.a'
                        for g in build_app.NS2.values() if g.get('own_device_translator')]
        self.assertGreater(len(libs), 1)
        for lib in libs:
            for f in (lib, lib.with_name('libtotk_xlate_bootstrap.o')):
                with self.subTest(file=str(f.relative_to(REPO))):
                    want = (f.parent / (f.name + '.sha256')).read_text().strip()
                    self.assertEqual(hashlib.sha256(f.read_bytes()).hexdigest(), want, f.name)

    def test_game_device_translator_selection(self):
        for g in build_app.NS2.values():
            want = (g['folder'] if g.get('own_device_translator') else build_app.GAME) / 'prebuilt/ios-arm64/libtotk_xlate.a'
            self.assertEqual(build_app.game_device_translator(build_app.GAME, g['version']), want, g['version'])
        for version in ('v143', 'botw160', None):
            self.assertEqual(build_app.game_device_translator(build_app.GAME, version), LIB)
        self.assertEqual({g['version'] for g in build_app.NS2.values() if g.get('own_device_translator')}, {'tk2', 'bw2'})
        work = Path('/nowhere/work')
        self.assertEqual(build_app.game_device_translator(work / 'totk', 'tk2'),
                         work / 'totk2/prebuilt/ios-arm64/libtotk_xlate.a')
        self.assertEqual(build_app.game_device_translator(work / 'totk', 'bw2'),
                         work / 'botw2/prebuilt/ios-arm64/libtotk_xlate.a')
        self.assertEqual(build_app.game_device_translator(work / 'totk', 'pkp'),
                         work / 'totk/prebuilt/ios-arm64/libtotk_xlate.a')

    def test_record_ns2_device_build_handles_sibling_own_translators(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tree = root / 'totk'
            for rel in ('Makefile', 'ios/project.yml', 'ios/project.generated.yml',
                        'ios/Gen/ios_embed.h', 'build/shader-seed/tk2/seed-manifest.json'):
                p = tree / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text('x')
            (tree / 'ios/Gen/modules').mkdir(parents=True, exist_ok=True)
            for rel in ('totk2/prebuilt/ios-arm64/libtotk_xlate.a', 'totk2/prebuilt/macos-arm64/totk_xlate'):
                p = root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b'bin')
            out = root / 'TOTK2.ipa'
            out.write_bytes(b'ipa')
            seed_dir = root / 'TOTK2-shader-seed'
            seed_dir.mkdir()
            (seed_dir / 'seed-manifest.json').write_text('{}')
            args = types.SimpleNamespace(platform='ios', ios_game_data='documents', device_gpu=None)
            g = dict(build_app.ns2_game('tk2'))
            build_app.record_ns2_device_build(tree, out, g, args)
            rec = json.loads((root / 'TOTK2-build-record.json').read_text())
            self.assertIn('../totk2/prebuilt/ios-arm64/libtotk_xlate.a', rec['source_sha256'])
            self.assertIn('../totk2/prebuilt/macos-arm64/totk_xlate', rec['source_sha256'])

    def test_the_runtime_start_up_object_is_linked_as_a_file(self):
        """From inside the archive nothing pulls it in, and without its initializer the first call has no runtime."""
        script = (XLATE / 'publish_ios_lib.sh').read_text()
        self.assertNotIn('libbootstrapperdll.o libRuntime', script)
        self.assertIn('cp "$PACK/libbootstrapperdll.o" "$OUT/libtotk_xlate_bootstrap.o"', script)
        ipa = (TOTK / 'ios/tools/build_ipa.py').read_text()
        self.assertIn("' Gen/deps/lib/libtotk_xlate_bootstrap.o Gen/deps/lib/libtotk_xlate.a", ipa)

    def test_library_exports_and_project_switch(self):
        exports = (XLATE / 'LibExports.cs').read_text()
        for name in ('totk_xlate_init', 'totk_xlate_request'):
            self.assertIn(f'EntryPoint = "{name}"', exports)
        project = (XLATE / 'totk_xlate.csproj').read_text()
        self.assertRegex(project, r"Condition=\"'\$\(TotkXlateLib\)' == 'true'\">\s*<OutputType>Library</OutputType>\s*<NativeLib>Static</NativeLib>")
        script = (XLATE / 'publish_ios_lib.sh').read_text()
        self.assertIn('-r ios-arm64', script)
        self.assertIn('-p:TotkXlateLib=true', script)
        self.assertIn('-p:PublishAotUsingRuntimePack=true', script)

    def test_service_and_library_share_one_request_path(self):
        """The command-line service and the library both answer through HandleLine, so they cannot drift apart."""
        service = (XLATE / 'Service.cs').read_text()
        run = service[service.index('public static int Run('):service.index('public static void Configure(')]
        self.assertIn('stdout.Write(HandleLine(line) + "\\n");', run)
        self.assertNotIn('Handle(JsonNode.Parse', run)
        self.assertIn('ShaderService.HandleLine(', (XLATE / 'LibExports.cs').read_text())

    def test_runtime_calls_the_library_only_on_the_device_build(self):
        rt = (TOTK / 'third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m').read_text()
        self.assertIn('#if TARGET_OS_IPHONE && defined(TOTK_DEVICE_XLATE)\n#define DEVICE_XLATE 1', rt)
        self.assertIn('#if TARGET_OS_IPHONE && !defined(DEVICE_XLATE)\n    return 1;', rt)   # no_translator: others as before
        self.assertIn('totk_xlate_request(json_string(request_sent(rq)).UTF8String, line, sizeof line);', rt)   # without the "_" keys (0cbcac96)
        nvn = (TOTK / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        self.assertIn('#if TARGET_OS_IPHONE && !defined(TOTK_DEVICE_XLATE)\n    return 0;   // no translator on the device', nvn)

    def test_packaging_builds_and_links_it_for_ios_only(self):
        build_app_src = (REPO / 'build_app.py').read_text()
        self.assertEqual(len(re.findall(r'^ +build_device_translator\(tree, logs(?:, v)?\)$', build_app_src, re.M)), 3)   # Tears of the Kingdom, Breath of the Wild and NS2
        ns2 = build_app_src[build_app_src.index('def main_ns2('):build_app_src.index('def identify_game(')]
        self.assertIn("build_device_translator(tree, logs, v)", ns2)
        self.assertIn("device_app = args.platform == 'ios'", ns2)
        self.assertIn("if args.platform == 'visionos':", ns2)
        self.assertIn("if args.platform == 'ios':   # visionOS keeps the startup shaders only", build_app_src)
        func = build_app_src[build_app_src.index('def build_device_translator('):build_app_src.index('def check_translator(')]
        self.assertIn("game_device_translator(tree, version)", func)
        self.assertIn("if n != 'main.cpp'", func)
        self.assertIn("'tools/totk_xlate/spirv_cross_inproc.cpp'", func)
        ipa = (TOTK / 'ios/tools/build_ipa.py').read_text()
        self.assertIn("device_xlate=not vision and all((xlate/lib).is_file() for lib in xlate_libs)", ipa)
        self.assertIn("OTHER_CFLAGS = $(inherited) -DTOTK_DEVICE_XLATE=1", ipa)
        self.assertRegex(ipa, r"libtotk_xlate\.a Gen/deps/lib/libtotk_spirv_cross\.a -lc\+\+ -lz -licucore")
        self.assertIn("xlate_libs=('libtotk_xlate_bootstrap.o','libtotk_xlate.a','libtotk_spirv_cross.a')", ipa)


if __name__ == '__main__':
    unittest.main()
