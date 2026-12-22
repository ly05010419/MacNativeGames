/* One game's romfs.c, or its reader of add-on content, with three files in place of the game's (tests/fs_path_calls.c has
   the calls, tests/test_fs_path.py builds the two together for every game). It includes the game's file to reach the index
   that file keeps to itself. */
#include DATA_SOURCE   /* -DDATA_SOURCE='"<game>/runtime/romfs.c"' from the test */
#include <stdint.h>
#include <string.h>

#if defined(TEST_ADD_ON) || defined(TEST_ARK_ADD_ON)
#define GIVE give_add_on
#else
#define GIVE give_romfs
#endif

/* The index as the runtime maps it: a head of 24 bytes, a record of 24 for each file, sorted by name, then the names.
   image: a file that holds text at 0, each file's bytes one after the other. */
void GIVE(int image, const char *const names[3], const char *const text[3]);
#ifdef TEST_ARK_ADD_ON   /* a tree of folders and files, each folder's children in one row */
void GIVE(int image, const char *const names[3], const char *const text[3]) {
    static char pool[] = "Layout" "Sound" "Resource" "Stream" "Common.bin" "line.bwav" "top.bin";
    static DmNode tree[] = {{1, 3, 0, 0, 0}, {4, 1, 0, 6, 0}, {5, 1, 6, 5, 0}, {0, 0, 44, 7, 1},   /* the root, Layout, Sound, top.bin */
        {0, 0, 25, 10, 1}, {6, 1, 11, 8, 0}, {7, 1, 19, 6, 0}, {0, 0, 35, 9, 1}};                  /* Common.bin, Resource, Stream, line.bwav */
    const int file[3] = {4, 7, 3};
    uint64_t offset = 0;
    (void)names;
    for (int i = 0; i < 3; i++) { tree[file[i]].a = offset; tree[file[i]].b = strlen(text[i]); offset += strlen(text[i]); }
    vols[0] = (AocVol){.index = 1, .fd = image, .nodes = tree, .node_count = sizeof tree / sizeof tree[0], .strs = pool, .strs_len = sizeof pool - 1, .mount = "aoc"};
    nvols = 1;
}
#else
void GIVE(int image, const char *const names[3], const char *const text[3]) {
    static uint8_t index[1024];
    uint64_t offset = 0; uint32_t name = 0;
    for (int i = 0; i < 3; i++) {
        uint64_t place[2] = {offset, strlen(text[i])}; uint32_t where[2] = {name, (uint32_t)strlen(names[i]) + 1};
        memcpy(index + 24 + 24 * i, place, sizeof place); memcpy(index + 24 + 24 * i + 16, where, sizeof where);
        memcpy(index + 24 + 24 * 3 + name, names[i], where[1]);
        offset += place[1]; name += where[1];
    }
#ifdef TEST_ADD_ON
    vols[0].index_bytes = index; vols[0].strings_offset = 24 + 24 * 3; vols[0].file_count = 3; vols[0].image_fd = image;
    strcpy(vols[0].mount, "aoc"); vols[0].loaded = 1;
#else
    index_bytes = index; strings_offset = 24 + 24 * 3; file_count = 3; image_fd = image;
#endif
}
#endif
