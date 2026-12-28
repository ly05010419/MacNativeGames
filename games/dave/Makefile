# Dave the Diver base v1.0.0.209 (010097F018538000), experimental. This standalone port keeps its game-specific host,
# rewriter, NVN-on-Metal changes and unchanged shader translator here, while common helpers and the HUD use shared/.
# Nothing here reads another games/ folder. Runtime dependencies use the repository's pinned tools/deps.
# Extraction and integrity checks must be completed before these development targets run.
GAME_DEFINE := -DGAME_DAVE=1 -DGAME_ORI=1   # Ori plus GAME_DAVE: the shared files hold Dave's own lines behind GAME_DAVE (as mvdk on wonder)
export MACOSX_DEPLOYMENT_TARGET := 26.0
GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m)
GFX_OBJECTS := $(addprefix build/gfx/,$(addsuffix .o,$(GFX_SRC)))
GFX_HEADERS := $(wildcard third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/*.inc third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h)
GFX_FLAGS := $(GAME_DEFINE) -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn/include
NATIVE_OPT ?= -O2
PY := .venv/bin/python
V := base
export GAME_DIR := $(V)
HACTOOL := tooling/hactool/hactool
REWRITE := DM_RULESET=native DM_PRIVATE_GATES=0 "$(PY)" -I third_party/d2r/patch_nso.py
MODULES := main subsdk0 sdk
REWRITE_TOOLS := ../../shared/third_party/d2r/relr.py $(addprefix third_party/d2r/,patch_nso.py call_window.py relr.py provenance.py)
EXEFS_INPUTS := $(addprefix extracted/$(V)/exefs/,main subsdk0 sdk rtld main.npdm)
REWRITE_OUTPUTS := $(foreach m,$(MODULES),$(addprefix rewritten/$(V)/$(m).,patched.bin fixups.tsv gates.tsv sites.tsv cuts.tsv params.tsv obs.tsv provenance.json))

.PHONY: rewrite runtime hactool
rewrite:
	"$(PY)" -I scripts/prepare_runtime.py --check-inputs
	@mkdir -p rewritten/$(V)
	for m in $(MODULES); do $(REWRITE) extracted/$(V)/exefs/$$m rewritten/$(V) $$m || exit 1; done

build/runtime_tables.h: scripts/prepare_runtime.py scripts/plt.py assets/expected-base.json $(EXEFS_INPUTS) $(REWRITE_TOOLS) $(REWRITE_OUTPUTS) rewritten/$(V)/build_src.sha256
	"$(PY)" -I scripts/prepare_runtime.py

build/romfs_config.h: scripts/prepare_romfs_backend.py assets/expected-base.json extracted/$(V)/romfs/index.json
	"$(PY)" -I scripts/prepare_romfs_backend.py

build/shared_fonts_config.h: scripts/prepare_shared_fonts.py extracted/firmware/shared-fonts/manifest.json $(wildcard extracted/firmware/shared-fonts/*.bfttf)
	"$(PY)" -I scripts/prepare_shared_fonts.py

OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))
OGG_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix ogg),$(error tools/deps could not make ogg))
VORBIS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix vorbis),$(error tools/deps could not make vorbis))
RUNTIME_SRC := $(filter-out runtime/frontend_ios.m,$(wildcard runtime/*.c runtime/*.m runtime/*.S))
build/dave-native: export MACOSX_DEPLOYMENT_TARGET := 26.0
build/dave-native: Makefile $(RUNTIME_SRC) $(wildcard runtime/*.h) build/runtime_tables.h build/romfs_config.h build/shared_fonts_config.h $(GFX_OBJECTS)
	xcrun clang -std=c11 $(NATIVE_OPT) -g -Wall -Wextra -Werror -Wno-deprecated-declarations $(GAME_DEFINE) -Ithird_party/d2r_gfx/gfx/nvn/include -Ibuild -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include -I$(VORBIS_PREFIX)/include -I$(OGG_PREFIX)/include $(RUNTIME_SRC) $(GFX_OBJECTS) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a $(VORBIS_PREFIX)/lib/libvorbis.a $(OGG_PREFIX)/lib/libogg.a -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation -framework AudioToolbox -framework VideoToolbox -framework CoreMedia -framework GameController -framework CoreHaptics -framework IOKit -o "$@"

runtime: build/dave-native build/shader-service/totk_xlate build/spirv-cross/spirv-cross

# The shader translator service: Ori's (prebuilt/macos-arm64/totk_xlate links games/ori's; source and patches in
# games/ori/tools/totk_xlate), checked by SHA-256.
build/shader-service/totk_xlate: prebuilt/macos-arm64/totk_xlate
	@mkdir -p "$(dir $@)"
	test "$$(shasum -a 256 "$<" | cut -d" " -f1)" = "$$(awk '{print $$1}' prebuilt/macos-arm64/totk_xlate.sha256)"
	cp -c "$<" "$@"
# spirv-cross built as build_app.py and games/by3 do (same pinned commit, sources and flags as its CMake Release build).
SPIRV_CROSS_COMMIT := aa217aeb6c9f0ace7a0ab233b28807edf45eb165
SPIRV_CROSS_SOURCES := main.cpp spirv_cfg.cpp spirv_cpp.cpp spirv_cross.cpp spirv_cross_parsed_ir.cpp spirv_cross_util.cpp \
  spirv_glsl.cpp spirv_hlsl.cpp spirv_msl.cpp spirv_parser.cpp spirv_reflect.cpp
build/spirv-cross/spirv-cross:
	@mkdir -p tooling "$(dir $@)obj"
	test -d tooling/spirv-cross || git clone -q https://github.com/KhronosGroup/SPIRV-Cross.git tooling/spirv-cross -c http.version=HTTP/1.1
	git -C tooling/spirv-cross checkout -q $(SPIRV_CROSS_COMMIT)
	for f in $(SPIRV_CROSS_SOURCES); do xcrun clang++ -O3 -DNDEBUG -std=c++11 -arch arm64 -Wno-deprecated-declarations \
	  -c "tooling/spirv-cross/$$f" -o "$(dir $@)obj/$$f.o" & done; wait
	xcrun clang++ -arch arm64 $(addprefix $(dir $@)obj/,$(addsuffix .o,$(SPIRV_CROSS_SOURCES))) -o "$@"

build/gfx/%.o: % $(GFX_HEADERS) Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -c "$<" -o "$@"

# hactool at the commit build_app.py pins, with this folder's patch (tools/hactool.patch: a private title-key file and the
# base Program NCA read in place inside the XCI/NSP, as build_app.py patches it).
HACTOOL_COMMIT := 1d64a83450e025622f3468c28fc4164dad2c5ef6
hactool: $(HACTOOL)
$(HACTOOL): tools/hactool.patch
	@mkdir -p tooling
	test -d tooling/hactool || git clone -q https://github.com/SciresM/hactool.git tooling/hactool -c http.version=HTTP/1.1
	git -C tooling/hactool checkout -q -f $(HACTOOL_COMMIT) && git -C tooling/hactool apply "$(abspath tools/hactool.patch)"
	cp tooling/hactool/config.mk.template tooling/hactool/config.mk && $(MAKE) -C tooling/hactool

.PHONY: graphics shader-tools prepare test app
graphics: $(GFX_OBJECTS)
shader-tools: build/shader-service/totk_xlate build/spirv-cross/spirv-cross
prepare: build/runtime_tables.h build/romfs_config.h build/shared_fonts_config.h

# 测试只使用合成输入，不要求 ROM 或密钥。
test:
	"$(PY)" -I -m unittest discover -s tests -p 'test_*.py' -v
	@mkdir -p build
	xcrun clang -std=c11 -Wall -Wextra -Werror tests/test_dave_hid.c runtime/dave_hid.c -o build/test-dave-hid
	build/test-dave-hid
	xcrun clang -std=c11 -Wall -Wextra -Werror tests/test_program_bindings.c -o build/test-program-bindings
	build/test-program-bindings

APP ?= $(HOME)/Applications/DAVE THE DIVER.app
app: runtime
	"$(PY)" -I scripts/package_app.py --out "$(APP)"
