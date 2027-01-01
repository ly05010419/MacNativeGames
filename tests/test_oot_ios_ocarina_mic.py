"""PR-3A: OOT iOS Ocarina Microphone Backend & Built-In Song Injection.

Verifies:
1. Pure-C oot_ios_mic_env_value mapping ("0", "songs", "1", invalid, NULL).
2. Compiled C harness linking games/oot/runtime/audio_input.c with a mock platform backend covering:
   - OOT_MIC=0 (unavailable), OOT_MIC=songs (available without mic permission; open/start/inject/read work cleanly),
     and OOT_MIC=1 (queries dm_audio_input_platform_device_available).
   - Lock-free dm_audio_input_listening() + dm_audio_input_listen_gen() (bumps on start/stop/close, zero UAF
     under concurrent open/start/stop/close stress test).
3. Compiled ObjC harness linking games/oot/runtime/audio_input.c + audio_input_mac.m covering:
   - Real OOT_MIC=songs platform behavior (info/prepare/start/play_notes/read/close).
   - Song cancellation on listening generation change (stop + quick restart cancels in-flight song with no stale tail).
   - OOT_MIC=1 + OOT_MIC_FILE=tone:440 test feed.
4. Shared project.yml has NO NSMicrophoneUsageDescription while build_ipa.project_for_oot_mic injects it for 'oot' only,
   oot_pane() OOT_MIC row + French translations, #ifdef GAME_OOT isolation across shared iOS files, non-deadlocking
   pre-launch permission prompt in main.m, iOS AVAudioEngine / PlayAndRecord / Playback / observer retention /
   interruption & media-reset recovery / restore-retry invariants, and untouched main.m AVAudioSession block.
"""
import importlib.util
import json
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / 'games/oot/ios'
TOTK_IOS = ROOT / 'games/totk/ios'
TOOLS = IOS / 'tools'
OOT_RT = ROOT / 'games/oot/runtime'
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_view  # noqa: E402

spec = importlib.util.spec_from_file_location('oot_build_ipa_mic', TOOLS / 'build_ipa.py')
build_ipa = importlib.util.module_from_spec(spec)
_shared = sys.modules.pop('compile_seed', None)
try:
    spec.loader.exec_module(build_ipa)
finally:
    sys.modules.pop('compile_seed', None)
    if _shared is not None:
        sys.modules['compile_seed'] = _shared


MIC_ENV_HARNESS = r'''
#include "settings_map.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "MIC ENV FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    CHECK(!strcmp(oot_ios_mic_env_value("0"), "0"));
    CHECK(!strcmp(oot_ios_mic_env_value("songs"), "songs"));
    CHECK(!strcmp(oot_ios_mic_env_value("1"), "1"));
    static const char *bad[] = {"", "2", "true", "on", "off", "mic", "SONGS", "1 ", " songs", "-1"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        CHECK(!strcmp(oot_ios_mic_env_value(bad[i]), "0"));
    }
    CHECK(!strcmp(oot_ios_mic_env_value(NULL), "0"));
    puts("mic env ok");
    return 0;
}
'''


