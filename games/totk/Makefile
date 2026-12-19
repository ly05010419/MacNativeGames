GAME_DEFINE := -DGAME_TOTK_RT=1   # names this folder: one runtime here builds TotK, BotW, Bananza and Pokopia; every compile carries it (tests/test_game_define.py)
GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m) \
           $(wildcard zeldaVR/gfx/*.c zeldaVR/gfx/*.m)   # zeldaVR: the VR modules (off unless TOTK_VR_CONTROL is set)
GFX_OBJECTS := $(addprefix build/gfx/,$(addsuffix .o,$(GFX_SRC)))
NATIVE_OPT ?= -O2
# The game binaries' own bundle id (runtime/game_info.plist, in __TEXT,__info_plist): Metal's archive builder then works
# in a cache folder of theirs, never in the one shared by programs without an id, also when a binary runs outside the app
# (the build's pipeline-archive mode). Only that folder is cleaned (totk_pipeline_archive_folders.h).
GAME_INFO := -Wl,-sectcreate,__TEXT,__info_plist,runtime/game_info.plist
GFX_FLAGS := -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn/include -Iruntime

# opus and libvpx: build_app.py passes these (codec_libraries); a make by hand asks the repository's tools/deps, which
# makes them once per Mac from pinned sources (no Homebrew).
OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))

PY := .venv/bin/python
# GPU work outside build/totk-native waits for the game slot too (the game binary takes it itself): one game or GPU
# probe at a time, see scripts/dev/game_slot.py. TOTK_SLOT_OWNER (claude, codex ...) names who is waiting.
GAME_SLOT_RUN = python3 scripts/dev/game_slot.py run --no-retry --purpose "make $@" --
ROM ?= ../TOTK [0100F2C0115B6000][v0].xci
KEYS ?= $(HOME)/Library/Application Support/Ryujinx/system/prod.keys

.PHONY: help dependencies extract modules probe probe-call rewrite-sdk rewrite-main verify test-call-window
help:
	@echo 'targets: dependencies extract modules probe probe-call rewrite-sdk rewrite-main verify test-call-window'
	@echo 'probe executes two original leaf functions; no game entry is executed.'

dependencies:
	@test -x "$(PY)" || python3 -m venv .venv
	"$(PY)" -m pip install -r requirements.txt

extract:
	"$(PY)" scripts/extract_exefs.py "$(ROM)" --keys "$(KEYS)" --output extracted/v0/exefs

modules:
	"$(PY)" scripts/prepare_modules.py extracted/v0/exefs --output extracted/v0/elf
	"$(PY)" scripts/map_dependencies.py extracted/v0/elf --output analysis/dependency-map.json > analysis/dependency-summary.json

build/native_leaf_probe: scripts/native_leaf_probe.c
	mkdir -p build
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror "$<" -o "$@"

probe: build/native_leaf_probe
	build/native_leaf_probe extracted/v0/elf/main.elf > analysis/native-leaf-probe.json
	@cat analysis/native-leaf-probe.json

rewrite-sdk:
	@mkdir -p rewritten/v0
	DM_RULESET=native DM_PRIVATE_GATES=0 "$(PY)" third_party/d2r/patch_nso.py extracted/v0/exefs/sdk rewritten/v0 sdk
	DM_RULESET=native DM_PRIVATE_GATES=0 "$(PY)" third_party/d2r/patch_nso.py extracted/v0/exefs/subsdk0 rewritten/v0 subsdk0

rewrite-main:
	@mkdir -p rewritten/v0
	DM_RULESET=native DM_PRIVATE_GATES=0 "$(PY)" third_party/d2r/patch_nso.py extracted/v0/exefs/main rewritten/v0 main

build/native_call_probe: scripts/native_call_probe.c
	mkdir -p build
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror "$<" -o "$@"

build/native-call-fixture.bin: scripts/emit_native_call_fixture.py third_party/d2r/call_window.py
	mkdir -p build
	"$(PY)" scripts/emit_native_call_fixture.py "$@"

probe-call: build/native_call_probe build/native-call-fixture.bin
	build/native_call_probe build/native-call-fixture.bin > analysis/native-call-probe.json
	@cat analysis/native-call-probe.json

test-call-window:
	"$(PY)" scripts/test_call_window.py

verify:
	"$(PY)" scripts/verify_rewrites.py

# The game data folder (runtime/game_data.h): what the runtime reads from the player's own files at start (module tables,
# RomFS / add-on content / shared-font sizes and hashes). The game binaries below are built from this repository alone and
# hold nothing of the game, so one can replace another in an app without its game files (update_runtime.py):
# make binary-<version> builds only them, game-data-<version> only this folder, runtime-<version> both.
# $(1) the version, $(2) its validation report (scripts/verify_rewrites.py)
define GAME_DATA
.PHONY: game-data-$(1)
build/game-data/$(1)/runtime-tables.bin: scripts/prepare_runtime.py $(2) rewritten/$(1)/build_src.sha256
	"$$(PY)" scripts/prepare_runtime.py --version $(1)
build/game-data/$(1)/rewriter.txt: build/game-data/$(1)/runtime-tables.bin
	@test -f $$@ || "$$(PY)" scripts/prepare_runtime.py --version $(1)
build/game-data/$(1)/process.txt: build/game-data/$(1)/runtime-tables.bin
	@test -f $$@ || "$$(PY)" scripts/prepare_runtime.py --version $(1)
build/game-data/$(1)/romfs-config.txt: scripts/prepare_romfs_backend.py extracted/$(1)/romfs/index.json
	"$$(PY)" scripts/prepare_romfs_backend.py --version $(1)
build/game-data/$(1)/shared-fonts.txt: scripts/prepare_shared_fonts.py extracted/firmware/shared-fonts/manifest.json
	"$$(PY)" scripts/prepare_shared_fonts.py --version $(1)
game-data-$(1): build/game-data/$(1)/runtime-tables.bin build/game-data/$(1)/rewriter.txt build/game-data/$(1)/process.txt build/game-data/$(1)/romfs-config.txt build/game-data/$(1)/shared-fonts.txt
endef
$(eval $(call GAME_DATA,v0,analysis/phase12-validation.json))
$(eval $(call GAME_DATA,v121,analysis/v121-port/phase12-validation.json))
$(eval $(call GAME_DATA,v143,analysis/v143-port/phase12-validation.json))
$(eval $(call GAME_DATA,botw160,analysis/botw160-port/phase12-validation.json))
$(eval $(call GAME_DATA,botw190,analysis/botw190-port/phase12-validation.json))
$(eval $(call GAME_DATA,dkb,analysis/dkb-port/phase12-validation.json))
$(eval $(call GAME_DATA,pkp,analysis/pkp-port/phase12-validation.json))
$(eval $(call GAME_DATA,tk2,analysis/tk2-port/phase12-validation.json))
$(eval $(call GAME_DATA,bw2,analysis/bw2-port/phase12-validation.json))
$(eval $(call GAME_DATA,splr,analysis/splr-port/phase12-validation.json))

.PHONY: runtime binary probe-loader boot

# The Atmosphère cheat interpreter (runtime/cheat_vm.c, from PR #22 by joevans): its own program, no game.
probe-cheat-vm:
	mkdir -p build/tests
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -Iruntime tests/cheats/probe.c runtime/cheat_vm.c -o build/tests/cheat_vm_probe
	build/tests/cheat_vm_probe

# The cheat engine (runtime/cheats.c) on a made-up main, built as BotW 1.9.0: a cheat whose stores leave main's image or
# whose branch leaves main's code is refused before it runs (crash reports 10 and 11, 2026-12-14).
probe-cheat-engine:
	mkdir -p build/tests
	xcrun clang $(GAME_DEFINE) -DGAME_BOTW190=1 -std=c11 -O1 -g -Wall -Wextra -Werror -Iruntime tests/cheats/engine_probe.c runtime/cheat_vm.c -o build/tests/cheat_engine_probe
	build/tests/cheat_engine_probe

# The app's own cheats (runtime/cheats_mng.h) run by that interpreter on a copy of 1.4.3's memory layout, then the NS2 Edition's.
probe-mng-cheats:
	mkdir -p build/tests
	xcrun clang -std=c11 -O1 -g -Wall -Wextra -Werror -Iruntime tests/cheats/mng_probe.c runtime/cheat_vm.c -o build/tests/mng_cheats_probe
	build/tests/mng_cheats_probe
	xcrun clang -std=c11 -O1 -g -Wall -Wextra -Werror -DGAME_TOTK2=1 -Iruntime tests/cheats/mng_probe.c runtime/cheat_vm.c -o build/tests/mng_cheats_probe_tk2
	build/tests/mng_cheats_probe_tk2

# The game binary and its launcher run on macOS 26 whatever SDK builds them: with no minimum, clang and ld take the
# SDK's version (Launcher 1.1.5, made on macOS 27, carried runtimes of minos 27.2 that macOS 26 refused, #2395). Set only on
# these targets (make passes it to what they are made of): the translator and spirv-cross targets keep their own flags.
build/totk-native: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework IOSurface -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -o "$@"

# Both warm-up lists come from the one shared shader list (docs/shader-list.md): pso_title.tsv is what the title screen,
# its menu and the save list use, the only list the first frame waits for (nvn_mtl.m warm_start); pso_manifest.tsv the rest.
# Each game has its own list: SHADER_LIST names it (Breath of the Wild's is games/botw/assets/shader_list.tsv; the
# botw160 targets default to it, build_app.py passes it).
SHADER_LIST ?= assets/shader_list.tsv
build/pso_manifest.tsv: $(SHADER_LIST) scripts/shader_list.py
	@mkdir -p build
	"$(PY)" scripts/shader_list.py export $(SHADER_LIST) build/pso_manifest.tsv build/pso_title.tsv
build/pso_title.tsv: build/pso_manifest.tsv

binary: build/totk-native build/pso_manifest.tsv build/pso_title.tsv
runtime: binary game-data-v0

probe-loader: runtime
	"$(PY)" scripts/verify_loader.py

boot: runtime
	build/totk-native rewritten/v0 boot

.PHONY: probe-romfs verify-boot romfs-patches
# Text entry with the Mac keyboard (nn::swkbd::ShowKeyboard, runtime/swkbd_host.c): the guest SDK builds the arguments and the
# call goes through main's own PLT stub; answers come from TOTK_SWKBD_ANSWER (no window). Negative control 22 ignores the
# game's maximum length and must fail.
# A window close in the middle of a save waits for it (runtime/fs_host.c runtime_fs_save_busy, runtime/frontend.m).
# Negative control 23: commit does not end the save, must fail.
# The negative controls are a test's runs (TOTK_SLOT_OWNER): their crash files are not sent (error_reports.py).
probe-save: runtime
	build/totk-native rewritten/v0 probe-save > analysis/native-probe-save.json
	@cat analysis/native-probe-save.json
	@if TOTK_PROBE_NEGATIVE=23 TOTK_SLOT_OWNER=make-probe build/totk-native rewritten/v0 probe-save > /dev/null 2>&1; then echo "save negative control passed unexpectedly"; exit 1; else echo "save negative control (commit does not end the save) failed as expected"; fi

probe-swkbd: runtime
	build/totk-native rewritten/v0 probe-swkbd > analysis/native-probe-swkbd.json
	@cat analysis/native-probe-swkbd.json
	@if TOTK_PROBE_NEGATIVE=22 TOTK_SLOT_OWNER=make-probe build/totk-native rewritten/v0 probe-swkbd > /dev/null 2>&1; then echo "swkbd negative control passed unexpectedly"; exit 1; else echo "swkbd negative control (maximum length ignored) failed as expected"; fi

probe-romfs: runtime
	"$(PY)" scripts/verify_romfs.py
# RomFS overlays served in place of the originals (runtime/romfs.c): quick-menu background capture timing at 60 fps, and the
# HeapDef sizes a true-2K output needs (TOTK_OUTPUT_RES; other sizes: make romfs-patches OUTPUT_RES=<w>x<h>).
OUTPUT_RES ?= 2560x1440
romfs-patches:
	"$(PY)" scripts/make_romfs_patches.py
	"$(PY)" scripts/make_output_res_overlay.py $(OUTPUT_RES)

verify-boot: runtime
	"$(PY)" scripts/verify_boot.py



GFX_HEADERS := $(wildcard runtime/input_prompts.h runtime/prompt_bindings.h runtime/keyboard_map.h runtime/controller_map.h third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/*.inc third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h third_party/smaa/*.h zeldaVR/gfx/*.h zeldaVR/runtime/*.h)

build/gfx/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -c "$<" -o "$@"

.PHONY: verify-shaders probe-thread probe-system-event
verify-shaders:
	"$(PY)" scripts/verify_shader_compilation.py

build/thread-probe: scripts/thread_probe.c runtime/threads.c runtime/thread_compat.h runtime/thread_enter.S
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -Ithird_party/d2r_gfx/gfx/nvn/include scripts/thread_probe.c runtime/threads.c runtime/thread_enter.S -o "$@"

probe-thread: build/thread-probe
	build/thread-probe > analysis/thread-probe.json
	@cat analysis/thread-probe.json

# CPU only, against the real threads.c: SystemEvent bindings end with their write handle, a signal wakes only the waiters of
# the signalled object, SignalToAddress writes mesosphère's value (tests/system_event_bind/probe.c; GAME_BOTW=1 for BotW's build)
build/system-event-probe: tests/system_event_bind/probe.c runtime/threads.c runtime/thread_enter.S
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror $(if $(GAME_BOTW),-DGAME_BOTW=1) -Ithird_party/d2r_gfx/gfx/nvn/include tests/system_event_bind/probe.c runtime/threads.c runtime/thread_enter.S -o "$@"

probe-system-event: build/system-event-probe
	build/system-event-probe | tee analysis/system-event-probe.log

.PHONY: probe-account probe-gfx
probe-account:
	"$(PY)" scripts/verify_account.py

probe-gfx: runtime
	"$(PY)" scripts/verify_gfx.py

.PHONY: probe-gpu-vr-ui-layout probe-gpu-visibility probe-gpu-pool-retire probe-gpu-tex-slots probe-gpu-arg-epoch probe-gpu-vertex-streams probe-gpu-vin probe-gpu-fout probe-gpu-pipeline-archive probe-gpu-widen probe-gpu-blockrt probe-gpu-midclear probe-gpu-winding probe-gpu-tile probe-gpu-depth-output probe-gpu-srgb-view probe-gpu-ds-clear probe-gpu-ub-rename probe-gpu-ubo-snapshot probe-gpu-upload-batch probe-gpu-storage-view probe-gpu-linear-rt probe-gpu-texture-retire probe-gpu-texels-region probe-gpu-layer-merge probe-gpu-cube-merge probe-gpu-compressed-alias probe-gpu-reg-follow probe-gpu-drv-c0 probe-gpu-dispatch-chain probe-gpu-copy-alias
# GPU paths isolated after a kernel panic: each probe runs alone, under the Metal API validation layer.
# They need a version's game code (rewritten/<version>) and game data (build/game-data/<version>), which a checkout
# usually lacks (2026-11-15: they named 1.0.0 only, and this Mac holds 1.4.3). PROBE_VERSION picks the version, else the
# first of v0, v121, v143 whose game code is under PROBE_ROOT. PROBE_ROOT is this folder by default (its game data is
# made by runtime-<version>, as before), or a work folder's copy of games/totk holding both, used as it is through
# TOTK_GAME_DATA: make probe-gpu-drv-c0 PROBE_ROOT=<work>/totk/
PROBE_ROOT ?=
# A version is usable with its game code, and under a named PROBE_ROOT also its game data (a work folder can hold 1.0.0's
# code without its data: 2026-11-15 on this Mac).
PROBE_HAS = $(and $(wildcard $(PROBE_ROOT)rewritten/$(1)/main.patched.bin),$(if $(PROBE_ROOT),$(wildcard $(PROBE_ROOT)build/game-data/$(1)/runtime-tables.bin),here))
PROBE_VERSION ?= $(firstword $(foreach v,v0 v121 v143,$(if $(call PROBE_HAS,$(v)),$(v))))
PROBE_BIN = build/totk-native$(if $(filter-out v0,$(PROBE_VERSION)),-$(PROBE_VERSION))
PROBE_NEEDS = $(if $(PROBE_ROOT),$(PROBE_BIN),runtime$(if $(filter-out v0,$(PROBE_VERSION)),-$(PROBE_VERSION)))
# Checked while the Makefile is read, so nothing starts building (make -j ran the build beside a checking recipe).
ifneq ($(filter probe-gpu-%,$(MAKECMDGOALS)),)
ifeq ($(filter v0 v121 v143,$(PROBE_VERSION)),)
$(error GPU probes need a version's game code$(if $(PROBE_ROOT), and game data): none of v0, v121, v143 under '$(or $(PROBE_ROOT),.)' (PROBE_VERSION='$(PROBE_VERSION)'); name a work folder with PROBE_ROOT=<work>/totk/)
endif
ifneq ($(PROBE_ROOT),)
ifeq ($(wildcard $(PROBE_ROOT)build/game-data/$(PROBE_VERSION)/runtime-tables.bin),)
$(error GPU probes: no game data at $(PROBE_ROOT)build/game-data/$(PROBE_VERSION)/runtime-tables.bin)
endif
endif
$(info GPU probe: $(PROBE_VERSION), $(PROBE_BIN), game code $(PROBE_ROOT)rewritten/$(PROBE_VERSION))
endif
.PHONY: probe-gpu-version
probe-gpu-version:
	@true
probe-gpu-vr-ui-layout probe-gpu-visibility probe-gpu-pool-retire probe-gpu-tex-slots probe-gpu-arg-epoch probe-gpu-vertex-streams probe-gpu-vin probe-gpu-fout probe-gpu-pipeline-archive probe-gpu-widen probe-gpu-blockrt probe-gpu-midclear probe-gpu-winding probe-gpu-tile probe-gpu-depth-output probe-gpu-srgb-view probe-gpu-ds-clear probe-gpu-ub-rename probe-gpu-ubo-snapshot probe-gpu-upload-batch probe-gpu-storage-view probe-gpu-linear-rt probe-gpu-texture-retire probe-gpu-texels-region probe-gpu-layer-merge probe-gpu-cube-merge probe-gpu-compressed-alias probe-gpu-reg-follow probe-gpu-drv-c0 probe-gpu-dispatch-chain probe-gpu-copy-alias: probe-gpu-version $(if $(filter v0 v121 v143,$(PROBE_VERSION)),$(PROBE_NEEDS))
	@mkdir -p analysis
	MTL_DEBUG_LAYER=1 MTL_DEBUG_LAYER_ERROR_MODE=assert TOTK_HEADLESS=1 $(if $(PROBE_ROOT),TOTK_GAME_DATA="$(PROBE_ROOT)build/game-data/$(PROBE_VERSION)") $(PROBE_BIN) "$(PROBE_ROOT)rewritten/$(PROBE_VERSION)" $@ > analysis/native-$@.json
	cat analysis/native-$@.json
.PHONY: desktop-launcher
# One desktop alias opens the packaged app, with its standard user-data folder.
DESKTOP_APP ?= $(HOME)/Desktop/Tears of the Kingdom  Mac.app
DESKTOP_TARGET ?= ../../out/Tears of the Kingdom.app
desktop-launcher:
	"$(PY)" tools/install_desktop_entry.py --app "$(DESKTOP_TARGET)" --desktop "$(DESKTOP_APP)"
.PHONY: probe-fps60 probe-realtime probe-fp64-fallback probe-fps-overlay
# 60 FPS: emulate the patched present-interval controller (main+0x8f6bec) against the shipping one.
probe-fps60:
	"$(PY)" scripts/verify_fps60_patch.py > analysis/native-probe-fps60.json; status=$$?; tail -c 400 analysis/native-probe-fps60.json; exit $$status
probe-realtime:
	"$(PY)" scripts/verify_realtime_patch.py
probe-fp64-fallback:
	python3 scripts/verify_fp64_fallback.py
.PHONY: probe-vertex-i2f
probe-vertex-i2f:
	xcrun clang $(GAME_DEFINE) -fobjc-arc tests/vertex_i2f/probe.m -framework Metal -framework Foundation -o build/vertex-i2f-probe
	$(GAME_SLOT_RUN) build/vertex-i2f-probe
.PHONY: clock-ocr-tool
# build/read-game-clock reads the in-game clock from a screenshot (scripts/verify_running_clock.py runs it).
clock-ocr-tool:
	xcrun clang $(GAME_DEFINE) -fobjc-arc scripts/diag/read_game_clock.m -framework Foundation -framework Vision -framework ImageIO -framework CoreGraphics -o build/read-game-clock
# On-screen FPS counter: glyph pixels, bounds and present-rate measurement (CPU only).
probe-fps-overlay:
	@mkdir -p build/tests
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -Ithird_party/d2r_gfx/gfx/nvn tests/fps_overlay/probe.c third_party/d2r_gfx/gfx/nvn/fps_overlay.c third_party/d2r_gfx/gfx/nvn/totk_sysload.c -framework IOKit -framework CoreFoundation -framework CoreGraphics -framework CoreText -o build/tests/fps_overlay_probe
	build/tests/fps_overlay_probe
# The leaderboard's frame-rate record (fps_board.c): average, median, 1% low, highest, interpolated frames.
.PHONY: probe-fps-board
probe-fps-board:
	@mkdir -p build/tests
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -Ithird_party/d2r_gfx/gfx/nvn tests/fps_board/probe.c third_party/d2r_gfx/gfx/nvn/fps_board.c -o build/tests/fps_board_probe
	build/tests/fps_board_probe
# VR (TOTK_VR_CONTROL): the BasaltVR control-socket client against a stand-in streamer; the same tool serves a running
# game for tests without a headset (zeldaVR/tests/fake_headset.c: serve <control file> [seconds] [png prefix] [yaw deg/s]).
.PHONY: probe-vr-link
build/tests/vr_fake_headset: zeldaVR/tests/fake_headset.c zeldaVR/gfx/totk_vr_link.c zeldaVR/gfx/totk_vr_link.h
	@mkdir -p build/tests
	xcrun clang $(GAME_DEFINE) -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-four-char-constants zeldaVR/tests/fake_headset.c zeldaVR/gfx/totk_vr_link.c -framework IOSurface -framework CoreFoundation -framework ApplicationServices -framework ImageIO -o "$@"
probe-vr-link: build/tests/vr_fake_headset
	build/tests/vr_fake_headset selftest
.PHONY: probe-audio
probe-audio: runtime
	build/totk-native rewritten/v0 probe-audio > analysis/native-audio-probe.json
	cat analysis/native-audio-probe.json
	@if TOTK_AUDIO_STOP_RELEASE=0 build/totk-native rewritten/v0 probe-audio > /dev/null 2> analysis/native-audio-probe-stop-negative.log; then echo "audio stop negative control passed unexpectedly"; exit 1; \
	else echo "audio negative control (a stopped voice keeps its queued buffers) failed as expected: $$(grep -o 'audio probe: [^"]*' analysis/native-audio-probe-stop-negative.log | head -1)"; fi
# Breath of the Wild 1.9.0: the same probe in the BOTW binary, with the volume ramps and depop (audio_mixer.c voice_ramp_mix).
.PHONY: probe-audio-botw190
probe-audio-botw190: runtime-botw190
	build/totk-native-botw190 rewritten/botw190 probe-audio > analysis/native-audio-probe-botw190.json
	cat analysis/native-audio-probe-botw190.json
	@if TOTK_AUDIO_RAMP=0 build/totk-native-botw190 rewritten/botw190 probe-audio > /dev/null 2> analysis/native-audio-probe-ramp-negative.log; then echo "audio ramp negative control passed unexpectedly"; exit 1; \
	else echo "audio negative control (volume steps and stops not smoothed) failed as expected: $$(grep -o 'audio probe: [^"]*' analysis/native-audio-probe-ramp-negative.log | head -1)"; fi
.PHONY: probe-vpool
probe-vpool: runtime
	build/totk-native rewritten/v0 probe-vpool > analysis/native-vpool-probe.json
	@cat analysis/native-vpool-probe.json

.PHONY: probe-memory
probe-memory: runtime
	build/totk-native rewritten/v0 probe-memory > analysis/native-memory-probe.json
	@cat analysis/native-memory-probe.json

.PHONY: probe-input
build/input-probe: scripts/input_probe.c runtime/input.c runtime/hid_feedback.c runtime/feedback_settings.h runtime/motion_fusion.c runtime/autoload.c runtime/autoload.h runtime/runtime.h
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -Wall -Wextra -Werror scripts/input_probe.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c -o "$@"
probe-input: build/input-probe
	build/input-probe > analysis/native-input-probe.json
	@cat analysis/native-input-probe.json
	@if TOTK_PROBE_NEGATIVE=20 build/input-probe > /dev/null 2> analysis/native-input-probe-negative.log; then echo "negative control 20 passed: the orientation check cannot see a reference-frame integration"; exit 1; else echo "negative control 20 (reference-frame integration) failed as expected: $$(cat analysis/native-input-probe-negative.log)"; fi

# TOTK_INPUT_FILE (runtime/input.c): lines at start, a line appended in place, the file replaced by a longer copy of the
# list (devicectl device copy to an iPhone) and by a new, shorter list.
.PHONY: probe-input-file
build/input-file-probe: scripts/input_file_probe.c runtime/input.c runtime/hid_feedback.c runtime/feedback_settings.h runtime/motion_fusion.c runtime/autoload.c runtime/autoload.h runtime/runtime.h
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -Wall -Wextra -Werror scripts/input_file_probe.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c -o "$@"
probe-input-file: build/input-file-probe
	build/input-file-probe

# TOTK_AUTOLOAD (runtime/autoload.c) through the production controller state; the last run is the negative control
# (auto-load off while presses are expected) and must fail.
.PHONY: probe-autoload
.PHONY: probe-movie
# Host VP9 movie::Decoder (runtime/movie_host.c) against ffmpeg's own VP9 decode of the blood-moon cutscene, frame by frame.
build/movie-probe: scripts/movie_probe.c runtime/movie_host.c runtime/movie_host.h runtime/runtime.h
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror -I$(VPX_PREFIX)/include scripts/movie_probe.c runtime/movie_host.c $(VPX_PREFIX)/lib/libvpx.a -o "$@"
probe-movie: build/movie-probe
	python3 scripts/movie_probe_inputs.py analysis/movie-probe
	build/movie-probe analysis/movie-probe/frames.ivf analysis/movie-probe/reference.nv12 $$(cat analysis/movie-probe/meta.txt) buffers | tee analysis/movie-probe.json
	build/movie-probe analysis/movie-probe/frames.ivf analysis/movie-probe/reference.nv12 $$(cat analysis/movie-probe/meta.txt) paced | tee -a analysis/movie-probe.json
build/autoload-probe: scripts/autoload_probe.c runtime/autoload.c runtime/autoload.h runtime/input.c runtime/hid_feedback.c runtime/feedback_settings.h runtime/motion_fusion.c runtime/runtime.h
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -Wall -Wextra -Werror scripts/autoload_probe.c runtime/autoload.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c -o "$@"
probe-autoload: build/autoload-probe
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 build/autoload-probe press
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 build/autoload-probe nosave
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 build/autoload-probe key
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 build/autoload-probe pad
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 TOTK_AUTOLOAD_LIMIT_S=1 build/autoload-probe limit
	env -u TOTK_AUTOLOAD build/autoload-probe off
	TOTK_AUTOLOAD=1 TOTK_AUTOLOAD_PERIOD_MS=400 TOTK_INPUT_SCRIPT= build/autoload-probe off
	@if env -u TOTK_AUTOLOAD TOTK_AUTOLOAD_PERIOD_MS=400 build/autoload-probe press 2>/dev/null; then echo "autoload negative control passed unexpectedly"; exit 1; \
	 else echo "autoload negative control (auto-load off, presses expected) failed as expected"; fi

.PHONY: shader-tools
# The pinned Ryujinx shader translator is copied out of the D2R checkout and patched (tools/totk_xlate/patches).
RYU_PINNED := tooling/d2r-mobile/dm/third_party/ryujinx
shader-tools:
	rm -rf build/ryujinx-src && mkdir -p build/ryujinx-src && cp -R $(RYU_PINNED)/. build/ryujinx-src/
	find build/ryujinx-src/src -maxdepth 2 \( -name obj -o -name bin \) -type d -exec rm -rf {} +
	for p in tools/totk_xlate/patches/*.patch; do patch -d build/ryujinx-src -p1 --forward < "$$p" || exit 1; done
	tooling/dotnet/dotnet build tools/totk_xlate/totk_xlate.csproj -c Release -o build/totk_xlate -p:RyuSrc=../../build/ryujinx-src

.PHONY: shader-service
# The runtime shader translation service as one native program (2026-10-17): the patched translator of make shader-tools
# plus tools/totk_xlate/Service.cs, published with NativeAOT. The runtime uses build/shader-service/totk_xlate, the only
# translation service (no Python, no .NET runtime; TOTK_SHADER_XLATE=<program> runs another build of it).
shader-service:
	@test -d build/ryujinx-src || { echo "make shader-tools first (it prepares the patched translator sources)"; exit 1; }
	tooling/dotnet/dotnet publish tools/totk_xlate/totk_xlate.csproj -c Release -r osx-arm64 -p:PublishAot=true \
	  -p:InvariantGlobalization=true -p:RyuSrc=../../build/ryujinx-src -o build/shader-service

.PHONY: graphics-tools
graphics-tools:
	tooling/dotnet/dotnet build tooling/d2r-mobile/dm/gfx/tools/dmsh_xlate/dmsh_xlate.csproj -c Release -o build/dmsh_xlate
	cmake -S tooling/spirv-cross -B build/spirv-cross -DCMAKE_BUILD_TYPE=Release -DSPIRV_CROSS_ENABLE_TESTS=OFF
	cmake --build build/spirv-cross -j 4

.PHONY: probe-metal-semantics
# GPU: Metal behaviours the shader translation relies on (2026-10-15): min / max / clamp / saturate with a NaN operand
# return the other one, safe math keeps NaN * 0 = NaN, a colour attachment the fragment function does not write is kept.
probe-metal-semantics:
	@mkdir -p build analysis
	xcrun clang $(GAME_DEFINE) -fobjc-arc -O1 -Wall -Wextra -Werror tests/metal_semantics/probe.m -framework Metal -framework Foundation -o build/metal-semantics-probe
	$(GAME_SLOT_RUN) build/metal-semantics-probe | tee analysis/metal-semantics-probe.log

.PHONY: probe-bc1astc
# BC1 -> ASTC 4x4 transcoding for GPUs without BC (iPhone A15/A16), checked through Metal's ASTC decoder; CPU and GPU agree.
probe-bc1astc:
	@mkdir -p build
	xcrun clang $(GAME_DEFINE) -fobjc-arc -O1 -Wall -Wextra -Werror -Wno-unused-parameter tests/bc1astc/probe.m third_party/d2r_gfx/gfx/tex/nvn_bc1astc.c -framework Metal -framework Foundation -o build/bc1astc-probe
	build/bc1astc-probe | tee analysis/probe-bc1astc.json

.PHONY: probe-gpu-bctc
# GPU transcoder for GPUs without BC (tex/nvn_bctc.metal): BC2/BC3/BC7 -> ASTC 4x4, BC4/BC5 -> EAC, decoded by Metal and
# compared with bcdec (kernel decoders exact, smooth-block PSNR, dual-plane ASTC on representable blocks).
probe-gpu-bctc:
	@mkdir -p build analysis
	xcrun clang $(GAME_DEFINE) -fobjc-arc -O1 -Wall -Wextra -Werror -Wno-unused-parameter tests/bctc/probe.m -framework Metal -framework Foundation -o build/bctc-probe
	build/bctc-probe | tee analysis/probe-gpu-bctc.json

.PHONY: probe-metalfx-interp
# GPU: MetalFX frame interpolation with synthetic frames of known motion (PSNR against the analytic middle frame): motion
# units and sign, depth / motion smaller than the output, premultiplied UI given apart, Metal 4 encoder, GPU time per
# interpolated frame at several sizes; negative controls with flipped / zero / wrongly scaled motion. Run alone (GPU).
probe-metalfx-interp:
	@mkdir -p build analysis
	xcrun clang $(GAME_DEFINE) -fobjc-arc -O1 -Wall -Wextra -Werror -Wno-unused-parameter tests/metalfx_interp/probe.m -framework Metal -framework MetalFX -framework Foundation -framework CoreGraphics -framework ImageIO -framework UniformTypeIdentifiers -o build/metalfx-interp-probe
	$(GAME_SLOT_RUN) build/metalfx-interp-probe | tee analysis/metalfx-interp-probe.log

.PHONY: probe-dirty-race
# CPU only: dirty-page tracker, "set read-only" racing "unprotect before a host write" (from D2R Mobile ef9b1ff), with a negative control.
probe-dirty-race:
	@mkdir -p build analysis
	xcrun clang $(GAME_DEFINE) -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-function -Ithird_party/d2r_gfx/gfx/nvn tests/dirty_race/probe.c -o build/dirty-race-probe
	build/dirty-race-probe | tee analysis/dirty-race-probe.log

.PHONY: probe-pool-index
# CPU only: memory pool address index vs the old linear scan, with two negative controls and a timing line.
probe-pool-index:
	@mkdir -p build analysis
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror -Ithird_party/d2r_gfx/gfx/nvn tests/pool_index/probe.c -o build/pool-index-probe
	build/pool-index-probe | tee analysis/pool-index-probe.log

.PHONY: probe-reverb
# Reference binaries are local tools, not part of the shipped runtime.
probe-reverb:
	@test -n "$(RYUJINX_AUDIO_REF)" || (echo 'Set RYUJINX_AUDIO_REF to the directory containing Ryujinx.Audio.dll'; exit 2)
	tooling/dotnet/dotnet run --project tests/reverb/Reference.csproj -p:ReferenceRoot="$(RYUJINX_AUDIO_REF)" -- analysis/reverb-reference.bin analysis/limiter-reference.bin
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -Wall -Wextra -Werror -Iruntime tests/reverb/probe.c runtime/audio_reverb.c -o build/reverb-probe
	build/reverb-probe analysis/reverb-reference.bin

.PHONY: probe-audio-effects
probe-audio-effects: runtime probe-reverb
	TOTK_LIMITER_REFERENCE=analysis/limiter-reference.bin build/totk-native rewritten/v0 probe-audio

# Host-only validation of live survey parsing and actor pointer traversal; no GPU or game.
.PHONY: probe-world-survey
build/world-survey-probe: scripts/world_survey_probe.c runtime/world_survey.c runtime/world_survey.h runtime/runtime.h
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -Wall -Wextra -Werror scripts/world_survey_probe.c -o "$@"
probe-world-survey: build/world-survey-probe
	build/world-survey-probe
	@TOTK_PROBE_NEGATIVE=1 build/world-survey-probe > analysis/world-survey-negative.log 2>&1; test $$? -eq 1
	@rg 'FAIL: position actually changed' analysis/world-survey-negative.log

# Isolated 1.2.1 build (the same SDK modules as 1.0.0); never replace the validated v0 executable or its game data.
.PHONY: runtime-v121 binary-v121
build/totk-native-v121: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-v121: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DTOTK_GAME_V121=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
binary-v121: build/totk-native-v121 build/pso_manifest.tsv build/pso_title.tsv
runtime-v121: binary-v121 game-data-v121

# Isolated 1.4.3 build; never replace the validated v0 executable or its game data.
.PHONY: runtime-v143 binary-v143
build/totk-native-v143: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-v143: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(filter-out build/gfx/zeldaVR/gfx/totk_vr.m.o,$(GFX_OBJECTS)) build/gfx-v143/zeldaVR/gfx/totk_vr.m.o Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DTOTK_GAME_V143=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches_v143.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(filter-out build/gfx/zeldaVR/gfx/totk_vr.m.o,$(GFX_OBJECTS)) build/gfx-v143/zeldaVR/gfx/totk_vr.m.o $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
binary-v143: build/totk-native-v143 build/pso_manifest.tsv build/pso_title.tsv
runtime-v143: binary-v143 game-data-v143

# Keep standalone rendering probe binaries outside the source checkout.
RENDER_PROBE_DIR ?= $(abspath $(CURDIR)/../../../TOTK_build/rendering-probes)
.PHONY: probe-texture-auto-layout
$(RENDER_PROBE_DIR)/texture-auto-layout-probe: tests/texture_auto_layout/probe.c third_party/d2r_gfx/gfx/nvn/nvn_tex.c third_party/d2r_gfx/gfx/nvn/nvn_tex.h third_party/d2r_gfx/gfx/tex/nvn_deswizzle.c
	@mkdir -p "$(RENDER_PROBE_DIR)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror -Ithird_party/d2r_gfx/gfx/nvn -Ithird_party/d2r_gfx/gfx/tex tests/texture_auto_layout/probe.c third_party/d2r_gfx/gfx/nvn/nvn_tex.c third_party/d2r_gfx/gfx/tex/nvn_deswizzle.c -o "$@"
probe-texture-auto-layout: $(RENDER_PROBE_DIR)/texture-auto-layout-probe
	"$(RENDER_PROBE_DIR)/texture-auto-layout-probe"

.PHONY: probe-depth16-clear
$(RENDER_PROBE_DIR)/depth16-clear-probe: tests/depth16_clear/probe.m third_party/d2r_gfx/gfx/nvn/nvn_depth_clear.h
	@mkdir -p "$(RENDER_PROBE_DIR)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn tests/depth16_clear/probe.m -framework Metal -framework Foundation -o "$@"
probe-depth16-clear: $(RENDER_PROBE_DIR)/depth16-clear-probe
	$(GAME_SLOT_RUN) "$(RENDER_PROBE_DIR)/depth16-clear-probe"

.PHONY: probe-fbread
.PHONY: probe-gpu-writeback
probe-gpu-writeback: runtime-botw160
	MTL_DEBUG_LAYER=1 build/totk-native-botw160 rewritten/botw160 probe-gpu-writeback

# Decals reading the attachment they write (nvn_fbread.h): overlapping draws see each other only through the tile read.
$(RENDER_PROBE_DIR)/fbread-probe: tests/fbread/probe.m third_party/d2r_gfx/gfx/nvn/nvn_fbread.h third_party/d2r_gfx/gfx/nvn/nvn_fbdep.h
	@mkdir -p "$(RENDER_PROBE_DIR)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -Wall -Wextra -Werror -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn tests/fbread/probe.m -framework Metal -framework Foundation -o "$@"
probe-fbread: $(RENDER_PROBE_DIR)/fbread-probe
	$(GAME_SLOT_RUN) "$(RENDER_PROBE_DIR)/fbread-probe"

# Independent, game-data-free DSP and production-mixer comparisons (from the original port, 2026-10-18). Keep vectors,
# .NET build output and executables outside the source checkout. Needs a .NET SDK and a Ryujinx.Audio build.
AUDIO_TEST_WORK ?= /tmp/totk-native-audio-effects
DOTNET ?= dotnet
.PHONY: test-audio-effects
test-audio-effects:
	@test -n "$(RYUJINX_AUDIO_REF)" || (echo 'Set RYUJINX_AUDIO_REF to the directory containing Ryujinx.Audio.dll'; exit 2)
	mkdir -p "$(AUDIO_TEST_WORK)"
	"$(DOTNET)" run --project tests/audio_effects/Reference.csproj -p:ReferenceRoot="$(RYUJINX_AUDIO_REF)" -p:BaseIntermediateOutputPath="$(AUDIO_TEST_WORK)/obj/" -p:OutputPath="$(AUDIO_TEST_WORK)/bin/" -- "$(AUDIO_TEST_WORK)/reference.bin"
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -ffp-contract=off -fsanitize=undefined -fno-sanitize-recover=all -Iruntime tests/audio_effects/probe.c runtime/audio_effects.c -o "$(AUDIO_TEST_WORK)/dsp-probe"
	"$(AUDIO_TEST_WORK)/dsp-probe" "$(AUDIO_TEST_WORK)/reference.bin"
	xcrun clang $(GAME_DEFINE) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -Iruntime tests/audio_effects/mixer_probe.c runtime/audio_effects.c runtime/audio_reverb.c -framework AudioToolbox -o "$(AUDIO_TEST_WORK)/mixer-probe"
	"$(AUDIO_TEST_WORK)/mixer-probe" "$(AUDIO_TEST_WORK)/reference.bin"

# ---- The Legend of Zelda: Breath of the Wild 1.6.0 (botw.md) ----
# The shared runtime and graphics layer compiled with GAME_BOTW: the graphics objects go to build/gfx-botw, so every TOTK
# binary keeps exactly the code it had. game_patches_botw.c replaces game_patches.c.
GFX_OBJECTS_BOTW := $(addprefix build/gfx-botw/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-botw/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_BOTW=1 -DGAME_BOTW160=1 -c "$<" -o "$@"
.PHONY: runtime-botw160 binary-botw160
# The add-on content volumes (games/botw/scripts/extract_aoc_romfs.py -> extracted/botw160/aoc/<index>); a missing index is not listed.
build/game-data/botw160/aoc-config.txt: scripts/prepare_romfs_backend.py $(wildcard extracted/botw160/aoc/*/index.json)
	"$(PY)" scripts/prepare_romfs_backend.py --version botw160 --aoc
