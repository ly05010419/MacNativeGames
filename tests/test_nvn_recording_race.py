"""Multi-threaded NVN command recording handle lifecycle, deterministic barrier, and fault-guard
stress test (tests/nvn_recording_race_probe.c).

Compiles games/totk's hle_nvn.c + totk_nvn_ext.c directly in GAME_BOTW2 configuration (-DGAME_NS2=1 -DGAME_BOTW2=1)
against an explicit whitelist of typed mock stubs (no catch-all auto-stubbing), and runs:
  - sync mode (GAME_BOTW2 default, OOT_QUEUE_ORDER=0)
  - notoken mode (GAME_BOTW2 with TOTK_COPY_TOKEN=0)
  - qo mode (guest queue ordering, OOT_QUEUE_ORDER=1 OOT_QO_ASYNC=0 OOT_REPLAY_AT_FLUSH=1)
  - qo_async mode (async guest queue ordering, OOT_QUEUE_ORDER=1 OOT_QO_ASYNC=1 OOT_REPLAY_AT_FLUSH=1)
  - qo_async_imm mode (immediate async guest queue ordering, OOT_QUEUE_ORDER=1 OOT_QO_ASYNC=1 OOT_REPLAY_AT_FLUSH=0)
under:
  - release optimization (-O2)
  - AddressSanitizer + UndefinedBehaviorSanitizer (-fsanitize=address,undefined)
  - ThreadSanitizer (-fsanitize=thread)

No Metal device, runtime, or game data required."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PROBE = ROOT / 'tests/nvn_recording_race_probe.c'
TOTK_GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx'
BW2_DEFINES = ['-DGAME_NS2=1', '-DGAME_BOTW2=1']

# Explicitly whitelisted mock symbols for linking hle_nvn.c + totk_nvn_ext.c offline without Metal/runtime.
# Any unexpected undefined symbol fails the link loudly instead of being auto-stubbed.
TYPED_STUBS_C = r'''
#include <stdint.h>
#include <stddef.h>
#include <time.h>

/* Data globals referenced by hle_nvn.c */
int g_draw_skip;
uint64_t g_t0_ns;
int g_totk_sr_on;
void (*runtime_abort_hook)(void);

/* Timing stub used by nvn_queue_order.inc and submit_exec */
uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t guest_ns(void) { return now_ns(); }

/* Explicit whitelist of void / zero-returning mock functions */
#define STUB_ZERO(name) long name(void) { return 0; }
STUB_ZERO(dm_detclock_enabled)
STUB_ZERO(dm_guest_frame_tick)
STUB_ZERO(dm_guest_write_prepare)
STUB_ZERO(hitch_overlay_note)
STUB_ZERO(mfx_cutscene)
STUB_ZERO(mfx_enabled)
STUB_ZERO(mfx_latch)
STUB_ZERO(mfx_set)
STUB_ZERO(movie_host_tick)
STUB_ZERO(mtl_addr)
STUB_ZERO(mtl_alloc_stats)
STUB_ZERO(mtl_args_stats)
STUB_ZERO(mtl_blit_stats)
STUB_ZERO(mtl_bw)
STUB_ZERO(mtl_chunk_commits)
STUB_ZERO(mtl_create_ns)
STUB_ZERO(mtl_create_stats)
STUB_ZERO(mtl_dead_forget)
STUB_ZERO(mtl_dispatch_barrier_stats)
STUB_ZERO(mtl_display_holds_any)
STUB_ZERO(mtl_drain)
STUB_ZERO(mtl_drawable_ns_take)
STUB_ZERO(mtl_ds_omit)
STUB_ZERO(mtl_exec_rest)
STUB_ZERO(mtl_eye_capture)
STUB_ZERO(mtl_eye_pass)
STUB_ZERO(mtl_finish)
STUB_ZERO(mtl_gpu_ms)
STUB_ZERO(mtl_gpu_span)
STUB_ZERO(mtl_has_window)
STUB_ZERO(mtl_keepalive_stats)
STUB_ZERO(mtl_last_fence)
STUB_ZERO(mtl_layer_stats)
STUB_ZERO(mtl_link_active)
STUB_ZERO(mtl_link_hz)
STUB_ZERO(mtl_link_paced_ticks)
STUB_ZERO(mtl_link_wait_tick)
STUB_ZERO(mtl_mem_stat)
STUB_ZERO(mtl_migrate_stats)
STUB_ZERO(mtl_noread_mark_frame)
STUB_ZERO(mtl_note_world)
STUB_ZERO(mtl_par_open_stats)
STUB_ZERO(mtl_pend_overlay_stats)
STUB_ZERO(mtl_pin_refs)
STUB_ZERO(mtl_pkg_miss)
STUB_ZERO(mtl_pkg_stats)
STUB_ZERO(mtl_pool_add)
STUB_ZERO(mtl_pool_del)
STUB_ZERO(mtl_pool_flush)
STUB_ZERO(mtl_pool_gen_stats)
STUB_ZERO(mtl_pool_invalidate)
STUB_ZERO(mtl_pool_read_check)
STUB_ZERO(mtl_pool_read_wait)
STUB_ZERO(mtl_pool_res_stats)
STUB_ZERO(mtl_present)
STUB_ZERO(mtl_present_diag)
STUB_ZERO(mtl_present_qos)
STUB_ZERO(mtl_present_skipped)
STUB_ZERO(mtl_present_wait)
STUB_ZERO(mtl_presented_time)
STUB_ZERO(mtl_probe_pin_rt)
STUB_ZERO(mtl_prog_prefetch)
STUB_ZERO(mtl_prog_release)
STUB_ZERO(mtl_qo_arm)
STUB_ZERO(mtl_qo_cpu_signal)
STUB_ZERO(mtl_qo_cursor)
STUB_ZERO(mtl_qo_event_gpu_projected)
STUB_ZERO(mtl_qo_event_ready)
STUB_ZERO(mtl_qo_set_callers)
STUB_ZERO(mtl_qo_state_restore)
STUB_ZERO(mtl_qo_state_save)
STUB_ZERO(mtl_qo_stopped)
STUB_ZERO(mtl_read_texels)
STUB_ZERO(mtl_reg_samp)
STUB_ZERO(mtl_reg_tex)
STUB_ZERO(mtl_ren_stats)
STUB_ZERO(mtl_scan_stats)
STUB_ZERO(mtl_set_frame)
STUB_ZERO(mtl_shader_scan_ns_take)
STUB_ZERO(mtl_shot_at_present)
STUB_ZERO(mtl_stats)
STUB_ZERO(mtl_stereo_project)
STUB_ZERO(mtl_stereo_replay)
STUB_ZERO(mtl_sub_begin)
STUB_ZERO(mtl_sub_capture_ubos)
STUB_ZERO(mtl_sub_commit)
STUB_ZERO(mtl_sub_index)
STUB_ZERO(mtl_sub_snapshot_ubos_cap)
STUB_ZERO(mtl_sub_snapshot_ubos_rest)
STUB_ZERO(mtl_take_submit_thread)
STUB_ZERO(mtl_tex_release)
STUB_ZERO(mtl_ub_present)
STUB_ZERO(mtl_ucap_dup)
STUB_ZERO(mtl_ucap_eye)
STUB_ZERO(mtl_ucap_free)
STUB_ZERO(mtl_ucap_overlay)
STUB_ZERO(mtl_udc_saved_bytes)
STUB_ZERO(mtl_upload_bytes)
STUB_ZERO(mtl_upload_gpu_ns_take)
STUB_ZERO(mtl_upload_ns_take)
STUB_ZERO(mtl_upload_wait_stats)
STUB_ZERO(mtl_use_stats)
STUB_ZERO(mtl_variant_stats)
STUB_ZERO(mtl_view_stats)
STUB_ZERO(mtl_wait)
STUB_ZERO(mtl_wait_stats)
STUB_ZERO(mtl_warm_wait)
STUB_ZERO(mtl_wb_fence_done)
STUB_ZERO(mtl_wb_storage_reused)
STUB_ZERO(mtl_write_texels)
STUB_ZERO(mtl_xv_window_tex)
STUB_ZERO(nvn_dirty_add_range)
STUB_ZERO(nvn_dirty_mp_stats)
STUB_ZERO(nvn_dirty_read_wait_stats)
STUB_ZERO(nvn_dirty_remove_range)
STUB_ZERO(nvn_dirty_stats)
STUB_ZERO(nvn_fmt_bpb)
STUB_ZERO(nvn_tex_layout)
STUB_ZERO(nvn_tex_level_offset)
STUB_ZERO(runtime_core_away)
STUB_ZERO(runtime_core_back)
STUB_ZERO(runtime_describe_address)
STUB_ZERO(runtime_frame_controller_return_pc)
STUB_ZERO(runtime_frame_step_update)
STUB_ZERO(runtime_frametrace_event)
STUB_ZERO(runtime_hle_wrap_named)
STUB_ZERO(runtime_module_offset)
STUB_ZERO(runtime_survey_pending)
STUB_ZERO(runtime_survey_sync)
STUB_ZERO(runtime_survey_sync_address)
STUB_ZERO(runtime_survey_tick)
STUB_ZERO(runtime_watch_set)
STUB_ZERO(runtime_watch_tick)
STUB_ZERO(totk_life_cb_mark)
STUB_ZERO(totk_life_cb_take)
STUB_ZERO(totk_life_handle_add)
STUB_ZERO(totk_life_handle_has)
STUB_ZERO(totk_life_log)
STUB_ZERO(totk_life_match)
STUB_ZERO(totk_life_on)
STUB_ZERO(totk_life_reg)
STUB_ZERO(totk_life_reg_serial)
STUB_ZERO(totk_prompt_remove_pool)
STUB_ZERO(totk_rt_submit_stats)
STUB_ZERO(totk_sr_frame)
STUB_ZERO(totk_texture_lifetime)
STUB_ZERO(totk_tl)
STUB_ZERO(totk_tl_frame)
'''


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def build_probe(extra_cflags, work):
    nvn = TOTK_GFX / 'nvn'
    base_flags = ['-std=gnu11', '-w', *extra_cflags, *BW2_DEFINES, f'-I{nvn}', f'-I{nvn / "include"}']

    probe_o = work / 'probe.o'
    r = run(['xcrun', 'clang', *base_flags, f'-DNVN_HLE_SOURCE="{nvn / "hle_nvn.c"}"',
             '-c', str(PROBE), '-o', str(probe_o)])
    if r.returncode:
        raise AssertionError('probe compile failed:\n' + r.stderr[-4000:])

    ext_o = work / 'totk_nvn_ext.o'
    r = run(['xcrun', 'clang', *base_flags, '-c', str(nvn / 'totk_nvn_ext.c'), '-o', str(ext_o)])
    if r.returncode:
        raise AssertionError('totk_nvn_ext compile failed:\n' + r.stderr[-4000:])

    vpool_o = work / 'totk_vpool.o'
    r = run(['xcrun', 'clang', *base_flags, '-DTOTK_VPOOL_POINT_AT_HOOK=probe_vpool_point_at_hook',
             '-c', str(nvn / 'totk_vpool.c'), '-o', str(vpool_o)])
    if r.returncode:
        raise AssertionError('totk_vpool compile failed:\n' + r.stderr[-4000:])

    stubs_c = work / 'stubs.c'
    stubs_c.write_text(TYPED_STUBS_C)
    stubs_o = work / 'stubs.o'
    link_flags = [f for f in extra_cflags if f.startswith('-fsanitize=')]
    r = run(['xcrun', 'clang', '-std=gnu11', '-w', *link_flags, '-c', str(stubs_c), '-o', str(stubs_o)])
    if r.returncode:
        raise AssertionError('stubs compile failed:\n' + r.stderr[-4000:])

    objs = [str(probe_o), str(ext_o), str(vpool_o), str(stubs_o)]
    for asm in ('nvn_thunks.S', 'nvn_entry.S'):
        if (nvn / asm).exists():
            o = work / (asm + '.o')
            objs.append(str(o))
            r = run(['xcrun', 'clang', '-c', str(nvn / asm), '-o', str(o)])
            if r.returncode:
                raise AssertionError(f'{asm} failed:\n' + r.stderr[-4000:])

    exe = work / 'probe'
    frameworks = ['-framework', 'Foundation', '-framework', 'Metal', '-framework', 'QuartzCore',
                  '-framework', 'CoreGraphics', '-framework', 'IOKit', '-framework', 'CoreFoundation']
    r = run(['xcrun', 'clang', *link_flags, *objs, *frameworks, '-o', str(exe)])
    if r.returncode:
        raise AssertionError('link failed (unexpected missing symbol?):\n' + r.stderr[-4000:])
    return exe


class NvnRecordingRace(unittest.TestCase):
    def _verify_mode(self, label, extra_cflags, extra_env=None):
        with tempfile.TemporaryDirectory() as d:
            exe = build_probe(extra_cflags, Path(d))
            env = os.environ.copy()
            if extra_env:
                env.update(extra_env)
            for mode in ('sync', 'notoken', 'qo', 'qo_async', 'qo_async_imm'):
                with self.subTest(build=label, mode=mode):
                    r = run([str(exe), mode], timeout=60, env=env)
                    if r.returncode != 0:
                        self.fail(f'[{label}/{mode}] probe failed (rc={r.returncode}):\nSTDOUT:\n{r.stdout[-3000:]}\nSTDERR:\n{r.stderr[-3000:]}')
                    lines = r.stdout.splitlines()
                    self.assertTrue(lines and lines[-1] == 'done 0',
                                    f'[{label}/{mode}] unexpected output:\n{r.stdout[-3000:]}\nSTDERR:\n{r.stderr[-3000:]}')
                    failed = [ln for ln in lines if ln.startswith('FAIL ')]
                    self.assertEqual(failed, [], f'[{label}/{mode}] failed checks: {failed}')

    def test_release_o2(self):
        self._verify_mode('O2', ['-O2'])

    def test_asan_ubsan(self):
        # -mllvm -asan-globals=0: NVN() packs 16-byte nvn_impl structs into custom Mach-O section __DATA,swnvn;
        # disabling global redzones avoids false positives when nvn_init_slots iterates that section while keeping
        # full heap-use-after-free, stack-buffer-overflow, double-free, and UBSan instrumentation active.
        # allow_user_segv_handler=1:handle_segv=0 lets the cross-page PROT_NONE fault-guard test exercise SIGSEGV.
        self._verify_mode('ASan+UBSan',
                          ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                           '-mllvm', '-asan-globals=0', '-fno-omit-frame-pointer'],
                          extra_env={'ASAN_OPTIONS': 'allow_user_segv_handler=1:handle_segv=0'})

    def test_tsan(self):
        self._verify_mode('TSan', ['-O1', '-g', '-fsanitize=thread', '-fno-omit-frame-pointer'])


if __name__ == '__main__':
    unittest.main()
