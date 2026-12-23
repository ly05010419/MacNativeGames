/* The names the application's RomFS is mounted under (games/totk/runtime/romfs_mounts.h), without game files or keys:
   Horizon mounts the same RomFS under every name nn::fs::MountRom is given (Tears of the Kingdom NS2: main mounts it, then
   its porter NRO again under its own name), and nn::fs::Unmount removes one name only. */
#include "../games/totk/runtime/romfs_mounts.h"
#include <stdio.h>
#include <string.h>

static int cases, failures;
static void expect(int ok, const char *what) {
    cases++;
    if (!ok) { failures++; printf("FAIL: %s\n", what); }
}
static int same(const char *a, const char *b) { return a && b && !strcmp(a, b); }

int main(void) {
    RomfsMounts m;
    memset(&m, 0, sizeof m);
    expect(romfs_mounts_relative(&m, "content:/Pack/a.pack") == NULL, "no name before the first mount");
    expect(!romfs_mounts_owns(&m, "content:/Pack/a.pack"), "nothing owned before the first mount");
    expect(romfs_mounts_count(&m) == 0, "no names at first");

    expect(romfs_mounts_add(&m, "content") == 1, "the first name is added");
    expect(romfs_mounts_add(&m, "content") == 0, "the same name again is already there");
    expect(romfs_mounts_count(&m) == 1, "one name after mounting it twice");
    expect(same(romfs_mounts_relative(&m, "content:/Pack/a.pack"), "Pack/a.pack"), "a path under the first name");

    expect(romfs_mounts_add(&m, "porter") == 1, "a second name is added");
    expect(romfs_mounts_count(&m) == 2, "two names");
    expect(same(romfs_mounts_relative(&m, "porter:/Data/b.bin"), "Data/b.bin"), "a path under the second name");
    expect(same(romfs_mounts_relative(&m, "content:/Pack/a.pack"), "Pack/a.pack"), "the first name still resolves");
    expect(romfs_mounts_owns(&m, "porter:/Data/b.bin") && romfs_mounts_owns(&m, "content:/x"), "both names are owned");
    expect(!romfs_mounts_owns(&m, "save:/x") && romfs_mounts_relative(&m, "save:/x") == NULL, "another mount is not");
    expect(!romfs_mounts_owns(&m, "port:/x") && !romfs_mounts_owns(&m, "porterx:/x"), "a name's prefix or extension is not");
    expect(!romfs_mounts_owns(&m, "porter") && !romfs_mounts_owns(&m, NULL), "a bare name or no path is not a path");
    expect(romfs_mounts_relative(&m, "porter:/../x") == NULL, "traversal under a name is refused");

    expect(romfs_mounts_remove(&m, "save") == 0, "removing a name that is not mounted");
    expect(romfs_mounts_remove(&m, "content") == 1, "removing the first name");
    expect(romfs_mounts_relative(&m, "content:/Pack/a.pack") == NULL, "the removed name no longer resolves");
    expect(same(romfs_mounts_relative(&m, "porter:/Data/b.bin"), "Data/b.bin"), "the other name still resolves");
    expect(romfs_mounts_count(&m) == 1, "one name left");
    expect(romfs_mounts_add(&m, "content") == 1, "a removed name can be mounted again");

    char name[8];
    for (int i = 0; romfs_mounts_count(&m) < ROMFS_MOUNT_NAMES; i++) {
        snprintf(name, sizeof name, "n%d", i);
        expect(romfs_mounts_add(&m, name) == 1, "filling the table");
    }
    expect(romfs_mounts_add(&m, "onemore") == -1, "no room past the table");
    expect(romfs_mounts_add(&m, "porter") == 0, "a mounted name is still there when the table is full");

    /* A name that shows one folder only: Breath of the Wild NS2's own program holds nothing but .nrr, and its data is the
       Switch 1 program's, mounted under another name (game_version.h GAME_ROMFS_OWN_FOLDER). */
    memset(&m, 0, sizeof m);
    expect(romfs_mounts_add_folder(&m, "content", ".nrr") == 1, "a name that shows one folder is added");
    expect(romfs_mounts_add(&m, "conorig") == 1, "a name that shows the whole RomFS beside it");
    expect(same(romfs_mounts_relative(&m, "content:/.nrr/All.nrr"), ".nrr/All.nrr"), "a path in the folder");
    expect(same(romfs_mounts_relative(&m, "content:/.nrr"), ".nrr"), "the folder itself");
    expect(romfs_mounts_relative(&m, "content:/System/Version.txt") == NULL, "a path outside the folder is not there");
    expect(romfs_mounts_relative(&m, "content:/.nrrx/a") == NULL, "a folder whose name only starts the same is not there");
    expect(same(romfs_mounts_relative(&m, "content://.nrr//./All.nrr"), ".nrr/All.nrr"), "a path in the folder, read as the console reads it");
    expect(romfs_mounts_relative(&m, "content:/.nrr/../System/Version.txt") == NULL, "a path that climbs out of the folder is not there");
    expect(romfs_mounts_owns(&m, "content:/System/Version.txt"), "a path outside the folder is still that mount's");
    expect(same(romfs_mounts_relative(&m, "conorig:/System/Version.txt"), "System/Version.txt"), "the other name shows everything");
    expect(romfs_mounts_remove(&m, "content") == 1 && romfs_mounts_add(&m, "content") == 1, "mounted again as the whole RomFS");
    expect(same(romfs_mounts_relative(&m, "content:/System/Version.txt"), "System/Version.txt"), "the folder went with the old mount");

    printf("%d RomFS mount cases\n", cases);
    return failures != 0;
}
