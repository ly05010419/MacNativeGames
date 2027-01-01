"""Ocarina of Time's per-frame GPU accounting, run (not read): the production bodies of gpu_tag_begin / gpu_tag_done /
mtl_gpu_ms / mtl_gpu_span / gpu_stall_ns and of sysload_busy_add are spliced into tests/oot_gpu_span_probe.c and driven
with synthetic command-buffer completions, including the captured pair with no start time (GPUStartTime 0.000000000,
GPUEndTime 588279.960720750). The negative controls put each guard back the way it was and require the same probe to fail."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / "games/oot/third_party/d2r_gfx/gfx/nvn"
GUARD = "    int usable = d > 0 && g0 > 0;\n"
NOTE = "    if (usable) sysload_note_gpu(g0, g1);"
STALL_GUARD = "    return (ref && now > ref) ? now - ref : 0;\n"
INACTIVE_GUARD = "    if (inactive) return 0;\n"
RESUME_ANCHOR = "    if (resumed > since) since = resumed;\n"


def _block(source, start, end="\n}\n"):
    at = source.index(start)
    return source[at:source.index(end, at) + len(end)]


def probe_source(mtl, sysload):
    parts = {
        "/* SYSLOAD_ADD */": _block(sysload, "double sysload_busy_add(sysload_busy *b,"),
        "/* RING */": _block(mtl, "#define GRING ", "g_gpu[GRING];"),
        "/* COUNTERS */": _block(mtl, "static _Atomic uint64_t g_cbw_committed,", ";\n"),
        "/* WATCHDOG */": _block(mtl, "static uint64_t gpu_stall_ns(uint64_t now,") + _block(mtl, "#define GPU_WATCH_GAP_NS"),
        "/* WATCHDOG_ACTIVE */": _block(mtl, "static uint64_t gpu_stall_active_ns(uint64_t now,"),
        "/* TAG_BEGIN */": _block(mtl, "static void gpu_tag_begin(uint64_t f) {"),
        "/* TAG_DONE */": _block(mtl, "static void gpu_tag_done(uint64_t f, double g0, double g1) {"),
        "/* READERS */": _block(mtl, "double mtl_gpu_ms(uint64_t f) {", "    return *t1 >= *t0 && *t1;\n}\n"),
    }
    fixture = (ROOT / "tests/oot_gpu_span_probe.c").read_text()
    for marker, value in parts.items():
        assert fixture.count(marker) == 1, marker
        assert value.strip(), marker
        fixture = fixture.replace(marker, value)
    return fixture


@unittest.skipUnless(sys.platform == "darwin", "clock_gettime_nsec_np and the Apple toolchain")
class GpuSpan(unittest.TestCase):
    def setUp(self):
        self.mtl = (NVN / "nvn_mtl.m").read_text(errors="replace")
        self.sysload = (NVN / "totk_sysload.c").read_text(errors="replace")

    def run_probe(self, mtl, expected_failure=None):
        with tempfile.TemporaryDirectory() as folder:
            path, binary = Path(folder) / "probe.c", Path(folder) / "probe"
            path.write_text(probe_source(mtl, self.sysload))
            build = subprocess.run([
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=undefined", "-fno-sanitize-recover=all",
                str(path), "-o", str(binary),
            ], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            if expected_failure is None:
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn("10 cases passed", run.stdout)
            else:
                self.assertNotEqual(run.returncode, 0, "the old rule unexpectedly passed")
                self.assertIn(expected_failure, run.stderr, run.stdout + run.stderr)

    def test_production_accounting(self):
        self.run_probe(self.mtl)

    def test_without_the_guard_a_zero_start_is_charged_to_the_frame(self):
        self.assertEqual(self.mtl.count(GUARD), 1)
        self.run_probe(self.mtl.replace(GUARD, "    int usable = d > 0;\n"),
                       "a zero start adds no GPU time")

    def test_without_the_guard_a_zero_start_reaches_the_load_line(self):
        self.assertEqual(self.mtl.count(NOTE), 1)
        self.run_probe(self.mtl.replace(NOTE, "    sysload_note_gpu(g0, g1);"),
                       "a zero start adds no busy time after a gap")

    def test_without_the_stall_guard_a_newer_reference_wraps(self):
        self.assertEqual(self.mtl.count(STALL_GUARD), 1)
        self.run_probe(self.mtl.replace(STALL_GUARD, "    return ref ? now - ref : 0;\n"),
                       "a reference newer than the reading is no elapsed time")

    def test_without_the_inactive_guard_paused_app_charges_stall_time(self):
        self.assertEqual(self.mtl.count(INACTIVE_GUARD), 1)
        self.run_probe(self.mtl.replace(INACTIVE_GUARD, "    if (!inactive) return 0;\n"),
                       "an inactive app charges no stall time")

    def test_without_the_resume_anchor_inactive_gap_triggers_hang(self):
        self.assertEqual(self.mtl.count(RESUME_ANCHOR), 1)
        self.run_probe(self.mtl.replace(RESUME_ANCHOR, "    (void)resumed;\n"),
                       "resume re-anchors elapsed stall time")

    def test_the_watchdog_decides_from_the_guard(self):
        body = _block(self.mtl, "static void *gpu_watchdog_main(void *arg) {")
        self.assertIn("gpu_stall_active_ns(clock_gettime_nsec_np(CLOCK_UPTIME_RAW), since, first, 0, resumed)", body)
        self.assertLess(body.index("since = atomic_load"), body.index("gpu_stall_active_ns(clock_gettime"))
        self.assertNotIn("now - ref", body)
        self.assertIn("if (from > first) first = from;", body)
        # last_look must advance on every wakeup (including while inactive) so returning from inactive stays clean.
        self.assertLess(body.index("last_look = now; from = back;"),
                        body.index("if (atomic_load_explicit(&g_app_inactive, memory_order_acquire)) continue;"))
        # Re-verification must happen under g_bg_mu before stop_notice_gpu / MDIE to close transition TOCTOU.
        lock_at = body.index("pthread_mutex_lock(&g_bg_mu);")
        unlock_at = body.index("pthread_mutex_unlock(&g_bg_mu);", lock_at)
        locked = body[lock_at:unlock_at]
        self.assertIn("atomic_load_explicit(&g_app_inactive, memory_order_acquire)", locked)
        self.assertIn("atomic_load_explicit(&g_app_resumed_ns, memory_order_acquire)", locked)
        self.assertIn("gpu_watch_from(last_look, check_now, from)", locked)
        self.assertIn("if (from > first) first = from;", locked)
        self.assertIn("gpu_stall_active_ns(check_now, since, first, inactive, resumed)", locked)
        self.assertLess(unlock_at, body.index("stop_notice_gpu(0)"))

    def test_time_the_process_stood_still_is_not_the_gpus(self):
        """Reports 2253, 2258, 2361 and seven more: "nothing finished for 42 seconds" from a thread that looks each second."""
        rule = "    return now > last_look && now - last_look > GPU_WATCH_GAP_NS ? now : from;\n"
        self.assertEqual(self.mtl.count(rule), 1)
        self.run_probe(self.mtl.replace(rule, "    (void)last_look; (void)now;\n    return from;\n"),
                       "a process that stood still for 53 s is not a GPU hang")

    def test_every_watchdog_is_the_same(self):
        start, own = "#define GPU_WATCH_GAP_NS", _block(self.mtl, "static void *gpu_watchdog_main(void *arg) {")
        for path in sorted(ROOT.glob("games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m")):
            text = path.read_text(errors="replace")
            if "gpu_watchdog_main(void *arg)" in text:
                with self.subTest(path=path):
                    self.assertEqual(_block(text, start), _block(self.mtl, start))
                    self.assertEqual(_block(text, "static void *gpu_watchdog_main(void *arg) {"), own)

    def test_app_active_publishes_resume_timestamp_before_clearing_inactive(self):
        resumed_store = "if (active) atomic_store_explicit(&g_app_resumed_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW), memory_order_release);"
        inactive_store = "atomic_store_explicit(&g_app_inactive, !active, memory_order_release);"
        own_active = _block(self.mtl, "static uint64_t gpu_stall_active_ns(uint64_t now,")
        own_app_active = _block(self.mtl, "void mtl_app_active(int active) {")
        for path in sorted(ROOT.glob("games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m")):
            text = path.read_text(errors="replace")
            if "gpu_watchdog_main(void *arg)" in text:
                with self.subTest(path=path):
                    body = _block(text, "void mtl_app_active(int active) {")
                    self.assertEqual(body, own_app_active)
                    self.assertEqual(_block(text, "static uint64_t gpu_stall_active_ns(uint64_t now,"), own_active)
                    self.assertIn(resumed_store, body)
                    self.assertIn(inactive_store, body)
                    self.assertLess(body.index(resumed_store), body.index(inactive_store))
                    self.assertLess(body.index("pthread_mutex_lock(&g_bg_mu);"), body.index(resumed_store))
                    self.assertLess(body.index(inactive_store), body.index("pthread_mutex_unlock(&g_bg_mu);"))


if __name__ == "__main__":
    unittest.main()
