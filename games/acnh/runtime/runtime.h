#pragma once
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
typedef struct { uint64_t where; unsigned kind, symbol; int64_t addend; } Reloc;
typedef struct { const char *name; uint64_t value, size; unsigned defined, binding, type; } Symbol;
typedef struct { uint64_t ret, original; unsigned timer, arg; } Gate;
typedef struct {
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
 const Symbol *symbols; unsigned nsym; const Reloc *relocs; unsigned nreloc;
 const Gate *gates; unsigned ngate; unsigned *hash, hash_mask;
 uint8_t *base; unsigned relative, symbolic, cross, weak;
} Module;
extern pthread_key_t runtime_keys[8];
_Noreturn void runtime_fail(const char *message);
void *runtime_symbol(const char *name);
void *runtime_override(const char *name);
void runtime_hle_stack_init(uint64_t tsd_offset);
void runtime_gpu_path_probe(const char *which);
int mtl_pipeline_archive_tool(int argc, char **argv);   // Mac only (nvn_mtl.m): the device's pipeline archive for packaging
void runtime_audio_probe(void);
void *runtime_hle_wrap(void *fn);
void runtime_hle_stack_set(uintptr_t top);
void *runtime_font_override(const char *name);
void *runtime_codec_override(const char *name);
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
void *runtime_time_override(const char *name);
void *runtime_applet_override(const char *name);
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with the Mac keyboard */
void runtime_swkbd_probe(void);
void runtime_swkbd_selftest(void);
void runtime_dump_threads(void);   /* threads.c: every guest thread's wait state and guest return chain (TOTK_INPUT_FILE "threads") */   /* diagnostic "kbtest": show the text entry bar from a thread of its own */
void runtime_frame_step_pin(double ms);                  /* game_patches.c: pin the real-time frame step (diagnostics), 0 = real time */
void runtime_frame_step_update(uint64_t now_ns);
/* Optional 60 FPS (3.0.1, 3.0.3) and 120 FPS (3.0.3): original 30 by default; choice is saved for the next launch. */
int runtime_frame_rate_active(void);
int runtime_frame_rate_available(void);
int runtime_display_max_hz(void);         /* frontend.m: the fastest refresh rate among the connected screens; 0 = unknown */
int runtime_frame_rate_offers(int fps);   /* 30 always; 60 / 120 when this build and app carry that rate's data */
int runtime_frame_rate_choice(void);
int runtime_frame_rate_locked(void);
int runtime_frame_rate_choose(int value);
void runtime_frame_rate_install(Module *module);
void runtime_thread_note_hle(unsigned index);            /* threads.c: the calling guest thread's last host call (hletrace) */
uint32_t runtime_thread_current_handle(void);            /* threads.c: handle of the calling guest thread, 0 on a host thread */
void *runtime_hle_wrap_named(void *fn, const char *name);/* hle_stack.c: runtime_hle_wrap with a name for diagnostics */
void runtime_hle_trace_set(int mode);                    /* hle_stack.c: 1 count host calls, 2 also log the first call of each, 0 stop and print */
void runtime_hle_describe(unsigned index, char *out, size_t cap);   /* hle_stack.c: readable name of a host-call wrapper */
/* Text entry bar in the game window (runtime/frontend.m, Mac): the player types on the keyboard, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; } RuntimeTextRequest;
int runtime_front_text_input(const RuntimeTextRequest *req, char *out, size_t out_size);
void runtime_front_text_test(const char *op, const char *text);   /* diagnostics: "type" text, "enter", "esc" into the open bar */
int runtime_core_away(void);          /* runtime/threads.c: a guest thread gives its virtual core up around a long host wait */
void runtime_core_back(int *away);
void runtime_save_probe(void);
int runtime_fs_save_busy(void);   /* runtime/fs_host.c: the game is writing save data (window close waits) */
uint8_t *runtime_module_base(const char *name);   /* runtime/loader.c: "main", "subsdk0", "sdk" (probes) */
uint64_t runtime_module_permission(uint64_t address,uint64_t size,unsigned permission);
uint64_t runtime_module_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute);
int runtime_module_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute);
void runtime_oe_push_message(uint32_t message);
void hle_bind_system_event(void *event, int autoclear);
uint64_t runtime_svc(unsigned num, uint64_t *regs, const char *module, uint64_t offset);
void runtime_gate(void);
void runtime_thread_init(void);
void runtime_dispatch(uint64_t ret, uint64_t *regs);

uint64_t runtime_image_bytes(void);

