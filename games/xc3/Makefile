# Xenoblade Chronicles 3 native runtime. Self-contained: the Horizon host (runtime/), the rewriter (third_party/d2r), the
# NVN-on-Metal layer (third_party/d2r_gfx), the shader translator (prebuilt/) and the scripts are this folder's own copies,
# forked from games/ot0 (from games/by3, from games/totk; see third_party/COPIES.md); nothing here reads another game's folder. Everything generated
# goes to the work folder.
# Inputs come from scripts/extract_code.py, scripts/merge_romfs.py and the rewrite (see README.md), then:
#   make prepare   # scripts/prepare_runtime.py: tables, RomFS index, fonts config
#   make runtime   # XC3_build/build/xc3-native-<version>
#   make boot      # run it from the work folder (cwd: extracted/ and rewritten/ are read relative to it)
# VERSION picks the game version (v100 or v221); by default the newest one extracted in the work folder.

# opus and libvpx come from the repository's tools/deps: made once per Mac from pinned sources (no Homebrew).
# make runs here (games/<game>); set a *_PREFIX to use another build.
GAME_DEFINE := -DGAME_XC3=1   # the game's identity macro on every compile (tests/test_game_define.py)
OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))

WORK ?= XC3_build
OUT := $(WORK)/build
include sources.mk   # $(SOURCE_CONTENT)
VERSIONS := v100 v221
VERSION ?= $(or $(lastword $(sort $(filter $(VERSIONS),$(notdir $(wildcard $(WORK)/extracted/v*))))),v100)
ifeq ($(filter $(VERSION),$(VERSIONS)),)
$(error VERSION=$(VERSION) is not one of $(VERSIONS))
endif
VOUT := $(OUT)/$(VERSION)
DISPLAY_VERSION := $(shell echo $(VERSION) | sed -E 's/^v([0-9])([0-9])([0-9])$$/\1.\2.\3/')
VERSION_DEFINE := -DXC3_GAME_$(shell echo $(VERSION) | tr a-z A-Z)
PY ?= python3
NATIVE_OPT ?= -O2

GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m)
GFX_OBJECTS := $(patsubst %,$(OUT)/obj/%.o,$(GFX_SRC))
GFX_HEADERS := $(wildcard third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h)
GFX_FLAGS := -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn/include