game-data-botw160: build/game-data/botw160/aoc-config.txt
build/totk-native-botw160: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-botw160: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_BOTW) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_BOTW=1 -DGAME_BOTW160=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches_botw.c runtime/aoc_romfs.c runtime/settings_service.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_BOTW) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-botw160 binary-botw160: SHADER_LIST ?= ../botw/assets/shader_list.tsv
binary-botw160: build/totk-native-botw160 build/pso_manifest.tsv build/pso_title.tsv
runtime-botw160: binary-botw160 game-data-botw160
# Breath of the Wild 1.9.0 (docs/botw-v1.9.0-port.md): the same runtime, and the graphics objects compiled with GAME_BOTW190
# as well (build/gfx-botw190; the NVN version it reports differs from 1.6.0's).
GFX_OBJECTS_BOTW190 := $(addprefix build/gfx-botw190/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-botw190/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_BOTW=1 -DGAME_BOTW190=1 -c "$<" -o "$@"
.PHONY: runtime-botw190 binary-botw190
# 1.9.0: the add-on content volumes the build imported from the --dlc NSPs (extracted/botw190/aoc/<index>).
build/game-data/botw190/aoc-config.txt: scripts/prepare_romfs_backend.py $(wildcard extracted/botw190/aoc/*/index.json)
	"$(PY)" scripts/prepare_romfs_backend.py --version botw190 --aoc
game-data-botw190: build/game-data/botw190/aoc-config.txt
build/totk-native-botw190: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-botw190: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_BOTW190) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_BOTW=1 -DGAME_BOTW190=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches_botw.c runtime/aoc_romfs.c runtime/settings_service.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_BOTW190) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-botw190 binary-botw190: SHADER_LIST ?= ../botw/assets/shader_list.tsv
binary-botw190: build/totk-native-botw190 build/pso_manifest.tsv build/pso_title.tsv
runtime-botw190: binary-botw190 game-data-botw190
# ---- Switch 2: Donkey Kong Bananza v458752 (docs/ns2-port.md) ----
# The same runtime and graphics layer compiled with GAME_DKB / GAME_NS2 (graphics objects in build/gfx-dkb, so the TOTK and
# BotW binaries keep exactly their code); game_patches_ns2.c replaces game_patches.c. Its modules are main and sdk only.
GFX_OBJECTS_DKB := $(addprefix build/gfx-dkb/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-dkb/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_DKB=1 -DGAME_NS2=1 -c "$<" -o "$@"
.PHONY: runtime-dkb binary-dkb
# The add-on content volumes (build_app.py step_aoc_ns2 -> extracted/dkb/aoc/<index>); a missing index is not listed.
build/game-data/dkb/aoc-config.txt: scripts/prepare_romfs_backend.py $(wildcard extracted/dkb/aoc/*/index.json)
	"$(PY)" scripts/prepare_romfs_backend.py --version dkb --aoc
game-data-dkb: build/game-data/dkb/aoc-config.txt
build/totk-native-dkb: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-dkb: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_DKB) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_DKB=1 -DGAME_NS2=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/aoc_romfs.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_DKB) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-dkb binary-dkb: SHADER_LIST ?= ../dkb/assets/shader_list.tsv
binary-dkb: build/totk-native-dkb build/pso_manifest.tsv build/pso_title.tsv
runtime-dkb: binary-dkb game-data-dkb
# ---- Switch 2: Pokemon Pokopia 2.0.1 (v655360) (docs/ns2-port.md) ----
# As Bananza's targets above, with GAME_POKOPIA (graphics objects in build/gfx-pkp). Its modules are main, subsdk0 and sdk.
GFX_OBJECTS_PKP := $(addprefix build/gfx-pkp/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-pkp/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_POKOPIA=1 -DGAME_NS2=1 -c "$<" -o "$@"
.PHONY: runtime-pkp binary-pkp
build/totk-native-pkp: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-pkp: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_PKP) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_POKOPIA=1 -DGAME_NS2=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_PKP) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-pkp binary-pkp: SHADER_LIST ?= ../pokopia/assets/shader_list.tsv
binary-pkp: build/totk-native-pkp build/pso_manifest.tsv build/pso_title.tsv
runtime-pkp: binary-pkp game-data-pkp
# ---- Switch 2: Tears of the Kingdom, Nintendo Switch 2 Edition 1.4.3 (docs/ns2-port.md) ----
# As Pokopia's targets above, with GAME_TOTK2 (graphics objects in build/gfx-tk2). Its modules are main, subsdk0 and sdk; its
# RomFS already holds the upgrade pack's files, so no add-on volume is mounted (no aoc_romfs.c).
# Its main loads an NRO through nn::ro (runtime/ro_host.c, lazy_bind.S: only the NS2 Editions build them).
GFX_OBJECTS_TK2 := $(addprefix build/gfx-tk2/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-tk2/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_TOTK2=1 -DGAME_NS2=1 -c "$<" -o "$@"
.PHONY: runtime-tk2 binary-tk2
build/totk-native-tk2: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-tk2: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_TK2) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_TOTK2=1 -DGAME_NS2=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/cheats.c runtime/cheat_vm.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c runtime/ro_host.c runtime/lazy_bind.S app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_TK2) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-tk2 binary-tk2: SHADER_LIST ?= ../totk2/assets/shader_list.tsv
binary-tk2: build/totk-native-tk2 build/pso_manifest.tsv build/pso_title.tsv
runtime-tk2: binary-tk2 game-data-tk2
# Its main loads an NRO through nn::ro (runtime/ro_host.c); prepare_runtime.py writes the verified rewrites of it.
game-data-tk2: build/game-data/tk2/nro.txt
build/game-data/tk2/nro.txt: build/game-data/tk2/runtime-tables.bin
	@test -f $@ || "$(PY)" scripts/prepare_runtime.py --version tk2
