"""Contract tests for DM_NVN_PASS_SPLIT (long render pass split while GPU is idle)."""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
NVN_MTL = ROOT / "games" / "totk" / "third_party" / "d2r_gfx" / "gfx" / "nvn" / "nvn_mtl.m"
HLE_NVN = ROOT / "games" / "totk" / "third_party" / "d2r_gfx" / "gfx" / "nvn" / "hle_nvn.c"


def extract_function(src: str, header: str) -> str:
    idx = src.index(header)
    brace = src.index("{", idx)
    depth = 0
    for i in range(brace, len(src)):
        if src[i] == "{":
            depth += 1
        elif src[i] == "}":
            depth -= 1
            if depth == 0:
                return src[idx : i + 1]
    raise AssertionError(f"Unbalanced braces for {header}")


class PassSplitTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mtl = NVN_MTL.read_text(encoding="utf-8")
        cls.hle = HLE_NVN.read_text(encoding="utf-8")
        cls.fn = extract_function(cls.mtl, "static void pass_split_try(void)")

    def test_defaults_and_env_overrides(self) -> None:
        self.assertIn('getenv("DM_NVN_PASS_SPLIT")', self.mtl)
        self.assertIn('getenv("DM_NVN_PASS_SPLIT_MAX")', self.mtl)
        self.assertRegex(self.mtl, r'pass_split_draws\(void\).*:\s*256\b')
        self.assertRegex(self.mtl, r'pass_split_max\(void\).*:\s*2\b')

    def test_splits_only_when_gpu_idle_and_plain_pass_open(self) -> None:
        for guard in [
            "!g_enc",
            "!g_cb",
            "!g_chunk_size",
            "g_draw_depth != 1",
            "g_mtk.on",
            "g_geo_ras.pr",
            "g_dsnap_ser",
            "g_rt_range_active",
            "g_fz.active",
            "g_lay.active",
            "g_pass.noatt",
            "g_pass.mfx",
            "g_nblk_wb",
            "g_enc_mode",
            "g_defer_replaying",
            "g_cg.replaying",
            "tbdr_on()",
            "pt_active()",
            "atomic_load(&g_q4_inflight) > 0",
            "g_stat_draw - g_chunk_mark < (uint64_t)n",
        ]:
            self.assertIn(guard, self.fn, f"Missing guard {guard} in pass_split_try")

    def test_split_ends_pass_commits_and_marks_resume(self) -> None:
        rp_idx = self.fn.index("rp_end();")
        split_idx = self.fn.index("mtl_sub_split();")
        resume_idx = self.fn.index("g_split_resume = 1;")
        self.assertLess(rp_idx, split_idx)
        self.assertLess(split_idx, resume_idx)

    def test_reopened_pass_skips_duplicate_mesh_prefetch(self) -> None:
        self.assertIn("if (!clear_only && !g_split_resume) mesh_batch_prefetch();", self.mtl)
        self.assertIn("g_setrt_n++; g_split_resume = 0;", self.mtl)

    def test_wired_into_draw_inner_and_periodic_log(self) -> None:
        self.assertIn("if (g_enc) pass_split_try();", self.mtl)
        self.assertIn("mtl_pass_splits()", self.hle)


if __name__ == "__main__":
    unittest.main()
