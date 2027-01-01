"""Link moves and enemy shield rumble (games/totk/runtime/link_moves.h, foes.h, feedback_game.h) on Tears of the Kingdom
Nintendo Switch 2 Edition (GAME_TOTK2) and 1.4.3 (TOTK_GAME_V143).

Cross-verified between NS1 1.4.3 and NS2 1.4.3 main ELFs:
- GameActor vtable (FOE_ACTOR_CLASS): 0x3633078 (v143) -> 0x3776860 (tk2)
- ASComponent vtable (MOVE_ANIMATION_VTABLE): 0x3947c00 (v143) -> 0x3a8cd40 (tk2)
- as::Controller vtable (MOVE_PLAYER_VTABLE): 0x3923f00 (v143) -> 0x3a69008 (tk2)
- Actor/animation struct offsets (+0x218, +0x2b4, +0x228, +0x40, +0x70, +0x58, +0xf0, +0xbac, +0xbb0, +0x164, +0x168)
  and AS/Player.root.asb.zs are identical between NS1 1.4.3 and NS2 1.4.3.
No game content, no controller required."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/totk/runtime'


def code(path):
    return re.sub(r'/\*.*?\*/', '', path.read_text(), flags=re.S)


class Tk2LinkRumbleWiring(unittest.TestCase):
    def test_link_moves_offsets(self):
        text = code(RUNTIME / 'link_moves.h')
        self.assertRegex(text, r'#if defined\(GAME_TOTK2\)')
        tk2 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[0]
        v143 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[1].split('#endif')[0]
        self.assertIn('MOVE_ANIMATION_VTABLE = 0x3a8cd40', tk2)
        self.assertIn('MOVE_PLAYER_VTABLE = 0x3a69008', tk2)
        self.assertIn('MOVE_ANIMATION_VTABLE = 0x3947c00', v143)
        self.assertIn('MOVE_PLAYER_VTABLE = 0x3923f00', v143)

    def test_foes_guard_and_offsets(self):
        text = code(RUNTIME / 'foes.h')
        self.assertIn('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)', text)
        self.assertNotIn('#if !TARGET_OS_IPHONE && (defined(TOTK_GAME_V143) || defined(GAME_TOTK2))', text)
        self.assertIn('#if TARGET_OS_IPHONE && !defined(FOES_HAVE_SCAN_HELPERS)', text)
        self.assertIn('vm_read_overwrite', text)
        tk2 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[0]
        v143 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[1].split('#endif')[0]
        self.assertIn('FOE_ACTOR_CLASS = 0x3776860', tk2)
        self.assertIn('FOE_ACTOR_NAME = TOTK2_ACTOR_NAME', tk2)
        self.assertIn('FOE_ACTOR_POS = 0x2b4', tk2)
        self.assertIn('FOE_ACTOR_CLASS = 0x3633078', v143)
        self.assertIn('ALIAS_START', text)
        self.assertIn('pthread_mutex_lock(&memory_lock);', text)
        self.assertIn('pthread_mutex_unlock(&memory_lock);', text)
        self.assertIn('__atomic_load_n(&heap_size, __ATOMIC_ACQUIRE)', text)
        self.assertNotIn('last = first + heap_size;', text)
        self.assertIn('a = start & ~(pg - 1)', text)
        self.assertNotIn('(start + pg - 1) & ~(pg - 1)', text)
        self.assertIn('if (whole && found && foes_hi) last = -100;', text)

    def test_feedback_game_enables_moves_for_tk2(self):
        text = code(RUNTIME / 'feedback_game.h')
        self.assertIn('#if TARGET_OS_OSX || TARGET_OS_IPHONE', text)
        self.assertIn('#if !FEEDBACK_PULSE', text)
        self.assertIn('ios_pulse_cancel', text)
        self.assertIn('!runtime_rumble_enabled() || !runtime_feedback_choice(0)', text)
        self.assertNotIn('int firstTick = 1;', text)
        self.assertIn('runtime_phone_rumble_set', text)
        self.assertIn('UIApplicationDidBecomeActiveNotification', text)
        self.assertIn('vm_read_overwrite', text)
        self.assertIn('bow_modules_ready()', text)
        self.assertIn('void runtime_feedback_modules_ready(void)', text)
        avail = text.split('int runtime_moves_available(void) {')[1].split('}')[0]
        self.assertIn('defined(TOTK_GAME_V143) || defined(GAME_TOTK2)', avail)
        self.assertIn('static BowTotkCache bowPlayer;', text)
        tk2_bow = text.split('#elif defined(GAME_TOTK2)')[1].split('#else')[0]
        self.assertIn('&bowPlayer', tk2_bow)
        self.assertIn('runtime_save_opened()', tk2_bow)
        self.assertIn('if (bow == BOW_UNKNOWN || (hitAt && runtime_now_ns() - hitAt > 80000000ull)) hitAt = 0;', text)
        self.assertIn('moves_look(state);', text.split('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)')[-1])

    def test_ios_bow_watch_defers_until_modules_ready_and_null_safe_lookup(self):
        fb = code(RUNTIME / 'feedback_game.h')
        bow_now = fb.split('static int bow_state_now(void) {')[1].split('#if defined(GAME_BOTW190)')[0]
        self.assertIn('if (!bow_modules_ready()) return BOW_UNKNOWN;', bow_now)
        probe_start = fb.split('static void bow_probe_start(void) {')[1].split('static void triggers_apply(')[0]
        self.assertIn('if (!bow_modules_ready()) return;', probe_start)
        loader = code(RUNTIME / 'loader.c')
        lookup = loader.split('uint8_t *runtime_module_base(const char *name){')[1].split('int runtime_modules_ready(void)')[0]
        self.assertIn('if(!name)return NULL;', lookup)
        self.assertIn('modules[i].name&&!strcmp(modules[i].name,name)', lookup)
        self.assertIn('__atomic_store_n(&module_count,nm,__ATOMIC_RELEASE);', loader)
        self.assertIn('__atomic_store_n(&modules_ready,1,__ATOMIC_RELEASE);', loader)
        self.assertIn('runtime_feedback_modules_ready();', loader)


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and Xcode command line tools')
class Tk2LinkRumbleProbes(unittest.TestCase):
    def _run_c_test(self, src, expected, *defines):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'probe'
            cmd = ['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                   '-I' + str(RUNTIME), *defines, str(ROOT / src), '-lm', '-o', str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn(expected, run.stdout)

    def test_link_moves_v143(self):
        self._run_c_test('tests/test_link_moves.c', 'link_moves: ok', '-DTOTK_GAME_V143=1')

    def test_link_moves_tk2(self):
        self._run_c_test('tests/test_link_moves.c', 'link_moves: ok', '-DGAME_TOTK2=1', '-DGAME_NS2=1')

    def test_foes_probe_v143(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DTOTK_GAME_V143=1')

    def test_foes_probe_tk2(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DGAME_TOTK2=1', '-DGAME_NS2=1')

    def test_foes_probe_locked_scan_ranges_v143(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DTOTK_GAME_V143=1', '-DFOES_TEST_LOCKED_SCAN_RANGES=1')

    def test_foes_probe_locked_scan_ranges_tk2(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DGAME_TOTK2=1', '-DGAME_NS2=1', '-DFOES_TEST_LOCKED_SCAN_RANGES=1')

    def test_runtime_module_base_null_safety_probe(self):
        loader_text = (RUNTIME / 'loader.c').read_text()
        m = re.search(r'uint8_t \*runtime_module_base\(const char \*name\)\{.*?^int runtime_modules_ready\(void\)\{.*?\}',
                      loader_text, flags=re.S | re.M)
        self.assertIsNotNone(m, 'runtime_module_base / runtime_modules_ready not found in loader.c')
        probe_c = f"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct {{ const char *name; uint8_t *base; }} Module;
static Module modules[4];
static unsigned module_count;
static int modules_ready;
{m.group(0)}
int main(void) {{
    uint8_t fake_main[16] = {{0}};
    assert(!runtime_modules_ready());
    assert(runtime_module_base("main") == NULL);
    assert(runtime_module_base(NULL) == NULL);
    /* Simulate partially-populated module table with NULL name entries before main is registered. */
    modules[0].name = NULL; modules[0].base = NULL;
    modules[1].name = NULL; modules[1].base = NULL;
    __atomic_store_n(&module_count, 2, __ATOMIC_RELEASE);
    assert(runtime_module_base("main") == NULL);
    assert(runtime_module_base(NULL) == NULL);
    modules[1].name = "main";
    __atomic_store_n(&modules[1].base, fake_main, __ATOMIC_RELEASE);
    __atomic_store_n(&modules_ready, 1, __ATOMIC_RELEASE);
    assert(runtime_modules_ready() == 1);
    assert(runtime_module_base("main") == fake_main);
    assert(runtime_module_base("sdk") == NULL);
    assert(runtime_module_base(NULL) == NULL);
    puts("module_lookup: ok");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'module_lookup_probe.c'
            exe = Path(directory) / 'module_lookup_probe'
            src.write_text(probe_c)
            cmd = ['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=undefined', '-fno-sanitize-recover=all', str(src), '-o', str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('module_lookup: ok', run.stdout)

    def test_ios_pulse_quiet_and_mute_before_first_tick_probe(self):
        fb_text = (RUNTIME / 'feedback_game.h').read_text()
        m = re.search(r'#if !FEEDBACK_PULSE\n(.*?)^#endif\n/\* ---- DualSense adaptive triggers',
                      fb_text, flags=re.S | re.M)
        self.assertIsNotNone(m, '!FEEDBACK_PULSE pulse section not found in feedback_game.h')
        pulse_code = m.group(1)
        probe_c = f"""
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include "rumble_pulse.h"