AUDIO_INPUT_MOCK_HARNESS = r'''
#include "audio_input.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "MOCK AUDIO FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static int mock_device_avail = 0;
static int mock_device_avail_calls = 0;
static int mock_prepare_fail = 0;
static int mock_prepare_calls = 0;
static int mock_start_calls = 0;
static int mock_close_calls = 0;
static int mock_failed = 0;
static int mock_route_changed = 0;

int dm_audio_input_platform_device_available(void) {
    mock_device_avail_calls++;
    return mock_device_avail;
}
int dm_audio_input_platform_prepare(void) {
    mock_prepare_calls++;
    return mock_prepare_fail ? -1 : 0;
}
int dm_audio_input_platform_start(void) {
    mock_start_calls++;
    return 0;
}
void dm_audio_input_platform_close(void) {
    mock_close_calls++;
}
int dm_audio_input_platform_failed(void) {
    return mock_failed;
}
int dm_audio_input_platform_route_changed(void) {
    int r = mock_route_changed;
    mock_route_changed = 0;
    return r;
}
void dm_audio_input_platform_info(char name[0x100], char uid[0x100], double *sample_rate, int *channels) {
    if (name) strcpy(name, "mock");
    if (uid) strcpy(uid, "mock-uid");
    if (sample_rate) *sample_rate = DM_AUDIO_INPUT_RATE;
    if (channels) *channels = 1;
}

static _Atomic int g_stress_done;
static void *poll_listening_thread(void *arg) {
    (void)arg;
    uint64_t prev_gen = dm_audio_input_listen_gen();
    while (!atomic_load_explicit(&g_stress_done, memory_order_acquire)) {
        int listening = dm_audio_input_listening();
        uint64_t gen = dm_audio_input_listen_gen();
        if (listening < 0 || listening > 1 || gen < prev_gen) return (void *)1;
        prev_gen = gen;
    }
    return NULL;
}

int main(void) {
    /* 1. Unset / OOT_MIC=0 / invalid -> unavailable, open fails */
    unsetenv("OOT_MIC");
    mock_device_avail = 1;
    mock_device_avail_calls = 0;
    CHECK(dm_audio_input_available() == 0);
    CHECK(dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800) == NULL);

    setenv("OOT_MIC", "0", 1);
    CHECK(dm_audio_input_available() == 0);
    CHECK(dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800) == NULL);

    setenv("OOT_MIC", "invalid", 1);
    CHECK(dm_audio_input_available() == 0);
    CHECK(mock_device_avail_calls == 0);

    /* 2. OOT_MIC=songs -> available WITHOUT hardware mic permission (mock_device_avail == 0) */
    mock_device_avail = 0;
    mock_device_avail_calls = 0;
    setenv("OOT_MIC", "songs", 1);
    CHECK(dm_audio_input_available() == 1);
    CHECK(mock_device_avail_calls == 0);

    uint64_t g0 = dm_audio_input_listen_gen();
    dm_audio_input_stream *s = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800);
    CHECK(s != NULL);
    CHECK(dm_audio_input_listening() == 0);
    CHECK(dm_audio_input_listen_gen() == g0);

    /* Failed start must NOT bump listen_gen or set listening */
    mock_prepare_fail = 1;
    CHECK(dm_audio_input_start(s) != 0);
    CHECK(dm_audio_input_listening() == 0);
    CHECK(dm_audio_input_listen_gen() == g0);
    mock_prepare_fail = 0;

    CHECK(dm_audio_input_start(s) == 0);
    CHECK(dm_audio_input_state(s) == 2);
    CHECK(dm_audio_input_listening() == 1);
    uint64_t g1 = dm_audio_input_listen_gen();
    CHECK(g1 == g0 + 1);

    /* Inject a 587.33 Hz sine wave (20 ms = 960 samples) and read it back */
    float sine[960];
    for (int i = 0; i < 960; i++) {
        sine[i] = (float)(0.08 * sin(2.0 * 3.14159265358979323846 * 587.33 * (double)i / DM_AUDIO_INPUT_RATE));
    }
    dm_audio_input_inject_begin();
    /* Stale generation is rejected atomically with zero frames pushed */
    CHECK(dm_audio_input_inject_for_gen(sine, 960, g1 + 99) == 0);
    CHECK(dm_audio_input_filled(s) == 0);
    /* Matching generation succeeds and pushes all 960 frames */
    CHECK(dm_audio_input_inject_for_gen(sine, 960, g1) == 1);
    dm_audio_input_inject_end();
    CHECK(dm_audio_input_filled(s) == 960);

    int16_t pcm[960];
    int got = dm_audio_input_read(s, pcm, 960);
    CHECK(got == 960);
    int peak = 0, crossings = 0;
    for (int i = 0; i < got; i++) {
        int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (a > peak) peak = a;
        if (i > 0 && (pcm[i - 1] < 0) != (pcm[i] < 0)) crossings++;
    }
    CHECK(peak > 4000 && peak < 32767);
    CHECK(crossings >= 21 && crossings <= 26);

    dm_audio_input_stop(s);
    CHECK(dm_audio_input_listening() == 0);
    CHECK(dm_audio_input_state(s) == 1);
    uint64_t g2 = dm_audio_input_listen_gen();
    CHECK(g2 == g1 + 1);
    /* Stopped stream rejects inject_for_gen even with current gen */
    CHECK(dm_audio_input_inject_for_gen(sine, 960, g2) == 0);
    /* Closing an already-stopped stream does not bump gen again */
    dm_audio_input_close(s);
    CHECK(dm_audio_input_listen_gen() == g2);

    /* Closing a started stream directly DOES drop listening to 0 and bump gen */
    s = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800);
    CHECK(s != NULL && dm_audio_input_start(s) == 0);
    CHECK(dm_audio_input_listening() == 1);
    uint64_t g3 = dm_audio_input_listen_gen();
    CHECK(g3 == g2 + 1);
    dm_audio_input_close(s);
    CHECK(dm_audio_input_listening() == 0);
    CHECK(dm_audio_input_listen_gen() == g3 + 1);

    /* 3. Concurrent UAF stress test: poll listening/gen while another thread rapidly opens/starts/closes */
    atomic_store_explicit(&g_stress_done, 0, memory_order_release);
    pthread_t poller;
    CHECK(pthread_create(&poller, NULL, poll_listening_thread, NULL) == 0);
    for (int iter = 0; iter < 400; iter++) {
        dm_audio_input_stream *tmp = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 1024);
        CHECK(tmp != NULL);
        CHECK(dm_audio_input_start(tmp) == 0);
        dm_audio_input_close(tmp);
    }
    atomic_store_explicit(&g_stress_done, 1, memory_order_release);
    void *ret = NULL;
    CHECK(pthread_join(poller, &ret) == 0 && ret == NULL);
    CHECK(dm_audio_input_listening() == 0);

    /* 4. OOT_MIC=1 -> delegates strictly to dm_audio_input_platform_device_available() */
    setenv("OOT_MIC", "1", 1);
    mock_device_avail = 0;
    mock_device_avail_calls = 0;
    CHECK(dm_audio_input_available() == 0);
    CHECK(mock_device_avail_calls == 1);
    CHECK(dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800) == NULL);

    mock_device_avail = 1;
    CHECK(dm_audio_input_available() == 1);
    CHECK(mock_device_avail_calls >= 2);
    s = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800);
    CHECK(s != NULL);
    CHECK(dm_audio_input_start(s) == 0);
    const float *planes[1] = {sine};
    dm_audio_input_process(planes, 1, 960, DM_AUDIO_INPUT_RATE);
    CHECK(dm_audio_input_filled(s) == 960);
    CHECK(dm_audio_input_read(s, pcm, 960) == 960);
    dm_audio_input_stop(s);
    dm_audio_input_close(s);

    puts("mock audio input ok");
    return 0;
}
'''


