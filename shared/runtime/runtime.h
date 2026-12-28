#pragma once
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC)
#include "keyboard_map.h"   /* struct KeyMap: the settings panel and runtime_input_* APIs */
#endif
#endif
#endif
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
typedef struct { uint64_t where; unsigned kind, symbol; int64_t addend; } Reloc;
typedef struct { const char *name; uint64_t value, size; unsigned defined, binding, type; } Symbol;
typedef struct { uint64_t ret, original; unsigned timer, arg; } Gate;
typedef struct {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
#elif defined(GAME_ORI)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, pre, init, ctor_flag, init_array, init_size;
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, key_off, init, ctor_flag, init_array, init_size, image_off, patch_size;
 int64_t patch_off;
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
#else
#if defined(GAME_BY3) || defined(GAME_EOW) || defined(GAME_XCX)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
#elif defined(GAME_ALC)
 const char *name, *digest, *patch_digest; size_t file_size, size, patch_size;
 /* patch_off is signed: images whose span exceeds a B's reach keep their patch area below the base
    (third_party/d2r/patch_nso.py); patch_off < 0 means base+patch_off is the arena's first byte. */
 uint64_t text_end, ro_off, data_off, key_off, init, ctor_flag, init_array, init_size;
 int64_t patch_off;
#elif defined(GAME_DREAD)
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, key_off, init, ctor_flag, init_array, init_size;
 /* patch_off < 0 when the patch area lies patch_lead bytes before the module (a 1.8 GiB .bss puts an after-image
    patch area out of branch reach); then the file starts at -patch_lead and .bss and the key page past it are zero. */
 int64_t patch_off; uint64_t patch_lead, patch_size, image_size;
#else
 const char *name, *digest; size_t file_size, size;
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
 uint64_t text_end, ro_off, data_off, key_off, init, ctor_flag, init_array, init_size;
 /* patch_off < 0 when the patch area lies patch_lead bytes before the module (games/dread's layout: a 1.2 GiB .bss puts
    an after-image patch area out of branch reach); then the file starts at -patch_lead and .bss and the key page past it
    are zero. */
 int64_t patch_off; uint64_t patch_lead, patch_size, image_size;
#else
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
#endif
#endif
#endif
#endif
#endif
 const Symbol *symbols; unsigned nsym; const Reloc *relocs; unsigned nreloc;
 const Gate *gates; unsigned ngate; unsigned *hash, hash_mask;
 uint8_t *base; unsigned relative, symbolic, cross, weak;
 unsigned interposed; const char *first_interposed;   /* references bound to an earlier module's definition (symbol_bind.h) */
} Module;
extern pthread_key_t runtime_keys[8];
_Noreturn void runtime_fail(const char *message);
void *runtime_symbol(const char *name);
void *runtime_override(const char *name);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_EOW)
void *runtime_module_override(const char *module, const char *name);   /* runtime/stdio_host.c */
#endif
#endif
#endif
void runtime_hle_stack_init(uint64_t tsd_offset);
void runtime_gpu_path_probe(const char *which);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
int mtl_pipeline_archive_tool(int argc, char **argv);   // Mac only (nvn_mtl.m): the device's pipeline archive for packaging
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_KIRBY)
int mtl_pipeline_archive_tool(int argc, char **argv);   // Mac only (nvn_mtl.m): the app's pipeline archive for packaging
#else
int mtl_pipeline_archive_tool(int argc, char **argv);   // Mac only (nvn_mtl.m): the device's pipeline archive for packaging
#endif
#endif
#endif
#endif
void runtime_audio_probe(void);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
#endif
#endif
void *runtime_hle_wrap(void *fn);
void runtime_hle_stack_set(uintptr_t top);
void *runtime_font_override(const char *name);
void *runtime_codec_override(const char *name);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#elif defined(GAME_UNICORN)
void *runtime_multistream_override(const char *name);
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#else
#if defined(GAME_P5R) || defined(GAME_W3)
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder (CRI Mana's VP9 movies) on the host */
#else
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
#endif
#endif
#endif
#endif
#endif
void *runtime_time_override(const char *name);
void *runtime_applet_override(const char *name);
#if defined(GAME_MVDK)
void *runtime_offline_override(const char *name);   /* runtime/offline_host.c: nifm and the console identity of an offline host */
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
#elif defined(GAME_WONDER)
void *runtime_offline_override(const char *name);   /* runtime/offline_host.c: nifm and the console identity of an offline host */
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with keyboard or controller */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
#elif defined(GAME_XC3)
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with keyboard or controller */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
#else
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with keyboard or controller */
#endif
#endif
#endif
#endif
void runtime_swkbd_probe(void);
void runtime_swkbd_selftest(void);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
void runtime_dump_threads(void);   /* threads.c: every guest thread's wait state and guest return chain (TOTK_INPUT_FILE "threads") */   /* diagnostic "kbtest": show the text entry bar from a thread of its own */
#else
#if defined(GAME_PSV)
void runtime_dump_threads(void);   /* threads.c: every guest thread's wait state and guest return chain (PSV_INPUT_FILE "threads") */   /* diagnostic "kbtest": show the text entry bar from a thread of its own */
#else
void runtime_dump_threads(void);   /* threads.c: every guest thread's wait state and guest return chain (TOTK_INPUT_FILE "threads") */   /* diagnostic "kbtest": show the text entry bar from a thread of its own */
#endif
#endif
void runtime_frame_step_pin(double ms);                  /* game_patches.c: pin the real-time frame step (diagnostics), 0 = real time */
void runtime_frame_step_update(uint64_t now_ns);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
int runtime_frame_step_active(void);
void runtime_frame_step_toggle(void);   /* key 5: experimental 60 fps track on/off */                     /* game_patches.c: 1 once the game's main loop reads the host frame step (the 60 fps track may present every tick) */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* Optional 60 FPS (3.0.1, 3.0.3) and 120 FPS (3.0.3): original 30 by default; choice is saved for the next launch. */
int runtime_frame_rate_active(void);
int runtime_frame_rate_available(void);
int runtime_display_max_hz(void);         /* frontend.m: the fastest refresh rate among the connected screens; 0 = unknown */
int runtime_frame_rate_offers(int fps);   /* 30 always; 60 / 120 when this build and app carry that rate's data */
int runtime_frame_rate_choice(void);
int runtime_frame_rate_locked(void);
int runtime_frame_rate_choose(int value);
void runtime_frame_rate_install(Module *module);
#endif
#endif
#endif
#endif
void runtime_thread_note_hle(unsigned index);            /* threads.c: the calling guest thread's last host call (hletrace) */
uint32_t runtime_thread_current_handle(void);            /* threads.c: handle of the calling guest thread, 0 on a host thread */
void *runtime_hle_wrap_named(void *fn, const char *name);/* hle_stack.c: runtime_hle_wrap with a name for diagnostics */
void runtime_hle_trace_set(int mode);                    /* hle_stack.c: 1 count host calls, 2 also log the first call of each, 0 stop and print */
void runtime_hle_describe(unsigned index, char *out, size_t cap);   /* hle_stack.c: readable name of a host-call wrapper */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN)
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; } RuntimeTextRequest;
#elif defined(GAME_TOMODACHI)
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; void (*changed)(const char *,void *); void *context; int (*cancelled)(void *); } RuntimeTextRequest;
#elif defined(GAME_WONDER)
/* Text entry in the game window (runtime/frontend.m, Mac): controller keyboard and Mac typing, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; } RuntimeTextRequest;
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
#elif defined(GAME_XC3)
/* Text entry in the game window (runtime/frontend.m, Mac): controller keyboard and Mac typing, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
#else
/* Text entry in the game window (runtime/frontend.m, Mac): controller keyboard and Mac typing, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
#endif
#endif
#endif
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; } RuntimeTextRequest;
#endif
int runtime_front_text_input(const RuntimeTextRequest *req, char *out, size_t out_size);
#if defined(GAME_TOMODACHI)
void runtime_front_text_cancel(void *context); /* cancel only the bar owned by this request */
#endif
void runtime_front_text_test(const char *op, const char *text);   /* diagnostics: "type" text, "enter", "esc" into the open bar */
int runtime_core_away(void);          /* runtime/threads.c: a guest thread gives its virtual core up around a long host wait */
void runtime_core_back(int *away);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
void runtime_spin_wait(unsigned module, uint64_t head);   // threads.c: a pass of a gated spin wait (loader.c runtime_dispatch)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
void runtime_spin_wait(unsigned module, uint64_t head);   // threads.c: a pass of a gated spin wait (loader.c runtime_dispatch)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
void runtime_spin_wait(unsigned module, uint64_t head);   // threads.c: a pass of a gated spin wait (loader.c runtime_dispatch)
#endif
#endif
#endif
#endif
void runtime_save_probe(void);
int runtime_fs_save_busy(void);   /* runtime/fs_host.c: the game is writing save data (window close waits) */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
extern char **runtime_main_argv;                 /* relaunch.c: main's arguments, for starting the game again */
_Noreturn void runtime_relaunch(const char *why);  /* relaunch.c: the game asked to launch itself (Q74) */
#endif
#endif
uint8_t *runtime_module_base(const char *name);   /* runtime/loader.c: "main", "subsdk0", "sdk" (probes) */
uint64_t runtime_module_permission(uint64_t address,uint64_t size,unsigned permission);
uint64_t runtime_module_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute);
int runtime_module_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute);
void runtime_oe_push_message(uint32_t message);
void hle_bind_system_event(void *event, int autoclear);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
void hle_signal_system_event(void *event);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_PSV)
void hle_signal_system_event(void *event);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
void hle_signal_system_event(void *event);   /* threads.c: signal an event bound with hle_bind_system_event (any thread) */
#else
#if defined(GAME_XCX)
void hle_signal_system_event(void *event);
#endif
#endif
#endif
uint64_t runtime_svc(unsigned num, uint64_t *regs, const char *module, uint64_t offset);
void runtime_gate(void);
void runtime_thread_init(void);
void runtime_dispatch(uint64_t ret, uint64_t *regs);

