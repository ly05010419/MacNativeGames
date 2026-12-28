#pragma once
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <TargetConditionals.h>
/* The virtual amiibo reader (amiibo_reader.h) and its menu and picker (amiibo_picker.h): Breath of the Wild and Tears of the Kingdom
   on the Mac, both editions. The other games of this folder and iPhone / iPad keep the "no NFC reader" answers. */
#if !TARGET_OS_IPHONE && (!defined(GAME_NS2) || defined(GAME_TOTK2) || defined(GAME_BOTW2))
#define RUNTIME_AMIIBO 1
#endif
typedef struct { uint64_t where; unsigned kind, symbol; int64_t addend; } Reloc;
typedef struct { const char *name; uint64_t value, size; unsigned defined, binding, type; } Symbol;
typedef struct { uint64_t ret, original; unsigned timer, arg; } Gate;
typedef struct {
 const char *name, *digest; size_t file_size, size;
 uint64_t text_end, ro_off, data_off, patch_off, key_off, init, ctor_flag, init_array, init_size;
 const Symbol *symbols; unsigned nsym; const Reloc *relocs; unsigned nreloc;
 const Gate *gates; unsigned ngate; unsigned *hash, hash_mask;
 uint8_t *base; unsigned relative, symbolic, cross, weak;
 unsigned interposed; const char *first_interposed;   /* references bound to an earlier module's definition (symbol_bind.h) */
} Module;
extern pthread_key_t runtime_keys[8];
_Noreturn void runtime_fail(const char *message);
int runtime_app_mode(void);   /* loader.c: 1 when this binary is the Mac app's own executable (Contents/MacOS), started as the app */
int runtime_app_launch(int argc, char **argv, char ***boot);   /* app/launcher.m: the player's folders and settings, then -1 to boot */
void runtime_input_file_start(void);   /* input.c: the TOTK_INPUT_FILE command channel (at start, or after runtime_app_launch) */
void runtime_cloud_save_start(const char *save_dir, const char *profile_dir);   /* cloud_save.m: save sync through a folder the player chooses (fs_host.c) */
void runtime_front_notice(const char *title, const char *detail);   /* frontend.m / frontend_ios.m: tell the player (cloud_save.m) */
void runtime_cloud_save_changed(void);
void runtime_cloud_save_quit(void);   /* the Mac window closes (frontend.m): uploads what is not uploaded yet */
/* The Mac's chosen sync folder (TOTK_CLOUD_SAVE_FOLDER) lives in this defaults suite, not the app's own: the app menu
   (frontend.m) and the launcher (app/launcher.m) may run in processes with different bundle identifiers. */
#define RUNTIME_SAVE_SYNC_DEFAULTS "org.macnativegames.save-sync"
void *runtime_symbol(const char *name);
void *runtime_override(const char *name);
void runtime_hle_stack_init(uint64_t tsd_offset);
void runtime_gpu_path_probe(const char *which);
int mtl_pipeline_archive_tool(int argc, char **argv);   // Mac only (nvn_mtl.m): the device's pipeline archive for packaging
void runtime_audio_probe(void);
void runtime_audio_output_restart(int recreate);   /* audio_mixer.c: start the outputs again after an audio session interruption (iOS) */
void *runtime_hle_wrap(void *fn);
void runtime_hle_stack_set(uintptr_t top);
void *runtime_font_override(const char *name);
void *runtime_codec_override(const char *name);
void *runtime_movie_override(const char *name);   /* runtime/movie_host.c: movie::Decoder for VP9 cutscenes */
void *runtime_time_override(const char *name);
void *runtime_applet_override(const char *name);
void *runtime_swkbd_override(const char *name);   /* runtime/swkbd_host.c: nn::swkbd text entry with keyboard or controller */
void runtime_swkbd_probe(void);
void runtime_swkbd_selftest(void);
void runtime_dump_threads(void);   /* threads.c: every guest thread's wait state and guest return chain (TOTK_INPUT_FILE "threads") */   /* diagnostic "kbtest": show the text entry bar from a thread of its own */
void runtime_frame_step_pin(double ms);                  /* game_patches.c: pin the real-time frame step (diagnostics), 0 = real time */
void runtime_frame_step_update(uint64_t now_ns);
void runtime_thread_note_hle(unsigned index);            /* threads.c: the calling guest thread's last host call (hletrace) */
uint32_t runtime_thread_current_handle(void);            /* threads.c: handle of the calling guest thread, 0 on a host thread */
void *runtime_hle_wrap_named(void *fn, const char *name);/* hle_stack.c: runtime_hle_wrap with a name for diagnostics */
void runtime_hle_trace_set(int mode);                    /* hle_stack.c: 1 count host calls, 2 also log the first call of each, 0 stop and print */
void runtime_hle_describe(unsigned index, char *out, size_t cap);   /* hle_stack.c: readable name of a host-call wrapper */
/* Text entry in the game window (runtime/frontend.m, Mac): controller keyboard and Mac typing, Return confirms (1, the text
   as UTF-8 in out), Escape cancels (0). The caller waits; give the virtual core up around it (runtime_core_away). */
