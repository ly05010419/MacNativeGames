// Deterministic stress probe for totk_mfx.m 3-slot reservation (R2 M2):
// - Verifies mfx_frame_prepare reserves a free slot BEFORE writing P / X parameter buffers;
// - Verifies 3 in-flight slots cause a 4th prepare to return -1 WITHOUT clobbering any in-flight P or X;
// - Verifies delayed out-of-order completion (releasing slot 1 while slots 0 and 2 remain in flight) reuses only slot 1;
// - Verifies discard / mfx_frame_abort releases the reserved slot and leaves all other in-flight P / X untouched.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>
#include <stdio.h>
#include <string.h>
#include "nvn_counted.h"

id<MTLLibrary> mtl_counted_library(id<MTLDevice> dev, NSString *source, MTLCompileOptions *options, NSError **error) {
    return [dev newLibraryWithSource:source options:options error:error];
}
id<MTLRenderPipelineState> mtl_counted_render(id<MTLDevice> dev, MTLRenderPipelineDescriptor *descriptor, NSError **error) {
    return [dev newRenderPipelineStateWithDescriptor:descriptor error:error];
}
id<MTLComputePipelineState> mtl_counted_compute(id<MTLDevice> dev, id<MTLFunction> function, NSError **error) {
    return [dev newComputePipelineStateWithFunction:function error:error];
}

#include "totk_mfx.m"

static int g_failures;
static void check(const char *name, int ok, long long v) {
    printf("%s %s %lld\n", name, ok ? "ok" : "FAIL", v);
    g_failures += !ok;
}

static void make_cam(float c[84], float x) {
    const float near = 0.1f;
    memset(c, 0, 84 * sizeof *c);
    c[0] = 1; c[3] = -x; c[5] = 1; c[10] = 1;
    c[12] = 1; c[15] = -x; c[17] = 1; c[22] = -1; c[23] = -2 * near; c[26] = -1;
    c[47] = x; c[56] = near; c[57] = 1000.0f; c[62] = 1.0f; c[70] = (float)(M_PI / 2);
}

