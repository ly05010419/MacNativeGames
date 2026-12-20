GAME_DEFINE := -DGAME_FEFW=1   # the game's identity macro on every compile (tests/test_game_define.py)
GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m) \
           $(wildcard zeldaVR/gfx/*.c zeldaVR/gfx/*.m)
WORK ?= .
OUT := $(WORK)/build
GFX_OBJECTS_FEFW := $(addprefix $(OUT)/gfx-fefw/,$(addsuffix .o,$(GFX_SRC)))
GFX_HEADERS := $(wildcard runtime/input_prompts.h runtime/prompt_bindings.h runtime/keyboard_map.h runtime/controller_map.h third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/*.inc third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h third_party/smaa/*.h zeldaVR/gfx/*.h zeldaVR/runtime/*.h)

NATIVE_OPT ?= -O2
GAME_INFO := -Wl,-sectcreate,__TEXT,__info_plist,runtime/game_info.plist
GFX_FLAGS := -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn/include -Iruntime

# opus, libvpx and dav1d (Fortune's Weave's AV1 movies): built once per Mac from pinned sources via ../../tools/deps.
OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))
DAV1D_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix dav1d),$(error tools/deps could not make dav1d))

PY ?= $(or $(wildcard .venv/bin/python),python3)
GAME_SLOT_RUN = python3 scripts/dev/game_slot.py run --no-retry --purpose "make $@" --
SHADER_LIST ?= assets/shader_list.tsv

.DEFAULT_GOAL := binary

.PHONY: help dependencies verify test-call-window
help:
	@echo 'targets: binary runtime game-data-fefw boot dependencies verify test-call-window shader-tools shader-service graphics-tools desktop-launcher test-opus-codec'

dependencies:
	@test -x "$(PY)" || python3 -m venv .venv
	"$(PY)" -m pip install -r requirements.txt

test-call-window:
	"$(PY)" scripts/test_call_window.py

verify:
	"$(PY)" scripts/verify_rewrites.py

define GAME_DATA
.PHONY: game-data-$(1)
$(OUT)/game-data/$(1)/runtime-tables.bin: scripts/prepare_runtime.py $(2) rewritten/$(1)/build_src.sha256
	"$$(PY)" scripts/prepare_runtime.py --version $(1)
$(OUT)/game-data/$(1)/rewriter.txt: $(OUT)/game-data/$(1)/runtime-tables.bin
	@test -f $$@ || "$$(PY)" scripts/prepare_runtime.py --version $(1)
$(OUT)/game-data/$(1)/process.txt: $(OUT)/game-data/$(1)/runtime-tables.bin
	@test -f $$@ || "$$(PY)" scripts/prepare_runtime.py --version $(1)
$(OUT)/game-data/$(1)/romfs-config.txt: scripts/prepare_romfs_backend.py extracted/$(1)/romfs/index.json
	"$$(PY)" scripts/prepare_romfs_backend.py --version $(1)
$(OUT)/game-data/$(1)/shared-fonts.txt: scripts/prepare_shared_fonts.py extracted/firmware/shared-fonts/manifest.json
	"$$(PY)" scripts/prepare_shared_fonts.py --version $(1)
game-data-$(1): $(OUT)/game-data/$(1)/runtime-tables.bin $(OUT)/game-data/$(1)/rewriter.txt $(OUT)/game-data/$(1)/process.txt $(OUT)/game-data/$(1)/romfs-config.txt $(OUT)/game-data/$(1)/shared-fonts.txt
endef
$(eval $(call GAME_DATA,fefw,analysis/fefw-port/phase12-validation.json))

$(OUT)/pso_manifest.tsv: $(SHADER_LIST) scripts/shader_list.py
	@mkdir -p "$(OUT)"
	"$(PY)" scripts/shader_list.py export $(SHADER_LIST) "$@" "$(OUT)/pso_title.tsv"
$(OUT)/pso_title.tsv: $(OUT)/pso_manifest.tsv

$(OUT)/gfx-fefw/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) $(GAME_DEFINE) -DGAME_NS2=1 -c "$<" -o "$@"

# ---- Switch 2: Fire Emblem: Fortune's Weave 1.1.1 (v131072) ----
# depth_mode=zero; no aoc. AV1 movies (Movie/Product/*.webm) decoded on host by dav1d (runtime/ns2_host.c, ns2_vd_decode).
$(OUT)/fefw-native: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/fefw-native: $(wildcard runtime/*.[ch] runtime/*.m runtime/*.S) $(GFX_OBJECTS_FEFW) Makefile runtime/game_info.plist app/launcher.m runtime/cloud_save.m
	@mkdir -p "$(dir $@)"
	xcrun clang -std=c11 $(NATIVE_OPT) $(GAME_INFO) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -Ithird_party/d2r_gfx/gfx/nvn/include $(GAME_DEFINE) -DGAME_NS2=1 -I$(DAV1D_PREFIX)/include -I$(OUT) -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include runtime/loader.c runtime/game_data.c runtime/game_patches_ns2.c runtime/ns2_host.c runtime/ns2_codec.c runtime/ns2_audio_out.c runtime/ns2_opus_ms.c runtime/offline_host.c runtime/world_survey.c runtime/game_slot.c runtime/services.c runtime/romfs.c runtime/threads.c runtime/gate.S runtime/hle_stack.S runtime/hle_stack.c runtime/thread_enter.S runtime/gfx_bridge.c runtime/frontend.m runtime/account.c runtime/input.c runtime/hid_feedback.c runtime/motion_fusion.c runtime/autoload.c runtime/gamepad.m runtime/input_prompts.m runtime/gamepad_feedback.m runtime/gfx_probe.c runtime/vpool_probe.m runtime/gpu_path_probe.m runtime/memory_probe.c runtime/shared_font.c runtime/ipc.c runtime/audio_renderer.c runtime/audio_mixer.c runtime/audio_reverb.c runtime/audio_effects.c runtime/fs_host.c runtime/opus_codec.c runtime/movie_host.c runtime/time_host.c runtime/applet_host.c runtime/swkbd_host.c app/launcher.m runtime/cloud_save.m $(GFX_OBJECTS_FEFW) $(DAV1D_PREFIX)/lib/libdav1d.a $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreMedia -framework VideoToolbox -framework CoreFoundation -framework AudioToolbox -framework GameController -framework CoreHaptics -framework IOKit -framework IOSurface -o "$@"

$(OUT)/pool-sources-list: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/pool-sources-list: tools/pool_sources_list.m third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.m third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.h third_party/d2r_gfx/gfx/nvn/nvn_refl.m third_party/d2r_gfx/gfx/nvn/nvn_refl.h Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang -std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn -Ithird_party/d2r_gfx/gfx/nvn/include $(GAME_DEFINE) -DGAME_NS2=1 tools/pool_sources_list.m third_party/d2r_gfx/gfx/nvn/nvn_pool_sources.m third_party/d2r_gfx/gfx/nvn/nvn_refl.m -framework Foundation -framework Metal -o "$@"

.PHONY: binary binaries runtime binary-fefw runtime-fefw game-data boot
binaries: $(OUT)/fefw-native $(OUT)/pool-sources-list
binary: binaries $(OUT)/pso_manifest.tsv $(OUT)/pso_title.tsv
runtime: binary game-data-fefw
game-data: game-data-fefw
binary-fefw: binary
runtime-fefw: runtime

boot: runtime
	"$(OUT)/fefw-native" rewritten/fefw boot

.PHONY: desktop-launcher
DESKTOP_APP ?= $(HOME)/Desktop/Fire Emblem Fortune's Weave  Mac.app
DESKTOP_TARGET ?= ../../out/FortunesWeave.app
desktop-launcher:
	"$(PY)" tools/install_desktop_entry.py --app "$(DESKTOP_TARGET)" --desktop "$(DESKTOP_APP)"

.PHONY: shader-tools shader-service graphics-tools
RYU_PINNED := ../../vendor/ryujinx
DOTNET ?= $(or $(wildcard tooling/dotnet/dotnet),$(wildcard ../../tooling/dotnet/dotnet),$(wildcard $(HOME)/.dotnet/dotnet),dotnet)
shader-tools:
	rm -rf build/ryujinx-src && mkdir -p build/ryujinx-src && cp -R $(RYU_PINNED)/. build/ryujinx-src/
	find build/ryujinx-src/src -maxdepth 2 \( -name obj -o -name bin \) -type d -exec rm -rf {} +
	for p in tools/fefw_xlate/patches/*.patch; do patch -d build/ryujinx-src -p1 --forward < "$$p" || exit 1; done
	"$(DOTNET)" build tools/fefw_xlate/fefw_xlate.csproj -c Release -o build/fefw_xlate -p:RyuSrc=../../build/ryujinx-src

shader-service:
	./tools/fefw_xlate/publish_native.sh "$(DOTNET)"
	mkdir -p build/shader-service && cp prebuilt/macos-arm64/fefw_xlate build/shader-service/fefw_xlate

graphics-tools:
	tooling/dotnet/dotnet build tooling/d2r-mobile/dm/gfx/tools/dmsh_xlate/dmsh_xlate.csproj -c Release -o build/dmsh_xlate
	cmake -S tooling/spirv-cross -B build/spirv-cross -DCMAKE_BUILD_TYPE=Release -DSPIRV_CROSS_ENABLE_TESTS=OFF
	cmake --build build/spirv-cross -j 4

OPUS_TEST_WORK ?= /tmp/fefw-native-opus-codec
OPUS_SANITIZERS ?= address,undefined
.PHONY: test-opus-codec
test-opus-codec:
	mkdir -p "$(OPUS_TEST_WORK)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=$(OPUS_SANITIZERS) -fno-sanitize-recover=all -I"$(OPUS_PREFIX)/include/opus" tests/opus_codec/probe.c "$(OPUS_PREFIX)/lib/libopus.a" -o "$(OPUS_TEST_WORK)/probe"
	"$(OPUS_TEST_WORK)/probe"
	@probe_status=0; "$(OPUS_TEST_WORK)/probe" --bad-range > "$(OPUS_TEST_WORK)/negative-range.log" 2>&1 || probe_status=$$?; test "$$probe_status" -eq 1
	@grep -q 'Opus stream integrity' "$(OPUS_TEST_WORK)/negative-range.log"
