"""6-core x 12-worker Horizon scheduler stress, invariant, and deterministic regression tests (shared/runtime/threads.c).

Exercises condvars (0x1C/0x1D), mutexes (0x1A/0x1B), address arbiters (0x34/0x35 types 0/1/2 + timeout races),
yield storms with lower-priority waiters (0x0B), multi-event WaitSynchronization/CancelSynchronization
(0x18/0x11/0x19 including >4 handles and INT64_MAX timeout), priority preemption (including running core owner
priority demotion, PI drop, cross-core demotion with caller self-yield, and non-AP TLR 0x36 via 0x0D), priority
inheritance, core migration (including running core owner mask expansion, disjoint mask migration, and filtered-kick
lower-priority waiter retry via 0x0F), >64 wake overflow fallback, diagnostic G-unlock races, and live
1->0 / 0->1 flag sched_opt toggles.

Run `python3 tests/test_sched_contention.py --bench` for a 4-round ABBA (0, 1, 1, 0) timing benchmark;
standard unittest execution asserts only deterministic correctness and structural lock/condvar invariants
so CI never flakes under host CPU load."""
import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
INCLUDE = ROOT / "games/totk/third_party/d2r_gfx/gfx/nvn/include"
RUNTIME = ROOT / "games/totk/runtime"


def build_and_run(defines, opts, extra_env=None):
    with tempfile.TemporaryDirectory() as folder:
        binary = str(Path(folder) / "sched-contention")
        build = subprocess.run(
            ["xcrun", "clang", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
             "-I" + str(INCLUDE), "-I" + str(RUNTIME), *defines,
             str(ROOT / "tests/test_sched_contention.c"),
             str(ROOT / "games/totk/runtime/thread_enter.S"),
             "-o", binary],
            capture_output=True, text=True, timeout=60,
        )
        if build.returncode != 0:
            raise AssertionError(build.stdout + build.stderr)
        import os
        results = []
        for opt in opts:
            env = {k: v for k, v in os.environ.items() if k != "TOTK_CORE_DIAG"}
            if extra_env:
                env.update(extra_env)
            run = subprocess.run([binary, str(opt)], env=env, capture_output=True, text=True, timeout=60)
            if run.returncode != 0:
                raise AssertionError(f"opt={opt} rc={run.returncode}: " + run.stdout + run.stderr)
            line = next(l for l in run.stdout.splitlines() if l.startswith('{"status":"pass"'))
            results.append(json.loads(line))
        return results


@unittest.skipUnless(sys.platform == "darwin" and platform.machine() == "arm64", "native Apple Silicon scheduler")
class SchedulerContention(unittest.TestCase):
    def test_ns2_6core_12worker_invariants_and_regressions(self):
        old, new = build_and_run(["-DGAME_NS2=1"], [0, 1])
        self.assertEqual(old["ncore"], 6)
        self.assertEqual(new["ncore"], 6)
        self.assertEqual(old["dual_violations"], 0)
        self.assertEqual(new["dual_violations"], 0)
        # Structural, non-timing invariants: out-of-lock futex wake + core morphing eliminates
        # condvar waits/signals and cuts total G acquisitions deterministically regardless of host load.
        self.assertLess(new["total_g_locks"], old["total_g_locks"] * 0.70, f"old={old} new={new}")
        self.assertLess(new["cv_waits"], old["cv_waits"] * 0.05, f"old={old} new={new}")
        self.assertLess(new["cv_signals"], old["cv_signals"] * 0.05, f"old={old} new={new}")

    def test_ns2_core_diag_unlock_race_regression(self):
        (res,) = build_and_run(["-DGAME_NS2=1"], [1], extra_env={"TOTK_CORE_DIAG": "1"})
        self.assertEqual(res["dual_violations"], 0)

    def test_switch1_3core_and_botw_invariants(self):
        for defines in ([], ["-DGAME_BOTW=1"]):
            with self.subTest(defines=defines):
                (res,) = build_and_run(defines, [1])
                self.assertEqual(res["ncore"], 3)
                self.assertEqual(res["dual_violations"], 0)


if __name__ == "__main__":
    if "--bench" in sys.argv:
        sys.argv.remove("--bench")
        rows = build_and_run(["-DGAME_NS2=1"], [0, 1, 1, 0])
        for r in rows:
            print(json.dumps(r))
    else:
        unittest.main()