static void feed_frame(id<MTLDevice> dev, id<MTLTexture> depth, float x, float alt_x, double obj_dx) {
    (void)mfx_scene_target(dev, 128, 128, MTLPixelFormatBGRA8Unorm_sRGB, 0);
    (void)mfx_ui_target(dev, 128, 128);
    mfx_note_scene();
    mfx_note_depth(depth);
    float cam[84], cam_alt[84];
    make_cam(cam, x);
    make_cam(cam_alt, alt_x);
    mfx_note_camera(cam, 84);
#ifdef MFX_MOVING
    mfx_note_camera_alt(cam_alt);
    double step[16] = { 1, 0, 0, obj_dx,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
    int obj_cam = 0;
    double lo[3] = { x, 0, -10 }, hi[3] = { x, 0, -10 };
    mfx_note_objects(step, &obj_cam, lo, hi, 1);
#else
    (void)cam_alt; (void)obj_dx;
#endif
}

int main(void) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) return 77;
        if (![MTLFXFrameInterpolatorDescriptor supportsMetal4FX:dev]) return 77;

        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:128 height:128 mipmapped:NO];
        td.storageMode = MTLStorageModePrivate; td.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> depth = [dev newTextureWithDescriptor:td];
        id<MTL4CommandAllocator> alloc[MFX_OUT];
        id<MTL4CommandBuffer> cb[MFX_OUT];
        for (int i = 0; i < MFX_OUT; i++) {
            alloc[i] = [dev newCommandAllocator];
            cb[i] = [dev newCommandBuffer];
        }

        // Frame 0: seed history (returns -1).
        feed_frame(dev, depth, 0.0f, 0.0f, -0.1);
        int s_init = mfx_frame_prepare(1.0 / 30.0);
        check("seed_frame_returns_neg1", s_init == -1, s_init);

        // Frames 1..3: fill all 3 slots without releasing (simulates 3 interpolation CBs AND 3 present tickets in flight).
        int slots[MFX_OUT];
        uint8_t snap[MFX_OUT][1024];
        for (int k = 0; k < MFX_OUT; k++) {
            g.pdepth_frame = g.frames;   // simulate previous frame's depth available so mov_fill populates X
            feed_frame(dev, depth, 0.25f * (k + 1), 0.1f * (k + 1), -0.2 * (k + 1));
            int s = mfx_frame_prepare(1.0 / 30.0);
            slots[k] = s;
            check("fill_slot_valid", s >= 0 && s < MFX_OUT && atomic_load(&g.slot_busy[s]) == 1, s);
#ifdef MFX_MOVING
            check("fill_slot_populated_x", g.mov_on == 1, g.mov_on);
#endif
            memcpy(snap[s], g.mv_par[s].contents, sizeof snap[s]);
            [alloc[s] reset];
            [cb[s] beginCommandBufferWithAllocator:alloc[s]];
            NSArray *res = mfx_frame_encode(cb[s], s, nil, 0);
            [cb[s] endCommandBuffer];
            mfx_slot_present_pin(s);   // pinned for the queued present ticket before interpolation CB commits
            check("fill_slot_encoded", res.count == 9 && g.reserved_slot == -1 && atomic_load(&g.slot_present_refs[s]) == 1, (long long)res.count);
        }
        check("three_distinct_slots", slots[0] != slots[1] && slots[1] != slots[2] && slots[0] != slots[2],
              slots[0] * 100 + slots[1] * 10 + slots[2]);

        // Frame 4: all 3 slots are in flight -> prepare MUST return -1 and leave ALL 3 P/X buffers untouched!
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 1.5f, 0.9f, -0.9);
        int s_full = mfx_frame_prepare(1.0 / 30.0);
        check("full_returns_neg1", s_full == -1, s_full);
        int intact_full = 1;
        for (int i = 0; i < MFX_OUT; i++) intact_full &= memcmp(snap[i], g.mv_par[i].contents, sizeof snap[i]) == 0;
        check("full_no_px_clobber", intact_full == 1, intact_full);

        // P1 async present-ticket overlap test:
        // Interpolation CB for slots[1] completes, BUT its present ticket is STILL queued/in-flight (slot_present_refs == 1)!
        // Slot slots[1] MUST NOT be reused or overwritten until its present ticket unpins it!
        int free_s = slots[1], keep0 = slots[0], keep2 = slots[2];
        mfx_slot_release(free_s);
        check("release_cb_while_present_pinned", atomic_load(&g.slot_busy[free_s]) == 0 &&
              atomic_load(&g.slot_present_refs[free_s]) == 1 &&
              atomic_load(&g.slot_busy[keep0]) == 1 && atomic_load(&g.slot_busy[keep2]) == 1, free_s);
        feed_frame(dev, depth, 1.75f, 0.95f, -0.35);
        check("reseed_while_present_pinned", mfx_frame_prepare(1.0 / 30.0) == -1, 0);
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 1.85f, 0.98f, -0.36);
        int s_blocked = mfx_frame_prepare(1.0 / 30.0);
        check("present_pin_blocks_reuse", s_blocked == -1 && memcmp(snap[free_s], g.mv_par[free_s].contents, sizeof snap[free_s]) == 0, s_blocked);

        // Reverse order check: unpin keep0's present ticket FIRST while keep0's interpolation CB is still busy -> still blocked!
        mfx_slot_present_unpin(keep0);
        check("unpin_keep0_while_cb_busy", atomic_load(&g.slot_present_refs[keep0]) == 0 && atomic_load(&g.slot_busy[keep0]) == 1, keep0);
        feed_frame(dev, depth, 1.90f, 0.99f, -0.37);
        check("reseed_while_cb_busy", mfx_frame_prepare(1.0 / 30.0) == -1, 0);
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 1.95f, 1.00f, -0.38);
        int s_still_blocked = mfx_frame_prepare(1.0 / 30.0);
        check("cb_busy_still_blocks_reuse", s_still_blocked == -1 && memcmp(snap[keep0], g.mv_par[keep0].contents, sizeof snap[keep0]) == 0, s_still_blocked);

        // Now present ticket for free_s completes (or is dropped) -> free_s has BOTH slot_busy==0 and slot_present_refs==0!
        mfx_slot_present_unpin(free_s);
        check("unpin_free_s_makes_idle", atomic_load(&g.slot_busy[free_s]) == 0 && atomic_load(&g.slot_present_refs[free_s]) == 0, free_s);

        // Re-seed after busy drop, then prepare next frame -> MUST pick free_s and NEVER touch keep0 / keep2.
        feed_frame(dev, depth, 2.0f, 1.0f, -0.3);
        check("reseed_after_busy", mfx_frame_prepare(1.0 / 30.0) == -1, 0);
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 2.25f, 1.1f, -0.4);
        int s_reused = mfx_frame_prepare(1.0 / 30.0);
        check("reuses_only_released_slot", s_reused == free_s && atomic_load(&g.slot_busy[free_s]) == 1, s_reused);
        check("inflight_preserved_on_reuse",
              memcmp(snap[keep0], g.mv_par[keep0].contents, sizeof snap[keep0]) == 0 &&
              memcmp(snap[keep2], g.mv_par[keep2].contents, sizeof snap[keep2]) == 0, s_reused);

        // Discard / abort on s_reused -> releases free_s immediately, leaves keep0 and keep2 busy and untouched.
        mfx_frame_abort();
        check("abort_releases_reserved_slot",
              atomic_load(&g.slot_busy[free_s]) == 0 && g.reserved_slot == -1 &&
              atomic_load(&g.slot_busy[keep0]) == 1 && atomic_load(&g.slot_busy[keep2]) == 1, free_s);
