"""TOTK NS2 (GAME_TOTK2) parity & toolchain regression tests:
1. Brazilian Portuguese (pt-BR) auto-selection in runtime/services.c and Info.plist CFBundleLocalizations.
2. update_runtime.py --native-5k / --no-native-5k support for tk2 (and MNGNative5K persistence in build_app.py).
3. DualSense adaptive bow trigger runtime_save_opened() guard on the NS2 title menu (runtime/feedback_game.h).
4. Mod SHA-256 verification cache (.mods-verified-v1) enabled for GAME_TOTK2 (runtime/romfs.c)."""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import build_app  # noqa: E402
import update_runtime  # noqa: E402
import test_file_handles as handles  # noqa: E402
import test_start_notice  # noqa: E402


def fake_romfs(folder: Path, files: dict[str, bytes]) -> Path:
    """Write synthetic romfs.bin and runtime-index.bin without importing Python 3.14-only compression.zstd."""
    folder.mkdir(parents=True)
    image, rows, strings = bytearray(), bytearray(), bytearray()
    for path in sorted(files):
        name = path.encode() + b'\0'
        rows += struct.pack('<QQII', len(image), len(files[path]), len(strings), len(name))
        image += files[path]
        strings += name
    (folder / 'romfs.bin').write_bytes(image)
    (folder / 'runtime-index.bin').write_bytes(
        struct.pack('<8sQQ', b'TOTKRFS1', len(files), 24 + len(rows)) + rows + strings
    )
    return folder