#undef TARGET_OS_IOS
#define TARGET_OS_IOS 1
#define RUMBLE_STALE_MS 250

static pthread_mutex_t wantLock = PTHREAD_MUTEX_INITIALIZER;
static float want[2][4];
static uint64_t wantAt[2];
static uint64_t fake_now = 1000000000ull;
static int fake_enabled = 1, fake_choice = 1;
static unsigned put_nonzero, phone_nonzero, phone_zero;

static uint64_t runtime_now_ns(void) {{ return fake_now; }}
static int runtime_rumble_enabled(void) {{ return fake_enabled; }}
static int runtime_feedback_choice(int gyro) {{ (void)gyro; return fake_choice; }}
static float rumble_put(unsigned side, const float v[4], uint64_t now) {{
    memcpy(want[side], v, sizeof want[side]);
    wantAt[side] = now;
    float a = v[0] > v[2] ? v[0] : v[2];
    if (a > 0.001f) put_nonzero++;
    return a;
}}
static void rumble_wake(float a) {{ (void)a; }}
static int fake_usleep(unsigned usec) {{ fake_now += (uint64_t)usec * 1000ull; return 0; }}
#define usleep fake_usleep

static void (^queued[8])(void);
static unsigned queued_head, queued_tail;
static void fake_dispatch_async(dispatch_queue_t q, void (^block)(void)) {{
    (void)q;
    assert(queued_tail < 8);
    queued[queued_tail++] = Block_copy(block);
}}
static void drain_queue(void) {{
    while (queued_head < queued_tail) {{
        void (^b)(void) = queued[queued_head++];
        b();
        Block_release(b);
    }}
}}
#define dispatch_async fake_dispatch_async