void runtime_fs_init(void);
void *runtime_fs_override(const char *name);
void runtime_fs_probe(void);

void *runtime_observer(const char *name);

void runtime_startup_checkpoint(uintptr_t caller, const char *boundary);

uint64_t runtime_now_ns(void);
uint32_t svc_thread_main_init(void);
int svc_thread(int num,uint64_t *regs);

void *runtime_gfx_override(const char *name);
int runtime_gfx_fault(void *addr,int is_write,void *context);
/* A thread that reads guest memory it does not own (uniform snapshot copies) sets this around the read: a SIGBUS / SIGSEGV
   on that thread then returns 1 from sigsetjmp instead of taking the process down (loader.c signal handler). */
#include <setjmp.h>
extern __thread sigjmp_buf *runtime_fault_guard;
void dm_guest_write_prepare(void *addr,size_t n);

void runtime_trace_guest(uint64_t fp,uint64_t lr);
uint64_t runtime_desired_language(void);   /* services.c: the game language as a Switch language code (8 bytes) */

void runtime_front_run(void(*callback)(void));
void runtime_boot_progress(const char *stage,uint64_t done,uint64_t total);
void runtime_boot_status(const char *stage,const char *detail);
/* Save sync through a folder the player chooses (runtime/cloud_save.m; fs_host.c and runtime/frontend.m call it) */
#define RUNTIME_SAVE_SYNC_DEFAULTS "org.macnativegames.save-sync"
void runtime_cloud_save_start(const char *save_dir, const char *profile_dir);
void runtime_cloud_save_changed(void);
void runtime_cloud_save_quit(void);   /* the Mac window closes: uploads what is not uploaded yet */
void runtime_front_notice(const char *title, const char *detail);   /* tell the player (frontend.m / the iPhone shell) */
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total);   /* a boot step counted in items (shader import) */
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
uint64_t runtime_output_res_extra_bytes(void);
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
void runtime_warm_progress(uint64_t done,uint64_t total,uint64_t shaders,uint64_t shader_total,uint64_t pipelines,uint64_t pipeline_total);
void runtime_warm_done(void);
void runtime_game_slot_acquire(const char *mode);   /* runtime/game_slot.c: one game at a time */
void *runtime_front_override(const char *name);
int runtime_front_focus(void);
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_toggle(void);   /* runtime/aspect_patch.h: key 4, 16:9 <-> ultrawide (Mac, 1.2.1 / 1.4.3); 0 where unavailable */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
void runtime_aspect_view(double w, double h);   /* the drawable's size (frontend.m / frontend_ios.m): the phone's screen shape */
int runtime_aspect_fit(int on);
void runtime_aspect_changed(float a);   /* game_patches.c: the ratio to the cameras already made (0 = the game's own) */
float runtime_aspect_ratio(void);        /* aspect_patch.h: the ratio the panel shows (16:9 for the game's own); 0 = the shape cannot change */
int runtime_aspect_set_ratio(float r);   /* aspect_patch.h: the panel's 画面比例; 0 where not available */
void runtime_front_resize_px(unsigned w, unsigned h);   /* frontend.m: test command "window <w> <h>", the window's content in pixels */
void runtime_front_resize_aspect(double ratio);   /* frontend.m: the window takes that shape (not in full screen) */   /* runtime/aspect_patch.h, Mac: 自适应窗口分辨率, the camera takes the window's shape (1) or not (0) */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line 0..2: FPS, shaders, load; 0 = not published */

void *runtime_account_override(const char *name);
void runtime_account_uid(uint64_t out[2]);

void runtime_gfx_probe(int negative);
void runtime_vpool_probe(void);

void runtime_memory_probe(void);

void runtime_input_key(unsigned code,int down);
void runtime_input_key_synthetic(unsigned code,int down);   /* scripted input: the fixed test layout (runtime/input.c) */
void runtime_input_mouse(int button,int down);   /* a mouse button over the game window: 0 left, 1 right, 2 middle, 3-4 side */
void runtime_input_clear(void);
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
void *runtime_input_override(const char *name);
void *runtime_by3_override(const char *name);
void *runtime_applets_override(const char *name);   /* runtime/system_applets.c: parental controls, error applet, eShop, album */   /* runtime/system_services.c: Bayonetta 3 network and system functions */
typedef struct { uint64_t buttons; int32_t lx,ly,rx,ry; int connected; } RuntimeGamepadState;
void runtime_gamepad_start(void);
void runtime_gamepad_read(RuntimeGamepadState *out);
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
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_detach(GCController *controller);
#endif