def _extract_c_function(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index('{', start)
    depth = 0
    for idx in range(brace, len(source)):
        if source[idx] == '{':
            depth += 1
        elif source[idx] == '}':
            depth -= 1
            if depth == 0:
                return source[start:idx + 1]
    raise AssertionError(f'unterminated function {signature}')


class Tk2PortugueseLocale(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), 'needs macOS clang and CoreFoundation')
    def test_services_desired_language_selects_pt_br_for_tk2(self):
        """Compile the real desired_language() body from games/totk/runtime/services.c across builds and check pt-BR."""
        services = (ROOT / 'games/totk/runtime/services.c').read_text()
        desired_fn = _extract_c_function(services, 'static uint64_t desired_language(void)')
        harness = f'''
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game_language.h"
static _Noreturn void runtime_fail(const char *msg) {{ fprintf(stderr, "FAIL: %s\\n", msg); exit(2); }}
{desired_fn}
int main(void) {{
    uint64_t v = desired_language();
    char out[9] = {{0}};
    memcpy(out, &v, 8);
    printf("%s\\n", out);
    return 0;
}}
'''
        compiler = handles.compiler()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / 'lang_probe.c'
            src.write_text(harness)
            cases = [
                ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], 'pt-BR', 'pt-BR'),
                ('tk2_pt_pt', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], 'pt-PT', 'pt'),
                ('v143', ['-DTOTK_GAME_V143=1'], 'pt-BR', 'pt-BR'),
                ('v121', ['-DTOTK_GAME_V121=1'], 'pt-BR', 'pt'),
                ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], 'pt-BR', 'pt-BR'),
                ('botw160', ['-DGAME_BOTW=1', '-DGAME_BOTW160=1'], 'pt-BR', 'pt'),
                ('bw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], 'pt-BR', 'pt-BR'),
                ('bw2_pt_pt', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], 'pt-PT', 'pt'),
            ]
            for label, defs, locale, expected in cases:
                with self.subTest(label=label, locale=locale):
                    exe = tmp_path / f'probe_{label}'
                    build = subprocess.run(
                        [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                         f'-I{ROOT / "games/totk/runtime"}', *defs, str(src),
                         '-framework', 'CoreFoundation', '-o', str(exe)],
                        capture_output=True, text=True,
                    )
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                    env = {k: v for k, v in os.environ.items() if k not in ('TOTK_LANG', 'TOTK_LOCALE')}
                    env['TOTK_LOCALE'] = locale
                    ran = subprocess.run([str(exe)], env=env, capture_output=True, text=True, check=True)
                    self.assertEqual(ran.stdout.strip(), expected)

    def test_step_app_includes_pt_br_localization_and_persists_native_5k_for_tk2(self):
        def fake_lists(tree, res, game, logs, shared=None):
            for name in ('pso_manifest.tsv', 'pso_title.tsv'):
                (res / 'build' / name).write_text('# resolved\n')

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for native_5k in (None, True, False):
                with self.subTest(native_5k=native_5k):
                    tree = root / f'tree_{native_5k}'
                    out = root / f'tk2_{native_5k}.app'
                    files = [
                        'build/totk-native-tk2', 'build/pso_manifest.tsv', 'build/pso_title.tsv',
                        'build/spirv-cross/spirv-cross', 'prebuilt/macos-arm64/totk_xlate',
                        'extracted/tk2/romfs/romfs.bin', 'extracted/tk2/romfs/runtime-index.bin',
                        'build/shader-seed/tk2/seed-manifest.json', 'build/shader-seed/tk2/pso_manifest.tsv',
                        *build_app.app_modules('tk2'),
                        *(f'build/game-data/tk2/{n}' for n in build_app.game_data_files('tk2')),
                    ]
                    (root / 'totk2/prebuilt/macos-arm64').mkdir(parents=True, exist_ok=True)
                    (root / 'totk2/prebuilt/macos-arm64/totk_xlate').write_bytes(b'test')
                    for rel in files:
                        p = tree / rel
                        p.parent.mkdir(parents=True, exist_ok=True)
                        p.write_bytes(b'test')
                    (tree / 'build/shader-seed/tk2/seed-manifest.json').write_text(json.dumps(dict(
                        version='tk2', chain='totk-native-v9-unverified', shaders=100,
                        files={'pso_manifest.tsv': hashlib.sha256(b'test').hexdigest()},
                    )))
                    with mock.patch.object(build_app, 'app_seal_valid', return_value=True), \
                         mock.patch.object(build_app, 'sign_app'), \
                         mock.patch.object(build_app, 'place_seed'), \
                         mock.patch.object(build_app, 'resolve_lists', side_effect=fake_lists), \
                         mock.patch.object(build_app, 'prepare_prompt_assets'), \
                         mock.patch.object(build_app, 'write_main_build_id'), \
                         mock.patch.object(build_app, 'write_rewritten_words'), \
                         mock.patch.object(build_app, 'mac_pipelines'):
                        build_app.step_app(tree, out, root / 'logs', version='tk2', game='tk2', native_5k=native_5k)
                    info = plistlib.loads((out / 'Contents/Info.plist').read_bytes())
                    self.assertIn('pt-BR', info['CFBundleLocalizations'])
                    self.assertIs(info.get('MNGNative5K'), native_5k)

    def test_update_runtime_migrates_old_bundle_localizations_with_pt_br(self):
        """An already-installed tk2 / v143 / botw190 app updated via update_runtime.py gets pt-BR in CFBundleLocalizations."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app = root / 'Tears of the Kingdom NS2.app'
            info_path = app / 'Contents/Info.plist'
            info_path.parent.mkdir(parents=True)
            for version, want_pt_br in (('tk2', True), ('v143', True), ('botw190', True), ('bw2', True), ('v121', False), ('botw160', False), ('dkb', False)):
                with self.subTest(version=version):
                    info_path.write_bytes(plistlib.dumps({
                        'CFBundleName': 'Game',
                        'CFBundleLocalizations': list(build_app.GAME_LANGUAGES),
                    }))
                    with mock.patch.object(build_app, 'source_commit', return_value='abc1234'):
                        update_runtime.record_commit(app, root / 'work', version=version)
                    info = plistlib.loads(info_path.read_bytes())
                    self.assertEqual('pt-BR' in info['CFBundleLocalizations'], want_pt_br)
                    self.assertEqual(info['CFBundleLocalizations'], build_app.bundle_localizations(version))


class Tk2UpdateNative5k(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.tree, self.res, self.logs = self.root / 'tree', self.root / 'res', self.root / 'logs'
        self.overlays = self.res / 'extracted/tk2/romfs-patches-out'
        self.overlays.mkdir(parents=True)
        self.saved = self.root / 'userdata/graphics-output.txt'
        self.saved.parent.mkdir()
        self.saved.write_text('2\n')

    def overlay(self, name='3840x2160', heapdef=None):
        folder = self.overlays / name
        folder.mkdir(exist_ok=True)
        (folder / 'manifest.tsv').write_text('old manifest\n')
        (folder / 'overlay.json').write_text(json.dumps({'version': 'tk2', 'heapdef': heapdef}))
        return folder

    def prepare(self, memory=32, preference=None, failure=None):
        def generate(argv, log, **kwargs):
            size = argv[2]
            folder = Path(argv[argv.index('--output-root') + 1]) / size
            folder.mkdir(parents=True)
            (folder / 'manifest.tsv').write_text(f'# {size}\n')
            (folder / 'overlay.json').write_text(json.dumps({'version': 'tk2', 'size': size, 'extra_kib': 1116160}))

        with mock.patch.object(build_app, 'native_5k_default', return_value=memory >= 32), \
             mock.patch.object(update_runtime, 'check_work_romfs', side_effect=failure) as checked, \
             mock.patch.object(update_runtime, 'run', side_effect=generate) as generated, \
             mock.patch.object(update_runtime, 'say'):
            action, made = update_runtime.prepare_native_5k(
                self.tree, self.res, self.root / 'data', 'tk2', self.logs, preference,
            )
        self.assertEqual(self.saved.read_text(), '2\n')
        return action, made, checked, generated

    def test_32gb_auto_and_explicit_on_generate_tk2_5k_overlay_and_stage_cleanly(self):
        self.overlay('3840x2160')
        action, made, checked, generated = self.prepare(memory=32, preference=None)
        self.assertEqual(action, 'add')
        checked.assert_called_once()
        self.assertEqual(generated.call_count, 1)
        cmd = [str(x) for x in generated.call_args.args[0][1:]]
        self.assertEqual(cmd[:4], ['scripts/make_output_res_overlay.py', '5120x2880', '--version', 'tk2'])
        self.assertTrue((made / '5120x2880/manifest.tsv').is_file())
        self.assertFalse((self.overlays / '5120x2880').exists())

        stage = self.root / 'stage'
        shutil.copytree(self.res, stage)
        update_runtime.replace_native_5k(stage, action, made, 'tk2')
        self.assertTrue((stage / 'extracted/tk2/romfs-patches-out/5120x2880/manifest.tsv').is_file())
        self.assertTrue((stage / 'extracted/tk2/romfs-patches-out/3840x2160/manifest.tsv').is_file())
        self.assertFalse((self.overlays / '5120x2880').exists())

    def test_smaller_mac_keeps_absent_and_explicit_on_promotes_and_off_removes_5k_only(self):
        self.overlay('3840x2160')
        self.assertEqual(self.prepare(memory=16, preference=None)[0], 'keep')
        action, made, _, _ = self.prepare(memory=16, preference=True)
        self.assertEqual(action, 'add')
        update_runtime.replace_native_5k(self.res, action, made, 'tk2')
        self.assertTrue((self.overlays / '5120x2880/manifest.tsv').is_file())

        # Existing 5K is preserved on a 16 GB Mac when preference is automatic.
        action, _, checked, generated = self.prepare(memory=16, preference=None)
        self.assertEqual(action, 'keep')
        checked.assert_not_called()
        generated.assert_not_called()

        # --no-native-5k drops 5K while keeping 4K.
        action, made, _, _ = self.prepare(memory=64, preference=False)
        self.assertEqual(action, 'remove')
        update_runtime.replace_native_5k(self.res, action, made, 'tk2')
        self.assertFalse((self.overlays / '5120x2880').exists())
        self.assertTrue((self.overlays / '3840x2160/manifest.tsv').is_file())

    def test_missing_work_romfs_and_modded_heapdef_errors(self):
        err = build_app.BuildError('not the RomFS of the app')
        action, _, _, generated = self.prepare(memory=32, preference=None, failure=err)
        self.assertEqual(action, 'keep')
        generated.assert_not_called()
        with self.assertRaisesRegex(build_app.BuildError, 'cannot add native 5K'):
            self.prepare(memory=32, preference=True, failure=err)

        self.overlay('3840x2160', heapdef='/mod/HeapDef.zs')
        self.assertEqual(self.prepare(memory=32, preference=None)[0], 'keep')
        with self.assertRaisesRegex(build_app.BuildError, 'same --mod'):
            self.prepare(memory=32, preference=True)

    def test_cli_accepts_tk2_and_rejects_unsupported_ns2_game(self):
        class Stop(Exception):
            pass

        for flag in ('--native-5k', '--no-native-5k'):
            for version, game, allowed in (('tk2', 'tk2', True), ('dkb', 'dkb', False), ('v121', 'totk', False)):
                with self.subTest(flag=flag, version=version):
                    app = self.root / f'{version}.app'
                    (app / 'Contents').mkdir(parents=True, exist_ok=True)
                    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.example.test'}))
                    with mock.patch.object(update_runtime, 'standalone_game', return_value=None), \
                         mock.patch.object(update_runtime, 'ocarina_app', return_value=False), \
                         mock.patch.object(update_runtime, 'fefw_app', return_value=False), \
                         mock.patch.object(update_runtime, 'cp77_app', return_value=False), \
                         mock.patch.object(update_runtime, 'app_identity', return_value=(game, version)), \
                         mock.patch.object(update_runtime, 'check_seed_chain', side_effect=Stop):
                        if allowed:
                            with self.assertRaises(Stop):
                                update_runtime.main([str(app), flag])
                        else:
                            with self.assertRaisesRegex(build_app.BuildError, r'--native-5k.*needs'):
                                update_runtime.main([str(app), flag])


@unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), 'needs macOS clang and GameController/AppKit')
class Tk2DualSenseSaveGuard(unittest.TestCase):
    def test_bow_state_now_is_unknown_until_save_opened(self):
        """Compile feedback_game.h (via gamepad_feedback.m) with GAME_TOTK2 and verify the title-menu save guard."""
        probe_src = r'''
#include <sys/mman.h>
#include <assert.h>
#include "gamepad_feedback.m"

static int saveOpened = 0;
int runtime_save_opened(void) { return saveOpened; }
_Noreturn void runtime_fail(const char *what) { fprintf(stderr, "runtime_fail: %s\n", what); abort(); }
uint64_t runtime_now_ns(void) { return 1000000000ull; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }
int runtime_dsu_motion_active(void) { return 0; }
int runtime_gamepad_game_input(void) { return 1; }
void runtime_gamepad_hid_battery(int left, int percent) { (void)left; (void)percent; }
void runtime_gamepad_switch_capture(void *c, int pressed) { (void)c; (void)pressed; }
void runtime_gamepad_switch_left(void *c, int x, int y) { (void)c; (void)x; (void)y; }
void runtime_gamepad_switch_right(void *c, int x, int y) { (void)c; (void)x; (void)y; }
int runtime_rumble_enabled(void) { return 1; }
int runtime_feedback_choice(int gyro) { (void)gyro; return 1; }
int runtime_gyro_enabled(void) { return 0; }
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *reads) { *values = *reads = 0; }

static uint8_t *fakeMain;
uint8_t *runtime_module_base(const char *name) { return !strcmp(name, "main") ? fakeMain : NULL; }

static uint8_t fakeModule[0x300], fakeScene[0x200], fakeComps[0x100], fakeResident[0x100];
static uint8_t fakeLinks[0x100], fakeLinkData[0x100], fakeActor[0x600], fakeBlock[0x800], fakeState[0x40];

int main(void) {
    size_t mainSize = TOTK2_SCENE_SLOT + 0x1000;
    fakeMain = mmap(NULL, mainSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(fakeMain != MAP_FAILED);

    uint64_t modPtr = (uintptr_t)fakeModule;
    memcpy(fakeMain + TOTK2_SCENE_SLOT, &modPtr, 8);
    uint64_t scenePtr = (uintptr_t)fakeScene;
    memcpy(fakeModule + TOTK2_SCENE, &scenePtr, 8);
    int32_t compCount = 14;
    memcpy(fakeScene + TOTK_SCENE_COUNT, &compCount, 4);
    uint64_t compsPtr = (uintptr_t)fakeComps;
    memcpy(fakeScene + TOTK_SCENE_COMPONENTS, &compsPtr, 8);
    uint64_t resPtr = (uintptr_t)fakeResident;
    memcpy(fakeComps + TOTK_RESIDENT * 8, &resPtr, 8);
    int32_t linkCount = 1;
    memcpy(fakeResident + TOTK_LINK_COUNT, &linkCount, 4);
    uint64_t linksPtr = (uintptr_t)fakeLinks;
    memcpy(fakeResident + TOTK_LINKS, &linksPtr, 8);
    uint64_t linkDataPtr = (uintptr_t)fakeLinkData;
    memcpy(fakeLinks + TOTK_LINK_DATA, &linkDataPtr, 8);
    uint64_t actorPtr = (uintptr_t)fakeActor;
    memcpy(fakeLinkData + TOTK_DATA_ACTOR, &actorPtr, 8);
    const char *playerName = "Player";
    memcpy(fakeActor + TOTK2_ACTOR_NAME, &playerName, 8);
    uint64_t blockPtr = (uintptr_t)fakeBlock;
    memcpy(fakeActor + TOTK143_PLAYER_BLOCK, &blockPtr, 8);
    uint64_t statePtr = (uintptr_t)fakeState;
    memcpy(fakeBlock + TOTK143_BLOCK_STATE, &statePtr, 8);

    fakeState[TOTK143_STATE_BYTE] = TOTK143_STATE_DRAWN;
    uint32_t actorFlags = 0;
    memcpy(fakeActor + TOTK143_ACTOR_FLAGS, &actorFlags, 4);

    saveOpened = 0;
    assert(bow_state_now() == BOW_UNKNOWN);

    saveOpened = 1;
    assert(bow_state_now() == BOW_DRAWN);

    fakeState[TOTK143_STATE_BYTE] = 0;
    assert(bow_state_now() == BOW_NOT_DRAWN);

    actorFlags = TOTK143_ACTOR_PAUSED;
    memcpy(fakeActor + TOTK143_ACTOR_FLAGS, &actorFlags, 4);
    assert(bow_state_now() == BOW_PAUSED);

    munmap(fakeMain, mainSize);
    puts("tk2 bow save guard ok");
    return 0;
}
'''
        compiler = handles.compiler()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / 'tk2_bow_guard_probe.m'
            src.write_text(probe_src)
            exe = tmp_path / 'tk2_bow_guard_probe'
            build = subprocess.run(
                [compiler, '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                 '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                 f'-I{ROOT / "games/totk/runtime"}', f'-I{ROOT / "shared/runtime"}',
                 str(src), str(ROOT / 'games/oot/runtime/motion_fusion.c'),
                 '-framework', 'Foundation', '-framework', 'AppKit',
                 '-framework', 'GameController', '-framework', 'CoreHaptics',
                 '-framework', 'CoreAudio', '-framework', 'IOKit',
                 '-o', str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('tk2 bow save guard ok', ran.stdout)


@unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), 'needs macOS clang and CoreFoundation')
class Tk2ModsVerifyCache(unittest.TestCase):
    HARNESS = r'''
#include <CoreFoundation/CoreFoundation.h>
static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button);
#define CFUserNotificationDisplayNotice shown_notice
#include HANDLE_SOURCE
#undef CFUserNotificationDisplayNotice

static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button) {
    (void)timeout; (void)flags; (void)icon; (void)sound; (void)localization; (void)header; (void)message; (void)button;
    return 0;
}
_Noreturn void runtime_fail(const char *message) {
    printf("ended\t%s\n", message);
    exit(0);
}
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
uint64_t runtime_output_res_extra_bytes(void) { return 0; }
int runtime_output_res(unsigned *w, unsigned *h) { *w = 1920; *h = 1080; return 0; }
int runtime_render_res(unsigned *w, unsigned *h) { *w = 0; *h = 0; return 0; }

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    char path[2048];
    snprintf(path, sizeof path, "%s/runtime-index.bin", argv[1]);
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return 2;
    index_size = (size_t)st.st_size;
    index_bytes = malloc(index_size);
    if (read(fd, index_bytes, index_size) != (ssize_t)index_size) return 2;
    close(fd);
    memcpy(&file_count, index_bytes + 8, 8);
    memcpy(&strings_offset, index_bytes + 16, 8);
    snprintf(path, sizeof path, "%s/romfs.bin", argv[1]);
    if ((image_fd = open(path, O_RDONLY)) < 0) return 2;
    const char *sha = getenv("TEST_ROMFS_SHA256");
    romfs_image_sha256 = sha && strlen(sha) == 64 ? sha : "0000000000000000000000000000000000000000000000000000000000000001";
    overlay_init();
    for (int i = 2; i < argc; i++) {
        uint64_t idx = file_index(argv[i]);
        uint32_t slot = idx == UINT64_MAX ? 0 : overlay_slot(idx);
        printf("%s\t%s\n", argv[i], idx == UINT64_MAX ? "missing" : slot ? overlays[slot - 1].path : "original");
    }
    return 0;
}
'''

    @classmethod
    def setUpClass(cls):
        cls._tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls._tmp.cleanup)
        folder = Path(cls._tmp.name)
        (folder / 'stubs.c').write_text(test_start_notice.STUBS)
        (folder / 'harness.c').write_text(cls.HARNESS)
        for header, text in handles.GENERATED.items():
            (folder / header).write_text(text)
        source = ROOT / 'games/totk/runtime/romfs.c'
        cls.programs = {}
        for name, defs in (('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1']), ('dkb', ['-DGAME_DKB=1', '-DGAME_NS2=1'])):
            flags = ['-DGAME_TOTK_RT=1', *defs, *handles.includes(ROOT / 'games/totk'), f'-I{folder}']
            prog, problem = handles.build(
                folder, f'romfs_{name}',
                [(folder / 'harness.c', [f'-DHANDLE_SOURCE="{source}"']), (folder / 'stubs.c', [])],
                flags, ['-framework', 'CoreFoundation'],
            )
            if not prog:
                raise AssertionError(problem)
            cls.programs[name] = prog

    def _write_overlay(self, folder: Path, entries: list[tuple[str, bytes, bytes | None]]):
        folder.mkdir(parents=True, exist_ok=True)
        lines = ['# path\tsize\tsha256\toriginal_sha256']
        for rel, content, orig in entries:
            target = folder / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
            sha = hashlib.sha256(content).hexdigest()
            orig_sha = '-' if orig is None else hashlib.sha256(orig).hexdigest()
            lines.append(f'{rel}\t{len(content)}\t{sha}\t{orig_sha}')
        (folder / 'manifest.tsv').write_text('\n'.join(lines) + '\n')

    def _run(self, which, romfs, mods, proof, target, *, patches='0', verify=None, romfs_sha=None):
        env = dict(
            TOTK_ROMFS_PATCHES=str(patches),
            TOTK_ROMFS_MODS=str(mods),
            TOTK_ROMFS_PROOF_DIR=str(proof),
        )
        if verify:
            env['TOTK_ROMFS_VERIFY'] = verify
        if romfs_sha:
            env['TEST_ROMFS_SHA256'] = romfs_sha
        ran = subprocess.run([self.programs[which], str(romfs), target], env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(ran.returncode, 0, ran.stderr)
        out = dict(line.split('\t', 1) for line in ran.stdout.splitlines() if '\t' in line)
        return out, ran.stderr

    def test_tk2_caches_and_invalidates_mods_proof_while_other_ns2_stays_full(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            orig_a, orig_b = b'original-a-bytes', b'original-b-bytes'
            romfs = fake_romfs(root / 'romfs', {'Pack/A.pack': orig_a, 'Pack/B.pack': orig_b})
            mods = root / 'mods'
            proof = root / 'proof'
            proof.mkdir()
            mod_bytes = b'modded-a-payload'
            self._write_overlay(mods, [('Pack/A.pack', mod_bytes, orig_a)])
            proof_file = proof / '.mods-verified-v1'

            # 1. Cold run on tk2 hashes and writes .mods-verified-v1.
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack')
            self.assertEqual(out['Pack/A.pack'], str(mods / 'Pack/A.pack'))
            self.assertIn('hashed in', err)
            self.assertNotIn('record reused', err)
            self.assertTrue(proof_file.is_file())
            self.assertEqual(proof_file.stat().st_size, 32)

            # 2. Warm run on tk2 reuses .mods-verified-v1.
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack')
            self.assertEqual(out['Pack/A.pack'], str(mods / 'Pack/A.pack'))
            self.assertIn('record reused in', err)

            # 3. TOTK_ROMFS_VERIFY=full bypasses cache and re-hashes.
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack', verify='full')
            self.assertIn('hashed in', err)
            self.assertNotIn('record reused', err)

            # 4. Different ROMFS_IMAGE_SHA256 invalidates cache (no cross-version false hit).
            other_sha = 'f' * 64
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack', romfs_sha=other_sha)
            self.assertIn('hashed in', err)
            self.assertNotIn('record reused', err)

            # Re-prime cache for default sha.
            self._run('tk2', romfs, mods, proof, 'Pack/A.pack')
            _, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack')
            self.assertIn('record reused in', err)

            # 5. Changing a prior overlay (romfs-patches) changes pre-hash and invalidates cache.
            patches = root / 'patches'
            self._write_overlay(patches, [('Pack/B.pack', b'patched-b-bytes!', orig_b)])
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack', patches=patches)
            self.assertIn('hashed in', err)
            self.assertNotIn('record reused', err)

            # 6. Tampering a mod file (same size, bumped mtime) invalidates cache and fails SHA-256 verification.
            tampered = mods / 'Pack/A.pack'
            tampered.write_bytes(b'TAMPER-a-payload')
            st = tampered.stat()
            os.utime(tampered, ns=(st.st_atime_ns, st.st_mtime_ns + 5_000_000_000))
            out, err = self._run('tk2', romfs, mods, proof, 'Pack/A.pack', patches=patches)
            self.assertIn('ended', out)
            self.assertIn('SHA-256', err)

            # Restore valid mod and confirm non-tk2 NS2 (dkb) never writes/uses .mods-verified-v1.
            tampered.write_bytes(mod_bytes)
            dkb_proof = root / 'dkb_proof'
            dkb_proof.mkdir()
            out, err = self._run('dkb', romfs, mods, dkb_proof, 'Pack/A.pack')
            self.assertEqual(out['Pack/A.pack'], str(mods / 'Pack/A.pack'))
            self.assertIn('hashed in', err)
            self.assertFalse((dkb_proof / '.mods-verified-v1').exists())


if __name__ == '__main__':
    unittest.main()