typedef struct { const char *prompt, *initial; int max_units, min_units, secure, digits_only; uint32_t disabled; } RuntimeTextRequest;
int runtime_front_text_input(const RuntimeTextRequest *req, char *out, size_t out_size);
void runtime_front_text_test(const char *op, const char *text);   /* diagnostics: "type" text, "enter", "esc" into the open bar */
int runtime_core_away(void);          /* runtime/threads.c: a guest thread gives its virtual core up around a long host wait */
void runtime_core_back(int *away);
void runtime_spin_wait(unsigned module, uint64_t head);   // threads.c: a pass of a gated spin wait (loader.c runtime_dispatch)
int runtime_guest_freeze_begin(unsigned *ports, int max);   /* threads.c: seal guest-thread start + suspend active guest threads (lock memory_lock first) */
void runtime_guest_freeze_end(const unsigned *ports, int nports);
void runtime_save_probe(void);
int runtime_fs_save_busy(void);   /* runtime/fs_host.c: the game is writing save data (window close waits) */
/* This game's fs_host.c mounts an external launcher's DM_SAVE folder as the save (and DM_SAVE_device as the device
   save); the shared account.c then opens with that launcher's fixed player 1. A port without this line ignores DM_SAVE. */
#define RUNTIME_EXTERNAL_SAVE 1
uint8_t *runtime_module_base(const char *name);   /* runtime/loader.c: "main", "subsdk0", "sdk" (probes) */
uint64_t runtime_module_permission(uint64_t address,uint64_t size,unsigned permission);
uint64_t runtime_module_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute);
int runtime_module_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute);
void runtime_oe_push_message(uint32_t message);
void hle_bind_system_event(void *event, int autoclear);
void hle_signal_system_event(void *event);   /* runtime/threads.c: any thread, once bound */
uint64_t runtime_svc(unsigned num, uint64_t *regs, const char *module, uint64_t offset);
void runtime_gate(void);
void runtime_thread_init(void);
void runtime_dispatch(uint64_t ret, uint64_t *regs);

uint64_t runtime_image_bytes(void);

void runtime_fs_init(void);
void *runtime_fs_override(const char *name);
void runtime_fs_probe(void);

void *runtime_observer(const char *name);
/* ro_host.c (GAME_LOADS_NRO): the NRO modules the game loads through nn::ro, and loader.c's binding of imports they define */
void *runtime_ro_override(const char *name);
void *runtime_ro_symbol(const char *name);
int runtime_ro_code_pc(uint64_t pc);
int runtime_ro_module_offset(uint64_t pc,const char **name,uint64_t *off);
uint64_t runtime_ro_permission(uint64_t address,uint64_t size,unsigned permission);
uint64_t runtime_ro_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute);
int runtime_ro_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute);
extern const char *runtime_rewritten_dir;   /* loader.c: the rewritten-module folder (argv[1]) */
void *runtime_lazy_defer(uint64_t slot,const char *name);
void runtime_lazy_track(uint64_t slot,const char *name);
void runtime_lazy_forget(uint64_t lo,uint64_t hi);
unsigned runtime_lazy_unbind(uint64_t lo,uint64_t hi);