uint64_t runtime_image_bytes(void);

void runtime_fs_init(void);
void *runtime_fs_override(const char *name);
void runtime_fs_probe(void);

void *runtime_observer(const char *name);

#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
void runtime_startup_checkpoint(uintptr_t caller);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
void runtime_startup_checkpoint(uintptr_t caller);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
void runtime_startup_checkpoint(uintptr_t caller);
#else
#if defined(GAME_ACNH)
void runtime_startup_checkpoint(uintptr_t caller, const char *boundary);
#else
void runtime_startup_checkpoint(uintptr_t caller);
#endif
#endif
#endif
#endif

uint64_t runtime_now_ns(void);
uint32_t svc_thread_main_init(void);
int svc_thread(int num,uint64_t *regs);

void *runtime_gfx_override(const char *name);
void *runtime_page_override(const char *name);   /* console_pages.c: asked last */
int runtime_gfx_fault(void *addr,int is_write,void *context);
/* A thread that reads guest memory it does not own (uniform snapshot copies) sets this around the read: a SIGBUS / SIGSEGV
   on that thread then returns 1 from sigsetjmp instead of taking the process down (loader.c signal handler). */
#include <setjmp.h>
extern __thread sigjmp_buf *runtime_fault_guard;
void dm_guest_write_prepare(void *addr,size_t n);

void runtime_trace_guest(uint64_t fp,uint64_t lr);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#elif defined(GAME_UNICORN)
uint64_t runtime_desired_language(void);   /* services.c: the game language as a Switch language code (8 bytes) */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
void runtime_describe_address(uint64_t a,char *out,size_t n);
void *runtime_guest_function(uint64_t main_offset);   /* loader.c: a function inside main by guest offset */
uint64_t runtime_desired_language(void);   /* services.c: the game language as a Switch language code (8 bytes) */
#else
uint64_t runtime_desired_language(void);   /* services.c: the game language as a Switch language code (8 bytes) */
#endif
#endif

void runtime_front_run(void(*callback)(void));
void runtime_boot_progress(const char *stage,uint64_t done,uint64_t total);
void runtime_boot_status(const char *stage,const char *detail);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total);   /* a boot step counted in items (shader import) */
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#elif defined(GAME_TOMODACHI)
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* Save sync through a folder the player chooses (runtime/cloud_save.m; fs_host.c and runtime/frontend.m call it) */
#define RUNTIME_SAVE_SYNC_DEFAULTS "org.macnativegames.save-sync"
void runtime_cloud_save_start(const char *save_dir, const char *profile_dir);
void runtime_cloud_save_changed(void);
void runtime_cloud_save_quit(void);   /* the Mac window closes: uploads what is not uploaded yet */
void runtime_front_notice(const char *title, const char *detail);   /* tell the player (frontend.m / the iPhone shell) */
#endif
#endif
#endif
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total);   /* a boot step counted in items (shader import) */
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#elif defined(GAME_PSV)
/* True 2K (runtime/game_patches.c, Mac): PSV_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
#else
int runtime_output_res(unsigned *w,unsigned *h);   /* shared RomFS/service ABI; no separate Odyssey output heap */
#endif
#endif
#endif
#endif
uint64_t runtime_output_res_extra_bytes(void);
#if defined(GAME_MVDK)
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_LM3)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_TOMODACHI)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
#elif defined(GAME_WONDER)
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
/* The settings panel's resolution (key 1, frontend.m): 1080p, MetalFX scaling 1080p up to the window, or the game's own
   canvas at its native size (2K; runtime_output_native gives it), the same with MetalFX scaling it up to the window
   (user 2026-10-25: "4K" as 2K + MetalFX, a 4K swapchain's heaps being too big for one GPU buffer); also 720p, a
   1280x720 canvas whose scene follows it (user 2026-10-25, in place of the Switch's own handheld / docked sizes: the game
   reads its docked scene size only at the start, so a switch to it never took effect).
   runtime_output_modes: a bit (1 << mode) for each this game and start offer; 0 when the resolution cannot change. */
enum { OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_720P };
int runtime_output_modes(void);
int runtime_output_mode(void);
int runtime_output_mode_set(int mode);                  /* returns 0 where that mode is not offered */
int runtime_output_native(int mode, unsigned *w, unsigned *h);   /* the canvas of OUTPUT_MODE_NATIVE / _NATIVE_METALFX; 0 when not offered */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_XC3)
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
/* The settings panel's resolution (key 1, frontend.m): 1080p, MetalFX scaling 1080p up to the window, or the game's own
   canvas at its native size (2K; runtime_output_native gives it), the same with MetalFX scaling it up to the window
   (user 2026-10-25: "4K" as 2K + MetalFX, a 4K swapchain's heaps being too big for one GPU buffer); also 720p, a
   1280x720 canvas whose scene follows it (user 2026-10-25, in place of the Switch's own handheld / docked sizes: the game
   reads its docked scene size only at the start, so a switch to it never took effect).
   runtime_output_modes: a bit (1 << mode) for each this game and start offer; 0 when the resolution cannot change. */
enum { OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_720P };
int runtime_output_modes(void);
int runtime_output_mode(void);
int runtime_output_mode_set(int mode);                  /* returns 0 where that mode is not offered */
int runtime_output_native(int mode, unsigned *w, unsigned *h);   /* the canvas of OUTPUT_MODE_NATIVE / _NATIVE_METALFX; 0 when not offered */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_PSV)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m, settings_panel.h) */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_render_pool_extra(void);               /* bytes the bigger render target pool adds to the application pool */
const char *runtime_picture_name(void);
const char *runtime_interp_name(void);                   /* key 2's current state for the shortcut box, NULL = the shared wording */                  /* key 3's current state for the shortcut box, NULL = the 2K canvas wording */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_EOW)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
#else
#if defined(GAME_ACNH)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
int runtime_acnh_resolution(void);
int runtime_display_max_px(unsigned *w, unsigned *h);   /* frontend.m (Mac): the largest screen's pixels; 0 without one */
int runtime_acnh_canvas_reset(void);   /* game_patches.c: the canvas back to the Resolution row's size (at most the framebuffers') */
int runtime_acnh_canvas_max(unsigned *w, unsigned *h);   /* game_patches.c: the framebuffers' size (the start's); 0 where the canvas cannot change */
int runtime_acnh_canvas_set(unsigned w, unsigned h, int message);   /* the canvas while running, at most that size; 0 where it cannot */   /* game_patches.c: the resolution table entry in force (3 = the game's 1920x1080) */
uintptr_t runtime_guest_heap(void);   /* services.c: the guest heap's start (its size: runtime_guest_committed) */
void runtime_guest_committed(uint64_t *heap_bytes, uint64_t *alias_mapped);   /* services.c: the heap and alias bytes committed now */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#elif defined(GAME_KIRBY)
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
#else
uint64_t runtime_render_pool_extra(void);   /* extra bytes for the verified maximum render canvas */
const char *runtime_picture_name(void);     /* legacy diagnostic name */
int runtime_output_mode_cycle(void);        /* legacy diagnostic scene cap cycle */
int runtime_scene_resolution(unsigned *w, unsigned *h);   /* selected scene cap; the canvas remains fixed */
int runtime_scene_resolution_max(unsigned *w, unsigned *h);
int runtime_scene_resolution_set(unsigned w, unsigned h);
#endif
#endif
#endif
#endif
void runtime_warm_progress(uint64_t done,uint64_t total,uint64_t shaders,uint64_t shader_total,uint64_t pipelines,uint64_t pipeline_total);
void runtime_warm_done(void);
void runtime_game_slot_acquire(const char *mode);   /* runtime/game_slot.c: one game at a time */
void *runtime_front_override(const char *name);
int runtime_front_focus(void);
#if defined(GAME_MVDK)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* key 1: all -> minimal (FPS only) -> off; returns the new mode, 0 = off */
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 -> fit to the window / display -> 21:9 (or TOTK_ASPECT) (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
int runtime_aspect_step(void);     /* key 4's step: 0 16:9, 1 fit to the window, 2 21:9 / TOTK_ASPECT; -1 where unavailable */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..3: FPS, shaders, render pipelines, load; 0 = not published */
#elif defined(GAME_LM3)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
int runtime_aspect_set_ratio(float r);   /* runtime/aspect_patch.h: the settings panel, 0 = 16:9; 0 where unavailable */
int runtime_frame_target_set(float ms);   /* runtime/game_patches.c: the game's target frame time (1.4.0), 0 = no sleep; 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
int fps_overlay_hud_mode(void);     /* gfx/nvn/fps_overlay.c (shared): the settings panel's overlay mode, HUD_MODE_* */
int fps_overlay_full_hud(void);
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* a HUD_* line (fps_overlay.h); 0 = not published */
#elif defined(GAME_ORI) || defined(GAME_UNICORN)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */
#elif defined(GAME_TOMODACHI)
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
#elif defined(GAME_WONDER)
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m; nothing on the phone) */
void fps_overlay_set_hud_mode(int mode);   /* gfx/nvn/fps_overlay.h HUD_MODE_*: the panel's overlay choice */
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_set_ratio(float r);   /* the settings panel (aspect_patch.h; game_patches_botw.c): 16:9, 16:10, 21:9, 32:9 ...; 0 where unavailable */
float runtime_aspect_ratio(void);        /* the ratio picked (16:9 = the game's own); 0 where the shape cannot be changed */
float runtime_aspect_start(void);        /* TOTK_ASPECT's ratio, 0 without it (the panel offers it too) */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..3: FPS, shaders, render pipelines, load; 0 = not published */
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */
#elif defined(GAME_XC3)
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m; nothing on the phone) */
void fps_overlay_set_hud_mode(int mode);   /* gfx/nvn/fps_overlay.h HUD_MODE_*: the panel's overlay choice */
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_set_ratio(float r);   /* the settings panel (aspect_patch.h; game_patches_botw.c): 16:9, 16:10, 21:9, 32:9 ...; 0 where unavailable */
float runtime_aspect_ratio(void);        /* the ratio picked (16:9 = the game's own); 0 where the shape cannot be changed */
float runtime_aspect_start(void);        /* TOTK_ASPECT's ratio, 0 without it (the panel offers it too) */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..3: FPS, shaders, render pipelines, load; 0 = not published */
#elif defined(GAME_PSV)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (PSV_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* key 1: all -> minimal (FPS only) -> off; returns the new mode, 0 = off */
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 -> fit to the window / display -> 21:9 (or TOTK_ASPECT) (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
int runtime_aspect_step(void);     /* key 4's step: 0 16:9, 1 fit to the window, 2 21:9 / TOTK_ASPECT; -1 where unavailable */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..3: FPS, shaders, render pipelines, load; 0 = not published */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
#elif defined(GAME_EOW)
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 (always here: game_patches.c) */
int fps_overlay_hud_mode(void);     /* gfx/nvn/fps_overlay.c (shared): the settings panel's overlay mode, HUD_MODE_* */
int fps_overlay_full_hud(void);
#else
#if defined(GAME_ACNH)
#elif defined(GAME_KIRBY)
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* key 1: all overlays -> FPS only -> off; returns the new mode (0 off, 1 all, 2 FPS only) */
#else
int runtime_aspect_toggle(void);   /* runtime/odyssey_aspect.c: key 4, 16:9 -> fit to the window / display -> 21:9 (or TOTK_ASPECT); 0 where unavailable */
int runtime_aspect_step(void);     /* key 4's step: 0 16:9, 1 fit to the window, 2 21:9 / TOTK_ASPECT; -1 where unavailable */
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m; nothing on the phone) */
void fps_overlay_set_hud_mode(int mode);   /* gfx/nvn/fps_overlay.h HUD_MODE_*: the panel's overlay choice */
#endif
int fps_overlay_hud_mode(void);
#if defined(GAME_ACNH)
int fps_overlay_full_hud(void);
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
#elif defined(GAME_KIRBY)
void fps_overlay_set_hud_mode(int mode);
int fps_overlay_value(void);          /* new pictures per second, -1 before the first measurement */
/* runtime/game_patches.c: Kirby's frame rate (60 / 30) and resolution (dynamic / fixed 1920x1080), switchable while the
   game runs and kept in the app's preferences; unavailable (0) with KIRBY_FPS60=0. */
