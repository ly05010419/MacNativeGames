/* The mods' own heap tables (games/totk/runtime/romfs_heap.h, #2551), without game files or keys: a mods folder whose
   .heap/heap-default has a manifest carries them, and their table of one output size is used only while its
   app-manifest.tsv is the app's overlay manifest of that size, byte for byte. Run with an empty folder to work in. */
#include "../games/totk/runtime/romfs_heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int cases, failures;
static void expect(int ok, const char *what) {
    cases++;
    if (!ok) { failures++; printf("FAIL: %s\n", what); }
}
static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) { printf("cannot write %s\n", path); exit(2); }
    fputs(text, f);
    fclose(f);
}
static void folder(const char *path) {
    if (mkdir(path, 0755)) { printf("cannot make %s\n", path); exit(2); }
}

int main(int argc, char **argv) {
    if (argc != 2) { printf("usage: test-romfs-heap <an empty folder>\n"); return 2; }
    char mods[1024], heap[4096], path[4200], app[1024], mine[4200], small[16];
    snprintf(mods, sizeof mods, "%s/mods", argv[1]);
    folder(mods);
    expect(!romfs_heap_mods(NULL, heap, sizeof heap), "no mods folder: no heap tables");
    expect(!romfs_heap_mods("", heap, sizeof heap), "an empty mods folder name: none");
    expect(!romfs_heap_mods("0", heap, sizeof heap), "TOTK_ROMFS_MODS=0: none");
    expect(!romfs_heap_mods(mods, heap, sizeof heap), "a mods folder without .heap: none");
    snprintf(path, sizeof path, "%s/.heap", mods);
    folder(path);
    snprintf(path, sizeof path, "%s/.heap/heap-default", mods);
    folder(path);
    expect(!romfs_heap_mods(mods, heap, sizeof heap), ".heap whose heap-default has no manifest: none");
    snprintf(path, sizeof path, "%s/.heap/heap-default/manifest.tsv", mods);
    put(path, "# path\tsize\tsha256\toriginal_sha256\n");
    expect(romfs_heap_mods(mods, heap, sizeof heap), "heap-default with a manifest: the mods carry heap tables");
    snprintf(path, sizeof path, "%s/.heap", mods);
    expect(!strcmp(heap, path), "the heap tables are <mods>/.heap");
    expect(!romfs_heap_mods(mods, small, sizeof small), "a heap folder path that does not fit: none");

    snprintf(app, sizeof app, "%s/app-romfs-patches-out-2560x1440", argv[1]);
    folder(app);
    snprintf(mine, sizeof mine, "%s/romfs-patches-out", heap);
    folder(mine);
    snprintf(mine, sizeof mine, "%s/romfs-patches-out/2560x1440", heap);
    snprintf(path, sizeof path, "%s/manifest.tsv", app);
    put(path, "# made by make_output_res_overlay.py\nSystem/HeapSize/a.HeapDef.byml.zs\t9\taa\tbb\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_MISSING, "no table of this size: missing");
    folder(mine);
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_MISSING, "a folder of this size without its manifest: missing");
    snprintf(path, sizeof path, "%s/manifest.tsv", mine);
    put(path, "# made by make_mod_manifest.py\nSystem/HeapSize/a.HeapDef.byml.zs\t9\tcc\tbb\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "no app-manifest.tsv: not known to be made from this app");
    snprintf(path, sizeof path, "%s/app-manifest.tsv", mine);
    put(path, "# made by make_output_res_overlay.py\nSystem/HeapSize/a.HeapDef.byml.zs\t9\taa\tbb\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OK, "app-manifest.tsv is the app's manifest: used");
    snprintf(path, sizeof path, "%s/manifest.tsv", app);
    put(path, "# made by make_output_res_overlay.py\nSystem/HeapSize/a.HeapDef.byml.zs\t9\tdd\tbb\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "the app's table of this size changed: another build");
    put(path, "# made by make_output_res_overlay.py\nSystem/HeapSize/a.HeapDef.byml.zs\t9\taa\tbb\nmore\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "the app's manifest is longer: another build");
    put(path, "# made by make_output_res_overlay.py\n");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "the app's manifest is a prefix of the copy: another build");
    remove(path);
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "the app has no overlay of this size: not used");
    static char big[9000];
    memset(big, 'x', sizeof big - 1);
    put(path, big);
    snprintf(path, sizeof path, "%s/app-manifest.tsv", mine);
    put(path, big);
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "manifests longer than 8 KiB are not compared: not used");
    put(path, "");
    snprintf(path, sizeof path, "%s/manifest.tsv", app);
    put(path, "");
    expect(romfs_heap_mode(mine, app) == ROMFS_HEAP_OTHER_APP, "two empty manifests prove nothing: not used");
    printf("%d RomFS heap cases, %d failed\n", cases, failures);
    return failures ? 1 : 0;
}