void runtime_startup_checkpoint(uintptr_t caller);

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
void runtime_scan_guest_stack(uint64_t fp);   /* loader.c: return addresses on the guest stack, after a Break */

void runtime_front_run(void(*callback)(void));
void runtime_boot_progress(const char *stage,uint64_t done,uint64_t total);
void runtime_boot_status(const char *stage,const char *detail);
void runtime_boot_count(const char *stage,uint64_t done,uint64_t total);   /* a boot step counted in items (shader import) */
/* True 2K (runtime/game_patches.c, Mac): TOTK_OUTPUT_RES=<w>x<h> sets the game's own output size. runtime_output_res gives it
   (0 when unset); runtime_output_res_extra_bytes is what the HeapDef overlay (scripts/make_output_res_overlay.py, same formula)
   adds to the texture heap and to Graphics, and so to the application pool (runtime/services.c). */
int runtime_output_res(unsigned *w,unsigned *h);
uint64_t runtime_output_res_extra_bytes(void);
int runtime_render_res(unsigned *w, unsigned *h);   /* TOTK_RENDER_RES above 1600x900 that the heaps count (1.4.3 on the Mac; 0 elsewhere) */
/* The settings panel's resolution (key 1, frontend.m): 1080p, MetalFX scaling 1080p up to the window, or the game's own
   canvas at its native size (2K; runtime_output_native gives it), the same with MetalFX scaling it up to the window
   (user 2026-10-25: "4K" as 2K + MetalFX, a 4K swapchain's heaps being too big for one GPU buffer); also 720p, a
   1280x720 canvas whose scene follows it (user 2026-10-25, in place of the Switch's own handheld / docked sizes: the game
   reads its docked scene size only at the start, so a switch to it never took effect). 720p + MetalFX: that 1280x720
   canvas with the MetalFX output stage scaling it up to the window, for Macs that cannot hold 1080p.
   Native 4K (1.4.3, an app built with native 4K: build_app.py's default on a Mac with 16 GB or more): a 3840x2160
   canvas and scene (game_patches_v143.c runtime_output_res).
   runtime_output_modes: a bit (1 << mode) for each this game and start offer; 0 when the resolution cannot change. */
/* OUTPUT_MODE_NATIVE_4K_METALFX (4K + MetalFX to the headset) and OUTPUT_MODE_NATIVE_6K: VR only (zeldaVR,
   game_patches_v143.c vr_big_mode). OUTPUT_MODE_1080P / _1080P_METALFX: Breath of the Wild NS2 (EDITION_OWN_IS_2K,
   where OUTPUT_MODE_OFF / _METALFX are the game's own 2560x1440). Append new modes so old graphics-output.txt values
   keep their meaning. */
