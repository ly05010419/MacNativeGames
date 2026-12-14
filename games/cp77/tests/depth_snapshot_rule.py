#!/usr/bin/env python3
"""A draw that writes depth or stencil and samples its pass's depth attachment through a texture slot must read the depth
stored when the draw starts (the console's behaviour). On Apple's GPUs the attachment sampled in the pass that writes it
reads blocks of undefined content (2026-11-10, Ocarina of Time: the seed bed's blended rim, white blocks around the bed).
The draw path makes a copy and the slot resolvers hand the copy out for that draw, reusing the copy across consecutive
depth-writing readers in the same pass until a barrier, clear, non-reader draw, or pass end."""
import pathlib

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m").read_text()

call = src.find("if (ds_reads_att && dsnap_draw_writes())")
assert call > 0, "the draw path does not guard depth-writing attachment readers"
block = src[call:call + 1200]
assert "g_dsnap_ser == R.rt.depth->serial && g_enc" in block, "consecutive same-pass readers must reuse the active depth copy"
assert "dsnap_prepare(R.rt.depth)" in block, "the draw path does not copy the depth attachment for a draw that writes and samples it"
assert "if (att_rs[i] != dser)" in block, "the snapped depth attachment must leave att_rs so att_unstored_read does not split the pass"
assert "dsnap_clear();" in block[block.index("} else {"):], "a draw that does not need the copy must drop the previous draw's copy"

prep = src[src.index("static int dsnap_prepare"):src.index("static int att_store_on")]
assert prep.index("rp_flush();") < prep.index("enc_b_copy_texture("), "the pass must end (its depth stored) before the copy"
assert "args_dirty_all();" in prep, "argument tables encoded with the attachment must be encoded again with the copy"

rp_end = src[src.index("static void rp_end_from"):src.index("hdr_shadow_store();")]
assert "dsnap_clear();" in rp_end, "ending a pass must drop the active depth snapshot"

bar = src[src.index("static void oot_bar_native"):src.index("static int oot_bar_shader_writes")]
assert "dsnap_clear();" in bar, "a game barrier must invalidate the active depth snapshot"

cds = src[src.index("static void clear_ds_quad"):src.index("static void prepare_shader_images")]
assert "dsnap_clear();" in cds, "a mid-pass depth/stencil clear must invalidate the active depth snapshot"

for fn in ("tex_fast(int tid)", "tex_fast_rid(int tid, void **out)"):
    body = src[src.index("static inline __attribute__((always_inline)) " + ("void *" if "rid" not in fn else "uint64_t ") + fn):][:400]
    assert "dsnap_hit(tid)" in body, fn + " does not resolve the attachment to the copy"
print("PASSED")