REAL_SONGS_AND_FEED_HARNESS = r'''
#include "audio_input.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "REAL SONGS FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    unsetenv("OOT_MIC_FILE");
    setenv("OOT_MIC", "songs", 1);
    CHECK(dm_audio_input_available() == 1);
    CHECK(dm_audio_input_platform_device_available() == 1);
    CHECK(dm_audio_input_platform_failed() == 0);
    CHECK(dm_audio_input_platform_route_changed() == 0);

    char name[0x100] = {0}, uid[0x100] = {0};
    double rate = 0.0;
    int ch = 0;
    dm_audio_input_platform_info(name, uid, &rate, &ch);
    CHECK(!strcmp(name, "Ocarina songs"));
    CHECK(!strcmp(uid, "songs"));
    CHECK(rate == DM_AUDIO_INPUT_RATE);
    CHECK(ch == 1);

    dm_audio_input_stream *s = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800);
    CHECK(s != NULL);
    CHECK(dm_audio_input_start(s) == 0);
    CHECK(dm_audio_input_state(s) == 2);
    CHECK(dm_audio_input_listening() == 1);

    /* Built-in song playback works in songs mode with no hardware mic */
    static const double note[1] = {587.33};
    CHECK(dm_audio_input_play_notes(note, 1, 0.25, 0.0) == 1);
    for (int i = 0; i < 100 && !dm_audio_input_playing(); i++) usleep(1000);
    usleep(30000);
    dm_audio_input_purge(s);
    int filled = 0;
    for (int i = 0; i < 100 && (filled = dm_audio_input_filled(s)) < 960; i++) usleep(10000);
    CHECK(filled >= 960);

    int16_t pcm[960];
    int got = dm_audio_input_read(s, pcm, 960);
    int crossings = 0, peak = 0;
    for (int i = 0; i < got; i++) {
        int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (a > peak) peak = a;
        if (i > 0 && (pcm[i - 1] < 0) != (pcm[i] < 0)) crossings++;
    }
    CHECK(got == 960 && peak > 4000 && crossings >= 21 && crossings <= 26);

    for (int i = 0; i < 200 && dm_audio_input_playing(); i++) usleep(10000);
    CHECK(!dm_audio_input_playing());

    /* Item 8: stop & immediately reopen ocarina mid-song -> song cancels immediately via listen_gen mismatch */
    static const double long_song[3] = {587.33, 659.25, 783.99};
    CHECK(dm_audio_input_play_notes(long_song, 3, 0.8, 0.2) == 1);   /* ~3.5 s total */
    usleep(40000);
    CHECK(dm_audio_input_playing() == 1);
    uint64_t before_restart = dm_audio_input_listen_gen();
    dm_audio_input_stop(s);
    CHECK(dm_audio_input_start(s) == 0);   /* reopened immediately, listening() is 1 again but gen changed! */
    CHECK(dm_audio_input_listen_gen() >= before_restart + 2);
    int cancelled = 0;
    for (int i = 0; i < 30; i++) {   /* must cancel well within 300 ms (vs 3.5 s song duration) */
        if (!dm_audio_input_playing()) { cancelled = 1; break; }
        usleep(10000);
    }
    CHECK(cancelled == 1);
    dm_audio_input_purge(s);
    usleep(40000);
    CHECK(dm_audio_input_filled(s) == 0);   /* zero stale tail notes injected into reopened stream */

    dm_audio_input_stop(s);
    dm_audio_input_close(s);

    /* OOT_MIC=1 + OOT_MIC_FILE=tone:440 works without hardware mic permission */
    setenv("OOT_MIC", "1", 1);
    setenv("OOT_MIC_FILE", "tone:440", 1);
    CHECK(dm_audio_input_available() == 1);
    dm_audio_input_platform_info(name, uid, &rate, &ch);
    CHECK(!strcmp(name, "test feed"));
    CHECK(!strcmp(uid, "tone:440"));
    CHECK(rate == DM_AUDIO_INPUT_RATE && ch == 1);

    s = dm_audio_input_open(DM_AUDIO_INPUT_PCM16, 1, DM_AUDIO_INPUT_RATE, 4800);
    CHECK(s != NULL);
    CHECK(dm_audio_input_start(s) == 0);
    for (int i = 0; i < 100 && (filled = dm_audio_input_filled(s)) < 960; i++) usleep(10000);
    CHECK(filled >= 960);
    got = dm_audio_input_read(s, pcm, 960);
    crossings = 0;
    for (int i = 1; i < got; i++) if ((pcm[i - 1] < 0) != (pcm[i] < 0)) crossings++;
    CHECK(got == 960 && crossings >= 15 && crossings <= 19);
    dm_audio_input_stop(s);
    dm_audio_input_close(s);

    puts("real songs and feed ok");
    return 0;
}
'''