enum { OUTPUT_MODE_OFF, OUTPUT_MODE_METALFX, OUTPUT_MODE_NATIVE, OUTPUT_MODE_NATIVE_METALFX, OUTPUT_MODE_720P, OUTPUT_MODE_NATIVE_4K, OUTPUT_MODE_NATIVE_5K, OUTPUT_MODE_NATIVE_4K_METALFX, OUTPUT_MODE_NATIVE_6K, OUTPUT_MODE_720P_METALFX, OUTPUT_MODE_4K_TO_5K_METALFX, OUTPUT_MODE_1080P, OUTPUT_MODE_1080P_METALFX };
enum { OUTPUT_MODE_LAST = OUTPUT_MODE_1080P_METALFX };
int runtime_output_modes(void);
int runtime_output_mode(void);
int runtime_output_mode_set(int mode);                  /* returns 0 where that mode is not offered */
int runtime_output_canvas_set(unsigned w,unsigned h);    /* 自适应窗口分辨率: the canvas at w x h, MetalFX off; 0 where it cannot */
int runtime_output_canvas_max(unsigned *w,unsigned *h);  /* the largest canvas runtime_output_canvas_set takes now; 0 where none */
int runtime_output_native(int mode, unsigned *w, unsigned *h);   /* the canvas of OUTPUT_MODE_NATIVE / _NATIVE_METALFX / _NATIVE_4K; 0 when not offered */
uint64_t runtime_output_size_current(void);              /* configured canvas: width in low 32 bits, height in high 32 bits */
int runtime_output_size_set(unsigned w,unsigned h);       /* NS2: queue the native game-thread display rebuild */
void runtime_warm_progress(uint64_t done,uint64_t total,uint64_t shaders,uint64_t shader_total,uint64_t pipelines,uint64_t pipeline_total);
void runtime_warm_done(void);
void runtime_warm_title(void);   /* nvn_mtl.m warm_start: the title may be seen now, the rest of the warm-up behind it or done */
void runtime_audio_hold(int on);   /* audio_mixer.c: silent output while the first frame waits for the warm-up */
void runtime_game_slot_acquire(const char *mode);   /* runtime/game_slot.c: one game at a time */
void *runtime_front_override(const char *name);
int runtime_front_focus(void);
void runtime_front_hdr_toggle(void);   /* Mac key 8: HDR / EDR, TOTK 1.4.3 and BotW 1.9.0 only */
void runtime_settings_page(int page);   /* tests (input file "settings <page>"): the panel opened on a page, -1 closed (frontend.m; nothing on the phone) */
void runtime_settings_press(int n);   /* tests (input file "settings press <n>"): the open page's controller target n pressed (frontend.m; nothing on the phone) */
void runtime_settings_toggle(void);   /* key 1 (runtime/input.c): the settings panel opens or closes (frontend.m; nothing on the phone) */
void fps_overlay_set_hud_mode(int mode);   /* gfx/nvn/fps_overlay.h HUD_MODE_*: the panel's overlay choice */
int fps_overlay_hud_mode(void);
int fps_overlay_full_hud(void);
int runtime_aspect_set_ratio(float r);   /* the settings panel (aspect_patch.h; game_patches_botw.c): 16:9, 16:10, 21:9, 32:9 ...; 0 where unavailable */
float runtime_aspect_ratio(void);        /* the ratio picked (16:9 = the game's own); 0 where the shape cannot be changed */
float runtime_aspect_start(void);        /* TOTK_ASPECT's ratio, 0 without it (the panel offers it too) */
void runtime_aspect_view(double w, double h);   /* frontend.m: the window's drawable size, which key 4 follows */
float runtime_aspect_now(void);     /* the ratio in force, 0 = the game's own 16:9 */
void runtime_aspect_fullscreen(int on);   /* frontend.m: the window entered / left full screen (Auto follows the screen only then) */
int runtime_aspect_set_auto(void);        /* the settings panel's Auto; 0 where unavailable */
int runtime_aspect_auto(void);            /* Auto is in force */
int runtime_aspect_auto_available(void);  /* the panel offers Auto (Tears of the Kingdom on the Mac) */
void runtime_front_resize_aspect(double ratio);   /* Mac: resize the window to a selected picture ratio */
int hud_compact(void);   /* gfx/nvn/fps_overlay.c: the overlay lines go to the window's corner panel (TOTK_HUD=corners: in the picture) */
int hud_snapshot(int line, char *out, size_t n, int *highlight);   /* line: fps_overlay.h HUD_* (drawn in HUD_ORDER); 0 = not published */

void *runtime_account_override(const char *name);

void runtime_gfx_probe(int negative);
void runtime_shader_seed(const char *corpus, const char *list);   /* nvn_mtl.m: seed-shaders mode (list: the shared shader list, or NULL) */
void runtime_vpool_probe(void);

void runtime_memory_probe(void);