int runtime_kirby_settings_available(void);
int runtime_kirby_fps(void);
void runtime_kirby_set_fps(int fps);
int runtime_kirby_fixed_res(void);
void runtime_kirby_set_fixed_res(int on);
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
#else
int fps_overlay_full_hud(void);
int runtime_aspect_set_ratio(float r);   /* the settings panel (aspect_patch.h; game_patches_botw.c): 16:9, 16:10, 21:9, 32:9 ...; 0 where unavailable */
float runtime_aspect_ratio(void);        /* the ratio picked (16:9 = the game's own); 0 where the shape cannot be changed */
float runtime_aspect_start(void);        /* TOTK_ASPECT's ratio, 0 without it (the panel offers it too) */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
#endif
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
#if defined(GAME_ACNH)
void runtime_aspect_view(double w, double h);   /* the drawable's size (frontend.m / frontend_ios.m): the phone's screen shape */
int runtime_aspect_fit(int on);
void runtime_aspect_changed(float a);   /* game_patches.c: the ratio to the cameras already made (0 = the game's own) */
float runtime_aspect_ratio(void);        /* aspect_patch.h: the ratio the panel shows (16:9 for the game's own); 0 = the shape cannot change */
int runtime_aspect_set_ratio(float r);   /* aspect_patch.h: the panel's 画面比例; 0 where not available */
void runtime_front_resize_px(unsigned w, unsigned h);   /* frontend.m: test command "window <w> <h>", the window's content in pixels */
void runtime_front_resize_aspect(double ratio);   /* frontend.m: the window takes that shape (not in full screen) */   /* runtime/aspect_patch.h, Mac: 自适应窗口分辨率, the camera takes the window's shape (1) or not (0) */
#elif defined(GAME_KIRBY)
#else
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
#endif
#endif
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */
#elif defined(GAME_EOW)
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* a HUD_* line (fps_overlay.h); 0 = not published */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */
#else
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* FPS, shaders, pipelines and load; 0 = not published */
#endif
#endif
#endif
#endif

void *runtime_account_override(const char *name);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_XC3)
#elif defined(GAME_PLA)
void *runtime_friends_override(const char *name);
unsigned runtime_fs_read_count(void);   /* fs_host.c: open-for-read counter (PLA load staging) */   /* friends.c: offline friend list */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
void *runtime_audio_out_override(const char *name);   /* runtime/audio_out.c: nn::audio::AudioOut (Super Smash Bros. Ultimate) */
void *runtime_ro_override(const char *name);       /* runtime/ro_host.c: nn::ro, the NRO modules Super Smash Bros. Ultimate loads */
int runtime_ro_query(uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm);   /* ro_host.c: QueryMemory of an NRO */
void *runtime_system_override(const char *name);   /* runtime/system_services.c: offline network and system functions */
void *runtime_font_observer(const char *name);     /* runtime/system_services.c: SMO_TRACE_FONT=1 font engine trace */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
void runtime_account_uid(uint64_t out[2]);
#endif
#endif
#endif
#endif

void runtime_gfx_probe(int negative);
#if defined(GAME_UNICORN)
void runtime_gpu_address_probe(void);
#endif
void runtime_vpool_probe(void);

void runtime_memory_probe(void);

#if defined(GAME_MVDK) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
void runtime_input_key(unsigned code,int down);
void runtime_input_clear(void);
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#elif defined(GAME_LM3)
void runtime_input_key(unsigned code,int down);
void runtime_input_key_modifiers(unsigned code,int down,unsigned modifiers);
void runtime_input_clear(void);
uint64_t runtime_input_buttons(void);   /* runtime/input.c: held buttons (keyboard and controller), npad bit order */
void runtime_guest_regions(uint64_t base[3],uint64_t size[3]);   /* runtime/services.c: heap, alias and ASLR regions */
void runtime_cheats_launch(Module *main_module);   /* runtime/cheats.c: before the modules are sealed */
int runtime_cheats_count(void);
const char *runtime_cheats_name(int i);
int runtime_cheats_state(int i);   /* CHEAT_ON | CHEAT_AT_LAUNCH | CHEAT_APPLIED | CHEAT_REFUSED */
const char *runtime_cheats_problem(int i);
int runtime_cheats_set(int i,int on);   /* returns the new state; saved, and the profile backed up before the first cheat */
enum { CHEAT_ON = 1, CHEAT_AT_LAUNCH = 2, CHEAT_APPLIED = 4, CHEAT_REFUSED = 8 };
void runtime_input_key_synthetic(unsigned code,int down);   /* scripted input: the fixed test layout (runtime/input.c) */
void runtime_input_mouse(int button,int down);   /* a mouse button over the game window: 0 left, 1 right, 2 middle, 3-4 side */
struct KeyMap;
void runtime_keymap_get(struct KeyMap *out);   /* the keyboard and mouse layout in force (keyboard_map.h) */
void runtime_keymap_set(const struct KeyMap *map);   /* in force at once, saved in keyboard.txt */
void runtime_keymap_reset(void);   /* the default, keyboard.txt removed */
void runtime_settings_toggle(void);   /* key 1 / the controller shortcut: open or close the settings panel (frontend.m) */
/* The settings panel's files, one word each next to controls.txt (TOTK_CONTROLS): runtime/gamepad.m. A run without
   TOTK_CONTROLS (a test) neither reads nor writes them. */