RUNTIME_SRC := $(filter-out runtime/frontend_ios.m,$(wildcard runtime/*.c runtime/*.m runtime/*.S))
RUNTIME_HEADERS := $(wildcard runtime/*.h)
GENERATED := $(VOUT)/runtime_tables.h $(VOUT)/romfs_config.h $(VOUT)/shared_fonts_config.h $(VOUT)/control_config.h

.PHONY: prepare gfx runtime boot clean
prepare:
	"$(PY)" scripts/prepare_runtime.py --work "$(WORK)" --version $(VERSION)

$(GENERATED):
	@echo "missing $@: run make prepare" && false

$(OUT)/obj/%.o: % $(GFX_HEADERS) Makefile $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) -g -Wall -Wextra $(GFX_FLAGS) -c "$<" -o "$@"

# The game binary and its launcher run on macOS 26 whatever SDK builds them: with no minimum, clang and ld take the
# SDK's version (Launcher 1.1.5, made on macOS 27, carried runtimes of minos 27.2 that macOS 26 refused, #2395). Set only on
# these targets (make passes it to what they are made of): the translator and spirv-cross targets keep their own flags.
$(OUT)/xc3-native-$(VERSION): export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/xc3-native-$(VERSION): $(RUNTIME_SRC) $(RUNTIME_HEADERS) $(GENERATED) $(GFX_OBJECTS) Makefile $(SOURCE_CONTENT)
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) -g -Wall -Wextra -Werror -Wno-deprecated-declarations $(VERSION_DEFINE) \
	  -Ithird_party/d2r_gfx/gfx/nvn/include -I$(VOUT) -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include \
	  $(RUNTIME_SRC) $(GFX_OBJECTS) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a \
	  -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics \
	  -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation \
	  -framework AudioToolbox -framework GameController -framework CoreHaptics -framework IOKit -o "$@"

gfx: $(GFX_OBJECTS)

runtime: $(OUT)/xc3-native-$(VERSION)

# The runtime shader translation the graphics layer starts on first use: <work>/build/shader-service/totk_xlate (the
# repository's prebuilt NativeAOT translator, checked against its SHA-256) and <work>/build/spirv-cross/spirv-cross,
# built like build_app.py does (same pinned commit, sources and flags as SPIRV-Cross's CMake Release build).
SPIRV_CROSS_COMMIT := aa217aeb6c9f0ace7a0ab233b28807edf45eb165
SPIRV_CROSS_SOURCES := main.cpp spirv_cfg.cpp spirv_cpp.cpp spirv_cross.cpp spirv_cross_parsed_ir.cpp spirv_cross_util.cpp \
  spirv_glsl.cpp spirv_hlsl.cpp spirv_msl.cpp spirv_parser.cpp spirv_reflect.cpp
.PHONY: shader-tools
shader-tools: $(OUT)/shader-service/totk_xlate $(OUT)/spirv-cross/spirv-cross
$(OUT)/shader-service/totk_xlate: prebuilt/macos-arm64/totk_xlate prebuilt/macos-arm64/totk_xlate.sha256 $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	test "$$(shasum -a 256 "$<" | cut -d' ' -f1)" = "$$(cut -d' ' -f1 "prebuilt/macos-arm64/totk_xlate.sha256")"
	cp "$<" "$@" && chmod +x "$@"
$(OUT)/spirv-cross/spirv-cross:
	@mkdir -p "$(WORK)/src" "$(dir $@)obj"
	test -d "$(WORK)/src/SPIRV-Cross" || git clone -q https://github.com/KhronosGroup/SPIRV-Cross.git "$(WORK)/src/SPIRV-Cross" -c http.version=HTTP/1.1
	git -C "$(WORK)/src/SPIRV-Cross" checkout -q $(SPIRV_CROSS_COMMIT)
	for f in $(SPIRV_CROSS_SOURCES); do xcrun clang++ -O3 -DNDEBUG -std=c++11 -arch arm64 -Wno-deprecated-declarations \
	  -c "$(WORK)/src/SPIRV-Cross/$$f" -o "$(dir $@)obj/$$f.o" & done; wait
	xcrun clang++ -arch arm64 $(addprefix $(dir $@)obj/,$(addsuffix .o,$(SPIRV_CROSS_SOURCES))) -o "$@"

# XC3_LOG: where the boot's stderr goes (the host is loud on purpose; every abort names what is missing).
# TOTK_HEADLESS is passed through only when set: the runtime goes headless when it exists at all, even empty.
# TOTK_CONTROLS: the settings panel (key 1) keeps its choices next to it, in the work folder's user-data.
# TOTK_UNCAPPED defaults to 0, as in the app: the game keeps its own pacing (30 fps) on every display.
# TOTK_GPU_ALLOW_SUBMIT defaults to 1, as in the app: the shared layer submits nothing to the GPU without it (TOTK_GPU_ALLOW_SUBMIT=0 for a CPU-only run).
XC3_LOG ?= $(WORK)/logs/boot.log
boot: runtime
	@mkdir -p "$(dir $(XC3_LOG))"
	cd "$(WORK)" && TOTK_GPU_ALLOW_SUBMIT=$${TOTK_GPU_ALLOW_SUBMIT-1} TOTK_UNCAPPED=$${TOTK_UNCAPPED-0} TOTK_CONTROLS="$${TOTK_CONTROLS-$(abspath $(WORK))/user-data/controls.txt}" ./build/xc3-native-$(VERSION) rewritten/$(VERSION) boot 2> "$(abspath $(XC3_LOG))"; echo "exit $$?; log: $(XC3_LOG)"

# The player's mods, made into checked tables: exefs patches (mods/<display version>/<name>/exefs/*.pchtxt) -> <work>/patches/<version>,
# RomFS mods (files under their RomFS paths in $(DATA)/mods/<version>, the folder the app reads) -> its manifest.tsv
# (sizes and SHA-256 of the replacements and the originals).
DATA ?= $(HOME)/Library/Application Support/MacNativeGames/XC3
.PHONY: patches mods app
# The app's startup shaders (scripts/prepare_shader_seed.py): every shader of the game's own files translated ahead of play
# (make shader-prepare, scripts/translate_shaders.py: the RomFS, the add-ons in $(WORK)/extracted/aoc, main) and the variants
# met in play on this Mac, from the work folder's translation cache and the app's own (SEED_CACHE, SEED_APP_CACHE), so a fresh
# app does not translate them while playing. Game-derived: it stays in the work folder and the local app.
SEED_CACHE ?= $(WORK)/build/shader-cache/rt-totk-native-v4-unverified
SEED_APP_CACHE ?= $(DATA)/shader-cache
SEED_PREPARED ?= $(OUT)/shader-prepared
.PHONY: shader-prepare shader-seed shader-libs
shader-prepare: shader-tools
	"$(PY)" scripts/translate_shaders.py --out "$(SEED_PREPARED)" --translator "$(OUT)/shader-service/totk_xlate" \
	  --spirv-cross "$(OUT)/spirv-cross/spirv-cross" --main "$(WORK)/rewritten/$(VERSION)/main.patched.bin" \
	  "$(WORK)/extracted/$(VERSION)" $(wildcard $(WORK)/extracted/aoc/*)
shader-seed:
	"$(PY)" scripts/prepare_shader_seed.py --out "$(OUT)/shader-seed" "$(SEED_PREPARED)" "$(SEED_CACHE)" "$(SEED_APP_CACHE)"
# The seed's shaders compiled into Metal libraries (scripts/build_shader_libs.py, all or nothing), which the runtime loads
# instead of compiling them while playing; make app carries them when they serve the seed.
shader-libs:
	"$(PY)" scripts/build_shader_libs.py --work "$(WORK)" --seed
patches:
	"$(PY)" scripts/prepare_patches.py --work "$(WORK)" --version $(VERSION)
mods:
	"$(PY)" scripts/make_mod_manifest.py "$(DATA)/mods/$(VERSION)" --romfs "$(WORK)/extracted/$(VERSION)/romfs"

# The app: a launcher (settings window with presets, then the game) and, in Contents/Resources/game, everything the game
# reads: the runtime, the shader tools, the rewritten modules and the RomFS, cloned from the work folder (APFS
# copy-on-write, so no extra space on the same volume; a plain copy elsewhere). The game writes only to $(DATA) and
# ~/Library/Logs/MacNativeGames, so the app keeps working without the work folder. Its icon comes from the game's own
# control data (GAME=<base or update NSP> KEYS=<prod.keys>), or the app goes without one.
APP ?= Xenoblade Chronicles 3.app
IN_APP = $(APP)/Contents/Resources/game
# SIGN=0: build.py signs the app itself, after its RomFS image is put in a GameData bundle (tools/port_app/game_data.py)
SIGN ?= 1
GAME ?=
KEYS ?=
$(OUT)/launcher: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/launcher: app/launcher.m Makefile $(SOURCE_CONTENT)
	xcrun clang $(GAME_DEFINE) -std=gnu11 -O2 -Wall -Wextra -Werror -fobjc-arc app/launcher.m -framework Cocoa -o "$@"
$(OUT)/AppIcon.icns:
	@if [ -n "$(GAME)" ] && [ -n "$(KEYS)" ]; then cd scripts && "$(PY)" extract_app_icon.py "$(GAME)" --keys "$(KEYS)" --title 010074F013262000 --output "$(abspath $@)"; \
	 else echo "no GAME= / KEYS=: the app gets no icon"; fi
app: runtime shader-tools $(OUT)/launcher $(OUT)/AppIcon.icns
	rm -rf "$(APP)" && mkdir -p "$(APP)/Contents/MacOS" "$(IN_APP)/build/shader-service" "$(IN_APP)/build/spirv-cross" \
	  "$(IN_APP)/rewritten" "$(IN_APP)/extracted/$(VERSION)"
	cp "$(OUT)/launcher" "$(APP)/Contents/MacOS/Xenoblade Chronicles 3"
	cp -c "$(OUT)/xc3-native-$(VERSION)" "$(IN_APP)/build/"
	cp -c "$(OUT)/shader-service/totk_xlate" "$(IN_APP)/build/shader-service/"
	cp -c "$(OUT)/spirv-cross/spirv-cross" "$(IN_APP)/build/spirv-cross/"
	cp -cR "$(WORK)/rewritten/$(VERSION)" "$(IN_APP)/rewritten/"
	cp -cR "$(WORK)/extracted/$(VERSION)/romfs" "$(IN_APP)/extracted/$(VERSION)/"
	[ ! -d "$(WORK)/extracted/firmware/shared-fonts" ] || cp -cR "$(WORK)/extracted/firmware" "$(IN_APP)/extracted/"
	[ "$(VERSION)" != v221 ] || [ ! -d "$(WORK)/extracted/aoc" ] || cp -cR "$(WORK)/extracted/aoc" "$(IN_APP)/extracted/"   # add-ons (2.2.1 only)
	[ ! -f "$(OUT)/shader-seed/seed-manifest.json" ] || cp -cR "$(OUT)/shader-seed" "$(IN_APP)/build/"   # make shader-seed first
	[ ! -f "$(OUT)/shader-libs/seed.txt" ] || ! "$(PY)" scripts/build_shader_libs.py --work "$(WORK)" --check >/dev/null || cp -cR "$(OUT)/shader-libs" "$(IN_APP)/build/"   # make shader-libs first
	[ -f "$(OUT)/AppIcon.icns" ] && cp "$(OUT)/AppIcon.icns" "$(APP)/Contents/Resources/" || true
	printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
	  '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
	  '<plist version="1.0"><dict>' \
	  '<key>CFBundleExecutable</key><string>Xenoblade Chronicles 3</string>' \
	  '<key>CFBundleIdentifier</key><string>org.macnativegames.xc3</string>' \
	  '<key>CFBundleName</key><string>Xenoblade Chronicles 3</string>' \
	  '<key>CFBundlePackageType</key><string>APPL</string>' \
	  '<key>CFBundleShortVersionString</key><string>$(DISPLAY_VERSION)</string>' \
	  '<key>CFBundleVersion</key><string>1</string>' \
	  '<key>CFBundleIconFile</key><string>AppIcon</string>' \
	  '<key>LSMinimumSystemVersion</key><string>26.0</string>' \
	  '<key>LSApplicationCategoryType</key><string>public.app-category.role-playing-games</string>' \
	  '<key>NSHighResolutionCapable</key><true/>' \
	  '<key>XC3Version</key><string>$(VERSION)</string>' \
	  '</dict></plist>' > "$(APP)/Contents/Info.plist"
	@if [ "$(SIGN)" = "1" ]; then codesign --force --sign - -r='designated => identifier "org.macnativegames.xc3"' "$(APP)"; fi   # the bundle ID as requirement (build_app.sign_app)
	@echo "built $(APP) for $(DISPLAY_VERSION)"

# Install the app where Launchpad and Spotlight look: /Applications, or ~/Applications when that is not writable.
INSTALL_DIR ?= $(shell [ -w /Applications ] && echo /Applications || echo $(HOME)/Applications)
.PHONY: install
install: app
	mkdir -p "$(INSTALL_DIR)" && rm -rf "$(INSTALL_DIR)/$(APP)" && cp -cR "$(APP)" "$(INSTALL_DIR)/"
	/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$(INSTALL_DIR)/$(APP)"
	@echo "installed $(INSTALL_DIR)/$(APP)"

clean:
	rm -rf "$(OUT)/obj" $(addprefix "$(OUT)/xc3-native-,$(addsuffix ",$(VERSIONS)))