void runtime_input_key(unsigned code,int down);   /* a window key: the player's layout (runtime/keyboard_map.h) */
void runtime_input_mouse(int button,int down);    /* runtime/gamepad.m, mouse mode: a mouse button through the same layout */
void runtime_keyboard_capture(int on);   /* iOS only (runtime/gamepad.m, TARGET_OS_IPHONE): a UIKit text field takes the hardware keyboard; it must not also drive the game */
void runtime_input_clear(void);
void runtime_input_clear_window(void);   /* focus loss: release window keys/mouse, keep physical controller input */
uint64_t runtime_keyboard_buttons(void);   /* runtime/input.c: the Switch buttons the held keys drive now (no lock) */
struct KeyMap;   /* runtime/keyboard_map.h */
void runtime_keymap_get(struct KeyMap *out);       /* runtime/input.c: the keyboard and mouse layout in force */
void runtime_keymap_set(const struct KeyMap *map); /* in force at once, saved in keyboard.txt (the settings panel) */
void runtime_keymap_reset(void);                   /* the default layout, keyboard.txt removed */
int runtime_graphics_initialized(void);   /* nv::InitializeGraphics has run on the host (runtime/gfx_bridge.c) */
void *runtime_ns2_override(const char *name);
void *runtime_offline_override(const char *name);   /* runtime/offline_host.c: nifm and the console identity of an offline host (GAME_NS2) */
void *runtime_ns2_codec_override(const char *name);
void *runtime_ns2_audio_out_override(const char *name);
void *runtime_ns2_opus_ms_override(const char *name);   /* nn::codec Opus multistream (runtime/ns2_opus_ms.c, GAME_NS2) */   /* nn::audio AudioOut (runtime/ns2_audio_out.c, GAME_NS2) */   /* nn::codec video and sync point events (runtime/ns2_codec.c, GAME_NS2) */   /* Switch 2 SDK calls (runtime/ns2_host.c, GAME_NS2 builds only) */
int runtime_handheld_mode(void);   /* TOTK_OPERATION_MODE=handheld (runtime/services.c) */
int runtime_amiibo_count(void);              /* runtime/amiibo_reader.h (RUNTIME_AMIIBO): the virtual reader's figures */
const char *runtime_amiibo_name(int index);
int runtime_amiibo_current(void);            /* the figure on the reader or waiting for the next scan, -1 none */
void runtime_amiibo_place(int index);        /* main thread: put a figure on the reader for one scan, -1 lifts it */
void runtime_front_amiibo_key(int code);     /* runtime/amiibo_picker.h: a test's key press in the open picker; any thread */
void runtime_front_amiibo_picker(int show);  /* runtime/amiibo_picker.h (RUNTIME_AMIIBO): the picker follows the game's scan; any thread */
void *runtime_input_override(const char *name);
typedef struct { uint64_t buttons; int32_t lx,ly,rx,ry; int connected; } RuntimeGamepadState;
void runtime_gamepad_start(void);
int runtime_gamepad_background_enabled(void);   /* Mac: saved opt-in; default off */
void runtime_gamepad_background_set(int on);    /* main thread: apply and save */
void runtime_gamepad_focus(int on);             /* Mac window focus, independent of the guest's focus state */
void runtime_gamepad_switch_left(void *controller, int x, int y);
void runtime_gamepad_switch_right(void *controller, int x, int y);
void runtime_gamepad_read(RuntimeGamepadState *out);
extern int (*runtime_vr_pad)(int plain, uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry);   /* zeldaVR: set by gfx/nvn/totk_vr.m while VR runs (the Quest 3 controllers) */
/* Mac software keyboard: exclusive controller capture; UI reads physical positions (controller_map.h),
   independent of gameplay remaps. Main-thread only. Closing waits for release before gameplay resumes. */
void runtime_gamepad_text_capture(int on);
void runtime_gamepad_text_read(RuntimeGamepadState *out);
int runtime_gamepad_game_input(void);   /* any thread: 1 while the game gets the controllers (no capture, nor its release wait) */
/* macOS opts in; the controller's settings button (L3 + R3 together, or the one picked in the key bindings) is latched
   independently of guest polling. */