{pulse_code}

#undef dispatch_async
#undef usleep

void runtime_phone_rumble_set(unsigned side, float al, float fl, float ah, float fh) {{
    (void)side; (void)fl; (void)fh;
    if (al > 0.001f || ah > 0.001f) phone_nonzero++;
    else phone_zero++;
}}

static void reset_state(void) {{
    queued_head = queued_tail = 0;
    put_nonzero = phone_nonzero = phone_zero = 0;
    fake_enabled = fake_choice = 1;
    memset(want, 0, sizeof want);
    wantAt[0] = wantAt[1] = 0;
    iosPulseAt = 0;
    iosGameAt[0] = iosGameAt[1] = 0;
    iosLastSentAt[0] = iosLastSentAt[1] = 0;
}}

int main(void) {{
    RumblePulse p = {{0}};
    assert(rumble_pulse_parse("0:0.6@160 15:0", &p));

    /* 1. Normal pulse from silent state fires on first tick. */
    reset_state();
    runtime_rumble_pulse(&p);
    assert(queued_tail == 1);
    drain_queue();
    assert(put_nonzero > 0 && phone_nonzero > 0);

    /* 2. runtime_feedback_quiet() clearing wantAt[0..1]=0 before first tick cancels queued pulse and bumps iosPulseId. */
    reset_state();
    runtime_rumble_pulse(&p);
    uint64_t id_before = iosPulseId;
    pthread_mutex_lock(&wantLock);
    wantAt[0] = wantAt[1] = 0;
    pthread_mutex_unlock(&wantLock);
    drain_queue();
    assert(put_nonzero == 0 && phone_nonzero == 0 && phone_zero >= 2);
    assert(iosPulseAt == 0 && iosPulseId == id_before + 1);

    /* 3. Muting via runtime_feedback_choice(0)==0 before first tick cancels queued pulse. */
    reset_state();
    runtime_rumble_pulse(&p);
    id_before = iosPulseId;
    fake_choice = 0;
    drain_queue();
    assert(put_nonzero == 0 && phone_nonzero == 0 && phone_zero >= 2);
    assert(iosPulseAt == 0 && iosPulseId == id_before + 1 && wantAt[0] == 0 && wantAt[1] == 0);

    /* 4. Disabling via runtime_rumble_enabled()==0 before first tick cancels queued pulse. */
    reset_state();
    runtime_rumble_pulse(&p);
    id_before = iosPulseId;
    fake_enabled = 0;
    drain_queue();
    assert(put_nonzero == 0 && phone_nonzero == 0 && phone_zero >= 2);
    assert(iosPulseAt == 0 && iosPulseId == id_before + 1);

    /* 5. ios_pulse_cancel() before first tick cancels queued pulse. */
    reset_state();
    runtime_rumble_pulse(&p);
    ios_pulse_cancel();
    drain_queue();
    assert(put_nonzero == 0 && phone_nonzero == 0);
    assert(iosPulseAt == 0);

    puts("ios_pulse_quiet_probe: ok");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'ios_pulse_probe.c'
            exe = Path(directory) / 'ios_pulse_probe'
            src.write_text(probe_c)
            cmd = ['xcrun', 'clang', '-std=gnu11', '-fblocks', '-O1', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=undefined', '-fno-sanitize-recover=all',
                   '-I' + str(RUNTIME), str(src), '-lm', '-o', str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('ios_pulse_quiet_probe: ok', run.stdout)

    def test_ios_arm64_syntax(self):
        sdk = subprocess.run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], capture_output=True, text=True)
        if sdk.returncode != 0:
            self.skipTest('iphoneos SDK not installed')
        nvn = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        inc = ['-I' + str(RUNTIME), '-I' + str(nvn), '-I' + str(nvn / 'include')]
        base = ['xcrun', '-sdk', 'iphoneos', 'clang', '-arch', 'arm64', '-miphoneos-version-min=26.0',
                '-std=gnu11', '-fsyntax-only', '-Werror=implicit-function-declaration', '-Werror=return-type',
                *inc, '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1']
        for src, extra in (('gamepad_feedback.m', ['-fobjc-arc']), ('services.c', [])):
            res = subprocess.run([*base, *extra, str(RUNTIME / src)], capture_output=True, text=True, timeout=60)
            self.assertEqual(res.returncode, 0, f'{src}: {res.stdout}{res.stderr}')


if __name__ == '__main__':
    unittest.main()
