/* Unified nn::fs host layer: RomFS (romfs.c) plus writable save, temporary and cache storage. */
#pragma once
#include <stddef.h>
#include <stdint.h>

void *runtime_fs_host_override(const char *name);

/* romfs.c */
int runtime_romfs_loose_size(const char *rel, uint64_t *out);
int runtime_romfs_loose_pread(const char *rel, uint64_t off, void *buf, uint64_t n);
/* pak_fs.c: files inside ShooterGame-Switch.pak and DLC paks. 1 = file, 0 = directory, -1 = absent. */
typedef struct PakStream PakStream;
int runtime_pak_kind(const char *rel);
int runtime_pak_load(const char *rel, uint8_t **out, uint64_t *size);
PakStream *runtime_pak_stream_open(const char *rel, uint64_t *size);
int runtime_pak_stream_read(PakStream *st, uint64_t off, void *buf, uint64_t n);
void runtime_pak_stream_close(PakStream *st);
unsigned runtime_pak_list(const char *dir, int (*emit)(void *ctx, const char *name, int is_dir, int64_t size), void *ctx);
#ifdef GAME_ARK
int runtime_ark_extract_shaders(const char *out_corpus);
#endif
int runtime_romfs_owns(const char *path);
int runtime_romfs_handle(uint64_t h);
unsigned runtime_romfs_open(uint64_t *out, const char *path, int mode);
unsigned runtime_romfs_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size);
unsigned runtime_romfs_size(int64_t *out, uint64_t h);
void runtime_romfs_close(uint64_t h);
unsigned runtime_romfs_entry_type(int *out, const char *path);
unsigned runtime_ark_entry_type(int *out, const char *path);
/* Immediate children of a RomFS directory ("" is the mount root). emit returns non-zero to stop. */
unsigned runtime_romfs_list(const char *path, int (*emit)(void *ctx, const char *name, int is_dir, int64_t size), void *ctx);

/* account.c: the local user identity */
void runtime_account_uid(uint64_t out[2]);

#if defined(GAME_BOTW) || defined(GAME_DKB) || defined(GAME_ARK)
/* aoc_romfs.c (Breath of the Wild only): the add-on content volumes. fs_host.c and services.c call them through these
   macros, appended to their existing lines, so the Tears of the Kingdom builds preprocess to the same text. */
void runtime_aoc_announce(void);
int runtime_aoc_count(void);
int runtime_aoc_list(int *out, int offset, int count);
unsigned runtime_aoc_cache_size(uint64_t *out, int index);
unsigned runtime_aoc_mount(const char *name, int index, void *cache, uint64_t size);
int runtime_aoc_owns(const char *path);
int runtime_aoc_owns_name(const char *name);
void runtime_aoc_unmount(const char *name);
unsigned runtime_aoc_open(uint64_t *out, const char *path, int mode);
int runtime_aoc_handle(uint64_t h);
unsigned runtime_aoc_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size);
unsigned runtime_aoc_size(int64_t *out, uint64_t h);
void runtime_aoc_close(uint64_t h);
unsigned runtime_aoc_entry_type(int *out, const char *path);
#ifdef GAME_ARK
unsigned runtime_aoc_directory(const char *path, int (*cb)(void *ctx, const char *name, int is_dir, int64_t size), void *user);
int runtime_aoc_pak_count(void);
int runtime_aoc_pak_info(int i, int *out_fd, uint64_t *out_off, uint64_t *out_size, char *out_name, size_t name_cap);
#endif
#define BOTW_AOC_OPEN(out, path, mode) if (runtime_aoc_owns(path)) return runtime_aoc_open((out), (path), (mode));
#define BOTW_AOC_READ(out, h, off, buf, size) if (runtime_aoc_handle(h)) return runtime_aoc_read((out), (h), (off), (buf), (size));
#define BOTW_AOC_SIZE(out, h) if (runtime_aoc_handle(h)) return runtime_aoc_size((out), (h));
#define BOTW_AOC_CLOSE(h) if (runtime_aoc_handle(h)) { runtime_aoc_close(h); return; }
#define BOTW_AOC_TYPE(out, path) if (runtime_aoc_owns(path)) return runtime_aoc_entry_type((out), (path));
#define BOTW_AOC_UNMOUNT(name) if (runtime_aoc_owns_name(name)) { runtime_aoc_unmount(name); return; }
#define BOTW_AOC_DIRECTORY(path) if (runtime_aoc_owns(path)) fprintf(stderr, "[aoc] OpenDirectory %s: add-on packs list no folders\n", (path));
#define BOTW_AOC_TABLE {"_ZN2nn2fs17MountAddOnContentEPKciPvm", runtime_aoc_mount}, {"_ZN2nn2fs31QueryMountAddOnContentCacheSizeEPmi", runtime_aoc_cache_size},
#else
#define BOTW_AOC_OPEN(out, path, mode)
#define BOTW_AOC_READ(out, h, off, buf, size)
#define BOTW_AOC_SIZE(out, h)
#define BOTW_AOC_CLOSE(h)
#define BOTW_AOC_TYPE(out, path)
#define BOTW_AOC_UNMOUNT(name)
#define BOTW_AOC_DIRECTORY(path)
#define BOTW_AOC_TABLE
#endif