void runtime_gamepad_settings_enable(int enabled);
int runtime_gamepad_settings_requested(void);
int runtime_gamepad_settings_button(void);               /* -1: L3 + R3 together, -2: off; else the physical button (controller_map.h) */
void runtime_gamepad_settings_button_set(int physical);   /* the key bindings; saved in controller-settings.txt (-1 default, -2 "none") */
int runtime_gamepad_screenshot_button(void);               /* the button held 3 s for a screenshot (controller_map.h), -1 none */
void runtime_gamepad_screenshot_button_set(int physical); /* the key bindings; saved in controller-screenshot.txt (none: "none"), the touchpad the default */
/* Forget held buttons and sticks: macOS stops delivering controller events (including releases) while the app is in
   the background, so a button held at focus loss would otherwise stay pressed for the game. */
void runtime_gamepad_clear(void);
int runtime_gamepad_type_set(int type);     /* runtime/gamepad.m: the settings panel's controller type (gamepad_layout.h GAMEPAD_TYPE_*), saved; returns the type in force */
int runtime_gamepad_type(int *detected);    /* runtime/gamepad.m, main thread: the picked type; *detected = auto's guess for the connected controller, -1 none */
int runtime_gamepad_battery_percent(void);  /* runtime/gamepad.m, main thread: the first controller's battery as a whole percent, -1 none or unknown */
void runtime_gamepad_hid_battery(int left, int percent);   /* runtime/gamepad.m, any thread: a Switch controller's battery read from its HID reports (left: a paired set's left Joy-Con), -1 none */
int runtime_gamepad_battery_left_percent(void);  /* runtime/gamepad.m: a paired Joy-Con set's left one, -1 none; the percent above is then the right one */
int runtime_setting_word(const char *name, char *word, size_t size);   /* runtime/gamepad.m: a one-word setting file next to controls.txt; 1 read, 0 none */
int runtime_texture_pack_active(void);   /* Mac TOTK: explicit TOTK_TEXTURE_PACK=1, frozen before guest memory is reserved */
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
#define RUNTIME_L2_DEADZONE 10               /* L2 (ZL, the lock-on) ignores this much of its travel, in percent, until the player picks */
int runtime_l2_deadzone(void);               /* runtime/gamepad_core.h: the dead zone in force, 0-50; 0 is off */
int runtime_l2_deadzone_locked(void);        /* TOTK_L2_DEADZONE decides (the panel's row greyed out) */
void runtime_l2_deadzone_set(int percent);   /* the settings panel's row: at once, saved in l2-deadzone.txt */
int runtime_mouse_set(int on);              /* runtime/gamepad.m: the settings panel's mouse mode, saved; returns it */
int runtime_mouse_enabled(void);
void runtime_mouse_set_hook(void (*hook)(void));   /* the window (frontend.m): mouse mode changed, on the main queue */
void runtime_mouse_move(double dx, double dy);      /* points, AppKit's deltaX / deltaY (down positive) */
void runtime_mouse_button(int button, int down);    /* main thread; 0 left, 1 right, 2 middle, 3 and 4 the side buttons */
void runtime_mouse_release(void);                   /* main thread: buttons up, stick centred */
#if (defined(GAME_BOTW190) || defined(GAME_BOTW2)) && TARGET_OS_OSX
int runtime_botw_mouse_camera_active(void) __attribute__((weak_import));         /* botw_mouse_camera.h: direct camera input active */
int runtime_botw_mouse_camera_move(double dx, double dy, int sensitivity, int invert_y) __attribute__((weak_import));
void runtime_botw_mouse_camera_reset(void) __attribute__((weak_import));
#endif
#if defined(GAME_TOTK2) && TARGET_OS_OSX
int runtime_tk2_mouse_camera_active(void) __attribute__((weak_import));         /* tk2_mouse_camera.h: direct camera input active */
int runtime_tk2_mouse_camera_move(double dx, double dy, int sensitivity, int invert_y) __attribute__((weak_import));
void runtime_tk2_mouse_camera_reset(void) __attribute__((weak_import));
#endif
/* The controller's capture button (runtime/gamepad.m): the Share button of a controller GameController reports, or bit 5 of
   a Switch controller's 0x30 HID report (a Pro Controller's square button below the D-pad). The hook is called once per
   press, on the main queue; the window (frontend.m) sets it to save a picture of the game's next frame (runtime/screenshot.h). */