# ---- Switch 2: Breath of the Wild, Nintendo Switch 2 Edition 1.9.0 (docs/ns2-port.md) ----
# As the targets above, with GAME_BOTW2 (graphics objects in build/gfx-bw2). Its upgrade pack and the DLC are add-on content
# volumes (aoc_romfs.c), and its main loads the same kind of NRO, from the upgrade pack. No cheat engine: it has no cheats yet.
GFX_OBJECTS_BW2 := $(addprefix build/gfx-bw2/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-bw2/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_BOTW2=1 -DGAME_NS2=1 -c "$<" -o "$@"
.PHONY: runtime-bw2 binary-bw2
build/totk-native-bw2: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-bw2: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_BW2) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_BOTW2=1 -DGAME_NS2=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/aoc_romfs.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c runtime/ro_host.c runtime/lazy_bind.S app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_BW2) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-bw2 binary-bw2: SHADER_LIST ?= ../botw2/assets/shader_list.tsv
binary-bw2: build/totk-native-bw2 build/pso_manifest.tsv build/pso_title.tsv
runtime-bw2: binary-bw2 game-data-bw2
# Its main loads an NRO through nn::ro (runtime/ro_host.c); prepare_runtime.py writes the verified rewrites of it.
game-data-bw2: build/game-data/bw2/nro.txt
build/game-data/bw2/nro.txt: build/game-data/bw2/runtime-tables.bin
	@test -f $@ || "$(PY)" scripts/prepare_runtime.py --version bw2