int runtime_setting_word(const char *name, char *word, size_t size);
void runtime_setting_save(const char *name, const char *word, const char *what);
void runtime_setting_remove(const char *name);
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#elif defined(GAME_ORI)
void runtime_input_key(unsigned code,int down);
void runtime_input_key_modifiers(unsigned code,int down,unsigned modifiers);
void runtime_input_clear(void);
uint64_t runtime_input_buttons(void);   /* runtime/input.c: held buttons (keyboard and controller), npad bit order */
void runtime_guest_regions(uint64_t base[3],uint64_t size[3]);   /* runtime/services.c: heap, alias and ASLR regions */
void runtime_cheats_launch(Module *main_module);   /* runtime/cheats.c: before the modules are sealed */
int runtime_cheats_count(void);
const char *runtime_cheats_name(int i);
int runtime_cheats_state(int i);   /* CHEAT_ON | CHEAT_AT_LAUNCH | CHEAT_APPLIED | CHEAT_REFUSED */
const char *runtime_cheats_problem(int i);
int runtime_cheats_set(int i,int on);   /* returns the new state; saved, and the profile backed up before the first cheat */
enum { CHEAT_ON = 1, CHEAT_AT_LAUNCH = 2, CHEAT_APPLIED = 4, CHEAT_REFUSED = 8 };
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
void runtime_input_key(unsigned code,int down);
#elif defined(GAME_XC3)
void runtime_input_key(unsigned code,int down);   /* a window key: the player's layout (runtime/keyboard_map.h) */
void runtime_input_mouse(int button,int down);    /* runtime/gamepad.m, mouse mode: a mouse button through the same layout */
void runtime_keyboard_capture(int on);   /* iOS only (runtime/gamepad.m, TARGET_OS_IPHONE): a UIKit text field takes the hardware keyboard; it must not also drive the game */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
void runtime_input_key(unsigned code,int down);
#elif defined(GAME_EOW)
void runtime_input_key(unsigned code,int down);
void runtime_input_key_synthetic(unsigned code,int down);   /* scripted input: the fixed test layout (runtime/input.c) */
void runtime_input_mouse(int button,int down);   /* a mouse button over the game window: 0 left, 1 right, 2 middle, 3-4 side */
#else
#if defined(GAME_ACNH)
void runtime_input_key(unsigned code,int down);
void runtime_input_key_synthetic(unsigned code,int down);   /* scripted input: the fixed test layout (runtime/input.c) */
void runtime_input_mouse(int button,int down);   /* a mouse button over the game window: 0 left, 1 right, 2 middle, 3-4 side */
#elif defined(GAME_KIRBY)
void runtime_input_key(unsigned code,int down);
#else
void runtime_input_key(unsigned code,int down);   /* a window key: the player's layout (runtime/keyboard_map.h) */
void runtime_input_mouse(int button,int down);    /* runtime/gamepad.m, mouse mode: a mouse button through the same layout */
void runtime_keyboard_capture(int on);   /* iOS only (runtime/gamepad.m, TARGET_OS_IPHONE): a UIKit text field takes the hardware keyboard; it must not also drive the game */
#endif
#endif
#endif
void runtime_input_clear(void);
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#elif defined(GAME_XC3)
uint64_t runtime_keyboard_buttons(void);   /* runtime/input.c: the Switch buttons the held keys drive now (no lock) */
struct KeyMap;   /* runtime/keyboard_map.h */
void runtime_keymap_get(struct KeyMap *out);       /* runtime/input.c: the keyboard and mouse layout in force */
void runtime_keymap_set(const struct KeyMap *map); /* in force at once, saved in keyboard.txt (the settings panel) */
void runtime_keymap_reset(void);                   /* the default layout, keyboard.txt removed */
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#elif defined(GAME_PSV)
int runtime_handheld_mode(void);   /* PSV_OPERATION_MODE=handheld (runtime/services.c) */
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
#elif defined(GAME_EOW)
struct KeyMap;
void runtime_keymap_get(struct KeyMap *out);   /* the keyboard and mouse layout in force (keyboard_map.h) */
void runtime_keymap_set(const struct KeyMap *map);   /* in force at once, saved in keyboard.txt */
void runtime_keymap_reset(void);   /* the default, keyboard.txt removed */
void runtime_settings_toggle(void);   /* key 1 / the controller shortcut: open or close the settings panel (frontend.m) */
/* The settings panel's files, one word each next to controls.txt (TOTK_CONTROLS): runtime/gamepad.m. A run without
   TOTK_CONTROLS (a test) neither reads nor writes them. */
int runtime_setting_word(const char *name, char *word, size_t size);
void runtime_setting_save(const char *name, const char *word, const char *what);
void runtime_setting_remove(const char *name);
#else
#if defined(GAME_ACNH)
struct KeyMap;
void runtime_keymap_get(struct KeyMap *out);   /* the keyboard and mouse layout in force (keyboard_map.h) */
void runtime_keymap_set(const struct KeyMap *map);   /* in force at once, saved in keyboard.txt */
void runtime_keymap_reset(void);   /* the default, keyboard.txt removed */
void runtime_settings_toggle(void);   /* key 1 / the controller shortcut: open or close the settings panel (frontend.m) */
/* The settings panel's files, one word each next to controls.txt (TOTK_CONTROLS): runtime/gamepad.m. A run without
   TOTK_CONTROLS (a test) neither reads nor writes them. */
int runtime_setting_word(const char *name, char *word, size_t size);
void runtime_setting_save(const char *name, const char *word, const char *what);
void runtime_setting_remove(const char *name);
#elif defined(GAME_KIRBY)
#else
uint64_t runtime_keyboard_buttons(void);   /* runtime/input.c: the Switch buttons the held keys drive now (no lock) */
struct KeyMap;   /* runtime/keyboard_map.h */
void runtime_keymap_get(struct KeyMap *out);       /* runtime/input.c: the keyboard and mouse layout in force */
void runtime_keymap_set(const struct KeyMap *map); /* in force at once, saved in keyboard.txt (the settings panel) */
void runtime_keymap_reset(void);                   /* the default layout, keyboard.txt removed */
#endif
#endif
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
#endif
#endif
void *runtime_input_override(const char *name);
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#elif defined(GAME_UNICORN)
void *runtime_by3_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#else
#if defined(GAME_OT0) || defined(GAME_PSV)
void *runtime_game_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#elif defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#elif defined(GAME_PLA)
void *runtime_pla_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#else
#if defined(GAME_BY3) || defined(GAME_XCX)
void *runtime_by3_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#elif defined(GAME_ALC)
void *runtime_alc_override(const char *name);   /* runtime/system_services.c: Astral Chain network and system functions */
#elif defined(GAME_DREAD)
int runtime_npdm_main_priority(void);   /* runtime/loader.c, from the verified main.npdm */
int runtime_npdm_default_core(void);
void *runtime_game_override(const char *name);
void *runtime_os_trace_override(const char *name);   /* runtime/os_trace.c: DREAD_OS_TRACE diagnostic */   /* runtime/system_services.c: network and system functions answered by name */
#elif defined(GAME_EOW)
void *runtime_game_override(const char *name);   /* runtime/system_services.c: network and system functions answered by name (from games/by3) */
#else
#if defined(GAME_ACNH)
void *runtime_by3_override(const char *name);
void *runtime_applets_override(const char *name);   /* runtime/system_applets.c: parental controls, error applet, eShop, album */   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#else
void *runtime_by3_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
#endif
#endif
#endif
#endif
typedef struct { uint64_t buttons; int32_t lx,ly,rx,ry; int connected; } RuntimeGamepadState;
void runtime_gamepad_start(void);
#if defined(GAME_MVDK)
void runtime_gamepad_switch_left(void *controller, int x, int y);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_WONDER)
void runtime_gamepad_switch_left(void *controller, int x, int y);
void runtime_gamepad_switch_right(void *controller, int x, int y);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
void runtime_gamepad_switch_left(void *controller, int x, int y);
void runtime_gamepad_switch_right(void *controller, int x, int y);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
void runtime_gamepad_switch_left(void *controller, int x, int y);
void runtime_gamepad_switch_right(void *controller, int x, int y);
#endif
#endif
#endif
#endif
void runtime_gamepad_read(RuntimeGamepadState *out);
#if defined(GAME_MVDK)
void runtime_gamepad_read_player2(RuntimeGamepadState *out);   /* gamepad.m: the second controller (controller No. 2) */
int runtime_gamepad_player2_connected(void);
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_cycle(void);       /* runtime/gamepad.m: key 6, the controller type auto -> Xbox -> PlayStation -> Switch (gamepad_layout.h GAMEPAD_TYPE_*) */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_mouse_toggle(void);             /* runtime/gamepad.m: key 7, mouse mode on (1) / off (0) */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_LM3)
void runtime_gamepad_set_overlay(int (*hook)(uint64_t held, uint64_t pressed));   /* main queue; 1: keep the controllers from the game */
uint64_t runtime_gamepad_held(void);   /* held buttons, leaving the press edges for runtime_gamepad_read */
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* The settings panel (runtime/settings_panel.h) and runtime/gamepad.m (from games/acnh): the controller layout
   (controller_map.h), the controller type (gamepad_layout.h GAMEPAD_TYPE_*), the controller's way to the panel (L3 + R3,
   or one button), and the controller read by the panel while it owns the input. */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_gamepad_type(int *detected);
int runtime_gamepad_type_set(int type);
int runtime_gamepad_battery_percent(void);
int runtime_gamepad_battery_left_percent(void);   /* a Joy-Con pair's left one, -1 none or unknown (the corner box) */
int runtime_gamepad_settings_button(void);
void runtime_gamepad_settings_button_set(int physical);
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_screenshot_button(void);               /* the button held 3 s for a screenshot (controller_map.h), -1 none */
void runtime_gamepad_screenshot_button_set(int physical); /* the key bindings; saved in controller-screenshot.txt (none: "none"), the touchpad the default */
/* The controller's capture button (runtime/gamepad.m): the Share button of a controller GameController reports, or bit 5
   of a Switch controller's 0x30 HID report. The hook is called once per press, on the main queue; the window (frontend.m)
   sets it to save a picture of the game's next frame (runtime/screenshot.h). */
void runtime_capture_set_hook(void (*hook)(void));
void runtime_capture_press(void) __attribute__((weak));   /* gamepad.m (weak: probes that link input.c alone): the capture button pressed once (the input file's "capture") */
void runtime_gamepad_switch_capture(void *controller, int pressed);   /* Switch 0x30 report: 1 while the button is down (any queue) */
/* DSU (cemuhook) motion and input over UDP, as games/totk (runtime/dsu_client.h, included by gamepad.m; the input page's
   DSU rows, runtime/dsu_settings_rows.h). Off by default. */