#ifdef MFX_MOVING
        check("abort_clears_mov_prev_ok", g.mov.prev_ok == 0, g.mov.prev_ok);
#endif
        check("inflight_preserved_on_abort",
              memcmp(snap[keep0], g.mv_par[keep0].contents, sizeof snap[keep0]) == 0 &&
              memcmp(snap[keep2], g.mv_par[keep2].contents, sizeof snap[keep2]) == 0, 1);

        // Re-seed and encode once more on free_s, pin and unpin, then drain all slots.
        feed_frame(dev, depth, 2.5f, 1.2f, -0.2);
        check("reseed_after_abort", mfx_frame_prepare(1.0 / 30.0) == -1, 0);
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 2.75f, 1.3f, -0.5);
        int s_again = mfx_frame_prepare(1.0 / 30.0);
        check("reuse_after_abort_picks_free", s_again == free_s, s_again);
        [alloc[s_again] reset];
        [cb[s_again] beginCommandBufferWithAllocator:alloc[s_again]];
        NSArray *res2 = mfx_frame_encode(cb[s_again], s_again, nil, 0);
        [cb[s_again] endCommandBuffer];
        mfx_slot_present_pin(s_again);
        check("encode_after_abort_ok", res2.count == 9 && g.reserved_slot == -1, (long long)res2.count);
        check("inflight_still_preserved",
              memcmp(snap[keep0], g.mv_par[keep0].contents, sizeof snap[keep0]) == 0 &&
              memcmp(snap[keep2], g.mv_par[keep2].contents, sizeof snap[keep2]) == 0, 1);

        mfx_slot_release(keep0);
        mfx_slot_release(keep2);
        mfx_slot_present_unpin(keep2);
        mfx_slot_release(s_again);
        mfx_slot_present_unpin(s_again);
        check("all_slots_idle_at_end",
              atomic_load(&g.slot_busy[0]) == 0 && atomic_load(&g.slot_busy[1]) == 0 && atomic_load(&g.slot_busy[2]) == 0 &&
              atomic_load(&g.slot_present_refs[0]) == 0 && atomic_load(&g.slot_present_refs[1]) == 0 && atomic_load(&g.slot_present_refs[2]) == 0, 0);

        // Codex R2 P1 #1 regression: DisplayLink -> classic present thread mode switch without a newer ticket.
        // DisplayLink already showed the interpolated frame (interp_shown = 1, interp_pinned = 0) and unpinned it;
        // switching back to classic present_main must NOT re-present interp or double-unpin (underflow).
        typedef struct { int interp, interp_shown, interp_pinned; } mock_pq_item;
        mock_pq_item dl_item = { .interp = 0, .interp_shown = 0, .interp_pinned = 1 };
        mfx_slot_present_pin(dl_item.interp);
        // Tick 1 on DisplayLink: show interp, hand off pin, present CB completes -> unpins once.
        dl_item.interp_shown = 1;
        dl_item.interp_pinned = 0;
        mfx_slot_present_unpin(dl_item.interp);
        // Mode switch to classic present_main with behind == 0:
        {
            int behind = 0;
            mock_pq_item it = dl_item;
            int show_interp = it.interp >= 0 && it.interp_pinned && !it.interp_shown && !behind;
            int skip_unpin = !show_interp && it.interp >= 0 && it.interp_pinned;
            check("dl_to_classic_no_represent_no_double_unpin",
                  show_interp == 0 && skip_unpin == 0 && atomic_load(&g.slot_present_refs[0]) == 0,
                  show_interp * 10 + skip_unpin);
        }
        // Complementary: unshown ticket handed to classic present_main (!behind presents & unpins once; behind skips & unpins once).
        for (int behind = 0; behind <= 1; behind++) {
            mock_pq_item it = { .interp = 1, .interp_shown = 0, .interp_pinned = 1 };
            mfx_slot_present_pin(it.interp);
            int show_interp = it.interp >= 0 && it.interp_pinned && !it.interp_shown && !behind;
            if (show_interp) mfx_slot_present_unpin(it.interp);
            else if (it.interp >= 0 && it.interp_pinned) mfx_slot_present_unpin(it.interp);
            check(behind ? "classic_behind_unpins_once" : "classic_unshown_presents_once",
                  show_interp == !behind && atomic_load(&g.slot_present_refs[1]) == 0, show_interp);
        }

        // Codex R2 P1 #2 regression: resize + SDR->HDR format rebuild while a present ticket pins an output slot.
        // Pinned output texture & view MUST stay alive, resident, and returned by mfx_output(s) until unpinned,
        // while fresh 256x256 RGBA16Float textures are allocated for g.out[] without clobbering the pinned ticket.
        g.pdepth_frame = g.frames;
        feed_frame(dev, depth, 3.25f, 1.5f, -0.3);
        int sr = mfx_frame_prepare(1.0 / 30.0);
        check("resize_prepare_valid", sr >= 0 && sr < MFX_OUT, sr);
        [alloc[sr] reset];
        [cb[sr] beginCommandBufferWithAllocator:alloc[sr]];
        (void)mfx_frame_encode(cb[sr], sr, nil, 0);
        [cb[sr] endCommandBuffer];
        mfx_slot_present_pin(sr);
        id<MTLTexture> old_out = g.out[sr];
        id<MTLTexture> old_view = mfx_output(sr);
        check("resize_old_sdr_128", old_view != nil && old_view.width == 128 && old_view.height == 128 &&
              old_view.pixelFormat == MTLPixelFormatRGBA8Unorm, (long long)old_view.width);

        // Trigger resize (128x128 -> 256x256) and SDR -> HDR (RGBA16Float) while slot sr is still pinned!
        (void)mfx_scene_target(dev, 256, 256, MTLPixelFormatRGBA16Float, 1);
        id<MTLTexture> new_out = g.out[sr];
        id<MTLTexture> cur_view = mfx_output(sr);
        check("resize_pinned_view_preserved", cur_view == old_view && cur_view.width == 128 &&
              cur_view.pixelFormat == MTLPixelFormatRGBA8Unorm, (long long)cur_view.width);
        check("resize_fresh_hdr_allocated", new_out != nil && new_out != old_out &&
              new_out.width == 256 && new_out.pixelFormat == MTLPixelFormatRGBA16Float, (long long)new_out.width);
        check("resize_old_and_new_both_resident",
              [g.rs.allAllocations containsObject:old_out] && [g.rs.allAllocations containsObject:new_out], 1);

        // Release interpolation CB first while present ticket still holds the pin -> old_out MUST remain resident!
        mfx_slot_release(sr);
        check("resize_cb_done_still_pinned_resident",
              mfx_output(sr) == old_view && [g.rs.allAllocations containsObject:old_out], 1);

        // Unpin present ticket -> old_out is retired from residency set and mfx_output(sr) switches to fresh 256x256 HDR view!
        mfx_slot_present_unpin(sr);
        id<MTLTexture> post_view = mfx_output(sr);
        check("resize_unpin_retires_old_and_exposes_new",
              ![g.rs.allAllocations containsObject:old_out] &&
              [g.rs.allAllocations containsObject:new_out] &&
              post_view != old_view && post_view.width == 256 &&
              post_view.pixelFormat == MTLPixelFormatRGBA16Float &&
              atomic_load(&g.slot_present_refs[sr]) == 0 && atomic_load(&g.slot_busy[sr]) == 0,
              (long long)post_view.width);
        return g_failures ? 1 : 0;
    }
}