void runtime_capture_set_hook(void (*hook)(void));
void runtime_capture_press(void) __attribute__((weak));   /* gamepad.m (weak: probes that link input.c alone): the capture button pressed once (the input file's "capture") */
void runtime_gamepad_switch_capture(void *controller, int pressed);   /* Switch 0x30 report: 1 while the button is down (any queue) */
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
/* The settings panel's DualSense haptics switch (runtime/dualsense_haptics.h, main queue): the game's HD rumble on the grips of a
   DualSense on a cable instead of through Core Haptics. Locked when TOTK_DUALSENSE_HAPTICS is set; choosing saves
   dualsense-haptics.txt and acts at once. */
int runtime_haptics_available(void);
int runtime_haptics_locked(void);
int runtime_haptics_choice(void);
void runtime_haptics_choose(int on);
/* The settings panel's switch for the rumble of Link's moves (runtime/feedback_game.h, main queue): Tears of the Kingdom 1.4.3
   only. Locked when TOTK_LINK_RUMBLE is set; choosing saves link-rumble.txt and acts at once. */
int runtime_moves_available(void);
int runtime_moves_locked(void);
int runtime_moves_choice(void);
void runtime_moves_choose(int on);
void runtime_rumble_set(unsigned side, float amp_low, float freq_low, float amp_high, float freq_high);   /* side 0 left, 1 right */
/* Optional arrow repeat (MIT PR #1632, @baromas): TOTK 1.4.3 (NS1 and NS2) on Mac, off until explicitly chosen.
   text_padding_v143.h and tk2_patches.h each reserve 288 bytes for the installer's stub; other builds are inert. */
int runtime_front_game_input(void);   /* focused Mac window, with no settings/text capture */
int runtime_auto_attach_available(void);
int runtime_auto_attach_choice(void);
int runtime_auto_attach_locked(void);
void runtime_auto_attach_choose(int on);
uint64_t runtime_auto_attach_input(uint64_t buttons);
void runtime_auto_attach_install(Module *m, uint64_t stub);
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
int runtime_motion_controller_live(void);   /* a controller with motion is attached now */
int runtime_tilt_available(void);   /* runtime/gamepad.m: tilt mode (LB + LT, runtime/gyro_tilt.h) is built into this game */
int runtime_tilt_allowed(void);     /* runtime/gamepad.m: canonical runtime & UI predicate (six-axis, TOTK_GYRO_EMU, controller gyro) */
int runtime_tilt_active(void);      /* runtime/gamepad.m: tilt mode owns the sticks */
int runtime_tilt_speed(void);       /* the settings panel's tilt rows: 60, 90, 180 or 360 degrees a second, saved in tilt.txt */
void runtime_tilt_speed_set(int speed);
int runtime_tilt_invert(void);      /* the stick axes reversed: TILT_INVERT_* bits (runtime/gyro_tilt.h), 0 none */
void runtime_tilt_invert_set(int invert);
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
void runtime_feedback_quiet(void);   /* focus lost: stop rumbling */
/* Guest execution pause barrier, monotonic clock & NS2 AudioOut pause (threads.c, loader.c, ns2_audio_out.c) */
int runtime_threads_pause(uint64_t timeout_ns);
void runtime_threads_resume(void);
int runtime_threads_is_paused(void);
uint64_t runtime_guest_time_ns(void);
void runtime_guest_time_pause(void);
void runtime_guest_time_resume(void);
void runtime_ns2_audio_out_pause(int on);
#ifdef __OBJC__
@class GCController;
void runtime_feedback_attach(GCController *controller);
void runtime_feedback_active(void);   /* the app became active: manual-activation controllers need their sensors on again */
void runtime_feedback_detach(GCController *controller);
#endif
