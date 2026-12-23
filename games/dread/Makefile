# Metroid Dread native runtime. Self-contained: the Horizon host (runtime/), the rewriter (third_party/d2r), the NVN-on-Metal
# layer (third_party/d2r_gfx), the shader translator (prebuilt/) and the scripts are this folder's own copies, forked from
# games/totk by way of games/by3; nothing here reads another game's folder. Everything generated goes to the work folder.
# Inputs come from scripts/extract_exefs.py, scripts/extract_romfs.py and the rewrite (see README.md), then:
#   make prepare   # scripts/prepare_runtime.py: tables, RomFS index, fonts config
#   make runtime   # ../Dread_build/build/dread-native
#   make probe     # map and link the three modules, then 4,000 cross-module calls on 4 threads (no game code runs)
#   make boot      # run it from the work folder (cwd: extracted/ and rewritten/ are read relative to it)

# opus and libvpx come from the repository's tools/deps: made once per Mac from pinned sources (no Homebrew).
# make runs here (games/<game>); set a *_PREFIX to use another build.
GAME_DEFINE := -DGAME_DREAD=1   # the game's identity macro on every compile (tests/test_game_define.py)
OPUS_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix opus),$(error tools/deps could not make opus))
VPX_PREFIX ?= $(or $(shell python3 ../../tools/deps prefix libvpx),$(error tools/deps could not make libvpx))

WORK ?= ../Dread_build
OUT := $(WORK)/build
include sources.mk   # $(SOURCE_CONTENT)
PY ?= python3
NATIVE_OPT ?= -O2
GAME_CPPFLAGS = $(if $(filter v100,$(GAME_DIR)),-DDREAD_V100=1,)

