/* What a game's path means inside its RomFS (shared/runtime/romfs_path.h), with synthetic names; no game files/keys. The
   paths themselves are read by fs_path.h (tests/test_fs_path.c). Ocarina of Time, Fire Emblem, Metroid Dread and the
   others whose own remedies these cases came from all use this one now. */
#include "../shared/runtime/romfs_path.h"

typedef struct { const char *mount, *path, *expected; } Case;
int main(void) {
    const Case cases[] = {
        {"content", "content:/Sound/Resource/Stream/opening.bwav", "Sound/Resource/Stream/opening.bwav"},
        {"content", "content://Sound/Resource/Stream/opening.bwav", "Sound/Resource/Stream/opening.bwav"},
        {"content", "content:////Sound/Resource/Stream/opening.bwav", "Sound/Resource/Stream/opening.bwav"},
        {"content", "content://Voice/Resource//Stream/line.bwav", "Voice/Resource/Stream/line.bwav"},   /* Ocarina of Time */
        {"Contents", "Contents:/Sound/Data/Dispos//data.elf.zst", "Sound/Data/Dispos/data.elf.zst"},   /* Fire Emblem */
        {"rom", "rom:/system/snd/../../sounds/streams/title.bfstm", "sounds/streams/title.bfstm"},   /* Metroid Dread */
        {"rom", "rom:/./data/board.nx", "data/board.nx"},   /* Mario Party */
        {"rom", "rom:/audio/wwise/bin/Switch/", "audio/wwise/bin/Switch"},   /* Pokemon Violet */
        {"rom", "rom:/dir\\sub\\file", "dir/sub/file"},
        {"rom", "rom:\\file", "file"},
        {"rom", "rom:/dir/../file", "file"},
        {"rom", "rom:/dir/a..b", "dir/a..b"},
        {"rom", "rom:/dir/.hidden", "dir/.hidden"},
        {"rom", "rom:/dir/文件.bin", "dir/文件.bin"},
        /* the mount itself has no name in the index */
        {"rom", "rom:/", ""},
        {"rom", "rom:////", ""},
        {"rom", "rom:/dir/..", ""},
        {"rom", "rom:/./", ""},
        /* never outside the RomFS */
        {"rom", "rom://../file", NULL},
        {"rom", "rom:/dir/../../file", NULL},
        {"rom", "rom:/dir//..//../file", NULL},
        /* another mount's, or no path of a mount */
        {NULL, "rom:/file", NULL},
        {"", "rom:/file", NULL},
        {"", ":/file", NULL},
        {"rom", NULL, NULL},
        {"rom", "", NULL},
        {"rom", "ro", NULL},
        {"rom", "rom", NULL},
        {"rom", "rom:", NULL},
        {"rom", "rom:file", NULL},
        {"rom", "/file", NULL},
        {"rom", "other:/file", NULL},
        {"rom", "rom2:/file", NULL},
        {"rom", "ro:/file", NULL},
        {"rom", "ROM:/file", NULL},
        {"rom", "rom:/dir/a:b", NULL},
    };
    const size_t count = sizeof cases / sizeof cases[0];
    for (size_t i = 0; i < count; ++i) {
        const Case *c = &cases[i];
        int file = c->expected && *c->expected, root = c->expected && !*c->expected;
        const char *result = romfs_path_relative(c->mount, c->path);
        if (!result != !file || (result && strcmp(result, c->expected)) || (result && !romfs_path_valid_relative(result))) {
            fprintf(stderr, "case %zu failed: %s -> %s (expected %s)\n", i, c->path ? c->path : "(null)",
                    result ? result : "(null)", c->expected ? c->expected : "(null)");
            return 1;
        }
        if (romfs_path_is_root(c->mount, c->path) != root) {
            fprintf(stderr, "case %zu failed: %s %s the mount itself\n", i, c->path ? c->path : "(null)", root ? "is not taken as" : "is taken as");
            return 1;
        }
    }

    /* The names of the index and of mounts are checked, not cleaned up. */
    const char *good[] = {"file", "dir/file", "dir/a..b", "dir/.hidden"}, *bad[] = {NULL, "", "/file", "dir//file", "dir/../file", "./file", "..", "dir\\file"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; ++i) if (!romfs_path_valid_relative(good[i])) { fprintf(stderr, "name %s refused\n", good[i]); return 1; }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) if (romfs_path_valid_relative(bad[i])) { fprintf(stderr, "name %s taken\n", bad[i]); return 1; }
    printf("PASS: %zu RomFS path cases\n", count);
    return 0;
}