class OOTIOSOcarinaMic(unittest.TestCase):
    def test_mic_env_value_c_harness(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / 'mic_env.c', Path(tmp) / 'mic_env'
            src.write_text(MIC_ENV_HARNESS)
            build = subprocess.run(
                [compiler, *game_define('oot'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-I', str(IOS / 'Sources'), str(src), str(IOS / 'Sources/settings_map.c'), '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('mic env ok', run.stdout)

    def test_audio_input_modes_and_listening_gen_with_mock_platform(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / 'audio_mock.c', Path(tmp) / 'audio_mock'
            src.write_text(AUDIO_INPUT_MOCK_HARNESS)
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=undefined', '-fno-sanitize-recover=all',
                 '-I', str(OOT_RT), str(src), str(OOT_RT / 'audio_input.c'), '-lm', '-lpthread', '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('mock audio input ok', run.stdout)

    def test_audio_input_real_songs_mode_gen_cancel_and_test_feed(self):
        compiler = shutil.which('clang')
        if not compiler or sys.platform != 'darwin':
            self.skipTest('macOS clang is required')
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / 'real_songs.c', Path(tmp) / 'real_songs'
            src.write_text(REAL_SONGS_AND_FEED_HARNESS)
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-fobjc-arc',
                 '-I', str(OOT_RT), str(src), str(OOT_RT / 'audio_input.c'), str(OOT_RT / 'audio_input_mac.m'),
                 '-framework', 'Foundation', '-framework', 'AVFAudio',
                 '-framework', 'AudioToolbox', '-framework', 'CoreAudio',
                 '-lm', '-lpthread', '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('real songs and feed ok', run.stdout)

    def test_project_yml_oot_only_mic_usage_and_settings_bundle_localization(self):
        import settings_strings
        project = (TOTK_IOS / 'project.yml').read_text()
        self.assertIn('- sdk: AVFAudio.framework', project)
        # Item 9 P2: shared project.yml must NOT carry NSMicrophoneUsageDescription (TOTK/BotW/DKB/PKP stay clean)
        self.assertNotIn('NSMicrophoneUsageDescription', project)
        # build_ipa.project_for_oot_mic injects NSMicrophoneUsageDescription for 'oot' ONLY
        for ver in ('v0', 'v121', 'v143', 'botw160', 'botw190', 'dkb', 'pkp'):
            self.assertNotIn('NSMicrophoneUsageDescription', build_ipa.project_for_oot_mic(project, ver), ver)
        oot_proj = build_ipa.project_for_oot_mic(project, 'oot')
        self.assertIn('NSMicrophoneUsageDescription:', oot_proj)
        photo_idx = oot_proj.index('NSPhotoLibraryAddUsageDescription:')
        mic_idx = oot_proj.index('NSMicrophoneUsageDescription:')
        self.assertGreater(mic_idx, photo_idx)
        self.assertLess(mic_idx - photo_idx, 200)
        # Idempotent if called twice
        self.assertEqual(build_ipa.project_for_oot_mic(oot_proj, 'oot').count('NSMicrophoneUsageDescription:'), 1)

        root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
        pane = build_ipa.oot_pane(root)
        rows = {s['Key']: s for s in pane['PreferenceSpecifiers'] if 'Key' in s}
        self.assertIn('OOT_MIC', rows)
        mic = rows['OOT_MIC']
        self.assertEqual(mic['Type'], 'PSMultiValueSpecifier')
        self.assertEqual(mic['Values'], ['0', 'songs', '1'])
        self.assertEqual(mic['DefaultValue'], '0')
        self.assertEqual(len(mic['Titles']), 3)

        fr = json.loads((TOOLS / 'settings_fr.json').read_text())
        tables = settings_strings.tables(pane, fr)
        for text in settings_strings.texts(pane):
            if not settings_strings.CJK.search(text) or (
                settings_strings.split(text) is None and text in ('繁體中文', '简体中文', '日本語')
            ):
                continue
            self.assertIn(text, tables['en'])
            en = tables['en'][text]
            self.assertIn(en, fr, f'missing French translation for {en!r}')
            self.assertNotRegex(tables['fr'][text], settings_strings.CJK)

        # Other games' panes must NOT contain OOT_MIC
        for game, fn in (
            ('totk', lambda r: build_ipa.pane_for(r, 'totk')),
            ('botw', build_ipa.botw_pane),
            ('bananza', build_ipa.bananza_pane),
            ('ns2', lambda r: build_ipa.pane_for(r, 'ns2')),
        ):
            other_root = plistlib.loads((IOS / 'Settings.bundle/Root.plist').read_bytes())
            other_rows = {s['Key']: s for s in fn(other_root)['PreferenceSpecifiers'] if 'Key' in s}
            self.assertNotIn('OOT_MIC', other_rows, f'{game} pane must not include OOT_MIC')

    def test_game_oot_isolation_and_ios_backend_invariants(self):
        sources = TOTK_IOS / 'Sources'
        oot_mic_tokens = (
            'oot_ios_mic_env_value',
            'ootMicFromEnvironment',
            'requestOotMicPermissionIfNeededThen',
            'OOT_MIC',
            '_ootMic',
            '_ootMicVal',
            'ootMicChanged',
            'requestRecordPermissionWithCompletionHandler',
        )
        for game in ('totk', 'botw', 'dkb', 'pkp'):
            for name in ('main.m', 'advanced_view.m', 'settings_map.h', 'settings_map.c'):
                view = game_view(game, sources / name)
                for token in oot_mic_tokens:
                    self.assertNotIn(token, view, f'{game}/{name} must not pull in OOT-only token {token}')

        # Item 2 P1: main.m prompts asynchronously (never blocking main thread with semaphore) when OOT_MIC=1 is undetermined
        oot_main = game_view('oot', sources / 'main.m')
        for token in (
            'ootMicFromEnvironment',
            'oot_ios_mic_env_value',
            'setenv("OOT_MIC"',
            '[oot] ocarina mic:',
            'requestOotMicPermissionIfNeededThen:',
            'AVAudioApplicationRecordPermissionUndetermined',
            'requestRecordPermissionWithCompletionHandler',
            'getenv("OOT_MIC_FILE")',
        ):
            self.assertIn(token, oot_main)
        req_fn = oot_main[oot_main.index('- (void)requestOotMicPermissionIfNeededThen:'):oot_main.index('- (void)prepareAndStart {')]
        self.assertNotIn('dispatch_semaphore_wait', req_fn, 'never block main thread on iOS permission alert')
        self.assertIn('dispatch_async(dispatch_get_main_queue()', req_fn)

        oot_adv = game_view('oot', sources / 'advanced_view.m')
        for token in ('_ootMic', '_ootMicVal', 'ootMicChanged', 'requestRecordPermissionWithCompletionHandler',
                      'AVAudioApplicationRecordPermissionUndetermined', 'AVAudioApplicationRecordPermissionDenied',
                      '@"songs"', 'forKey:@"OOT_MIC"'):
            self.assertIn(token, oot_adv)
        self.assertLess(oot_adv.index('control:_ootMic'), oot_adv.index('control:_hud'))

        # Item 1 P1: dm_audio_input_listening() must NOT dereference input_streams
        core = (OOT_RT / 'audio_input.c').read_text()
        listening_fn = core[core.index('int dm_audio_input_listening(void)'):core.index('void dm_audio_input_process(')]
        self.assertNotIn('input_streams', listening_fn)
        self.assertIn('input_listening_count', listening_fn)
        self.assertIn('dm_audio_input_listen_gen', listening_fn)

        # Verify audio_input.h and audio_input_mac.m structure (Items 3, 6, 7, 8)
        hdr = (OOT_RT / 'audio_input.h').read_text()
        self.assertEqual(hdr.count('#if TARGET_OS_OSX || TARGET_OS_IOS'), 2)
        self.assertIn('uint64_t dm_audio_input_listen_gen(void);', hdr)
        self.assertIn('int dm_audio_input_inject_for_gen(const float *mono, uint32_t frames, uint64_t expected_gen);', hdr)
        mac = (OOT_RT / 'audio_input_mac.m').read_text()
        self.assertIn('#if TARGET_OS_OSX || TARGET_OS_IOS', mac)
        self.assertIn('#elif TARGET_OS_IOS', mac)
        for token in (
            'AVAudioSessionCategoryPlayAndRecord',
            'AVAudioSessionCategoryOptionDefaultToSpeaker',
            'AVAudioSessionCategoryOptionAllowBluetoothHFP',
            'AVAudioSessionCategoryPlayback',
            'AVAudioEngine',
            'installTapOnBus:0',
            'removeTapOnBus:0',
            'AVAudioSessionRouteChangeNotification',
            'AVAudioSessionRouteChangeReasonCategoryChange',
            'AVAudioSessionInterruptionNotification',
            'AVAudioSessionInterruptionTypeEnded',
            'AVAudioSessionMediaServicesWereResetNotification',
            'ios_input_stop_engine_locked(int keep_observers)',
            'ios_input_ensure_observers_locked',
            'ios_input_remove_session_observers_locked',
            'if (catOk && actOk)',
            'dm_audio_input_listen_gen()',
            'dm_audio_input_inject_for_gen(',
            'dm_audio_input_play_notes',
            'Ocarina songs',
        ):
            self.assertIn(token, mac)
        self.assertNotIn('requestRecordPermission', core + mac)

    def test_main_av_audio_session_block_untouched(self):
        # Verify lines ~490-555 (startGame AVAudioSession + audio_resume + audio_observe) in main.m have zero diff
        # vs PR-2B head 0fa2ade2a6e01eb4a4b110e5968f1cb0b5aa97c3 (reserved for PR #2746 audio-spatial work).
        main_now = (TOTK_IOS / 'Sources/main.m').read_text()
        base_check = subprocess.run(
            ['git', 'show', '0fa2ade2a6e01eb4a4b110e5968f1cb0b5aa97c3:games/totk/ios/Sources/main.m'],
            cwd=ROOT, capture_output=True, text=True)
        if base_check.returncode != 0:
            self.skipTest('PR-2B base commit not present in shallow git history')
        main_base = base_check.stdout
        for start_marker, end_marker in (
            ('- (void)startGame {', '- (BOOL)prefersHomeIndicatorAutoHidden'),
            ('static BOOL g_audio_interrupted;', '#if !TARGET_OS_VISION && defined(GAME_NS2)'),
        ):
            s_now = main_now[main_now.index(start_marker):main_now.index(end_marker)]
            s_base = main_base[main_base.index(start_marker):main_base.index(end_marker)]
            self.assertEqual(s_now, s_base, f'main.m AVAudioSession block ({start_marker}) must stay untouched')


if __name__ == '__main__':
    unittest.main()
