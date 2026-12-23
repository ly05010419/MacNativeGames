# Super Mario Party Jamboree 2.3.0. Use the shared runtime selected by GAME_AOCX, as hwdex does.
# Keep generated files, game data and caches under WORK, outside the checkout.
GAME_DEFINE := -DGAME_JAMBOREE=1 -DGAME_AOCX=1
# Only the explicit preparation target may provision dependencies. The
# offline build requires both prefixes to be present before it starts.
ifeq ($(MAKECMDGOALS),deps)
OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))
.PHONY: deps
deps:
	@printf 'OPUS_PREFIX=%s\nVPX_PREFIX=%s\n' "$(OPUS_PREFIX)" "$(VPX_PREFIX)"
else
OPUS_PREFIX ?= $(error Set OPUS_PREFIX to the prepared libopus prefix)
VPX_PREFIX ?= $(error Set VPX_PREFIX to the prepared libvpx prefix)
endif

ifeq ($(MAKECMDGOALS),deps)
WORK := .
else
WORK ?= $(error Set WORK to the work folder (README.md))
endif
OUT := $(WORK)/build
include sources.mk   # $(SOURCE_CONTENT)
PY ?= .venv/bin/python
NATIVE_OPT ?= -O2
# The host's bundle id (runtime/game_info.plist), as Tears of the Kingdom's: Metal's archive builder then works in a cache
# folder of its own, which the pipeline archive needs to write (totk_pipeline_archive_folders.h; the pipeline-archive mode).
GAME_INFO := -Wl,-sectcreate,__TEXT,__info_plist,runtime/game_info.plist

GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m)
GFX_OBJECTS := $(patsubst %,$(OUT)/obj/gfx/%.o,$(GFX_SRC))
GFX_HEADERS := $(wildcard third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/*.inc third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h)
GFX_FLAGS := -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc $(GAME_DEFINE) -Ithird_party/d2r_gfx/gfx/nvn/include
RUNTIME_SRC := $(filter-out runtime/frontend_ios.m,$(wildcard runtime/*.c runtime/*.m runtime/*.S))
RUNTIME_OBJECTS := $(patsubst %,$(OUT)/obj/rt/%.o,$(RUNTIME_SRC))
RUNTIME_HEADERS := $(wildcard runtime/*.h runtime/*.inc)
GENERATED := $(OUT)/runtime_tables.h $(OUT)/romfs_config.h $(OUT)/shared_fonts_config.h $(OUT)/nro_digests.h

.PHONY: prepare runtime probe boot clean
prepare:
	"$(PY)" scripts/prepare_runtime.py --work "$(WORK)"

$(GENERATED):
	@echo "missing $@: run make prepare" && false

$(OUT)/obj/gfx/%.o: % $(GFX_HEADERS) Makefile $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	xcrun clang $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -c "$<" -o "$@"

$(OUT)/obj/rt/%.o: % $(RUNTIME_HEADERS) $(GENERATED) Makefile $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) -g -Wall -Wextra -Werror -Wno-deprecated-declarations -fobjc-arc \
	  -Ithird_party/d2r_gfx/gfx/nvn/include -I$(OUT) -I"$(OPUS_PREFIX)/include/opus" -I"$(VPX_PREFIX)/include" -c "$<" -o "$@"

$(OUT)/jamboree-native: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/jamboree-native: $(RUNTIME_OBJECTS) $(GFX_OBJECTS) runtime/game_info.plist Makefile $(SOURCE_CONTENT)
	xcrun clang $(GAME_DEFINE) $(GAME_INFO) $(RUNTIME_OBJECTS) $(GFX_OBJECTS) \
	  "$(OPUS_PREFIX)/lib/libopus.a" "$(VPX_PREFIX)/lib/libvpx.a" \
	  -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics \
	  -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation \
	  -framework AudioToolbox -framework GameController -framework CoreHaptics -framework IOKit -framework VideoToolbox -framework CoreMedia -o "$@"

runtime: shader-tools $(OUT)/jamboree-native

probe: runtime
	cd "$(WORK)" && ./build/jamboree-native rewritten/local probe

boot: runtime
	cd "$(WORK)" && ./build/jamboree-native rewritten/local boot

# Shader translation uses the reference project's pinned SPIRV-Cross commit.
# build_jamboree.py exports it from the local checkout to $(WORK)/src/SPIRV-Cross.
SPIRV_CROSS_COMMIT := aa217aeb6c9f0ace7a0ab233b28807edf45eb165
SPIRV_CROSS_SOURCES := main.cpp spirv_cfg.cpp spirv_cpp.cpp spirv_cross.cpp spirv_cross_parsed_ir.cpp \
  spirv_cross_util.cpp spirv_glsl.cpp spirv_hlsl.cpp spirv_msl.cpp spirv_parser.cpp spirv_reflect.cpp
SPIRV_CROSS_OBJECTS := $(addprefix $(OUT)/spirv-cross/obj/,$(addsuffix .o,$(SPIRV_CROSS_SOURCES)))
.PHONY: shader-tools
shader-tools: $(OUT)/shader-service/totk_xlate $(OUT)/spirv-cross/spirv-cross
$(OUT)/shader-service/totk_xlate: prebuilt/macos-arm64/totk_xlate prebuilt/macos-arm64/totk_xlate.sha256 $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	test "$$(shasum -a 256 "$<" | cut -d' ' -f1)" = "$$(cut -d' ' -f1 prebuilt/macos-arm64/totk_xlate.sha256)"
	cp "$<" "$@" && chmod +x "$@"
ifneq ($(PREBUILT_SPIRV_CROSS),1)
$(OUT)/spirv-cross/obj/%.cpp.o: $(WORK)/src/SPIRV-Cross/%.cpp Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang++ -O3 -DNDEBUG -std=c++11 -arch arm64 -Wno-deprecated-declarations -c "$<" -o "$@"
$(OUT)/spirv-cross/spirv-cross: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/spirv-cross/spirv-cross: $(SPIRV_CROSS_OBJECTS)
	xcrun clang++ -arch arm64 $(SPIRV_CROSS_OBJECTS) -o "$@"
endif

clean:
	rm -rf "$(OUT)/obj" "$(OUT)/jamboree-native"