int runtime_dsu_motion_active(void);     /* fresh DSU six-axis samples currently own motion, not just an open socket */
typedef struct {
    int enabled, slot, locked;
    char endpoint[264];
} RuntimeDSUSettings;
typedef struct {
    int connected, sensor;
    double acc[3], gyro[3];   /* gyro in degrees/second for the settings display */
    uint32_t buttons;
    uint8_t axes[4];
    char error[160];
} RuntimeDSUStatus;
void runtime_dsu_settings(RuntimeDSUSettings *out);   /* main queue; environment overrides saved preferences */
void runtime_dsu_status(RuntimeDSUStatus *out);       /* main queue; passive snapshot */
int runtime_dsu_apply(const RuntimeDSUSettings *settings); /* 0 applied and saved, -1 invalid, -2 environment locked */
void runtime_feedback_motion_source_changed(void);   /* gamepad_feedback.m: switch between DSU and native motion without changing rumble */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
/* The settings panel's rumble switch: in force at once when the game has the vibration devices (it got them at start), else
   from the next launch; saved in rumble.txt. TOTK_RUMBLE or an agent's test session decide first (locked). */
int runtime_rumble_locked(void);
int runtime_rumble_choice(void);
void runtime_rumble_choose(int on);
/* The shared settings panel's rumble and gyro rows (shared/runtime/settings_panel.h settings_feedback_row): gyro 0 is the
   rumble switch above; gyro 1 is motion, which TOTK_GYRO alone decides here (locked). runtime/hid_feedback.c. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
/* Named by the shared panel's rumble strength and mouse sensitivity rows, which this game does not have (its rumble has no
   strength setting and its mouse only clicks): declared for the panel's helpers, defined nowhere, so a row that used them
   would fail to link instead of doing nothing. */
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
int runtime_mouse_sensitivity(void);
int runtime_mouse_sensitivity_locked(void);
void runtime_mouse_sensitivity_set(int value);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif

/* Unified macOS controls; preference loading precedes guest-code patching. */
void runtime_controls_prepare(void);
int runtime_controls_handle_key(unsigned code,unsigned modifiers);
void runtime_front_control_test(const char *command);
int runtime_render_configure(unsigned w,unsigned h,int quality);
uint64_t runtime_render_applied(void);
#elif defined(GAME_ORI)
void runtime_gamepad_set_overlay(int (*hook)(uint64_t held, uint64_t pressed));   /* main queue; 1: keep the controllers from the game */
uint64_t runtime_gamepad_held(void);   /* held buttons, leaving the press edges for runtime_gamepad_read */
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif

/* Unified macOS controls; preference loading precedes guest-code patching. */
void runtime_controls_prepare(void);
int runtime_controls_handle_key(unsigned code,unsigned modifiers);
void runtime_front_control_test(const char *command);
int runtime_render_configure(unsigned w,unsigned h,int quality);
uint64_t runtime_render_applied(void);
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */

/* Save sync through a folder the player chooses (runtime/cloud_save.m; fs_host.c and runtime/frontend.m call it) */
#define RUNTIME_SAVE_SYNC_DEFAULTS "org.macnativegames.save-sync"
void runtime_cloud_save_start(const char *save_dir, const char *profile_dir);
void runtime_cloud_save_changed(void);
void runtime_cloud_save_quit(void);   /* the Mac window closes: uploads what is not uploaded yet */
void runtime_front_notice(const char *title, const char *detail);   /* runtime/frontend.m: tell the player */
#endif
#elif defined(GAME_TOMODACHI)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_UNICORN)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_WONDER)
/* Mac software keyboard: exclusive controller capture; UI reads physical positions (controller_map.h),
   independent of gameplay remaps. Main-thread only. Closing waits for release before gameplay resumes. */
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
/* macOS opts in; the physical L2 + R2 + left-stick click chord, held for a second, is latched independently of guest polling. */
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_set(int type);     /* runtime/gamepad.m: the settings panel's controller type (gamepad_layout.h GAMEPAD_TYPE_*), saved; returns the type in force */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: a one-word setting file next to controls.txt; 1 read, 0 none */
void runtime_setting_save(const char *name, const char *word, const char *what);   /* runtime/gamepad.m: saves one; what names it in a failure line */
int runtime_mouse_set(int on);              /* runtime/gamepad.m: the settings panel's mouse mode, saved; returns it */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
int runtime_phone_fps(void);                /* d2r_gfx hle_nvn.c, iPhone / iPad: 30 while held at 30 (TOTK_PHONE_FPS), else 60 */
void runtime_phone_fps_set(int fps);        /* 30 holds 30, anything else up to 60: the touch controls' button, at once */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
/* The settings panel's rumble (gyro 0) and gyro aiming (gyro 1) switches (runtime/hid_feedback.c): locked when TOTK_RUMBLE /
   TOTK_GYRO or an agent's test session decides; present when the game has the device in this run; the choice in force, and
   choosing saves rumble.txt / gyro.txt and mutes or unmutes a present device at once. Its strength
   (runtime/gamepad_feedback.m): locked when TOTK_RUMBLE_GAIN is set; set saves rumble-gain.txt and applies at once. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
/* The settings panel's DualSense bow trigger switch (runtime/gamepad_feedback.m, main queue): available for Breath of the Wild
   1.9.0 and Tears of the Kingdom 1.4.3; locked when TOTK_DUALSENSE_TRIGGERS or an agent's test session decides; the choice
   in force; choosing saves dualsense-triggers.txt and turns the connected DualSense's triggers on or off at once. */
int runtime_triggers_available(void);
int runtime_triggers_locked(void);
int runtime_triggers_choice(void);
void runtime_triggers_choose(int on);
void runtime_triggers_release(void);   /* the game ends (atexit, and the window's close, whose _exit skips it): both triggers off */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_motion_phone(int on);  /* the iPhone's own sensor feeds the six-axis device (1) / stops (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_active(void);   /* the app became active: manual-activation controllers need their sensors on again */
void runtime_feedback_detach(GCController *controller);
#endif
#else
#if defined(GAME_OT0)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_XC3)
/* Mac software keyboard: exclusive controller capture; UI reads physical positions (controller_map.h),
   independent of gameplay remaps. Main-thread only. Closing waits for release before gameplay resumes. */
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
/* macOS opts in; the controller's settings button (L3 + R3 together, or the one picked in the key bindings) is latched
   independently of guest polling. */
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
int runtime_gamepad_settings_button(void);               /* -1: L3 + R3 together; else the physical button (controller_map.h) */
void runtime_gamepad_settings_button_set(int physical);   /* the key bindings; saved in controller-settings.txt, -1 the default */
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_set(int type);     /* runtime/gamepad.m: the settings panel's controller type (gamepad_layout.h GAMEPAD_TYPE_*), saved; returns the type in force */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_gamepad_battery_percent(void);  /* runtime/gamepad.m, main thread: the first controller's battery as a whole percent, -1 none or unknown */
int runtime_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: a one-word setting file next to controls.txt; 1 read, 0 none */
void runtime_setting_save(const char *name, const char *word, const char *what);   /* runtime/gamepad.m: saves one; what names it in a failure line */
int runtime_shared_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: the same, shared by both games (the folder above controls.txt's) */
void runtime_shared_setting_save(const char *name, const char *word, const char *what);
void runtime_setting_remove(const char *name);   /* runtime/gamepad.m: back to the default (a settings panel reset) */
/* runtime/gamepad.m, main thread: the controller layout (controller_map.h, CONTROLLER_BUTTONS entries each) in force;
   set puts one in force and saves it in controls.txt, reset goes back to the default and removes the file. */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_mouse_sensitivity(void);          /* runtime/gamepad.m: mouse mode's sensitivity, 1-100 (50) */
int runtime_mouse_sensitivity_locked(void);   /* TOTK_MOUSE_SENSITIVITY decides (the panel's slider greyed out) */
void runtime_mouse_sensitivity_set(int value);   /* the settings panel's slider: at once, saved in mouse-sensitivity.txt */
int runtime_mouse_set(int on);              /* runtime/gamepad.m: the settings panel's mouse mode, saved; returns it */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
int runtime_phone_fps(void);                /* d2r_gfx hle_nvn.c, iPhone / iPad: 30 while held at 30 (TOTK_PHONE_FPS), else 60 */
void runtime_phone_fps_set(int fps);        /* 30 holds 30, anything else up to 60: the touch controls' button, at once */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
/* The settings panel's rumble (gyro 0) and gyro aiming (gyro 1) switches (runtime/hid_feedback.c): locked when TOTK_RUMBLE /
   TOTK_GYRO or an agent's test session decides; present when the game has the device in this run; the choice in force, and
   choosing saves rumble.txt / gyro.txt and mutes or unmutes a present device at once. Its strength
   (runtime/gamepad_feedback.m): locked when TOTK_RUMBLE_GAIN is set; set saves rumble-gain.txt and applies at once. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
/* The settings panel's DualSense bow trigger switch (runtime/gamepad_feedback.m, main queue): available for Breath of the Wild
   1.9.0 and Tears of the Kingdom 1.4.3; locked when TOTK_DUALSENSE_TRIGGERS or an agent's test session decides; the choice
   in force; choosing saves dualsense-triggers.txt and turns the connected DualSense's triggers on or off at once. */
int runtime_triggers_available(void);
int runtime_triggers_locked(void);
int runtime_triggers_choice(void);
void runtime_triggers_choose(int on);
void runtime_triggers_release(void);   /* the game ends (atexit, and the window's close, whose _exit skips it): both triggers off */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_motion_phone(int on);  /* the iPhone's own sensor feeds the six-axis device (1) / stops (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_active(void);   /* the app became active: manual-activation controllers need their sensors on again */
void runtime_feedback_detach(GCController *controller);
#endif
/* Xenoblade Chronicles 3: declarations this port keeps beside TotK's newer ones (see third_party/COPIES.md). */
uint64_t runtime_desired_language(void);   /* services.c: the game language as a Switch language code (8 bytes) */
int runtime_output_res_toggle(void);                    /* legacy two-state output size switch */
int runtime_output_mode_cycle(void);                    /* key 3: MetalFX 2K -> native 2K -> off */
/* Xenoblade Chronicles 3's render scale (game_patches.c, stage 13): offered (this version has the sites), saved (the
   choice for the next start: 0 original, 1 full, 2 2K), saved by the panel, and in use (what this start applied). */
int runtime_render_scale_offered(void);
int runtime_render_scale_saved(void);
void runtime_render_scale_save(int choice);
int runtime_render_scale(void);
void runtime_shortcut_help_toggle(void);
int fps_overlay_toggle_hints(void);   /* shared key 1 toggle for FPS, shader and system-load overlays */
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
void *runtime_game_override(const char *name);   /* runtime/system_services.c: Bayonetta 3 network and system functions */
int runtime_aoc_list(int *out, int offset, int count);   /* runtime/fs_host.c: the verified add-ons (extracted/aoc); out NULL: the count */
#elif defined(GAME_PSV)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in PSV_RUMBLE=1 / PSV_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* PSV_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when PSV_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_PLA)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* The iPhone / iPad app's shell (games/totk/ios/Sources, shared with Tears of the Kingdom and its ports) */
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
int runtime_phone_fps(void);                /* iOS: 30, this game's own step (games/pla/ios/Sources/ios_front.m) */
void runtime_aspect_view(double w, double h);   /* iOS (ios_front.m): the drawable's shape; the picture keeps 16:9 with bars */
void runtime_keyboard_capture(int on);      /* iOS (ios_front.m): a UIKit text field takes the hardware keyboard */
void runtime_motion_phone(int on);          /* iOS (ios_front.m): the phone's own sensor starts (1) / stops (0) feeding runtime_motion_feed */
void runtime_phone_fps_set(int fps);        /* nothing to switch (ios_front.m) */
int runtime_hook_branch(unsigned slot, uint8_t *at, const void *target, const char *what);   /* loader.c: a guest-text jump to a host function, phone-safe */
enum { HOOK_SLOT_FONT = 0, HOOK_SLOT_BANK_BOOTSTRAP = 1 };   /* runtime_hook_branch slots (one per hook) */
int mtl_pipeline_archive_tool(int argc, char **argv);   /* Mac only (nvn_mtl.m): the device's pipeline archive for packaging */
int mtl_msl_rewrite_tool(const char *folder);           /* Mac only (nvn_mtl.m): the device's shader sources with PLA's MSL fixes */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
void *runtime_offline_override(const char *name);   /* shared/runtime/offline_host.c */
#elif defined(GAME_SSBU)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_cycle(void);       /* runtime/gamepad.m: key 6, the controller type auto -> Xbox -> PlayStation -> Switch (gamepad_layout.h GAMEPAD_TYPE_*) */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_mouse_toggle(void);             /* runtime/gamepad.m: key 7, mouse mode on (1) / off (0) */
int runtime_aoc_owned(int *fighters);       /* runtime/services.c (Q96): DLC owned (*fighters of them), -1 when turned off */
void runtime_album_set_photo_dir(const char *dir);   /* runtime/album_service.c (Q56): the Photos menu's folder, for the next photo */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_TMNT)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_cycle(void);       /* runtime/gamepad.m: key 6, the controller type auto -> Xbox -> PlayStation -> Switch (gamepad_layout.h GAMEPAD_TYPE_*) */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_mouse_toggle(void);             /* runtime/gamepad.m: key 7, mouse mode on (1) / off (0) */
int runtime_aoc_owned(int *fighters);       /* runtime/services.c (Q96): DLC owned (*fighters of them), -1 when turned off */
void runtime_album_set_photo_dir(const char *dir);   /* runtime/album_service.c (Q56): the Photos menu's folder, for the next photo */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif

void runtime_cloud_save_start(const char *save_dir, const char *profile_dir);
void runtime_cloud_save_changed(void);
void runtime_cloud_save_quit(void);
void runtime_front_notice(const char *title, const char *detail);
#else
#if defined(GAME_BY3) || defined(GAME_DREAD)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_ALC)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif

/* From the TotK tree: the settings panel, mouse mode and key bindings the copied runtime files use. */
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
void runtime_spin_wait(unsigned module, uint64_t head);   // threads.c: a pass of a gated spin wait (loader.c runtime_dispatch)
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
enum { OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_720P };
int runtime_output_mode(void);   /* the mode in force (this port: always OFF) */
int runtime_output_modes(void);
int runtime_output_mode_set(int mode);                  /* returns 0 where that mode is not offered */
int runtime_output_native(int mode, unsigned *w, unsigned *h);   /* the canvas of OUTPUT_MODE_NATIVE / _NATIVE_METALFX; 0 when not offered */
void runtime_audio_hold(int on);   /* audio_mixer.c: silent output while the first frame waits for the warm-up */
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m; nothing on the phone) */
int runtime_aspect_set_ratio(float r);   /* the settings panel (aspect_patch.h; game_patches_botw.c): 16:9, 16:10, 21:9, 32:9 ...; 0 where unavailable */
float runtime_aspect_ratio(void);        /* the ratio picked (16:9 = the game's own); 0 where the shape cannot be changed */
float runtime_aspect_start(void);        /* TOTK_ASPECT's ratio, 0 without it (the panel offers it too) */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
void runtime_input_mouse(int button,int down);    /* runtime/gamepad.m, mouse mode: a mouse button through the same layout */
void runtime_keyboard_capture(int on);   /* iOS only (runtime/gamepad.m, TARGET_OS_IPHONE): a UIKit text field takes the hardware keyboard; it must not also drive the game */
uint64_t runtime_keyboard_buttons(void);   /* runtime/input.c: the Switch buttons the held keys drive now (no lock) */
void runtime_keymap_get(struct KeyMap *out);       /* runtime/input.c: the keyboard and mouse layout in force */
void runtime_keymap_set(const struct KeyMap *map); /* in force at once, saved in keyboard.txt (the settings panel) */
void runtime_keymap_reset(void);                   /* the default layout, keyboard.txt removed */
void runtime_gamepad_switch_left(void *controller, int x, int y);
void runtime_gamepad_switch_right(void *controller, int x, int y);
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
int runtime_gamepad_settings_button(void);               /* -1: L3 + R3 together; else the physical button (controller_map.h) */
void runtime_gamepad_settings_button_set(int physical);   /* the key bindings; saved in controller-settings.txt, -1 the default */
int runtime_gamepad_type_set(int type);     /* runtime/gamepad.m: the settings panel's controller type (gamepad_layout.h GAMEPAD_TYPE_*), saved; returns the type in force */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_gamepad_battery_percent(void);  /* runtime/gamepad.m, main thread: the first controller's battery as a whole percent, -1 none or unknown */
int runtime_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: a one-word setting file next to controls.txt; 1 read, 0 none */
void runtime_setting_save(const char *name, const char *word, const char *what);   /* runtime/gamepad.m: saves one; what names it in a failure line */
int runtime_shared_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: the same, shared by both games (the folder above controls.txt's) */
void runtime_shared_setting_save(const char *name, const char *word, const char *what);
void runtime_setting_remove(const char *name);   /* runtime/gamepad.m: back to the default (a settings panel reset) */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_mouse_sensitivity(void);          /* runtime/gamepad.m: mouse mode's sensitivity, 1-100 (50) */
int runtime_mouse_sensitivity_locked(void);   /* TOTK_MOUSE_SENSITIVITY decides (the panel's slider greyed out) */
void runtime_mouse_sensitivity_set(int value);   /* the settings panel's slider: at once, saved in mouse-sensitivity.txt */
int runtime_mouse_set(int on);              /* runtime/gamepad.m: the settings panel's mouse mode, saved; returns it */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
int runtime_phone_fps(void);                /* d2r_gfx hle_nvn.c, iPhone / iPad: 30 while held at 30 (TOTK_PHONE_FPS), else 60 */
void runtime_phone_fps_set(int fps);        /* 30 holds 30, anything else up to 60: the touch controls' button, at once */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
int runtime_triggers_available(void);
int runtime_triggers_locked(void);
int runtime_triggers_choice(void);
void runtime_triggers_choose(int on);
void runtime_triggers_release(void);   /* the game ends (atexit, and the window's close, whose _exit skips it): both triggers off */
void runtime_motion_phone(int on);  /* the iPhone's own sensor feeds the six-axis device (1) / stops (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_feedback_active(void);   /* the app became active: manual-activation controllers need their sensors on again */
void runtime_gamepad_hid_battery(int left, int percent);   /* runtime/gamepad.m, any thread: a Switch controller's battery read from its HID reports (left: a paired set's left Joy-Con), -1 none */
int runtime_gamepad_battery_left_percent(void);  /* runtime/gamepad.m: a paired Joy-Con set's left one, -1 none; the percent above is then the right one */
#elif defined(GAME_EOW)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* The settings panel (runtime/settings_panel.h) and runtime/gamepad.m (from games/acnh): the controller layout
   (controller_map.h), the controller type (gamepad_layout.h GAMEPAD_TYPE_*), the controller's way to the panel (L3 + R3,
   or one button), and the controller read by the panel while it owns the input. */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_gamepad_type(int *detected);