game-data-bw2: build/game-data/bw2/aoc-config.txt
build/game-data/bw2/aoc-config.txt: scripts/prepare_romfs_backend.py $(wildcard extracted/bw2/aoc/*/index.json)
	"$(PY)" scripts/prepare_romfs_backend.py --version bw2 --aoc

# ---- Switch 2: Splatoon Raiders v65536 (docs/ns2-port.md) ----
# As Bananza's targets above, with GAME_SPLR (graphics objects in build/gfx-splr). Its modules are main, subsdk0 (movie) and sdk.
GFX_OBJECTS_SPLR := $(addprefix build/gfx-splr/,$(addsuffix .o,$(GFX_SRC)))
build/gfx-splr/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DGAME_SPLR=1 -DGAME_NS2=1 -c "$<" -o "$@"
.PHONY: runtime-splr binary-splr
build/totk-native-splr: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/totk-native-splr: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_SPLR) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include -DGAME_SPLR=1 -DGAME_NS2=1 -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_SPLR) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework CoreAudio -framework IOKit -framework IOSurface -o "$@"
runtime-splr binary-splr: SHADER_LIST ?= ../splr/assets/shader_list.tsv
binary-splr: build/totk-native-splr build/pso_manifest.tsv build/pso_title.tsv
runtime-splr: binary-splr game-data-splr

# Production Opus-wrapper regression checks; no game assets or audio device needed.
OPUS_TEST_WORK ?= /tmp/totk-native-opus-codec
OPUS_SANITIZERS ?= address,undefined
.PHONY: test-opus-codec
test-opus-codec:
	mkdir -p "$(OPUS_TEST_WORK)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=$(OPUS_SANITIZERS) -fno-sanitize-recover=all -I"$(OPUS_PREFIX)/include/opus" tests/opus_codec/probe.c "$(OPUS_PREFIX)/lib/libopus.a" -o "$(OPUS_TEST_WORK)/probe"
	"$(OPUS_TEST_WORK)/probe"
	@probe_status=0; "$(OPUS_TEST_WORK)/probe" --bad-range > "$(OPUS_TEST_WORK)/negative-range.log" 2>&1 || probe_status=$$?; test "$$probe_status" -eq 1
	@grep -q 'Opus stream integrity' "$(OPUS_TEST_WORK)/negative-range.log"

.PHONY: probe-gpu-sampler-border
probe-gpu-sampler-border: runtime-v143
	@tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; TOTK_BORDER_PLAIN=0 TOTK_PROFILE_DIR="$$tmp/profile" TOTK_SHADER_CACHE="$$tmp/cache" DM_PSO_RECORD="$$tmp/pso.tsv" $(GAME_SLOT_RUN) build/totk-native-v143 rewritten/v143 probe-gpu-sampler-border

.PHONY: probe-gpu-sampler-border-edge
probe-gpu-sampler-border-edge: probe-gpu-sampler-border

.PHONY: probe-playtime
probe-playtime:
	@mkdir -p build
	xcrun clang $(GAME_DEFINE) -Wall -Wextra -Werror -fobjc-arc tests/playtime/probe.m -framework Foundation -o build/playtime-probe
	build/playtime-probe

# The build and launch-time mod readers share ranges derived from the actual runtime sources.
runtime/botw_pchtxt_sites.h: scripts/emit_botw_pchtxt_sites.py scripts/patch_sites.py runtime/game_patches_botw.c runtime/game_version.h runtime/botw_shadow_res.h runtime/botw_fov.h runtime/botw_stereo.h runtime/botw_vr_camera.h runtime/botw_vr_projection.h runtime/botw_vr_ui_profile.h
	"$(PY)" scripts/emit_botw_pchtxt_sites.py --out "$@"
build/totk-native-botw160 build/totk-native-botw190: runtime/botw_pchtxt_sites.h

# The TotK adapter has per-game VR metadata and fixed stream/render controls.
build/gfx-v143/zeldaVR/gfx/totk_vr.m.o: zeldaVR/gfx/totk_vr.m $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -DTOTK_GAME_V143=1 -c "$<" -o "$@"