GFX_SRC := $(wildcard third_party/d2r_gfx/gfx/nvn/*.c third_party/d2r_gfx/gfx/nvn/*.m third_party/d2r_gfx/gfx/nvn/*.S third_party/d2r_gfx/gfx/tex/*.c third_party/d2r_gfx/gfx/tex/*.m)
GFX_OBJECTS := $(patsubst %,$(OUT)/obj/%.o,$(GFX_SRC))
GFX_HEADERS := $(wildcard third_party/d2r_gfx/gfx/nvn/*.h third_party/d2r_gfx/gfx/nvn/*.inc third_party/d2r_gfx/gfx/nvn/include/*.h third_party/d2r_gfx/host/*.h)
GFX_FLAGS := -std=gnu11 -Wno-error -Wno-unused-function -Wno-unused-parameter -fobjc-arc -Ithird_party/d2r_gfx/gfx/nvn/include

RUNTIME_SRC := $(filter-out runtime/frontend_ios.m,$(wildcard runtime/*.c runtime/*.m runtime/*.S))
RUNTIME_HEADERS := $(wildcard runtime/*.h)
GENERATED := $(OUT)/runtime_tables.h $(OUT)/romfs_config.h $(OUT)/shared_fonts_config.h

.PHONY: prepare runtime probe boot clean
prepare:
	"$(PY)" scripts/prepare_runtime.py --work "$(WORK)"

$(GENERATED):
	@echo "missing $@: run make prepare" && false

$(OUT)/obj/%.o: % $(GFX_HEADERS) Makefile $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) $(NATIVE_OPT) $(GAME_CPPFLAGS) -g -Wall -Wextra $(GFX_FLAGS) -c "$<" -o "$@"

# The game binary and its launcher run on macOS 26 whatever SDK builds them: with no minimum, clang and ld take the
# SDK's version (Launcher 1.1.5, made on macOS 27, carried runtimes of minos 27.2 that macOS 26 refused, #2395). Set only on
# these targets (make passes it to what they are made of): the translator and spirv-cross targets keep their own flags.
$(OUT)/dread-native: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/dread-native: $(RUNTIME_SRC) $(RUNTIME_HEADERS) $(GENERATED) $(GFX_OBJECTS) Makefile $(SOURCE_CONTENT)
	xcrun clang $(GAME_DEFINE) -std=c11 $(NATIVE_OPT) $(GAME_CPPFLAGS) -g -Wall -Wextra -Werror -Wno-deprecated-declarations \
	  -Ithird_party/d2r_gfx/gfx/nvn/include -I$(OUT) -I$(OPUS_PREFIX)/include/opus -I$(VPX_PREFIX)/include \
	  $(RUNTIME_SRC) $(GFX_OBJECTS) $(OPUS_PREFIX)/lib/libopus.a $(VPX_PREFIX)/lib/libvpx.a \
	  -framework Metal -framework MetalFX -framework Foundation -framework QuartzCore -framework ImageIO -framework CoreGraphics \
	  -framework CoreText -framework UniformTypeIdentifiers -fobjc-arc -framework Cocoa -framework CoreVideo -framework CoreFoundation \
	  -framework AudioToolbox -framework GameController -framework CoreHaptics -framework IOKit -o "$@"

runtime: $(OUT)/dread-native

# The runtime shader translation the graphics layer starts on first use: <work>/build/shader-service/totk_xlate (the
# repository's prebuilt NativeAOT translator, checked against its SHA-256) and <work>/build/spirv-cross/spirv-cross,
# built like build_app.py does (same pinned commit, sources and flags as SPIRV-Cross's CMake Release build).
SPIRV_CROSS_PROGRAM := $(shell python3 ../../tools/deps program spirv-cross)
.PHONY: shader-tools
shader-tools: $(OUT)/shader-service/totk_xlate $(OUT)/spirv-cross/spirv-cross
$(OUT)/shader-service/totk_xlate: prebuilt/macos-arm64/totk_xlate prebuilt/macos-arm64/totk_xlate.sha256 $(SOURCE_CONTENT)
	@mkdir -p "$(dir $@)"
	test "$$(shasum -a 256 "$<" | cut -d' ' -f1)" = "$$(cut -d' ' -f1 "prebuilt/macos-arm64/totk_xlate.sha256")"
	cp "$<" "$@" && chmod +x "$@"
$(OUT)/spirv-cross/spirv-cross: $(SPIRV_CROSS_PROGRAM)
	@mkdir -p "$(dir $@)"
	cp "$(SPIRV_CROSS_PROGRAM)" "$@" && chmod +x "$@"

.PHONY: shader-seed shader-libs
shader-seed: shader-tools
	"$(PY)" scripts/prepare_shader_seed.py --romfs "$(WORK)/extracted/$(GAME_DIR)/romfs" --output "$(OUT)/shader-seed" \
	  --translator "$(OUT)/shader-service/totk_xlate" --spirv-cross "$(OUT)/spirv-cross/spirv-cross" --version $(GAME_DIR)
shader-libs:
	"$(PY)" scripts/build_shader_libs.py --work "$(WORK)" --seed

# The game version the boot, the probe and the mods use (runtime/game_version.h TOTK_GAME_DIR).
GAME_DIR = $(or $(DREAD_VERSION),v210)

# DREAD_LOG: where the boot's stderr goes (the host is loud on purpose; every abort names what is missing).
DREAD_LOG ?= $(WORK)/logs/boot.log
boot: runtime
	@mkdir -p "$(dir $(DREAD_LOG))"
	@"$(PY)" scripts/build_shader_libs.py --work "$(WORK)" --check || echo "warning: the shader libraries do not serve the prepared seed (make shader-seed shader-libs); shaders will compile while playing"
	cd "$(WORK)" && TOTK_HEADLESS=$${TOTK_HEADLESS-} ./build/dread-native rewritten/$(GAME_DIR) boot 2> "$(abspath $(DREAD_LOG))"; echo "exit $$?; log: $(DREAD_LOG)"

probe: runtime
	cd "$(WORK)" && ./build/dread-native rewritten/$(GAME_DIR) probe

# The player's RomFS mods (mods/<name>/romfs/...) -> their manifest.tsv (sizes and SHA-256 of the replacements and the
# originals).
.PHONY: mods app
mods:
	for d in mods/*/romfs; do [ -d "$$d" ] && "$(PY)" scripts/make_mod_manifest.py "$$d" --romfs "$(WORK)/extracted/$(GAME_DIR)/romfs"; done; true

# The app: a small launcher bundle (settings window with presets, then the game) that runs the game from the work
# folder, which it names in Info.plist (DreadWorkFolder): nothing large is copied. Its icon comes from the game's own
# control data (GAME=<card image or NSP> KEYS=<prod.keys>), or the app goes without one.
APP ?= Metroid Dread.app
GAME ?=
KEYS ?=
$(OUT)/launcher: export MACOSX_DEPLOYMENT_TARGET := 26.0
$(OUT)/launcher: app/launcher.m Makefile $(SOURCE_CONTENT)
	xcrun clang $(GAME_DEFINE) -std=gnu11 -O2 -Wall -Wextra -Werror -fobjc-arc app/launcher.m -framework Cocoa -o "$@"
$(OUT)/AppIcon.icns:
	@if [ -n "$(GAME)" ] && [ -n "$(KEYS)" ]; then cd scripts && "$(PY)" extract_app_icon.py "$(GAME)" --keys "$(KEYS)" --title 010093801237c000 --output "$(abspath $@)"; \
	 else echo "no GAME= / KEYS=: the app gets no icon"; fi
app: runtime shader-tools $(OUT)/launcher $(OUT)/AppIcon.icns
	rm -rf "$(APP)" && mkdir -p "$(APP)/Contents/MacOS" "$(APP)/Contents/Resources"
	cp "$(OUT)/launcher" "$(APP)/Contents/MacOS/Metroid Dread"
	[ -f "$(OUT)/AppIcon.icns" ] && cp "$(OUT)/AppIcon.icns" "$(APP)/Contents/Resources/" || true
	printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
	  '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
	  '<plist version="1.0"><dict>' \
	  '<key>CFBundleExecutable</key><string>Metroid Dread</string>' \
	  '<key>CFBundleIdentifier</key><string>org.macnativegames.dread</string>' \
	  '<key>CFBundleName</key><string>Metroid Dread</string>' \
	  '<key>CFBundlePackageType</key><string>APPL</string>' \
	  '<key>CFBundleShortVersionString</key><string>2.1.0</string>' \
	  '<key>CFBundleVersion</key><string>1</string>' \
	  '<key>CFBundleIconFile</key><string>AppIcon</string>' \
	  '<key>LSMinimumSystemVersion</key><string>26.0</string>' \
	  '<key>LSApplicationCategoryType</key><string>public.app-category.action-games</string>' \
	  '<key>NSHighResolutionCapable</key><true/>' \
	  '<key>DreadWorkFolder</key><string>$(abspath $(WORK))</string>' \
	  '</dict></plist>' > "$(APP)/Contents/Info.plist"
	codesign --force --sign - "$(APP)"
	@echo "built $(APP) (game data stay in $(abspath $(WORK)))"

# Install the (small) app where Launchpad and Spotlight look: /Applications, or ~/Applications when that is not writable.
INSTALL_DIR ?= $(shell [ -w /Applications ] && echo /Applications || echo $(HOME)/Applications)
.PHONY: install
install: app
	mkdir -p "$(INSTALL_DIR)" && rm -rf "$(INSTALL_DIR)/$(APP)" && cp -R "$(APP)" "$(INSTALL_DIR)/"
	/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$(INSTALL_DIR)/$(APP)"
	@echo "installed $(INSTALL_DIR)/$(APP)"

# Native unit tests (synthetic data, no game files): texel region writes vs the whole-level path, and the movie decoder's
# Stop and Reset with a frame still held, in buffer and texture mode (tests/movie_stop, AddressSanitizer).
.PHONY: test
test: $(OUT)/test-texel-region $(OUT)/test-movie-stop
	"$(OUT)/test-texel-region"
	"$(OUT)/test-movie-stop"
$(OUT)/test-movie-stop: tests/movie_stop/test.c runtime/movie_host.c runtime/movie_host.h Makefile
	@mkdir -p "$(dir $@)"
	xcrun clang -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
	  -I$(VPX_PREFIX)/include -Ithird_party/d2r_gfx/gfx/nvn/include \
	  runtime/movie_host.c tests/movie_stop/test.c $(VPX_PREFIX)/lib/libvpx.a -o "$@"
$(OUT)/test-texel-region: tests/texel_region/test.c third_party/d2r_gfx/gfx/nvn/nvn_tex.c third_party/d2r_gfx/gfx/tex/nvn_deswizzle.c
	@mkdir -p "$(dir $@)"
	xcrun clang $(GAME_DEFINE) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -Ithird_party/d2r_gfx/gfx/nvn -Ithird_party/d2r_gfx/gfx/tex $^ -o "$@"

clean:
	rm -rf "$(OUT)/obj" "$(OUT)/dread-native"