int runtime_gamepad_type_set(int type);
int runtime_gamepad_battery_percent(void);
int runtime_gamepad_battery_left_percent(void);   /* a Joy-Con pair's left one, -1 none or unknown (the corner box) */
int runtime_gamepad_settings_button(void);
void runtime_gamepad_settings_button_set(int physical);
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_screenshot_button(void);               /* the button held 3 s for a screenshot (controller_map.h), -1 none */
void runtime_gamepad_screenshot_button_set(int physical); /* the key bindings; saved in controller-screenshot.txt (none: "none"), the touchpad the default */
/* The controller's capture button (runtime/gamepad.m): the Share button of a controller GameController reports, or bit 5
   of a Switch controller's 0x30 HID report. The hook is called once per press, on the main queue; the window (frontend.m)
   sets it to save a picture of the game's next frame (runtime/screenshot.h). */
void runtime_capture_set_hook(void (*hook)(void));
void runtime_capture_press(void) __attribute__((weak));   /* gamepad.m (weak: probes that link input.c alone): the capture button pressed once (the input file's "capture") */
void runtime_gamepad_switch_capture(void *controller, int pressed);   /* Switch 0x30 report: 1 while the button is down (any queue) */
void runtime_gamepad_switch_left(void *controller, int x, int y);    /* gamepad_feedback.m: a Switch controller's sticks from its HID reports */
void runtime_gamepad_switch_right(void *controller, int x, int y);
int runtime_gamepad_background_enabled(void);   /* Mac: saved opt-in (controller-background.txt); default off */
void runtime_gamepad_background_set(int on);    /* main thread: apply and save */
void runtime_gamepad_focus(int on);             /* Mac window focus, independent of the guest's focus state */
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
void runtime_gamepad_hid_battery(int left, int percent);   /* runtime/gamepad.m, any thread: a Switch controller's battery read from its HID reports (left: a paired set's left Joy-Con), -1 none */
/* DSU (cemuhook) motion and input over UDP, as games/totk (runtime/dsu_client.h, included by gamepad.m; the input page's
   DSU rows, runtime/dsu_settings_rows.h). Off by default. */
int runtime_dsu_motion_active(void);     /* fresh DSU six-axis samples currently own motion, not just an open socket */
typedef struct {
    int enabled, slot, locked;
    char endpoint[264];
} RuntimeDSUSettings;
typedef struct {
    int connected, sensor;
    double acc[3], gyro[3];   /* gyro in degrees/second for the settings display */
    uint32_t buttons;
    uint8_t axes[4];
    char error[160];
} RuntimeDSUStatus;
void runtime_dsu_settings(RuntimeDSUSettings *out);   /* main queue; environment overrides saved preferences */
void runtime_dsu_status(RuntimeDSUStatus *out);       /* main queue; passive snapshot */
int runtime_dsu_apply(const RuntimeDSUSettings *settings); /* 0 applied and saved, -1 invalid, -2 environment locked */
void runtime_feedback_motion_source_changed(void);   /* gamepad_feedback.m: switch between DSU and native motion without changing rumble */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
/* The shared settings panel's rumble and gyro switches (shared/runtime/settings_panel.h settings_feedback_row; shared
   runtime/hid_feedback.c): gyro 0 rumble, 1 motion. In force at once when the game has the device (it got its devices at
   the start), else from the next launch; saved in rumble.txt / gyro.txt (runtime/feedback_settings.h). TOTK_RUMBLE /
   TOTK_GYRO or an agent's test session decide first (locked). This panel shows the rumble row only. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
/* Named by the shared panel's rumble strength and mouse sensitivity rows, which this game does not have (its rumble has no
   strength setting and its mouse only clicks): declared for the panel's helpers, defined nowhere, so a row that used them
   would fail to link instead of doing nothing. */
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
int runtime_mouse_sensitivity(void);
int runtime_mouse_sensitivity_locked(void);
void runtime_mouse_sensitivity_set(int value);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
#elif defined(GAME_XCX)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif

void runtime_address_probe(void);
void runtime_touch_probe(void);
void runtime_sdk_ipc_probe(void);
void runtime_pseudo_device_id(uint8_t *out);
void runtime_sdk_ipc_compat(Module *module);
int runtime_extended_va(void);
void runtime_ipc_address_probe(uint64_t address);
void runtime_exit_section_enter(void);
void runtime_exit_section_leave(void);
int runtime_exit_section_active(void);
int runtime_exit_request_close(void);
#else
#if defined(GAME_ACNH)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* The iPhone / iPad app's shell (games/totk/ios/Sources, shared with Tears of the Kingdom) */
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
void runtime_keyboard_capture(int on);   /* iOS only (shared gamepad_core.h): a UIKit text field takes the hardware keyboard; it must not also drive the game */
void runtime_motion_phone(int on);  /* shared motion_fusion.c: the iPhone's own sensor feeds the six-axis device (1) / stops (0) */
int runtime_phone_fps(void);                /* iOS: 30 (Animal Crossing plays at 30 FPS there; ios_front.m) */
void runtime_phone_fps_set(int fps);        /* the touch controls' frame-rate button: nothing to switch (ios_front.m) */
void runtime_settings_page(int page);   /* the Mac settings panel's page; nothing on the phone */
/* The settings panel (runtime/settings_panel.h) and runtime/gamepad.m: the controller layout (controller_map.h), the
   controller type (gamepad_layout.h GAMEPAD_TYPE_*), the controller's way to the panel (L3 + R3, or one button), and the
   controller read by the panel while it owns the input. */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_gamepad_type(int *detected);
int runtime_gamepad_type_set(int type);
int runtime_gamepad_battery_percent(void);
int runtime_gamepad_settings_button(void);
void runtime_gamepad_settings_button_set(int physical);
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_battery_left_percent(void);   /* runtime/gamepad.m: a Joy-Con pair's left one, -1 none or unknown (the corner box) */
int runtime_gamepad_screenshot_button(void);               /* the button held 3 s for a screenshot (controller_map.h), -1 none */
void runtime_gamepad_screenshot_button_set(int physical); /* the key bindings; saved in controller-screenshot.txt (none: "none"), the touchpad the default */
/* The controller's capture button (runtime/gamepad.m, as games/odyssey): the Share button of a controller GameController
   reports, or bit 5 of a Switch controller's 0x30 HID report (a Pro Controller's square button below the D-pad). The hook is
   called once per press, on the main queue; the window (frontend.m) sets it to save a picture of the game's next frame
   (runtime/screenshot.h). */
void runtime_capture_set_hook(void (*hook)(void));
void runtime_capture_press(void) __attribute__((weak));   /* gamepad.m (weak: probes that link input.c alone): the capture button pressed once (the input file's "capture") */
void runtime_gamepad_switch_capture(void *controller, int pressed);   /* Switch 0x30 report: 1 while the button is down (any queue) */
void runtime_gamepad_switch_left(void *controller, int x, int y);    /* gamepad_feedback.m: a Switch controller's sticks from its HID reports */
void runtime_gamepad_switch_right(void *controller, int x, int y);
int runtime_gamepad_background_enabled(void);   /* Mac: saved opt-in (controller-background.txt); default off */
void runtime_gamepad_background_set(int on);    /* main thread: apply and save */
void runtime_gamepad_focus(int on);             /* Mac window focus, independent of the guest's focus state */
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
void runtime_gamepad_hid_battery(int left, int percent);   /* runtime/gamepad.m, any thread: a Switch controller's battery read from its HID reports (left: a paired set's left Joy-Con), -1 none */
/* DSU (cemuhook) motion and input over UDP, as games/totk (runtime/dsu_client.h, included by gamepad.m; the input page's
   DSU rows, runtime/dsu_settings_rows.h). Off by default. */
int runtime_dsu_motion_active(void);     /* fresh DSU six-axis samples currently own motion, not just an open socket */
typedef struct {
    int enabled, slot, locked;
    char endpoint[264];
} RuntimeDSUSettings;
typedef struct {
    int connected, sensor;
    double acc[3], gyro[3];   /* gyro in degrees/second for the settings display */
    uint32_t buttons;
    uint8_t axes[4];
    char error[160];
} RuntimeDSUStatus;
void runtime_dsu_settings(RuntimeDSUSettings *out);   /* main queue; environment overrides saved preferences */
void runtime_dsu_status(RuntimeDSUStatus *out);       /* main queue; passive snapshot */
int runtime_dsu_apply(const RuntimeDSUSettings *settings); /* 0 applied and saved, -1 invalid, -2 environment locked */
void runtime_feedback_motion_source_changed(void);   /* gamepad_feedback.m: switch between DSU and native motion without changing rumble */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
/* The shared settings panel's rumble and gyro switches (shared/runtime/settings_panel.h settings_feedback_row; shared
   runtime/hid_feedback.c): gyro 0 rumble, 1 motion. In force at once when the game has the device (it got its devices at
   the start), else from the next launch; saved in rumble.txt / gyro.txt (runtime/feedback_settings.h). TOTK_RUMBLE /
   TOTK_GYRO or an agent's test session decide first (locked). This panel shows the rumble row only. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
/* Named by the shared panel's rumble strength and mouse sensitivity rows, which this game does not have (its rumble has no
   strength setting and its mouse only clicks): declared for the panel's helpers, defined nowhere, so a row that used them
   would fail to link instead of doing nothing. */
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
int runtime_mouse_sensitivity(void);
int runtime_mouse_sensitivity_locked(void);
void runtime_mouse_sensitivity_set(int value);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
#elif defined(GAME_KIRBY)
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
#else
int runtime_gamepad_set_players(int count);    /* controller support: two only when both physical seats are occupied */
int runtime_gamepad_second_connected(void);
void runtime_gamepad_read_player(int player, RuntimeGamepadState *out);
void runtime_gamepad_clear_player(int player);
/* Mac software keyboard: exclusive controller capture; UI reads physical positions (controller_map.h),
   independent of gameplay remaps. Main-thread only. Closing waits for release before gameplay resumes. */
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
/* macOS opts in; the controller's settings button (L3 + R3 together, or the one picked in the key bindings) is latched
   independently of guest polling. */
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
int runtime_gamepad_settings_button(void);               /* -1: L3 + R3 together; else the physical button (controller_map.h) */
void runtime_gamepad_settings_button_set(int physical);   /* the key bindings; saved in controller-settings.txt, -1 the default */
int runtime_gamepad_screenshot_button(void);               /* the button held 3 s for a screenshot (controller_map.h), -1 none */
void runtime_gamepad_screenshot_button_set(int physical); /* the key bindings; saved in controller-screenshot.txt (none: "none"), the touchpad the default */
/* The controller's capture button (runtime/gamepad.m, as games/totk): the Share button of a controller GameController
   reports, or bit 5 of a Switch controller's 0x30 HID report (a Pro Controller's square button below the D-pad). The hook is
   called once per press, on the main queue; the window (frontend.m) sets it to save a picture of the game's next frame
   (runtime/screenshot.h). */
