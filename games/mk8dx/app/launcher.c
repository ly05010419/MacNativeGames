/* Mario Kart 8 Deluxe.app launcher: points the runtime at the app's game files and the player's data folder, then runs it.
   The plumbing every port's launcher shares (the bundle, the data folder, backups, the common environment, logs, the run
   loop with the settings panel's "Restart now") is app_launcher.h, a link into shared/app/ (as games/p5r's); this file
   keeps what is this game's own.

   App:    Contents/MacOS/MK8DX (this); Contents/Resources/game/{build/mk8dx-native, build/shader-service/totk_xlate,
           build/spirv-cross/spirv-cross, build/shader-seed/, build/shader-libs/, rewritten/local,
           romfs/{index.json, runtime-index.bin, romfs.bin}, fonts/, mii-model/, aoc/<index>/} (scripts/package_app.py).
           The runtime finds its translator and the seed beside its build/ folder (totk_shader_rt.m root_dir) and the
           precompiled Metal libraries beside the path it was started by (nvn_mtl.m exe_rel): build/shader-libs.
           build/shader-seed and build/shader-libs are links into Contents/Helpers/ShaderData-<version>.bundle, and
           build/pipelines into Contents/Helpers/Pipelines.bundle (tools/port_app/shader_data.py, pipelines.py).
   Data:   ~/Library/Application Support/MacNativeGames/MK8DX (runtime/game_version.h GAME_FOLDER): profile/ (the saves),
           shader-cache/rt-<chain>/, game-slot/, backups/, commands.txt, last-run.log. MK8DX_DATA_DIR=<absolute dir> uses
           another folder.
   The game reads the console's Mii parts (runtime/mii_model.c) and the add-on content (runtime/fs_host.c) from folders
   the runtime would otherwise look for relative to its working folder, which launcher_play makes the data folder: both
   are given here as the bundle's own, absolute. */
#include "app_launcher.h"
#include "../third_party/d2r_gfx/gfx/nvn/dmsh_chain.h"   /* DMSH_CHAIN: the translation chain the shader cache is named by */

#define NAME "Mario Kart 8 Deluxe"

int main(int argc, char **argv) {
    int check = launcher_check_asked(argc, argv, NAME);
    if (check < 0) return 2;
    struct launcher_bundle b;
    if (launcher_find_bundle(&b)) return 1;
    char runtime[PATH_MAX], modules[PATH_MAX], romfs[PATH_MAX], fonts[PATH_MAX], mii[PATH_MAX], aoc[PATH_MAX];
    char main_module[PATH_MAX], index[PATH_MAX], shape[PATH_MAX];
    launcher_join(runtime, b.game, "build/mk8dx-native"); launcher_join(modules, b.game, "rewritten/local");
    launcher_join(romfs, b.game, "romfs"); launcher_join(fonts, b.game, "fonts");
    launcher_join(mii, b.game, "mii-model"); launcher_join(aoc, b.game, "aoc");
    launcher_join(main_module, modules, "main.patched.bin"); launcher_join(index, romfs, "runtime-index.bin");
    launcher_join(shape, mii, "ShapeHigh.dat");
    if (access(runtime, X_OK)) { perror(NAME ": missing runtime"); return 1; }
    if (access(main_module, R_OK) || access(index, R_OK)) { perror(NAME ": missing game data"); return 1; }
    if (access(shape, R_OK)) { perror(NAME ": missing the Mii parts"); return 1; }   /* runtime/mii_model.c stops without them */
    if (check) { puts(NAME " launcher: runtime and game data present; game was not launched"); return 0; }

    char folder[PATH_MAX]; struct launcher_data d;
    if (launcher_data_folder(folder, &b, NAME, "MK8DX_DATA_DIR", NULL, "MK8DX")) return 1;
    launcher_data_files(&d, folder);
    char cache[PATH_MAX], slot[PATH_MAX];
    launcher_join(cache, d.data, "shader-cache"); mkdir(cache, 0755);
    launcher_join(cache, d.data, "shader-cache/rt-" DMSH_CHAIN);   /* a new chain starts a cache of its own */
    launcher_join(slot, d.data, "game-slot");
    mkdir(cache, 0755); mkdir(slot, 0755);

    /* The graphics switches its test runs use (README.md): GPU submission with the wider barriers, render-target
       blocking and mid-pass clears. No GPU keep-alive spin kernels (they kept a MacBook Air's GPU busy for nothing,
       games/p5r 2026-11-22). */
    setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1);
    setenv("TOTK_GPU_WIDEN", "1", 1);
    setenv("TOTK_GPU_BLOCKRT", "1", 1);
    setenv("TOTK_GPU_MIDCLEAR", "1", 1);
    setenv("TOTK_GPU_KEEPALIVE", "0", 0);
    launcher_common_env(&d, cache, romfs, fonts, slot, "Mario Kart 8 Deluxe.app");
    setenv("TOTK_MII_MODEL", mii, 1);
    setenv("TOTK_AOC_DIR", aoc, 1);   /* an app built without the Booster Course Pass has no aoc/: the game lists none */
    /* The game's language follows the Mac's first preferred language (runtime/services.c reads TOTK_LOCALE). */
    launcher_set_locale();
    /* The player's button layout (runtime/controller_map.h), when controls.txt exists in the data folder. */
    setenv("TOTK_CONTROLS", d.controls, 0);
    /* Shader variants and pipelines the game met that the app's seed lacks, sent to the shader inbox when the settings
       panel's switch is on (totk_contrib_upload.h, GAME_INBOX_ID "mk8dx"; the data folder is this game's own): identifiers only. */
    char contrib[PATH_MAX]; launcher_join(contrib, d.data, "shader-list-contribution.txt");
    setenv("TOTK_SHADER_CONTRIB", contrib, 0);

    struct launcher_play play = {.name = NAME, .data = &d, .runtime = runtime, .argv0 = "mk8dx-native",
                                 .modules = modules, .stamp_with_pid = 1};
    return launcher_play(&play);
}
