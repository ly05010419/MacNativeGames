/* The common MacNativeGames launcher owns the data folder, backups and
   restarts. The signed app is read-only, including its local shader seed. */
#include "app_launcher.h"
#include "../runtime/game_version.h"
#include "../third_party/d2r_gfx/gfx/nvn/dmsh_chain.h"

int main(int argc, char **argv) {
    int check = launcher_check_asked(argc, argv, GAME_NAME);
    if (check < 0) return 2;
    struct launcher_bundle b;
    if (launcher_find_bundle(&b)) return 1;

    char runtime[PATH_MAX], modules[PATH_MAX], romfs[PATH_MAX], fonts[PATH_MAX], path[PATH_MAX];
    launcher_join(runtime, b.game, "build/jamboree-native");
    launcher_join(modules, b.game, "rewritten/local");
    launcher_join(romfs, b.game, "romfs");
    launcher_join(fonts, b.game, "fonts");
    if (access(runtime, X_OK)) { perror(runtime); return 1; }
    const char *required[] = {
        "rewritten/local/main.patched.bin", "rewritten/local/sdk.patched.bin",
        "rewritten/local/subsdk0.patched.bin", "rewritten/local/nro",
        "romfs/romfs.bin", "romfs/runtime-index.bin", "fonts/0-standard.bfttf",
        "build/shader-seed/seed-manifest.json", "build/shader-service/totk_xlate",
        "build/spirv-cross/spirv-cross", NULL
    };
    for (int i = 0; required[i]; ++i) {
        launcher_join(path, b.game, required[i]);
        if (access(path, R_OK)) { perror(path); return 1; }
    }
    if (check) { puts(GAME_NAME " launcher and local resources present"); return 0; }

    char folder[PATH_MAX], cache[PATH_MAX], slot[PATH_MAX];
    struct launcher_data d;
    if (launcher_data_folder(folder, &b, GAME_NAME, "JAMBOREE_DATA_DIR", NULL, GAME_FOLDER)) return 1;
    launcher_data_files(&d, folder);
    launcher_join(cache, d.data, "shader-cache");
    mkdir(cache, 0755);
    launcher_join(cache, d.data, "shader-cache/rt-" DMSH_CHAIN);
    launcher_join(slot, d.data, "game-slot");
    mkdir(cache, 0755);
    mkdir(slot, 0755);
    launcher_common_env(&d, cache, romfs, fonts, slot, GAME_NAME ".app");
    launcher_set_locale();
    setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1);
    setenv("TOTK_GPU_WIDEN", "1", 1);
    setenv("TOTK_GPU_BLOCKRT", "1", 1);
    setenv("TOTK_GPU_MIDCLEAR", "1", 1);
    setenv("TOTK_GPU_KEEPALIVE", "0", 0);
    setenv("TOTK_CONTROLS", d.controls, 0);
    launcher_join(path, d.data, "graphics.txt");
    setenv("ODYSSEY_GFX_SETTINGS", path, 1);  /* shared picture filters */
    launcher_join(path, d.data, "face-buttons.txt");
    FILE *face = fopen(path, "r");
    if (face) {
        char mode[16];
        if (fscanf(face, "%15s", mode) == 1 && (!strcmp(mode, "position") || !strcmp(mode, "label")))
            setenv("TOTK_FACE_BUTTONS", mode, 0);
        fclose(face);
    }
    launcher_join(path, d.data, "shader-list-contribution.txt");
    setenv("TOTK_SHADER_CONTRIB", path, 0);
    struct launcher_play play = {.name = GAME_NAME, .data = &d, .runtime = runtime,
                                 .argv0 = "jamboree-native", .modules = modules, .stamp_with_pid = 1};
    return launcher_play(&play);
}