void runtime_capture_set_hook(void (*hook)(void));
void runtime_capture_press(void) __attribute__((weak));   /* gamepad.m (weak: probes that link input.c alone): the capture button pressed once (the input file's "capture") */
void runtime_gamepad_switch_capture(void *controller, int pressed);   /* Switch 0x30 report: 1 while the button is down (any queue) */
int runtime_gamepad_background_enabled(void);   /* Mac: saved opt-in (controller-background.txt); default off */
void runtime_gamepad_background_set(int on);    /* main thread: apply and save */
void runtime_gamepad_focus(int on);             /* Mac window focus, independent of the guest's focus state */
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
void runtime_gamepad_hid_battery(int left, int percent);   /* runtime/gamepad.m, any thread: a Switch controller's battery read from its HID reports (left: a paired set's left Joy-Con), -1 none */
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_set(int type);     /* runtime/gamepad.m: the settings panel's controller type (gamepad_layout.h GAMEPAD_TYPE_*), saved; returns the type in force */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_gamepad_battery_left_percent(void);   /* runtime/gamepad.m: a Joy-Con pair's left one, -1 none or unknown */
int runtime_gamepad_battery_percent(void);  /* runtime/gamepad.m, main thread: the first controller's battery as a whole percent, -1 none or unknown */
int runtime_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: a one-word setting file next to controls.txt; 1 read, 0 none */
void runtime_setting_save(const char *name, const char *word, const char *what);   /* runtime/gamepad.m: saves one; what names it in a failure line */
void runtime_setting_remove(const char *name);   /* runtime/gamepad.m: back to the default (a settings panel reset) */
/* runtime/gamepad.m, main thread: the controller layout (controller_map.h, CONTROLLER_BUTTONS entries each) in force;
   set puts one in force and saves it in controls.txt, reset goes back to the default and removes the file. */
void runtime_controller_map_get(uint16_t *map, uint8_t *modes);
void runtime_controller_map_set(const uint16_t *map, const uint8_t *modes);
void runtime_controller_map_reset(void);
int runtime_mouse_sensitivity(void);          /* runtime/gamepad.m: mouse mode's sensitivity, 1-100 (50) */
int runtime_mouse_sensitivity_locked(void);   /* TOTK_MOUSE_SENSITIVITY decides (the panel's slider greyed out) */
void runtime_mouse_sensitivity_set(int value);   /* the settings panel's slider: at once, saved in mouse-sensitivity.txt */
int runtime_mouse_set(int on);              /* runtime/gamepad.m: the settings panel's mouse mode, saved; returns it */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
void runtime_touch_pad_set(const RuntimeGamepadState *state);   /* on-screen touch controls (iOS) */
/* The iPhone / iPad app's shell (games/totk/ios/Sources, shared with Tears of the Kingdom) */
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
int runtime_phone_fps(void);                /* iOS: 60, this game's own (ios_front.m) */
void runtime_phone_fps_set(int fps);        /* nothing to switch (ios_front.m) */
void runtime_settings_page(int page);   /* the Mac settings panel's page; nothing on the phone */
int runtime_phone_fps(void);                /* d2r_gfx hle_nvn.c, iPhone / iPad: 30 while held at 30 (TOTK_PHONE_FPS), else 60 */
void runtime_phone_fps_set(int fps);        /* 30 holds 30, anything else up to 60: the touch controls' button, at once */
/* Controller rumble and motion (opt-in TOTK_RUMBLE=1 / TOTK_GYRO=1): the game's hid side in runtime/hid_feedback.c, the
   Mac controller's haptics and motion sensors in runtime/gamepad_feedback.m. */
#define RUNTIME_MOTION_MAX 32
typedef struct { uint64_t sampling, delta_ns; float acc[3], gyro[3], angle[3], dir[9]; } RuntimeMotionState;   /* G, rev/s, rev, 3 axes */
int runtime_rumble_enabled(void);
int runtime_gyro_enabled(void);
void *runtime_hid_feedback_override(const char *name);
int runtime_hid_feedback_flag(const char *name, int v);   /* "flag rumble|gyro 0|1"; 0 = not one of these names */
/* The settings panel's rumble (gyro 0) and gyro aiming (gyro 1) switches (runtime/hid_feedback.c): locked when TOTK_RUMBLE /
   TOTK_GYRO or an agent's test session decides; present when the game has the device in this run; the choice in force, and
   choosing saves rumble.txt / gyro.txt and mutes or unmutes a present device at once. Its strength
   (runtime/gamepad_feedback.m): locked when TOTK_RUMBLE_GAIN is set; set saves rumble-gain.txt and applies at once. */
int runtime_feedback_locked(int gyro);
int runtime_feedback_present(int gyro);
int runtime_feedback_choice(int gyro);
void runtime_feedback_choose(int gyro, int on);
int runtime_rumble_gain_locked(void);
float runtime_rumble_gain(void);
void runtime_rumble_gain_set(float gain);
void runtime_hid_feedback_stats(uint64_t *values, uint64_t *motion_reads);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
/* games/totk's DualSense bow trigger switch: Odyssey has no bow, so never available (runtime/gamepad_feedback.m's stubs);
   frontend.m still calls runtime_triggers_release when the game ends. */
int runtime_triggers_available(void);
int runtime_triggers_locked(void);
int runtime_triggers_choice(void);
void runtime_triggers_choose(int on);
void runtime_triggers_release(void);   /* the game ends (atexit, and the window's close, whose _exit skips it): both triggers off */
int runtime_motion_read(RuntimeMotionState *out, int max);   /* newest first; 0 = no motion now */
void runtime_motion_start(void);   /* the game (re)started its sensor: angle and direction start over */
void runtime_motion_feed(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* runtime/motion_fusion.c */
int runtime_motion_axes(const char *spec);   /* TOTK_GYRO_AXES ("-x,y,-z"): 1 set, 0 unset, -1 malformed */
void runtime_motion_deadzone_default(double deg_s);   /* when TOTK_GYRO_DEADZONE is unset: 1.2 for HID motion, else 0 */
void runtime_motion_live(int on);   /* a controller with motion attached (1) / detached (0) */
int runtime_motion_controller_live(void);   /* a controller with motion is attached now */
int runtime_tilt_available(void);   /* runtime/gamepad.m: tilt mode (LB + LT, runtime/gyro_tilt.h) is built into this game */
int runtime_tilt_allowed(void);     /* runtime/gamepad.m: canonical runtime & UI predicate (six-axis, TOTK_GYRO_EMU, controller gyro) */
int runtime_tilt_active(void);      /* runtime/gamepad.m: tilt mode owns the sticks */
int runtime_tilt_speed(void);       /* the settings panel's tilt rows: 60, 90, 180 or 360 degrees a second, saved in tilt.txt */
void runtime_tilt_speed_set(int speed);
int runtime_tilt_invert(void);      /* the stick axes reversed: TILT_INVERT_* bits (runtime/gyro_tilt.h), 0 none */
void runtime_tilt_invert_set(int invert);
/* DSU (cemuhook) motion and input over UDP, as games/totk (runtime/dsu_client.h, included by gamepad.m; the input page's
   DSU rows, runtime/dsu_settings_rows.h). Off by default. */
int runtime_dsu_motion_active(void);     /* fresh DSU six-axis samples currently own motion, not just an open socket */
typedef struct {
    int enabled, slot, locked;
    char endpoint[264];
} RuntimeDSUSettings;
typedef struct {
    int connected, sensor;
    double acc[3], gyro[3];   /* gyro in degrees/second for the settings display */
    uint32_t buttons;
    uint8_t axes[4];
    char error[160];
} RuntimeDSUStatus;
void runtime_dsu_settings(RuntimeDSUSettings *out);   /* main queue; environment overrides saved preferences */
void runtime_dsu_status(RuntimeDSUStatus *out);       /* main queue; passive snapshot */
int runtime_dsu_apply(const RuntimeDSUSettings *settings); /* 0 applied and saved, -1 invalid, -2 environment locked */
void runtime_feedback_motion_source_changed(void);   /* switch between DSU and native motion without changing rumble */
void runtime_motion_phone(int on);  /* the iPhone's own sensor feeds the six-axis device (1) / stops (0) */
void runtime_motion_mouse(int on);  /* mouse mode (key 7) takes the sensor over (1) / gives it back to the controller (0) */
void runtime_motion_feed_mouse(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
void runtime_motion_tilt(int on);   /* tilt mode (LB + LT) takes the sensor over (1) / gives it back to mouse or controller (0) */
void runtime_motion_feed_tilt(const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);   /* already in the reference frame */
#endif
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
void runtime_feedback_active(void);   /* the app became active: manual-activation controllers need their sensors on again */
#endif
void runtime_feedback_detach(GCController *controller);
#endif
#endif
#endif
#endif
