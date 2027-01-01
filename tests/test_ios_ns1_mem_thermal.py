"""iOS 500 ms mutex-throttled thermal frame-rate guard tests (hle_nvn.c).

Verifies the thermal frame-rate guard deliverables and cross-platform invariants:
  1. games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c:
     - Wires dm_thermal_now() into TOTK_THERMAL_GUARD (default 1 on iOS, 0 on macOS, 0 disables).
     - 500 ms mutex-throttled sampling with monotonic re-sample under g_thermal_mu and atomic g_paced_hz access.
     - State-transition logging and hysteresis frame-rate ceiling (Serious -> 40 on 120 Hz / 30 on 60 Hz,
       Critical -> 30, recover only after >=5s continuously at <=Fair) without overriding a lower user cap
       or speeding up a slower non-held clock/interval.
  2. Compiled C behavioral probe executing the exact extracted production functions from hle_nvn.c.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def function_def(source: str, sig: str) -> str:
    """Return full function definition starting at sig through its matching closing brace."""
    pos = 0
    while True:
        idx = source.index(sig, pos)
        eol = source.index('\n', idx)
        if '{' in source[idx:eol]:
            break
        pos = eol + 1
    start = source.index('{', idx)
    depth = 0
    for i in range(start, len(source)):
        ch = source[i]
        if ch == '{':
            depth += 1
        elif ch == '}':
            depth -= 1
            if depth == 0:
                return source[idx:i + 1]
    raise AssertionError(f'unclosed function {sig}')


def function_body(source: str, sig: str) -> str:
    defn = function_def(source, sig)
    return defn[defn.index('{'):]


class IosNs1MemThermalSourceTests(unittest.TestCase):
    hle_nvn = (NVN / 'hle_nvn.c').read_text()

    def test_hle_nvn_thermal_guard_wiring_and_mac_default_off(self):
        en = function_body(self.hle_nvn, 'static int thermal_guard_enabled(void) {')
        self.assertIn('getenv("TOTK_THERMAL_GUARD")', en)
        ios_en, mac_en = en.split('#else', 1)
        self.assertIn('#if TARGET_OS_IPHONE', ios_en)
        self.assertIn('!(e && !strcmp(e, "0"))', ios_en)
        self.assertIn('strcmp(e, "0") != 0', mac_en)

        tick = function_body(self.hle_nvn, 'static void thermal_guard_tick(uint64_t now) {')
        self.assertIn('dm_thermal_now()', tick)
        self.assertIn('__atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED)', tick)
        self.assertIn('THERMAL_SAMPLE_NS', tick)
        self.assertIn('pthread_mutex_lock(&g_thermal_mu);', tick)
        self.assertIn('uint64_t cur = now_ns();', tick)
        self.assertIn('cur < prev_sample || cur - prev_sample < THERMAL_SAMPLE_NS', tick)
        self.assertIn('pthread_mutex_unlock(&g_thermal_mu);', tick)
        self.assertIn('[thermal] state', tick)
        self.assertIn('[thermal] recovered', tick)

        hold = function_body(self.hle_nvn, 'static int game_hold_fps(void) {')
        self.assertIn('apply_thermal_ceiling(rate, g_hz, atomic_load(&g_thermal_cap))', hold)
        # Does not mutate user's g_fps_lock
        self.assertNotIn('g_fps_lock', hold)

        cfg_fn = function_body(self.hle_nvn, 'void nvn_present_config(int hz, int display_mode) {')
        self.assertIn('__atomic_store_n(&g_paced_hz, hz, __ATOMIC_RELAXED)', cfg_fn)
        pcfg_fn = function_body(self.hle_nvn, 'static void present_cfg(const win_t *o) {')
        self.assertIn('__atomic_store_n(&g_paced_hz, hz, __ATOMIC_RELAXED)', pcfg_fn)
        pticks_fn = function_body(self.hle_nvn, 'static unsigned present_ticks(const win_t *o) {')
        self.assertIn('thermal_effective_ticks(unheld, g_hz, __atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED), hold, base_hold)', pticks_fn)
        pperiod_fn = function_body(self.hle_nvn, 'static uint64_t present_period(const win_t *o) {')
        self.assertIn('__atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED)', pperiod_fn)
        sr_fn = function_body(self.hle_nvn, 'static void sr_frame(const win_t *o) {')
        self.assertIn('__atomic_load_n(&g_paced_hz, __ATOMIC_RELAXED)', sr_fn)

        acq = function_body(self.hle_nvn, 'NVN(nvnWindowAcquireTexture, NVNwindowAcquireTextureResult,')
        self.assertIn('thermal_guard_tick(', acq)
        pres = function_body(self.hle_nvn, 'NVN(nvnQueuePresentTexture, void,')
        self.assertIn('thermal_guard_tick(', pres)


class IosNs1MemThermalBehaviorTests(unittest.TestCase):
    hle_nvn = (NVN / 'hle_nvn.c').read_text()

    def test_thermal_guard_hysteresis_and_cap_precedence_probe(self):
        """Compile and run the exact extracted thermal guard state machine from hle_nvn.c."""
        enum_idx = self.hle_nvn.index('enum { THERMAL_NOMINAL = 0,')
        end_idx = self.hle_nvn.index('static thermal_guard_state g_thermal_guard')
        snippet = self.hle_nvn[enum_idx:end_idx]

        # Strip thermal_guard_enabled (uses LOG) since we test the pure state machine & cap precedence directly
        en_start = snippet.index('static int thermal_guard_enabled(void) {')
        en_end = snippet.index('static int thermal_guard_ceiling_for(')
        pure_snippet = snippet[:en_start] + snippet[en_end:]

        probe = f'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

{pure_snippet}

static const uint64_t SEC = 1000000000ull;

int main(void) {{
    int rec = 0;

    /* 1. Nominal / Fair -> no ceiling */
    thermal_guard_state s = {{-1, 0, 0, 0}};
    assert(thermal_guard_step(&s, THERMAL_NOMINAL, 0, 120, &rec) == 0 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 1 * SEC, 120, &rec) == 0 && !rec);

    /* 2. Serious -> 40 fps on 120 Hz, 30 fps on 60 Hz (and unknown 0 Hz) */
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 2 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 3 * SEC, 60, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 3 * SEC, 0, &rec) == 30 && !rec);

    /* 3. Recovery hysteresis: requires >=5s continuous at <=Fair */
    assert(thermal_guard_step(&s, THERMAL_FAIR, 10 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_NOMINAL, 14 * SEC + 999999999ull, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_NOMINAL, 15 * SEC, 120, &rec) == 0 && rec == 1);

    /* 4. Bounce back to Serious resets the 5s recovery timer */
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 20 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 21 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 25 * SEC, 120, &rec) == 40 && !rec); /* only 4s */
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 25 * SEC + 1, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 26 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 30 * SEC, 120, &rec) == 40 && !rec); /* only 4s since reset */
    assert(thermal_guard_step(&s, THERMAL_FAIR, 31 * SEC, 120, &rec) == 0 && rec == 1);

    /* 5. Critical -> 30 fps on both 120 Hz and 60 Hz; dropping to Serious does NOT relax before <=Fair >=5s */
    assert(thermal_guard_step(&s, THERMAL_CRITICAL, 40 * SEC, 120, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_CRITICAL, 41 * SEC, 60, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 42 * SEC, 120, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_SERIOUS, 50 * SEC, 120, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 51 * SEC, 120, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 55 * SEC + 999999999ull, 120, &rec) == 30 && !rec);
    assert(thermal_guard_step(&s, THERMAL_FAIR, 56 * SEC, 120, &rec) == 0 && rec == 1);

    /* 6. Edge case: cooling starting at timestamp 0 */
    thermal_guard_state z = {{-1, 0, 0, 0}};
    assert(thermal_guard_step(&z, THERMAL_SERIOUS, 0, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&z, THERMAL_FAIR, 0, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&z, THERMAL_FAIR, 4 * SEC, 120, &rec) == 40 && !rec);
    assert(thermal_guard_step(&z, THERMAL_FAIR, 5 * SEC, 120, &rec) == 0 && rec == 1);

    /* 7. Negative state (-1 on Mac / unsupported) leaves inactive state untouched */
    thermal_guard_state m = {{-1, 0, 0, 0}};
    assert(thermal_guard_step(&m, -1, 100 * SEC, 120, &rec) == 0 && !rec);

    /* 8. User cap & clock ceiling precedence: never overrides a lower user cap or lower g_hz */
    assert(apply_thermal_ceiling(0, 120, 0) == 0);
    assert(apply_thermal_ceiling(0, 120, 40) == 40);
    assert(apply_thermal_ceiling(0, 120, 30) == 30);
    assert(apply_thermal_ceiling(0, 30, 40) == 0);   /* TOTK_UNCAPPED_HZ=30 must not be raised to 40 */
    assert(apply_thermal_ceiling(0, 40, 40) == 0);
    assert(apply_thermal_ceiling(0, 40, 30) == 30);
    assert(apply_thermal_ceiling(0, 0, 40) == 40);
    assert(apply_thermal_ceiling(60, 120, 40) == 40);
    assert(apply_thermal_ceiling(120, 120, 40) == 40);
    assert(apply_thermal_ceiling(60, 120, 30) == 30);
    assert(apply_thermal_ceiling(40, 120, 30) == 30);
    assert(apply_thermal_ceiling(30, 120, 40) == 30);
    assert(apply_thermal_ceiling(30, 120, 30) == 30);
    assert(apply_thermal_ceiling(24, 120, 30) == 24);
    assert(apply_thermal_ceiling(30, 120, 0) == 30);

    /* 8b. Display tick conversion under thermal-only hold: never speeds up a slower non-held interval */
    assert(thermal_effective_ticks(2, 40, 60, 30, 0) == 3);   /* 60Hz screen, 40Hz clock, interval=2 (20fps) -> 3 ticks, not 2 (30fps) */
    assert(thermal_effective_ticks(2, 60, 120, 40, 0) == 4);  /* 120Hz screen, 60Hz clock, interval=2 (30fps) -> 4 ticks, not 3 (40fps) */
    assert(thermal_effective_ticks(1, 120, 120, 40, 0) == 3); /* 120Hz screen, 120Hz clock, interval=1 -> 3 ticks (40fps) */
    assert(thermal_effective_ticks(2, 40, 60, 30, 30) == 2);  /* explicit base_hold keeps standard 2 ticks */

    /* 9. State names */
    assert(strcmp(thermal_state_name(0), "nominal") == 0);
    assert(strcmp(thermal_state_name(1), "fair") == 0);
    assert(strcmp(thermal_state_name(2), "serious") == 0);
    assert(strcmp(thermal_state_name(3), "critical") == 0);

    printf("PASS\\n");
    return 0;
}}
'''
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'probe.c'
            exe = Path(tmp) / 'probe'
            src.write_text(probe)
            built = subprocess.run(
                ['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(exe)],
                capture_output=True, text=True,
            )
            self.assertEqual(built.returncode, 0, built.stderr)
            res = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stdout.strip(), 'PASS')


if __name__ == '__main__':
    unittest.main()
