"""Breath of the Wild NS2 (GAME_BOTW2) Upgrade Pack (aocup:, AOC index 3) overlay, runtime concurrency,
cross-mount/nested NS2 protection, Builder fail-closed merge, autoload, and icons_mod tests.

Compiles the real games/totk/runtime/aoc_romfs.c, romfs.c, and autoload.c with -Wall -Wextra -Werror against minimal
host harnesses and synthetic TOTKRFS1 images, with zero game data and zero live game launches.
"""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
sys.path.insert(0, str(ROOT / 'tests'))

import make_mod_manifest  # noqa: E402
import mod_folder  # noqa: E402
from tools.builder import botw_formats as F, controller_mods, games, icons_mod, mod_botw, mod_library, mod_tools  # noqa: E402
from tools.builder_jobs import tabs  # noqa: E402

RUNTIME = ROOT / 'games/totk/runtime'
GFX_INC = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'

AOC_HARNESS = r'''
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Deterministic pause hook between handle_entry() lock release and pread() for fd-reuse race test. */
static pthread_mutex_t race_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t race_cv = PTHREAD_COND_INITIALIZER;
static int race_armed, race_paused, race_resume, race_fd = -1;

static void test_before_pread(int rfd) {
    pthread_mutex_lock(&race_mu);
    if (race_armed) {
        race_armed = 0;
        race_fd = rfd;
        race_paused = 1;
        pthread_cond_broadcast(&race_cv);
        while (!race_resume) pthread_cond_wait(&race_cv, &race_mu);
    }
    pthread_mutex_unlock(&race_mu);
}
#define AOC_TEST_BEFORE_PREAD(fd) test_before_pread(fd)

#include "aoc_romfs.c"

static jmp_buf fail_jmp;
static int fail_armed;
static char fail_msg[1024];

_Noreturn void runtime_fail(const char *message) {
    snprintf(fail_msg, sizeof fail_msg, "%s", message ? message : "(null)");
    if (fail_armed) longjmp(fail_jmp, 1);
    fprintf(stderr, "UNEXPECTED FAIL: %s\n", fail_msg);
    exit(99);
}

void runtime_boot_progress(const char *stage, uint64_t done, uint64_t total) { (void)stage; (void)done; (void)total; }
void dm_guest_write_prepare(void *addr, size_t size) { (void)addr; (void)size; }

/* Minimal game-data lookup reading key-value lines from TOTK_GAME_DATA/<file>. */
static char kv_buf[32][128];
static _Atomic unsigned kv_next;
static const char *read_kv(const char *file, const char *key) {
    const char *dir = getenv("TOTK_GAME_DATA");
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir ? dir : ".", file);
    FILE *f = fopen(path, "r");
    if (!f) runtime_fail("missing game data file");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char k[128], v[128];
        if (sscanf(line, "%127s %127s", k, v) == 2 && !strcmp(k, key)) {
            fclose(f);
            char *out = kv_buf[atomic_fetch_add(&kv_next, 1) % 32];
            snprintf(out, 128, "%s", v);
            return out;
        }
    }
    fclose(f);
    runtime_fail("missing game data key");
}
uint64_t runtime_game_number(const char *file, const char *key) { return strtoull(read_kv(file, key), NULL, 0); }
const char *runtime_game_sha256(const char *file, const char *key) { return read_kv(file, key); }
void runtime_game_data_path(const char *file, char *out, size_t cap) {
    const char *dir = getenv("TOTK_GAME_DATA");
    snprintf(out, cap, "%s/%s", dir ? dir : ".", file);
}

static int read_all(const char *path, char *out, size_t cap, int64_t *size_out) {
    uint64_t h = 0;
    unsigned r = runtime_aoc_open(&h, path, 1);
    if (r) return (int)r;
    int64_t sz = -1;
    if (runtime_aoc_size(&sz, h)) { runtime_aoc_close(h); return -1; }
    if (size_out) *size_out = sz;
    uint64_t got = 0;
    if ((size_t)sz > cap) { runtime_aoc_close(h); return -2; }
    if (runtime_aoc_read(&got, h, 0, out, (uint64_t)sz) || got != (uint64_t)sz) { runtime_aoc_close(h); return -3; }
    runtime_aoc_close(h);
    return 0;
}

#define CHECK(c, what) do { if (!(c)) { fprintf(stderr, "CHECK FAILED: %s\n", what); return 2; } } while (0)

typedef struct { uint64_t h; char buf[256]; uint64_t got; unsigned rc; } ReaderArgs;
static void *reader_thread(void *arg) {
    ReaderArgs *ra = (ReaderArgs *)arg;
    ra->rc = runtime_aoc_read(&ra->got, ra->h, 0, ra->buf, sizeof ra->buf);
    return NULL;
}

static pthread_mutex_t bar_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bar_cv = PTHREAD_COND_INITIALIZER;
static int bar_ready, bar_go;

static void *mount_worker(void *arg) {
    int *rc = (int *)arg;
    pthread_mutex_lock(&bar_mu);
    bar_ready++;
    pthread_cond_broadcast(&bar_cv);
    while (!bar_go) pthread_cond_wait(&bar_cv, &bar_mu);
    pthread_mutex_unlock(&bar_mu);
    *rc = (int)runtime_aoc_mount("aocup", 3, NULL, 0);
    return NULL;
}

static _Atomic int stress_stop;
static _Atomic int stress_bad;
static void *stress_toggler(void *arg) {
    (void)arg;
    for (int i = 0; i < 200; i++) {
        if (runtime_aoc_mount("aocup", 3, NULL, 0) != 0) atomic_store(&stress_bad, 1);
        sched_yield();
        runtime_aoc_unmount("aocup");
        sched_yield();
    }
    atomic_store(&stress_stop, 1);
    return NULL;
}
static void *stress_reader(void *arg) {
    (void)arg;
    while (!atomic_load(&stress_stop)) {
        (void)runtime_aoc_owns("aocup:/UI/StockItem/Armor_001_Head.sbitemico");
        (void)runtime_aoc_owns_name("aocup");
        uint64_t h = 0;
        unsigned r = runtime_aoc_open(&h, "aocup:/UI/StockItem/Armor_001_Head.sbitemico", 1);
        if (r == NOT_FOUND) continue;
        if (r != 0) { atomic_store(&stress_bad, 2); break; }
        char buf[256]; uint64_t got = 0;
        if (runtime_aoc_read(&got, h, 0, buf, sizeof buf) != 0 || got < 24 || memcmp(buf, "Yaz0", 4) != 0) {
            atomic_store(&stress_bad, 3);
            runtime_aoc_close(h);
            break;
        }
        runtime_aoc_close(h);
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *mode = argv[1];

    if (!strcmp(mode, "overlay")) {
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup");
        CHECK(runtime_aoc_mount("aoc", 1, NULL, 0) == 0, "mount aoc");

        int type = -1;
        CHECK(runtime_aoc_entry_type(&type, "aocup:/UI/StockItem/Armor_001_Head.sbitemico") == 0 && type == 1, "overlaid file type");
        CHECK(runtime_aoc_entry_type(&type, "aocup:/UI/StockItem") == 0 && type == 0, "overlaid parent dir type");
        char buf[512]; int64_t sz = 0;
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0, "read overlaid larger");
        CHECK(sz > 32 && !memcmp(buf, "Yaz0", 4) && memmem(buf, (size_t)sz, "FRES_MOD", 8) != NULL, "overlaid larger Yaz0 bytes");

        uint64_t h = 0, got = 0;
        CHECK(runtime_aoc_open(&h, "aocup:/UI/StockItem/Armor_001_Head.sbitemico", 1) == 0, "open overlaid for slice");
        char slice[16];
        CHECK(runtime_aoc_read(&got, h, 0, slice, 4) == 0 && got == 4 && !memcmp(slice, "Yaz0", 4), "offset 0 slice read");
        CHECK(runtime_aoc_read(&got, h, sz - 4, slice, 32) == 0 && got == 4 && !memcmp(slice, buf + sz - 4, 4), "EOF clamp read");
        CHECK(runtime_aoc_read(&got, h, sz + 1, slice, 4) == INVALID, "past-EOF offset rejected");
        runtime_aoc_close(h);

        fail_armed = 1;
        if (!setjmp(fail_jmp)) { runtime_aoc_close(h); CHECK(0, "double close must fail"); }
        fail_armed = 0;
        CHECK(strstr(fail_msg, "close invalid add-on content handle") && strstr(fail_msg, "already closed"), "double close msg");

        CHECK(read_all("aocup:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read overlaid SARC");
        CHECK(sz >= 0x20 && !memcmp(buf, "SARC", 4), "overlaid valid SARC bytes");

        CHECK(read_all("aocup:/Model/Armor_001.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read overlaid zstd TexH");
        CHECK(sz == 12 && !memcmp(buf, "\x28\xb5\x2f\xfd\x00\x00\x00\x00TEXH", 12), "overlaid zstd TexH bytes");

        CHECK(read_all("aocup:/Model/Unchanged.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read fallback file");
        CHECK(sz == 14 && !memcmp(buf, "ORIG_UNCHANGED", 14), "fallback bytes");

        CHECK(runtime_aoc_open(&h, "aocup:/Actor/OnlyInConorig.sbactorpack", 1) == NOT_FOUND, "conorig-only file not in aocup");

        const char *prot[][2] = {
            {"aocup:/.nrr/AllDll.Nin_Ounce_NVN2.nrr", "ORIG_NRR"},
            {"aocup:/.nro/libPorterDll.Nin_Ounce_NVN2.snro", "ORIG_NRO"},
            {"aocup:/Sub/Nested/.nro/hidden.bin", "ORIG_SUB_NRO_DIR"},
            {"aocup:/Sub/Nested/mod.nro", "ORIG_SUB_NRO_EXT"},
            {"aocup:/Sub/Nested/table.nrr", "ORIG_SUB_NRR_EXT"},
            {"aocup:/System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc", "ORIG_ROULEAU"},
            {"aocup:/System/AoCUpgradeVersion.txt", "1\n"},
            {"aocup:/System/Version.txt", "1.9.0\n"},
            {"aocup:/Pack/Bootup_Graphics.pack", "ORIG_NVN2_SHADERS"},
            {"aocup:/Shader/uking_mat.product.sbfsha", "ORIG_SBFSHA"},
            {"aocup:/Shader/custom.sharcb", "ORIG_SHARCB"},
        };
        for (size_t k = 0; k < sizeof prot / sizeof prot[0]; k++) {
            CHECK(read_all(prot[k][0], buf, sizeof buf, &sz) == 0, prot[k][0]);
            CHECK(sz == (int64_t)strlen(prot[k][1]) && !memcmp(buf, prot[k][1], (size_t)sz), prot[k][0]);
        }

        CHECK(read_all("aoc:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read aoc1");
        CHECK(sz == 14 && !memcmp(buf, "DLC1_BOOTUP_OK", 14), "aoc1 untouched by TOTK_ROMFS_MODS");

        puts("PASS: overlay");
        return 0;
    }

    if (!strcmp(mode, "fd-reuse-race")) {
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup");
        uint64_t h1 = 0;
        CHECK(runtime_aoc_open(&h1, "aocup:/UI/StockItem/Armor_001_Head.sbitemico", 1) == 0, "open h1");
        pthread_mutex_lock(&race_mu);
        race_armed = 1; race_paused = 0; race_resume = 0; race_fd = -1;
        pthread_mutex_unlock(&race_mu);

        ReaderArgs ra = { .h = h1 };
        pthread_t th;
        CHECK(pthread_create(&th, NULL, reader_thread, &ra) == 0, "create reader thread");

        /* Wait until reader has released handle lock and is paused right before pread(). */
        pthread_mutex_lock(&race_mu);
        while (!race_paused) pthread_cond_wait(&race_cv, &race_mu);
        int captured_fd = race_fd;
        pthread_mutex_unlock(&race_mu);
        CHECK(captured_fd >= 0, "captured reader fd");

        /* Close h1 while reader is in flight, then open a different file reusing the handle slot. */
        runtime_aoc_close(h1);
        uint64_t h2 = 0, got2 = 0; char buf2[512];
        CHECK(runtime_aoc_open(&h2, "aocup:/Pack/Bootup.pack", 1) == 0, "open h2 reusing slot");
        CHECK(h2 == h1, "handle slot reused");
        CHECK(runtime_aoc_read(&got2, h2, 0, buf2, sizeof buf2) == 0 && got2 >= 0x20 && !memcmp(buf2, "SARC", 4), "h2 reads valid SARC");
        /* Original fd must still be open (refcount held by in-flight reader), not closed or reused! */
        CHECK(fcntl(captured_fd, F_GETFD) != -1, "in-flight fd stays open until reader finishes");
        runtime_aoc_close(h2);

        /* Resume paused reader and verify it reads exact original Yaz0 icon bytes without error. */
        pthread_mutex_lock(&race_mu);
        race_resume = 1;
        pthread_cond_broadcast(&race_cv);
        pthread_mutex_unlock(&race_mu);
        pthread_join(th, NULL);

        CHECK(ra.rc == 0 && ra.got > 32 && !memcmp(ra.buf, "Yaz0", 4) && memmem(ra.buf, ra.got, "FRES_MOD", 8) != NULL, "in-flight reader got exact original bytes");
        /* After reader exits, deferred close() must have closed captured_fd (no fd leak). */
        CHECK(fcntl(captured_fd, F_GETFD) == -1 && errno == EBADF, "deferred close released fd cleanly");
        puts("PASS: fd-reuse-race");
        return 0;
    }

    if (!strcmp(mode, "concurrent-mount")) {
        /* 8 threads racing on first mount of unloaded volume 3. */
        pthread_t threads[8]; int rcs[8];
        for (int i = 0; i < 8; i++) CHECK(pthread_create(&threads[i], NULL, mount_worker, &rcs[i]) == 0, "spawn mount_worker");
        pthread_mutex_lock(&bar_mu);
        while (bar_ready < 8) pthread_cond_wait(&bar_cv, &bar_mu);
        bar_go = 1;
        pthread_cond_broadcast(&bar_cv);
        pthread_mutex_unlock(&bar_mu);
        for (int i = 0; i < 8; i++) { pthread_join(threads[i], NULL); CHECK(rcs[i] == 0, "concurrent first mount ok"); }

        /* Concurrent mount/unmount toggling vs lookup/open/read/close. */
        pthread_t tog[2], rdr[2];
        for (int i = 0; i < 2; i++) CHECK(pthread_create(&rdr[i], NULL, stress_reader, NULL) == 0, "spawn reader");
        for (int i = 0; i < 2; i++) CHECK(pthread_create(&tog[i], NULL, stress_toggler, NULL) == 0, "spawn toggler");
        for (int i = 0; i < 2; i++) pthread_join(tog[i], NULL);
        for (int i = 0; i < 2; i++) pthread_join(rdr[i], NULL);
        CHECK(atomic_load(&stress_bad) == 0, "stress mount/unmount/read race-free");
        puts("PASS: concurrent-mount");
        return 0;
    }

    if (!strcmp(mode, "disabled")) {
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup disabled");
        char buf[256]; int64_t sz = 0;
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0, "read orig icon");
        CHECK(sz == 9 && !memcmp(buf, "ORIG_ICON", 9), "orig icon bytes when disabled");
        puts("PASS: disabled");
        return 0;
    }

    if (!strcmp(mode, "expect-mount-fail")) {
        fail_armed = 1;
        if (!setjmp(fail_jmp)) {
            runtime_aoc_mount("aocup", 3, NULL, 0);
            fprintf(stderr, "expected mount failure, succeeded instead\n");
            return 3;
        }
        fail_armed = 0;
        /* Partial manifest validation failure must never publish overlays onto vols[2]. */
        CHECK(vols[2].overlays == NULL && vols[2].noverlay == 0, "no partial overlay published on failure");
        printf("FAIL_MSG:%s\n", fail_msg);
        return 0;
    }

    if (!strcmp(mode, "tamper-after-mount")) {
        CHECK(argc == 3, "need file path to tamper");
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount before tamper");
        FILE *f = fopen(argv[2], "wb");
        CHECK(f != NULL, "reopen mod file");
        fputs("TAMPERED_BYTES_DIFFERENT_SIZE!", f);
        fclose(f);
        uint64_t h = 0;
        fail_armed = 1;
        if (!setjmp(fail_jmp)) {
            runtime_aoc_open(&h, "aocup:/Pack/Bootup.pack", 1);
            fprintf(stderr, "expected open failure after tamper, succeeded instead\n");
            return 4;
        }
        fail_armed = 0;
        printf("FAIL_MSG:%s\n", fail_msg);
        return 0;
    }

    if (!strcmp(mode, "sarc-guard")) {
        CHECK(argc == 3, "need expected mode (valid|tampered)");
        int expect_titlebg_mod = !strcmp(argv[2], "valid");
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup sarc-guard");
        char buf[4096]; int64_t sz = 0;
        /* Direct-manifest SARCs with protected members MUST be rejected (original bytes served). */
        CHECK(read_all("aocup:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read Bootup.pack");
        CHECK(sz == 22 && !memcmp(buf, "ORIG_BOOTUP_PACK_BYTES", 22), "evil uncompressed SARC rejected on aocup");
        CHECK(read_all("aocup:/Model/Unchanged.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read Yaz0 evil target");
        CHECK(sz == 14 && !memcmp(buf, "ORIG_UNCHANGED", 14), "evil Yaz0-SARC rejected on aocup");
        CHECK(read_all("aocup:/Model/Armor_001.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read nested evil target");
        CHECK(sz == 9 && !memcmp(buf, "ORIG_TEXH", 9), "evil nested Yaz0-SARC rejected on aocup");
        /* Valid Yaz0-SARC mod with innocent member MUST be allowed. */
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0, "read valid Yaz0-SARC");
        CHECK(sz > 4 && !memcmp(buf, "Yaz0", 4), "valid Yaz0-SARC served on aocup");
        /* TitleBG.pack: allowed when protected member is byte-identical to aocup orig, rejected when tampered! */
        CHECK(read_all("aocup:/Pack/TitleBG.pack", buf, sizeof buf, &sz) == 0, "read TitleBG.pack");
        int has_mod = memmem(buf, (size_t)sz, "MOD_EFF_BYTES", 13) != NULL;
        CHECK(has_mod == expect_titlebg_mod, "TitleBG.pack allow/reject matches unmodified vs tampered protected member");
        puts("PASS: sarc-guard");
        return 0;
    }

    if (!strcmp(mode, "r3-guards")) {
        /* 1. Backslash normalization parity with mod_botw.py */
        CHECK(bw2_overlay_path_blocked("System\\Version.txt") == 1, "backslash System\\Version.txt");
        CHECK(bw2_overlay_path_blocked("Pack\\Bootup_Graphics.pack") == 1, "backslash Bootup_Graphics");
        CHECK(bw2_overlay_path_blocked("Sub\\.nro\\hidden.bin") == 1, "backslash .nro segment");
        CHECK(bw2_overlay_path_blocked("Sub\\Nested\\mod.nro") == 1, "backslash .nro suffix");
        CHECK(bw2_overlay_path_blocked("Shader\\x.bfsha") == 1, "backslash shader suffix");
        CHECK(bw2_overlay_path_blocked("Actor\\Safe.bxml") == 0, "backslash safe file");

        /* 2. Mount aocup with corrupt/adversarial archives in TOTK_ROMFS_MODS: ALL must be rejected! */
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup r3-guards");
        char buf[512]; int64_t sz = 0;
        CHECK(read_all("aocup:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0 && sz == 22 && !memcmp(buf, "ORIG_BOOTUP_PACK_BYTES", 22), "corrupt .pack rejected");
        CHECK(read_all("aocup:/Model/Armor_001.TexH.sbfres", buf, sizeof buf, &sz) == 0 && sz == 9 && !memcmp(buf, "ORIG_TEXH", 9), "4-byte Yaz0 .sbfres rejected");
        CHECK(read_all("aocup:/Model/Unchanged.TexH.sbfres", buf, sizeof buf, &sz) == 0 && sz == 14 && !memcmp(buf, "ORIG_UNCHANGED", 14), "corrupt .sbfres rejected");
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0 && sz == 9 && !memcmp(buf, "ORIG_ICON", 9), "Yaz0 overshoot / truncated non-SARC rejected");
        CHECK(read_all("aocup:/Pack/TitleBG.pack", buf, sizeof buf, &sz) == 0 && sz == 12 && !memcmp(buf, "ORIG_TITLEBG", 12), "DAG bomb / bad SARC rejected");
        CHECK(read_all("aocup:/UI/Truncated.szs", buf, sizeof buf, &sz) == 0 && sz == 8 && !memcmp(buf, "ORIG_SZS", 8), "truncated non-SARC .szs rejected");
        puts("PASS: r3-guards");
        return 0;
    }

    return 2;
}
'''

ROMFS_GUARD_HARNESS = r'''
#include "romfs.c"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static jmp_buf rf_jmp;
static int rf_armed;
static char rf_msg[1024];

_Noreturn void runtime_fail(const char *message) {
    snprintf(rf_msg, sizeof rf_msg, "%s", message ? message : "(null)");
    if (rf_armed) longjmp(rf_jmp, 1);
    fprintf(stderr, "FAIL: %s\n", rf_msg);
    exit(99);
}
void runtime_boot_progress(const char *stage, uint64_t done, uint64_t total) { (void)stage; (void)done; (void)total; }
void runtime_boot_status(const char *title, const char *detail) { (void)title; (void)detail; }
void dm_guest_write_prepare(void *addr, size_t size) { (void)addr; (void)size; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void *runtime_fs_host_override(const char *name) { (void)name; return NULL; }

static char kv_buf[16][128];
static unsigned kv_next;
static const char *read_kv(const char *file, const char *key) {
    const char *dir = getenv("TOTK_GAME_DATA");
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir ? dir : ".", file);
    FILE *f = fopen(path, "r");
    if (!f) runtime_fail("missing game data file");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char k[128], v[128];
        if (sscanf(line, "%127s %127s", k, v) == 2 && !strcmp(k, key)) {
            fclose(f);
            char *out = kv_buf[kv_next++ % 16];
            snprintf(out, 128, "%s", v);
            return out;
        }
    }
    fclose(f);
    runtime_fail("missing game data key");
}
uint64_t runtime_game_number(const char *file, const char *key) { return strtoull(read_kv(file, key), NULL, 0); }
const char *runtime_game_sha256(const char *file, const char *key) { return read_kv(file, key); }

static int read_rom(const char *path, char *out, size_t cap, int64_t *sz_out) {
    uint64_t h = 0, got = 0; int64_t sz = 0;
    unsigned r = runtime_romfs_open(&h, path, 1);
    if (r) return (int)r;
    if (runtime_romfs_size(&sz, h) || (size_t)sz > cap || runtime_romfs_read(&got, h, 0, out, (uint64_t)sz) || got != (uint64_t)sz) {
        runtime_romfs_close(h); return -1;
    }
    runtime_romfs_close(h);
    if (sz_out) *sz_out = sz;
    return 0;
}

#define CHECK(c, what) do { if (!(c)) { fprintf(stderr, "CHECK FAILED: %s\n", what); return 2; } } while (0)

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "expect-fail")) {
        rf_armed = 1;
        if (!setjmp(rf_jmp)) {
            mount_rom("content", NULL, 0);
            fprintf(stderr, "expected romfs fail, succeeded instead\n");
            return 3;
        }
        rf_armed = 0;
        printf("FAIL_MSG:%s\n", rf_msg);
        return 0;
    }

    /* Mount content: (restricted to .nrr) and conorig: (full base RomFS) as BotW NS2 does. */
    CHECK(mount_rom("content", NULL, 0) == 0, "mount content");
    CHECK(mount_rom_index("conorig", 0, NULL, 0) == 0, "mount conorig");

    char buf[4096]; int64_t sz = 0;
    /* Build romfs-patches (mods=0) MUST still serve .nrr/AllDll.Nin_Ounce_NVN2.nrr on content:. */
    CHECK(read_rom("content:/.nrr/AllDll.Nin_Ounce_NVN2.nrr", buf, sizeof buf, &sz) == 0, "read build .nrr");
    CHECK(sz == 9 && !memcmp(buf, "BUILD_NRR", 9), "build .nrr preserved despite player mod");

    /* Player TOTK_ROMFS_MODS (mods=1) MUST be blocked on protected NS2 files on conorig:/content:. */
    CHECK(read_rom("conorig:/Pack/Bootup_Graphics.pack", buf, sizeof buf, &sz) == 0, "read Bootup_Graphics");
    CHECK(sz == 12 && !memcmp(buf, "ORIG_BOOT_GX", 12), "Bootup_Graphics protected on conorig");
    CHECK(read_rom("conorig:/System/Version.txt", buf, sizeof buf, &sz) == 0, "read Version.txt");
    CHECK(sz == 6 && !memcmp(buf, "1.9.0\n", 6), "Version.txt protected on conorig");
    uint64_t h = 0;
    CHECK(runtime_romfs_open(&h, "conorig:/Sub/evil.nro", 1) == NOT_FOUND, "added nested .nro blocked on conorig");
    CHECK(runtime_romfs_open(&h, "conorig:/Shader/evil.sbfsha", 1) == NOT_FOUND, "added shader blocked on conorig");

    /* Direct-manifest SARCs/Yaz0-SARCs containing protected members MUST be rejected on conorig:. */
    CHECK(read_rom("conorig:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read Bootup.pack");
    CHECK(sz == 11 && !memcmp(buf, "ORIG_BOOTUP", 11), "evil uncompressed SARC rejected on conorig");
    CHECK(read_rom("conorig:/Actor/Hero.sbactorpack", buf, sizeof buf, &sz) == 0, "read Hero.sbactorpack");
    CHECK(sz == 9 && !memcmp(buf, "ORIG_HERO", 9), "evil Yaz0-SARC rejected on conorig");
    CHECK(runtime_romfs_open(&h, "conorig:/Pack/AddedEvil.pack", 1) == NOT_FOUND, "added evil SARC rejected on conorig");
    CHECK(runtime_romfs_open(&h, "conorig:/Pack/AddedYaz0Evil.ssarc", 1) == NOT_FOUND, "added evil Yaz0-SARC rejected on conorig");
    /* Builder-merged TitleBG.pack with aocup-only Nin_Ounce_NVN2 member is cleanly skipped on conorig (no crash!). */
    CHECK(read_rom("conorig:/Pack/TitleBG.pack", buf, sizeof buf, &sz) == 0, "read TitleBG on conorig");
    CHECK(sz == 12 && !memcmp(buf, "ORIG_TITLEBG", 12), "TitleBG with aocup Nin_Ounce_NVN2 safely skipped on conorig");

    /* Safe player mod file (valid Yaz0-SARC) on conorig: MUST still apply! */
    CHECK(read_rom("conorig:/Actor/Safe.sbactorpack", buf, sizeof buf, &sz) == 0, "read safe mod");
    CHECK(sz > 4 && !memcmp(buf, "Yaz0", 4), "safe Yaz0-SARC overlaid on conorig");

    puts("PASS: romfs-guard");
    return 0;
}
'''

AUTOLOAD_HARNESS = r'''
#include "autoload.c"
#include <stdio.h>
#include <string.h>

static _Atomic int g_presses;
void runtime_input_key_synthetic(unsigned code, int down) { (void)code; if (down) atomic_fetch_add(&g_presses, 1); }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_app_mode(void) { return 1; }
_Noreturn void runtime_fail(const char *m) { fprintf(stderr, "FAIL: %s\n", m); exit(99); }

#define CHECK(c, what) do { if (!(c)) { fprintf(stderr, "CHECK FAILED: %s\n", what); return 2; } } while (0)

int main(int argc, char **argv) {
    CHECK(argc == 2, "need marker path");
    FILE *f = fopen(argv[1], "w"); CHECK(f != NULL, "create marker"); fclose(f);
    CHECK(runtime_autoload_marker(argv[1]) == 1, "autoload marker arms AL_WAIT");

#ifdef GAME_BOTW2
    /* TotK paths must NOT trigger or mark save opened on BotW NS2. */
    runtime_autoload_save_file_opened("save:/slot_00/caption.sav");
    runtime_autoload_save_file_opened("save:/slot_00/progress.sav");
    CHECK(runtime_save_opened() == 0, "bw2 ignores TotK progress.sav");
    CHECK(atomic_load(&g_state) == AL_WAIT, "bw2 stays AL_WAIT on TotK caption.sav");

    /* BotW NS2 slot paths save:/N/caption.sav and save:/N/game_data.sav MUST work. */
    runtime_autoload_save_file_opened("save:/0/caption.sav");
    CHECK(atomic_load(&g_state) == AL_PRESSING, "bw2 starts pressing on save:/0/caption.sav");
    runtime_autoload_save_file_opened("save:/0/game_data.sav");
    CHECK(runtime_save_opened() == 1, "bw2 marks save opened on save:/0/game_data.sav");
    CHECK(atomic_load(&g_state) == AL_DONE, "bw2 stops pressing on save:/0/game_data.sav");
    puts("PASS: autoload-bw2");
#else
    /* TotK negative control: BotW save:/0/game_data.sav must NOT trigger TotK autoload. */
    runtime_autoload_save_file_opened("save:/0/caption.sav");
    runtime_autoload_save_file_opened("save:/0/game_data.sav");
    CHECK(runtime_save_opened() == 0, "totk ignores BotW game_data.sav");
    CHECK(atomic_load(&g_state) == AL_WAIT, "totk stays AL_WAIT on BotW caption.sav");

    runtime_autoload_save_file_opened("save:/slot_00/caption.sav");
    CHECK(atomic_load(&g_state) == AL_PRESSING, "totk starts pressing on save:/slot_00/caption.sav");
    runtime_autoload_save_file_opened("save:/slot_00/progress.sav");
    CHECK(runtime_save_opened() == 1, "totk marks save opened on save:/slot_00/progress.sav");
    CHECK(atomic_load(&g_state) == AL_DONE, "totk stops pressing on save:/slot_00/progress.sav");
    puts("PASS: autoload-totk");
#endif
    return 0;
}
'''


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_volume(vol_dir: Path, files: dict[str, bytes]) -> tuple[int, str, str]:
    vol_dir.mkdir(parents=True, exist_ok=True)
    image, rows, strings = bytearray(), bytearray(), bytearray()
    for path in sorted(files):
        blob = files[path]
        name = path.encode() + b'\0'
        rows += struct.pack('<QQII', len(image), len(blob), len(strings), len(name))
        image += blob
        strings += name
    index = struct.pack('<8sQQ', b'TOTKRFS1', len(files), 24 + len(rows)) + rows + strings
    (vol_dir / 'romfs.bin').write_bytes(image)
    (vol_dir / 'runtime-index.bin').write_bytes(index)
    return len(image), sha256_bytes(bytes(image)), sha256_bytes(index)


def make_sarc(members: dict[str, bytes], yaz0: bool = False) -> bytes:
    raw = F.sarc_write(F.Sarc(members, {k: 4 for k in members}))
    return F.yaz0_compress(raw) if yaz0 else raw


AOC1_FILES = {
    'Pack/Bootup.pack': b'DLC1_BOOTUP_OK',
}

AOC3_FILES = {
    '.nro/libPorterDll.Nin_Ounce_NVN2.snro': b'ORIG_NRO',
    '.nrr/AllDll.Nin_Ounce_NVN2.nrr': b'ORIG_NRR',
    'Model/Armor_001.TexH.sbfres': b'ORIG_TEXH',
    'Model/Unchanged.TexH.sbfres': b'ORIG_UNCHANGED',
    'Pack/Bootup.pack': b'ORIG_BOOTUP_PACK_BYTES',
    'Pack/Bootup_Graphics.pack': b'ORIG_NVN2_SHADERS',
    'Shader/custom.sharcb': b'ORIG_SHARCB',
    'Shader/uking_mat.product.sbfsha': b'ORIG_SBFSHA',
    'Sub/Nested/.nro/hidden.bin': b'ORIG_SUB_NRO_DIR',
    'Sub/Nested/mod.nro': b'ORIG_SUB_NRO_EXT',
    'Sub/Nested/table.nrr': b'ORIG_SUB_NRR_EXT',
    'System/AoCUpgradeVersion.txt': b'1\n',
    'System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc': b'ORIG_ROULEAU',
    'System/Version.txt': b'1.9.0\n',
    'UI/StockItem/Armor_001_Head.sbitemico': b'ORIG_ICON',
}


@unittest.skipUnless(sys.platform == 'darwin', 'compiled macOS runtime test')
class AocupOverlayRuntime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('clang')
        if not cc:
            raise unittest.SkipTest('clang is required')
        cls.build_dir = Path(tempfile.mkdtemp())

        def compile_c(name, source, extra_flags, libs=('-framework', 'CoreFoundation')):
            src = cls.build_dir / f'{name}.c'
            src.write_text(source)
            exe = cls.build_dir / name
            built = subprocess.run(
                [cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                 '-DGAME_TOTK_RT=1', *extra_flags, f'-I{RUNTIME}', f'-I{GFX_INC}',
                 str(src), *libs, '-o', str(exe)],
                capture_output=True, text=True, timeout=60,
            )
            if built.returncode != 0:
                raise AssertionError(f'failed to compile {name}:\n{built.stderr}')
            return exe

        cls.exe = compile_c('aocup_overlay_test', AOC_HARNESS, ['-DGAME_BOTW2=1', '-DGAME_NS2=1'])
        cls.romfs_exe = compile_c('romfs_guard_test', ROMFS_GUARD_HARNESS, ['-DGAME_BOTW2=1', '-DGAME_NS2=1'])
        cls.autoload_bw2_exe = compile_c('autoload_bw2_test', AUTOLOAD_HARNESS, ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], libs=())
        cls.autoload_totk_exe = compile_c('autoload_totk_test', AUTOLOAD_HARNESS, [], libs=())

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.build_dir, ignore_errors=True)

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.aoc_root = self.tmp / 'aoc'
        self.game_data = self.tmp / 'game-data'
        self.game_data.mkdir()
        sz1, img1, idx1 = make_volume(self.aoc_root / '1', AOC1_FILES)
        sz3, img3, idx3 = make_volume(self.aoc_root / '3', AOC3_FILES)
        (self.game_data / 'aoc-config.txt').write_text(
            'AOC_PRESENT_MASK 5\n'
            f'AOC1_IMAGE_SIZE {sz1}\nAOC1_IMAGE_SHA256 {img1}\nAOC1_INDEX_SHA256 {idx1}\n'
            f'AOC3_IMAGE_SIZE {sz3}\nAOC3_IMAGE_SHA256 {img3}\nAOC3_INDEX_SHA256 {idx3}\n'
        )
        self.mods = self.tmp / 'mods'
        self.mods.mkdir()

    def write_mods(self, files: dict[str, tuple[bytes, str]], bad_sha: dict[str, str] | None = None,
                   bad_size: dict[str, int] | None = None):
        bad_sha = bad_sha or {}
        bad_size = bad_size or {}
        lines = ['# path\tsize\tsha256\toriginal_sha256']
        for rel, (data, orig) in sorted(files.items()):
            p = self.mods / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
            size = bad_size.get(rel, len(data))
            sha = bad_sha.get(rel, sha256_bytes(data))
            lines.append(f'{rel}\t{size}\t{sha}\t{orig}')
        (self.mods / 'manifest.tsv').write_text('\n'.join(lines) + '\n')

    def run_harness(self, *args, mods_env=None):
        env = {k: v for k, v in os.environ.items()
               if k not in ('TOTK_ROMFS_MODS', 'TOTK_AOC', 'TOTK_GAME_DATA', 'TOTK_ROMFS_PROOF_DIR', 'TOTK_SLOT_OWNER')}
        env.update(
            TOTK_AOC=str(self.aoc_root),
            TOTK_GAME_DATA=str(self.game_data),
            TOTK_ROMFS_PROOF_DIR=str(self.tmp / 'proof'),
        )
        (self.tmp / 'proof').mkdir(exist_ok=True)
        if mods_env is not None:
            env['TOTK_ROMFS_MODS'] = mods_env
        return subprocess.run([str(self.exe), *args], env=env, capture_output=True, text=True, timeout=30)

    def test_overlay_fallback_offsets_and_protected_ns2_files(self):
        fake_conorig_sha = 'a' * 64
        valid_icon = F.yaz0_compress(b'FRES_MODDED_LARGER_ICON_PAYLOAD_FOR_ARMOR_001_HEAD')
        valid_bootup = make_sarc({'Actor/Boot.bxml': b'ok'})
        valid_texh = b'\x28\xb5\x2f\xfd\x00\x00\x00\x00TEXH'
        self.write_mods({
            'UI/StockItem/Armor_001_Head.sbitemico': (valid_icon, fake_conorig_sha),
            'Pack/Bootup.pack': (valid_bootup, fake_conorig_sha),
            'Model/Armor_001.TexH.sbfres': (valid_texh, '-'),
            'Actor/OnlyInConorig.sbactorpack': (make_sarc({'Actor/Only.bxml': b'ok'}, yaz0=True), fake_conorig_sha),
            # Every protected NS2 path below (root AND nested subdirs) must be ignored on aocup:
            '.nrr/AllDll.Nin_Ounce_NVN2.nrr': (b'EVIL_NRR', '-'),
            '.nro/libPorterDll.Nin_Ounce_NVN2.snro': (b'EVIL_NRO', '-'),
            'Sub/Nested/.nro/hidden.bin': (b'EVIL_SUB_DIR', '-'),
            'Sub/Nested/mod.nro': (b'EVIL_SUB_NRO', '-'),
            'Sub/Nested/table.nrr': (b'EVIL_SUB_NRR', '-'),
            'System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc': (b'EVIL_ROULEAU', '-'),
            'System/AoCUpgradeVersion.txt': (b'9\n', '-'),
            'System/Version.txt': (b'0.0.0\n', fake_conorig_sha),
            'Pack/Bootup_Graphics.pack': (b'SWITCH1_MAXWELL_SHADERS', fake_conorig_sha),
            'Shader/uking_mat.product.sbfsha': (b'EVIL_SBFSHA', '-'),
            'Shader/custom.sharcb': (b'EVIL_SHARCB', '-'),
        })
        res = self.run_harness('overlay', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('PASS: overlay', res.stdout)
        self.assertIn('aocup overlay: 3 files from', res.stderr)
        self.assertIn('(11 protected skipped)', res.stderr)
        self.assertIn('skipping protected NS2 file Pack/Bootup_Graphics.pack', res.stderr)
        self.assertIn('skipping protected NS2 file Sub/Nested/mod.nro', res.stderr)

    def test_pread_fd_reuse_race_is_safe_and_leak_free(self):
        """Fix 1 [P1]: closing handle and reusing slot while reader is paused before pread() stays safe and leak-free."""
        self.write_mods({
            'UI/StockItem/Armor_001_Head.sbitemico': (F.yaz0_compress(b'FRES_MODDED_LARGER_ICON_PAYLOAD_FOR_ARMOR_001_HEAD'), 'a' * 64),
            'Pack/Bootup.pack': (make_sarc({'Actor/Boot.bxml': b'ok'}), 'a' * 64),
        })
        res = self.run_harness('fd-reuse-race', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('PASS: fd-reuse-race', res.stdout)

    def test_concurrent_first_mount_lookup_and_unmount_stress(self):
        """Fix 2 [P1]: concurrent first mounts and mount/unmount/read stress are race-free."""
        self.write_mods({
            'UI/StockItem/Armor_001_Head.sbitemico': (F.yaz0_compress(b'FRES_MODDED_LARGER_ICON_PAYLOAD_FOR_ARMOR_001_HEAD'), 'a' * 64),
            'Pack/Bootup.pack': (make_sarc({'Actor/Boot.bxml': b'ok'}), 'a' * 64),
        })
        res = self.run_harness('concurrent-mount', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('PASS: concurrent-mount', res.stdout)

    def test_base_romfs_content_and_conorig_block_protected_ns2_player_mods(self):
        """Fix 3 + R2 Fix 1 [P1]: romfs.c protects content:/.nrr and conorig: from protected paths AND direct-manifest SARCs."""
        romfs_dir = self.tmp / 'base-romfs'
        base_files = {
            'Actor/Hero.sbactorpack': b'ORIG_HERO',
            'Actor/Safe.sbactorpack': b'ORIG_SAFE',
            'Pack/Bootup.pack': b'ORIG_BOOTUP',
            'Pack/Bootup_Graphics.pack': b'ORIG_BOOT_GX',
            'Pack/TitleBG.pack': b'ORIG_TITLEBG',
            'System/Version.txt': b'1.9.0\n',
        }
        sz, img_sha, idx_sha = make_volume(romfs_dir, base_files)
        gdata = self.tmp / 'romfs-gdata'
        gdata.mkdir()
        (gdata / 'romfs-config.txt').write_text(
            f'ROMFS_IMAGE_SIZE {sz}\nROMFS_IMAGE_SHA256 {img_sha}\nROMFS_INDEX_SHA256 {idx_sha}\n'
        )
        # Build's romfs-patches (mods=0): legitimately adds .nrr/AllDll.Nin_Ounce_NVN2.nrr
        patches = self.tmp / 'romfs-patches'
        (patches / '.nrr').mkdir(parents=True)
        (patches / '.nrr/AllDll.Nin_Ounce_NVN2.nrr').write_bytes(b'BUILD_NRR')
        (patches / 'manifest.tsv').write_text(
            f'.nrr/AllDll.Nin_Ounce_NVN2.nrr\t9\t{sha256_bytes(b"BUILD_NRR")}\t-\n'
        )
        # Player's TOTK_ROMFS_MODS (mods=1): direct protected paths + direct-manifest evil SARCs + safe Yaz0-SARC
        evil_sarc = make_sarc({'Shader/x.bfsha': b'MAXWELL_SH', 'Actor/A.bxml': b'ok'})
        evil_yaz0_sarc = make_sarc({'sub/x.nro': b'NRO0', 'Actor/Hero.bxml': b'ok'}, yaz0=True)
        merged_titlebg = make_sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'NS2_TERA_ORIG',
            'Effect/A.sesetlist': b'MOD_EFF_BYTES',
        })
        safe_yaz0_sarc = make_sarc({'Actor/Safe.bxml': b'SAFE_MOD_DATA'}, yaz0=True)
        pmod = self.tmp / 'player-mods'
        entries = {
            '.nrr/AllDll.Nin_Ounce_NVN2.nrr': (b'EVIL_NRR_', sha256_bytes(b'BUILD_NRR')),
            'Pack/Bootup_Graphics.pack': (b'EVIL_GX', sha256_bytes(b'ORIG_BOOT_GX')),
            'System/Version.txt': (b'0.0.0\n', sha256_bytes(b'1.9.0\n')),
            'Sub/evil.nro': (b'EVIL_NRO', '-'),
            'Shader/evil.sbfsha': (b'EVIL_SH', '-'),
            'Pack/Bootup.pack': (evil_sarc, sha256_bytes(b'ORIG_BOOTUP')),
            'Actor/Hero.sbactorpack': (evil_yaz0_sarc, sha256_bytes(b'ORIG_HERO')),
            'Pack/AddedEvil.pack': (evil_yaz0_sarc, '-'),
            'Pack/AddedYaz0Evil.ssarc': (make_sarc({'Shader/x.bfsha': b'BAD'}, yaz0=True), '-'),
            'Pack/TitleBG.pack': (merged_titlebg, sha256_bytes(b'ORIG_TITLEBG')),
            'Actor/Safe.sbactorpack': (safe_yaz0_sarc, sha256_bytes(b'ORIG_SAFE')),
        }
        lines = ['# path\tsize\tsha256\torig']
        for rel, (blob, orig) in sorted(entries.items()):
            p = pmod / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(blob)
            lines.append(f'{rel}\t{len(blob)}\t{sha256_bytes(blob)}\t{orig}')
        (pmod / 'manifest.tsv').write_text('\n'.join(lines) + '\n')

        proof = self.tmp / 'romfs-proof'
        proof.mkdir()
        env = {k: v for k, v in os.environ.items()
               if not k.startswith('TOTK_')}
        env.update(
            TOTK_ROMFS=str(romfs_dir),
            TOTK_ROMFS_PATCHES=str(patches),
            TOTK_ROMFS_MODS=str(pmod),
            TOTK_GAME_DATA=str(gdata),
            TOTK_ROMFS_PROOF_DIR=str(proof),
        )
        res = subprocess.run([str(self.romfs_exe)], env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('PASS: romfs-guard', res.stdout)
        self.assertIn('skipping protected NS2 file .nrr/AllDll.Nin_Ounce_NVN2.nrr', res.stderr)
        self.assertIn('skipping protected NS2 file Pack/Bootup_Graphics.pack', res.stderr)
        self.assertIn('skipping protected NS2 archive Pack/Bootup.pack', res.stderr)
        self.assertIn('skipping protected NS2 archive Actor/Hero.sbactorpack', res.stderr)

        # R2 Fix 3 [P2]: embedded NUL byte in manifest.tsv must fail closed in romfs.c too!
        safe_line = f'Actor/Safe.sbactorpack\t{len(safe_yaz0_sarc)}\t{sha256_bytes(safe_yaz0_sarc)}\t{sha256_bytes(b"ORIG_SAFE")}'
        (pmod / 'manifest.tsv').write_bytes(safe_line.encode() + b'\x00\tSMUGGLED\n')
        res_nul = subprocess.run([str(self.romfs_exe), 'expect-fail'], env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(res_nul.returncode, 0, res_nul.stdout + res_nul.stderr)
        self.assertIn('FAIL_MSG:RomFS overlay manifest line contains NUL byte', res_nul.stdout)

        # R2 Fix 3 [P2]: EACCES (non-ENOENT) manifest open failure in romfs.c must fail closed!
        if os.geteuid() != 0:
            mf = pmod / 'manifest.tsv'
            mf.write_text(safe_line + '\n')
            mf.chmod(0)
            try:
                res_perm = subprocess.run([str(self.romfs_exe), 'expect-fail'], env=env, capture_output=True, text=True, timeout=30)
            finally:
                mf.chmod(stat.S_IRUSR | stat.S_IWUSR)
            self.assertEqual(res_perm.returncode, 0, res_perm.stdout + res_perm.stderr)
            self.assertIn('FAIL_MSG:RomFS overlay manifest cannot be opened', res_perm.stdout)

    def test_aocup_direct_manifest_sarc_and_yaz0_sarc_protection(self):
        """R2 Fix 1 [P1]: aoc_romfs.c inspects direct-manifest SARC/Yaz0-SARC payloads, blocking protected members while allowing unmodified orig members."""
        orig_titlebg = make_sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'NS2_TERA_ORIG',
            'Effect/A.sesetlist': b'ORIG_EFF',
        })
        aoc3_with_titlebg = {**AOC3_FILES, 'Pack/TitleBG.pack': orig_titlebg}
        sz1, img1, idx1 = make_volume(self.aoc_root / '1', AOC1_FILES)
        sz3, img3, idx3 = make_volume(self.aoc_root / '3', aoc3_with_titlebg)
        (self.game_data / 'aoc-config.txt').write_text(
            'AOC_PRESENT_MASK 5\n'
            f'AOC1_IMAGE_SIZE {sz1}\nAOC1_IMAGE_SHA256 {img1}\nAOC1_INDEX_SHA256 {idx1}\n'
            f'AOC3_IMAGE_SIZE {sz3}\nAOC3_IMAGE_SHA256 {img3}\nAOC3_INDEX_SHA256 {idx3}\n'
        )
        evil_sarc = make_sarc({'Shader/x.bfsha': b'MAXWELL'})
        evil_yaz0_sarc = make_sarc({'sub/x.nro': b'NRO0'}, yaz0=True)
        evil_nested = make_sarc({'Inner/nested.ssarc': make_sarc({'sub/x.nro': b'NRO0'}, yaz0=True)})
        valid_yaz0_sarc = make_sarc({'Actor/Safe.bxml': b'VALID_MOD'}, yaz0=True)
        valid_titlebg = make_sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'NS2_TERA_ORIG',
            'Effect/A.sesetlist': b'MOD_EFF_BYTES',
        })
        tampered_titlebg = make_sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'EVIL_TERA_MOD',
            'Effect/A.sesetlist': b'MOD_EFF_BYTES',
        })

        for label, titlebg_blob in (('valid', valid_titlebg), ('tampered', tampered_titlebg)):
            with self.subTest(titlebg=label):
                self.write_mods({
                    'Pack/Bootup.pack': (evil_sarc, 'a' * 64),
                    'Model/Unchanged.TexH.sbfres': (evil_yaz0_sarc, '-'),
                    'Model/Armor_001.TexH.sbfres': (evil_nested, '-'),
                    'UI/StockItem/Armor_001_Head.sbitemico': (valid_yaz0_sarc, 'a' * 64),
                    'Pack/TitleBG.pack': (titlebg_blob, 'a' * 64),
                })
                res = self.run_harness('sarc-guard', label, mods_env=str(self.mods))
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('PASS: sarc-guard', res.stdout)
                self.assertIn('skipping protected NS2 archive Pack/Bootup.pack', res.stderr)
                self.assertIn('skipping protected NS2 archive Model/Unchanged.TexH.sbfres', res.stderr)
                self.assertIn('skipping protected NS2 archive Model/Armor_001.TexH.sbfres', res.stderr)

    def test_missing_or_disabled_manifest_falls_back_cleanly(self):
        for mods_env in (None, '', '0', str(self.tmp / 'nonexistent-mods')):
            with self.subTest(mods_env=mods_env):
                res = self.run_harness('disabled', mods_env=mods_env)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('PASS: disabled', res.stdout)

    def test_strict_manifest_errors_fail_closed_without_partial_publish(self):
        """Fix 5 [P2]: EACCES, malformed lines, extra columns, bad hex, and overly long lines fail closed."""
        valid_blob = make_sarc({'Actor/Boot.bxml': b'ok'})
        (self.mods / 'Pack').mkdir(parents=True, exist_ok=True)
        (self.mods / 'Pack/Bootup.pack').write_bytes(valid_blob)
        good_line = f'Pack/Bootup.pack\t{len(valid_blob)}\t{sha256_bytes(valid_blob)}\t{"a" * 64}\n'

        # 1. Trailing garbage / 5th column after a valid line must fail and publish nothing.
        for label, bad_line in (
            ('extra_column', f'UI/StockItem/Armor_001_Head.sbitemico\t4\t{"b" * 64}\t{"a" * 64}\tEXTRA\n'),
            ('uppercase_sha', f'UI/StockItem/Armor_001_Head.sbitemico\t4\t{"A" * 64}\t-\n'),
            ('negative_size', f'UI/StockItem/Armor_001_Head.sbitemico\t-5\t{"a" * 64}\t-\n'),
            ('missing_column', f'UI/StockItem/Armor_001_Head.sbitemico\t4\t{"a" * 64}\n'),
            ('too_long', 'A' * 9000 + '\n'),
        ):
            with self.subTest(label=label):
                (self.mods / 'manifest.tsv').write_text(good_line + bad_line)
                res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('FAIL_MSG:aocup overlay manifest line', res.stdout)

        # 1b. Embedded NUL byte smuggling extra columns past strlen must fail closed and publish nothing.
        (self.mods / 'manifest.tsv').write_bytes(
            good_line.encode() + f'UI/StockItem/Armor_001_Head.sbitemico\t4\t{"b" * 64}\t-'.encode() + b'\x00\tEXTRA\n'
        )
        res_nul = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
        self.assertEqual(res_nul.returncode, 0, res_nul.stdout + res_nul.stderr)
        self.assertIn('FAIL_MSG:aocup overlay manifest line contains NUL byte', res_nul.stdout)

        # 2. Unreadable manifest (EACCES, not ENOENT) must fail explicitly.
        if os.geteuid() != 0:
            mf = self.mods / 'manifest.tsv'
            mf.write_text(good_line)
            mf.chmod(0)
            try:
                res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
            finally:
                mf.chmod(stat.S_IRUSR | stat.S_IWUSR)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            self.assertIn('FAIL_MSG:aocup overlay manifest cannot be opened', res.stdout)

    def test_bad_sha256_stops_mount(self):
        self.write_mods(
            {'Pack/Bootup.pack': (b'MODDED', 'b' * 64)},
            bad_sha={'Pack/Bootup.pack': '0' * 64},
        )
        res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:RomFS overlay integrity mismatch: Pack/Bootup.pack', res.stdout)

    def test_bad_size_stops_mount(self):
        self.write_mods(
            {'Pack/Bootup.pack': (b'MODDED', 'b' * 64)},
            bad_size={'Pack/Bootup.pack': 999},
        )
        res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:RomFS overlay file missing or wrong size:', res.stdout)

    def test_r3_corrupt_archives_backslash_and_dag_bomb_fail_closed_in_c(self):
        """R3 Fix 1 & Fix 2 [P1]: backslash normalization, 4-byte Yaz0, corrupt .pack/.sbfres, Yaz0 overshoot, SARC size mismatch, SFAT 24-bit offset, and overlapping-slice DAG bomb all fail closed in C."""
        aoc3_ext = {**AOC3_FILES, 'Pack/TitleBG.pack': b'ORIG_TITLEBG', 'UI/Truncated.szs': b'ORIG_SZS'}
        sz1, img1, idx1 = make_volume(self.aoc_root / '1', AOC1_FILES)
        sz3, img3, idx3 = make_volume(self.aoc_root / '3', aoc3_ext)
        (self.game_data / 'aoc-config.txt').write_text(
            'AOC_PRESENT_MASK 5\n'
            f'AOC1_IMAGE_SIZE {sz1}\nAOC1_IMAGE_SHA256 {img1}\nAOC1_INDEX_SHA256 {idx1}\n'
            f'AOC3_IMAGE_SIZE {sz3}\nAOC3_IMAGE_SHA256 {img3}\nAOC3_INDEX_SHA256 {idx3}\n'
        )
        # Yaz0 stream claiming 4 bytes uncompressed: 1 literal 'A', then back-ref copying 5 bytes (overshoots 4!)
        yaz0_overshoot = b'Yaz0' + struct.pack('>III', 4, 0, 0) + bytes([0x80, ord('A'), 0x30, 0x00])
        # Non-SARC Yaz0 (.szs) whose first 16 decompressed bytes are valid 'FRES...' but truncated mid-stream at byte 40 of 200!
        trunc_non_sarc_szs = F.yaz0_compress(b'FRES' + b'Z' * 196)[:40]
        # Build a 16-node overlapping SARC DAG bomb pointing all 16 entries at the same inner SARC slice
        inner = make_sarc({'a.bxml': b'ok'})
        names = [f'm{k:02d}.pack' for k in range(16)]
        sfnt = bytearray()
        offs = []
        for nm in names:
            offs.append(len(sfnt))
            sfnt += nm.encode() + b'\0'
            while len(sfnt) % 4:
                sfnt += b'\0'
        data_off = 0x14 + 0xC + 16 * len(names) + 8 + len(sfnt)
        nodes = b''.join(struct.pack('<IIII', F.sarc_hash(nm), 0x01000000 | (off // 4), 0, len(inner))
                         for nm, off in zip(names, offs))
        dag_bomb = (b'SARC' + struct.pack('<HHIIHH', 0x14, 0xFEFF, data_off + len(inner), data_off, 0x100, 0) +
                    b'SFAT' + struct.pack('<HHI', 0xC, len(names), F.SARC_KEY) + nodes +
                    b'SFNT' + struct.pack('<HH', 8, 0) + sfnt + inner)
        # SARC with declared header +8 size mismatching actual length (appended trailing bytes)
        bad_size_sarc = make_sarc({'a.bxml': b'ok'}) + b'\0\0\0\0'
        # SARC with high 24-bit SFAT name offset (0x01010000 -> offset 0x40000, previously aliased to 0 under & 0xFFFF)
        good_sarc = bytearray(make_sarc({'a.bxml': b'ok'}))
        struct.pack_into('<I', good_sarc, 0x14 + 0xC + 4, 0x01010000)
        high_off_sarc = bytes(good_sarc)
        # SARC with overlong (>4096 bytes) member name
        overlong_sarc = make_sarc({'A' * 4100: b'ok'})

        for label, titlebg_bad in (('dag_bomb', dag_bomb), ('bad_sarc_size', bad_size_sarc),
                                   ('high_sfat_offset', high_off_sarc), ('overlong_name', overlong_sarc)):
            with self.subTest(titlebg_case=label):
                self.write_mods({
                    'Pack/Bootup.pack': (b'CORRUPT_NOT_SARC', 'a' * 64),
                    'Model/Armor_001.TexH.sbfres': (b'Yaz0', '-'),
                    'Model/Unchanged.TexH.sbfres': (b'CORRUPT_PLAIN_TEXT', '-'),
                    'UI/StockItem/Armor_001_Head.sbitemico': (yaz0_overshoot, 'a' * 64),
                    'UI/Truncated.szs': (trunc_non_sarc_szs, '-'),
                    'Pack/TitleBG.pack': (titlebg_bad, 'a' * 64),
                })
                res = self.run_harness('r3-guards', mods_env=str(self.mods))
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('PASS: r3-guards', res.stdout)

    def test_tampering_after_mount_stops_open(self):
        self.write_mods({'Pack/Bootup.pack': (make_sarc({'Actor/Boot.bxml': b'ok'}), 'b' * 64)})
        res = self.run_harness('tamper-after-mount', str(self.mods / 'Pack/Bootup.pack'), mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:aocup overlay file changed while the game ran', res.stdout)

    def test_autoload_bw2_detects_botw_save_and_totk_negative_control(self):
        """Fix 7 [P2 + Wave 4 live backport]: autoload.c detects save:/N/game_data.sav on GAME_BOTW2, not on TotK."""
        res_bw2 = subprocess.run([str(self.autoload_bw2_exe), str(self.tmp / 'marker-bw2')],
                                 capture_output=True, text=True, timeout=15)
        self.assertEqual(res_bw2.returncode, 0, res_bw2.stdout + res_bw2.stderr)
        self.assertIn('PASS: autoload-bw2', res_bw2.stdout)

        res_totk = subprocess.run([str(self.autoload_totk_exe), str(self.tmp / 'marker-totk')],
                                  capture_output=True, text=True, timeout=15)
        self.assertEqual(res_totk.returncode, 0, res_totk.stdout + res_totk.stderr)
        self.assertIn('PASS: autoload-totk', res_totk.stdout)


class Bw2CharactersAndBuilderMods(unittest.TestCase):
    """Characters/Models tab (GameBanana 6386), Builder Mods page, fail-closed aocup: merge, mod_tools, icons_mod."""

    @unittest.skipUnless(sys.platform == 'darwin', 'clang required')
    def test_settings_game_enables_gamebanana_6386_for_botw2(self):
        cc = shutil.which('clang')
        if not cc:
            self.skipTest('clang is required')
        src = (
            '#define SETTINGS_GAME_PART 1\n'
            '#include "game_version.h"\n'
            '/* check macros directly without AppKit */\n'
        )
        hdr = (RUNTIME / 'settings_game.h').read_text()
        part1_macros = hdr[:hdr.index('#include "totk_fps_limit.h"')]
        check = (
            src + part1_macros + '\n#endif\n' +
            '#if !defined(SETTINGS_HAS_CHARACTERS) || SETTINGS_HAS_CHARACTERS != 1\n'
            '#error "SETTINGS_HAS_CHARACTERS must be 1 for GAME_BOTW2"\n#endif\n'
            '#if SETTINGS_GAMEBANANA_GAME != 6386 || SETTINGS_GAMEBANANA_CHARACTERS != 10051 || SETTINGS_GAMEBANANA_MODELS != 10047\n'
            '#error "GameBanana 6386 IDs mismatch for GAME_BOTW2"\n#endif\n'
            'int ok = 1;\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / 'check_macros.c'
            p.write_text(check)
            res = subprocess.run(
                [cc, '-fsyntax-only', '-std=c11', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                 f'-I{RUNTIME}', str(p)],
                capture_output=True, text=True, timeout=30,
            )
            self.assertEqual(res.returncode, 0, res.stderr)

    def test_builder_catalog_and_routing_for_bw2(self):
        self.assertIn('mods', games.PAGES['bw2'])
        self.assertEqual(controller_mods.LATEST['bw2'], 'bw2')
        self.assertIn('bw2', make_mod_manifest.APP_VERSIONS)
        self.assertNotIn('bw2', make_mod_manifest.VERSIONS)
        self.assertEqual(mod_library.TITLE_IDS['bw2'], '01007EF00011E000')
        self.assertTrue(mod_botw.supported('bw2'))
        self.assertTrue(mod_tools.spelling_fixed('bw2'))
        with tempfile.TemporaryDirectory() as home, patch.dict(os.environ, HOME=home):
            want = Path(home) / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
            self.assertEqual(mod_folder.mods_folder('bw2'), want)
            self.assertTrue(mod_tools.supported(ROOT, games.BW2, 'bw2'))

    def test_icons_mod_guards_bw2_away_from_totk_generator(self):
        """icons_mod treats bw2 as BotW (no TotK .rsizetable.zs / icons_generate.py) and invokes make_botw_button_icons.py."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        app = self._make_bw2_app(tmp)
        self.assertTrue(icons_mod.botw('bw2'))
        self.assertIsNone(icons_mod.table_name(ROOT, app, 'bw2'))
        self.assertEqual(icons_mod.archives('bw2'), '*.sbfarc')
        lib = mod_library.open_library(tmp / 'BotW2', 'bw2', tmp / 'BotW2/mods/bw2')
        (lib.path('bootup-mod') / 'romfs/Pack').mkdir(parents=True)
        (lib.path('bootup-mod') / 'romfs/Pack/Bootup.pack').write_bytes(b'x')
        lib.state['enabled'] = ['bootup-mod']
        self.assertEqual(icons_mod.font_mods(lib, 'bw2'), ['bootup-mod'])
        seen = {}
        def fake_run(argv, cancel, timeout_s, env=None):
            argv = [str(a) for a in argv]
            seen['argv'] = argv
            romfs = Path(argv[4])
            (romfs / 'Font').mkdir(parents=True, exist_ok=True)
            (romfs / 'Font/Font_US.sbfarc').write_bytes(b'remapped')
            return 0, b'', ''
        with patch.object(icons_mod.cancellable, 'run', side_effect=fake_run):
            work, table = icons_mod.build(ROOT, app, 'bw2', lib, {}, tmp / 'Builder', style='playstation')
        self.assertEqual(seen['argv'][3], str(icons_mod.BOTW_SCRIPT))
        self.assertIn('--version', seen['argv'])
        self.assertEqual(seen['argv'][seen['argv'].index('--version') + 1], 'bw2')
        self.assertIsNone(table)
        self.assertTrue((work / 'romfs/Font/Font_US.sbfarc').is_file())

    def _make_bw2_app(self, root: Path, extra_aocup: dict[str, bytes] | None = None) -> Path:
        app = root / 'Breath of the Wild NS2.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.botw2'}))

        sword_path = 'Actor/Pack/Weapon_Sword_001.bactorpack'
        texh_path = 'Model/Armor_001.TexH.bfres'
        upgraded_path = 'Pack/Bootup.pack'
        romfs_rstb = F.Rstb(crcs={}, names={})
        romfs_rstb.set(sword_path, 1000)
        romfs_rstb.set(upgraded_path, 2000)

        aocup_rstb = F.Rstb(crcs={}, names={})
        aocup_rstb.set(sword_path, 1000)
        aocup_rstb.set(upgraded_path, 5000)       # larger on NS2
        aocup_rstb.set(texh_path, 1234567)        # NS2-only .TexH.bfres entry

        romfs_titlebg = make_sarc({'Model/Link.Tex.sbfres': b'sw1_link_tex', 'Effect/A.sesetlist': b'sw1_eff'})
        aocup_titlebg = make_sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'NS2_TERA_NVN2',
            'Effect/A.sesetlist': b'ns2_eff',
        })
        orig_sword = make_sarc({'Actor/Weapon_Sword_001.bxml': b'orig_sword_100'}, yaz0=True)

        romfs_files = {
            'Actor/Pack/Weapon_Sword_001.sbactorpack': orig_sword,
            'Pack/TitleBG.pack': romfs_titlebg,
            'Pack/Bootup_Graphics.pack': b'SW1_MAXWELL_GRAPHICS_PACK',
            mod_botw.RSTB_PATH: F.yaz0_compress(F.rstb_write(romfs_rstb)),
        }
        aocup_files = {
            'Aoc/0010/Pack/AocMainField.pack': make_sarc({'Map/A.byaml': b'orig_aoc_map'}),
            'Model/Armor_001.TexH.sbfres': b'NS2_HIGHRES_TEX',
            'Pack/TitleBG.pack': aocup_titlebg,
            'Pack/Bootup_Graphics.pack': b'NS2_NVN2_GRAPHICS_PACK',
            mod_botw.RSTB_PATH: F.yaz0_compress(F.rstb_write(aocup_rstb)),
            **(extra_aocup or {}),
        }
        make_volume(app / 'Contents/Resources/totk/extracted/bw2/romfs', romfs_files)
        sz3, img3, idx3 = make_volume(app / 'Contents/Resources/totk/extracted/bw2/aoc/3', aocup_files)
        gd = app / 'Contents/Resources/totk/build/game-data/bw2'
        gd.mkdir(parents=True, exist_ok=True)
        (gd / 'aoc-config.txt').write_text(
            f'AOC_PRESENT_MASK 4\nAOC3_IMAGE_SIZE {sz3}\nAOC3_IMAGE_SHA256 {img3}\nAOC3_INDEX_SHA256 {idx3}\n'
        )
        return app

    def test_bw2_mods_tab_preserves_aocup_rstb_sarc_and_blocks_protected_ns2(self):
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        mod_src = tmp / 'mods_in/LinkSkin'
        (mod_src / 'romfs/actor/pack').mkdir(parents=True)
        (mod_src / 'romfs/actor/pack/weapon_sword_001.sbactorpack').write_bytes(
            make_sarc({'Actor/Weapon_Sword_001.bxml': b'modded_sword_' * 40}, yaz0=True)
        )
        mod_link_sbfres = F.yaz0_compress(b'FRES_MODDED_LINK_MODEL')
        mod_titlebg = make_sarc({'Model/Link.sbfres': mod_link_sbfres})
        (mod_src / 'romfs/Pack').mkdir(parents=True)
        (mod_src / 'romfs/Pack/TitleBG.pack').write_bytes(mod_titlebg)
        (mod_src / 'romfs/Pack/Bootup_Graphics.pack').write_bytes(b'BAD_SWITCH1_SHADER_PACK')
        (mod_src / 'romfs/Sub/Nested').mkdir(parents=True)
        (mod_src / 'romfs/Sub/Nested/evil.nro').write_bytes(b'BAD_NESTED_NRO')
        sw1_mod_rstb = F.Rstb(crcs={}, names={})
        sw1_mod_rstb.set('Actor/Pack/Weapon_Sword_001.bactorpack', 8888)
        sw1_mod_rstb.set('Pack/Bootup.pack', 1500)   # smaller than NS2's 5000: must NEVER shrink NS2's entry
        (mod_src / 'romfs/System/Resource').mkdir(parents=True)
        (mod_src / 'romfs' / mod_botw.RSTB_PATH).write_bytes(F.yaz0_compress(F.rstb_write(sw1_mod_rstb)))
        (mod_src / 'exefs').mkdir(parents=True)
        (mod_src / 'exefs/main-1.9.0.pchtxt').write_text('@nsobid-00\n')

        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(mod_src)}, home=home)
            self.assertTrue(added['ok'], added)
            self.assertTrue(added['result']['status']['ok'], added)
            [mod] = added['result']['mods']
            self.assertTrue(mod['valid'], mod)
            self.assertIsNone(mod['code'])   # not_for_game on bw2

            enabled = tabs.call('mods', 'enable', app, {'mod': mod['id'], 'on': True}, home=home)
            self.assertTrue(enabled['ok'], enabled)
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertTrue(applied['ok'] and applied['result']['ok'], applied)

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        self.assertTrue((load / 'manifest.tsv').is_file())
        self.assertFalse((home / 'Library/Application Support/MacNativeGames/TOTK').exists())
        self.assertFalse((home / 'Library/Application Support/MacNativeGames/BotW').exists())
        self.assertFalse((load / 'Pack/Bootup_Graphics.pack').exists())
        self.assertFalse((load / 'Sub/Nested/evil.nro').exists())

        merged_titlebg = F.sarc_read((load / 'Pack/TitleBG.pack').read_bytes())
        self.assertEqual(merged_titlebg.files['Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc'], b'NS2_TERA_NVN2')
        self.assertEqual(merged_titlebg.files['Model/Link.sbfres'], mod_link_sbfres)

        merged_rstb = F.rstb_read((load / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(merged_rstb.get('Model/Armor_001.TexH.bfres'), 1234567)
        self.assertEqual(merged_rstb.get('Pack/Bootup.pack'), 5000)
        self.assertGreaterEqual(merged_rstb.get('Actor/Pack/Weapon_Sword_001.bactorpack'), 8888)

    def test_nested_sarc_with_protected_member_or_corrupt_pack_fails_closed(self):
        """Fix 3 & Fix 4 [P1]: nested protected members and corrupt packs are refused without touching library or overlay."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        # Install a clean baseline mod first so we can verify prior installed state stays untouched on failure.
        good = tmp / 'mods_in/GoodMod'
        (good / 'romfs/Actor/Pack').mkdir(parents=True)
        (good / 'romfs/Actor/Pack/Weapon_Sword_001.sbactorpack').write_bytes(
            make_sarc({'Actor/Weapon_Sword_001.bxml': b'good_sword_payload'}, yaz0=True)
        )
        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(good)}, home=home)
            self.assertTrue(added['ok'] and added['result']['status']['ok'], added)
            good_id = added['result']['mods'][0]['id']
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': good_id, 'on': True}, home=home)['ok'])
            self.assertTrue(tabs.call('mods', 'apply', app, {}, home=home)['result']['ok'])

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        before_manifest = (load / 'manifest.tsv').read_text()

        # 1. Nested Yaz0-compressed SARC inside Pack/TitleBG.pack containing a protected .sbfsha shader -> refused!
        nested_bad = tmp / 'mods_in/NestedShader'
        (nested_bad / 'romfs/Pack').mkdir(parents=True)
        inner_evil = make_sarc({'Shader/evil.sbfsha': b'MAXWELL'}, yaz0=True)
        (nested_bad / 'romfs/Pack/TitleBG.pack').write_bytes(make_sarc({'Inner/sub.ssarc': inner_evil}))

        # 2. Nested SARC containing a .nro file under an arbitrary subdirectory -> refused!
        nested_nro = tmp / 'mods_in/NestedNro'
        (nested_nro / 'romfs/Pack').mkdir(parents=True)
        (nested_nro / 'romfs/Pack/TitleBG.pack').write_bytes(make_sarc({'Deep/Sub/mod.nro': b'NRO0'}))

        # 3. Corrupt/unparseable SARC pack -> refused (never falls back to unfiltered raw pack)!
        corrupt = tmp / 'mods_in/CorruptPack'
        (corrupt / 'romfs/Pack').mkdir(parents=True)
        (corrupt / 'romfs/Pack/TitleBG.pack').write_bytes(b'NOT_A_VALID_SARC_ARCHIVE_BYTES')

        with patch.dict(os.environ, MNG_LANG='en'):
            for bad_src in (nested_bad, nested_nro, corrupt):
                with self.subTest(bad_src=bad_src.name):
                    res = tabs.call('mods', 'add', app, {'path': str(bad_src)}, home=home)
                    self.assertTrue(res['ok'], res)
                    self.assertFalse(res['result']['status']['ok'], res)
                    self.assertEqual([m['id'] for m in res['result']['mods']], [good_id])

        self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)

    def test_missing_or_truncated_aoc3_fails_closed_preserving_prior_install(self):
        """Fix 4 [P1]: missing AOC3 index, truncated AOC3 image, or unmerged single-source mod fail closed."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        good = tmp / 'mods_in/GoodMod'
        (good / 'romfs/Actor/Pack').mkdir(parents=True)
        (good / 'romfs/Actor/Pack/Weapon_Sword_001.sbactorpack').write_bytes(
            make_sarc({'Actor/Weapon_Sword_001.bxml': b'good_sword_payload'}, yaz0=True)
        )
        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(good)}, home=home)
            good_id = added['result']['mods'][0]['id']
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': good_id, 'on': True}, home=home)['ok'])
            self.assertTrue(tabs.call('mods', 'apply', app, {}, home=home)['result']['ok'])

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        before_manifest = (load / 'manifest.tsv').read_text()

        # Case A: Truncate aoc/3/romfs.bin -> apply must fail closed and keep previous load folder intact!
        aoc3_img = app / 'Contents/Resources/totk/extracted/bw2/aoc/3/romfs.bin'
        orig_img = aoc3_img.read_bytes()
        aoc3_img.write_bytes(orig_img[:8])
        try:
            with patch.dict(os.environ, MNG_LANG='en'):
                applied = tabs.call('mods', 'apply', app, {}, home=home)
                self.assertTrue(applied['ok'], applied)
                self.assertFalse(applied['result']['ok'], applied)
                self.assertEqual(applied['result']['reason'], 'botw_failed')
            self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
        finally:
            aoc3_img.write_bytes(orig_img)

        # Case B: Remove aoc/3/runtime-index.bin -> add AND apply must fail closed!
        aoc3_idx = app / 'Contents/Resources/totk/extracted/bw2/aoc/3/runtime-index.bin'
        orig_idx = aoc3_idx.read_bytes()
        aoc3_idx.unlink()
        try:
            with patch.dict(os.environ, MNG_LANG='en'):
                added2 = tabs.call('mods', 'add', app, {'path': str(good)}, home=home)
                self.assertFalse(added2['result']['status']['ok'], added2)
                applied = tabs.call('mods', 'apply', app, {}, home=home)
                self.assertFalse(applied['result']['ok'], applied)
                self.assertEqual(applied['result']['reason'], 'botw_failed')
            self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
        finally:
            aoc3_idx.write_bytes(orig_idx)

        # Case C: Single pre-existing unmerged mod (no source/) with a corrupt SARC must still fail closed on apply!
        lib_dir = home / 'Library/Application Support/MacNativeGames/BotW2/mod-library/bw2' / good_id
        shutil.rmtree(lib_dir / mod_botw.SOURCE)
        (lib_dir / 'romfs/Pack').mkdir(parents=True, exist_ok=True)
        (lib_dir / 'romfs/Pack/TitleBG.pack').write_bytes(b'CORRUPT_RAW_PACK')
        with patch.dict(os.environ, MNG_LANG='en'):
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertFalse(applied['result']['ok'], applied)
            self.assertEqual(applied['result']['reason'], 'botw_failed')
        self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)

    def test_mod_tools_includes_aocup_paths_in_discovery_case_fix_and_ambiguity_check(self):
        """Fix 6 [P2]: AOC3-only TexH and top folders are included in discovery & case-fix while rejecting ambiguity."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp, extra_aocup={
            'Model/Ambiguous.TexH.sbfres': b'A1',
            'Model/ambiguous.TexH.sbfres': b'A2',
        })

        # 1. top_folders includes AOC3-only top folder 'Aoc'.
        self.assertIn('Aoc', mod_tools.top_folders(ROOT, app, 'bw2'))

        # 2. Wrong-case AOC3-only TexH file is case-fixed, validated as replacing 1 file, and hashed with orig='-'.
        mod_src = tmp / 'mods_in/TexHMod'
        (mod_src / 'romfs/model').mkdir(parents=True)
        valid_texh = b'\x28\xb5\x2f\xfd\x00\x00\x00\x00CUSTOM_TEXH'
        (mod_src / 'romfs/model/armor_001.texh.sbfres').write_bytes(valid_texh)
        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(mod_src)}, home=home)
            self.assertTrue(added['ok'] and added['result']['status']['ok'], added)
            [mod] = added['result']['mods']
            self.assertTrue(mod['valid'], mod)
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': mod['id'], 'on': True}, home=home)['ok'])
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertTrue(applied['ok'] and applied['result']['ok'], applied)

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        self.assertTrue((load / 'Model/Armor_001.TexH.sbfres').is_file())
        manifest = (load / 'manifest.tsv').read_text()
        self.assertIn(f'Model/Armor_001.TexH.sbfres\t{len(valid_texh)}\t{sha256_bytes(valid_texh)}\t-\n', manifest)

        # 3. Ambiguous case in AOC3 index must NOT be auto-renamed by game_spelling.
        ambig = tmp / 'ambig_mod'
        (ambig / 'model').mkdir(parents=True)
        (ambig / 'model/AMBIGUOUS.texh.sbfres').write_bytes(b'X')
        renamed = mod_tools.game_spelling(ROOT, app, 'bw2', ambig)
        self.assertEqual(renamed, [])

    def test_bw2_bnp_package_merges_over_aocup_rstb(self):
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        bnp = tmp / 'Linkle.bnp'
        with zipfile.ZipFile(bnp, 'w') as z:
            z.writestr('info.json', json.dumps({'name': 'Linkle', 'platform': 'switch'}))
            z.writestr('01007EF00011E000/romfs/Actor/Pack/Weapon_Sword_001.sbactorpack',
                       make_sarc({'Actor/Weapon_Sword_001.bxml': b'bnp_sword_' * 30}, yaz0=True))
            z.writestr('logs/rstb.json', json.dumps({'Actor/Pack/Weapon_Sword_001.bactorpack': 7777}))

        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(bnp)}, home=home)
            self.assertTrue(added['ok'] and added['result']['status']['ok'], added)
            [mod] = added['result']['mods']
            self.assertTrue(mod['valid'], mod)
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': mod['id'], 'on': True}, home=home)['ok'])
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertTrue(applied['ok'] and applied['result']['ok'], applied)

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        merged_rstb = F.rstb_read((load / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(merged_rstb.get('Model/Armor_001.TexH.bfres'), 1234567)
        self.assertEqual(merged_rstb.get('Pack/Bootup.pack'), 5000)
        self.assertGreaterEqual(merged_rstb.get('Actor/Pack/Weapon_Sword_001.bactorpack'), 7777)

    def test_texts_json_injecting_protected_member_fails_closed(self):
        """R2 Fix 1 [P1]: texts.json injecting x.nro into a language SARC pack must fail closed on bw2."""
        from tools.builder import botw_msbt as M
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        msg_ssarc = make_sarc(
            {'ActorType/Weapon.msbt': M.msbt_write(M.Msbt({'Sword': M.Entry(M.contents_text([{'text': 'Sword'}], False))}, groups=1))},
            yaz0=True,
        )
        bootup_usen = make_sarc({'Message/Msg_USen.product.ssarc': msg_ssarc})
        app = self._make_bw2_app(tmp, extra_aocup={'Pack/Bootup_USen.pack': bootup_usen})
        # Also include Pack/Bootup_USen.pack in base romfs index so apply_texts discovers USen.
        base_romfs_dir = app / 'Contents/Resources/totk/extracted/bw2/romfs'
        base_idx = make_mod_manifest.read_index(base_romfs_dir / 'runtime-index.bin')
        base_img = (base_romfs_dir / 'romfs.bin').read_bytes()
        base_files = {k: base_img[o:o + s] for k, (o, s) in base_idx.items()}
        base_files['Pack/Bootup_USen.pack'] = bootup_usen
        make_volume(base_romfs_dir, base_files)

        # Install a valid baseline mod first to verify prior overlay stays untouched on refusal.
        good = tmp / 'mods_in/GoodMod'
        (good / 'romfs/Actor/Pack').mkdir(parents=True)
        (good / 'romfs/Actor/Pack/Weapon_Sword_001.sbactorpack').write_bytes(
            make_sarc({'Actor/Weapon_Sword_001.bxml': b'good_sword_payload'}, yaz0=True)
        )
        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(good)}, home=home)
            good_id = added['result']['mods'][0]['id']
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': good_id, 'on': True}, home=home)['ok'])
            self.assertTrue(tabs.call('mods', 'apply', app, {}, home=home)['result']['ok'])
        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        before_manifest = (load / 'manifest.tsv').read_text()

        # Malicious BNP whose texts.json injects x.nro (and nested sub/evil.sbfsha) into Msg_USen.product.ssarc
        for bad_name in ('x.nro', 'sub/evil.sbfsha'):
            with self.subTest(bad_name=bad_name):
                evil_bnp = tmp / f'evil_{bad_name.replace("/", "_")}.bnp'
                with zipfile.ZipFile(evil_bnp, 'w') as z:
                    z.writestr('info.json', json.dumps({'name': 'EvilTexts', 'platform': 'switch'}))
                    z.writestr('logs/texts.json', json.dumps({'USen': {bad_name: {'L': {'contents': [{'text': 'x'}]}}}},))
                with patch.dict(os.environ, MNG_LANG='en'):
                    res = tabs.call('mods', 'add', app, {'path': str(evil_bnp)}, home=home)
                    self.assertTrue(res['ok'], res)
                    self.assertFalse(res['result']['status']['ok'], res)
                    self.assertEqual([m['id'] for m in res['result']['mods']], [good_id])
                self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)

        # Legitimate texts.json editing ActorType/Weapon.msyt MUST still succeed on bw2.
        good_bnp = tmp / 'good_texts.bnp'
        with zipfile.ZipFile(good_bnp, 'w') as z:
            z.writestr('info.json', json.dumps({'name': 'GoodTexts', 'platform': 'switch'}))
            z.writestr('logs/texts.json', json.dumps({'USen': {'ActorType/Weapon.msyt': {'Sword': {'contents': [{'text': 'Blade'}]}}}},))
        with patch.dict(os.environ, MNG_LANG='en'):
            res = tabs.call('mods', 'add', app, {'path': str(good_bnp)}, home=home)
            self.assertTrue(res['ok'] and res['result']['status']['ok'], res)

    def test_aoc3_index_bounds_and_tail_truncation_fail_closed(self):
        """R2 Fix 2 [P1]: <24-byte header, OOB/unterminated name slice, duplicate entry, and unvisited image tail truncation raise MergeFailed."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        good = tmp / 'mods_in/GoodMod'
        (good / 'romfs/Actor/Pack').mkdir(parents=True)
        (good / 'romfs/Actor/Pack/Weapon_Sword_001.sbactorpack').write_bytes(
            make_sarc({'Actor/Weapon_Sword_001.bxml': b'good_sword_payload'}, yaz0=True)
        )
        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(good)}, home=home)
            good_id = added['result']['mods'][0]['id']
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': good_id, 'on': True}, home=home)['ok'])
            self.assertTrue(tabs.call('mods', 'apply', app, {}, home=home)['result']['ok'])
        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        before_manifest = (load / 'manifest.tsv').read_text()

        aoc3_dir = app / 'Contents/Resources/totk/extracted/bw2/aoc/3'
        idx_path, img_path = aoc3_dir / 'runtime-index.bin', aoc3_dir / 'romfs.bin'
        orig_idx, orig_img = idx_path.read_bytes(), img_path.read_bytes()

        # 1. Header < 24 bytes (previously raised uncaught struct.error).
        bad_short_hdr = b'TOTKRFS1\x01\x00\x00\x00'
        # 2. Out-of-bounds name slice (string table truncated mid-name).
        bad_oob_name = orig_idx[:-4]
        # 3. Unterminated name slice (replace last NUL byte in string table with 'X').
        bad_unterm = orig_idx[:-1] + b'X'
        # 4. Duplicate entry pointing at the same string twice.
        row0 = orig_idx[24:48]
        strings_blob = orig_idx[struct.unpack_from('<Q', orig_idx, 16)[0]:]
        bad_dup = struct.pack('<8sQQ', b'TOTKRFS1', 2, 24 + 48) + row0 + row0 + strings_blob

        for label, bad_bytes in (
            ('short_header', bad_short_hdr),
            ('oob_name', bad_oob_name),
            ('unterminated_name', bad_unterm),
            ('duplicate_entry', bad_dup),
        ):
            with self.subTest(case=label):
                idx_path.write_bytes(bad_bytes)
                try:
                    with self.assertRaises(ValueError):
                        make_mod_manifest.read_index(idx_path)
                    with self.assertRaises(mod_botw.MergeFailed):
                        mod_botw.Game(ROOT, app, 'bw2')
                    with patch.dict(os.environ, MNG_LANG='en'):
                        applied = tabs.call('mods', 'apply', app, {}, home=home)
                        self.assertFalse(applied['result']['ok'], applied)
                        self.assertEqual(applied['result']['reason'], 'botw_failed')
                    self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
                finally:
                    idx_path.write_bytes(orig_idx)

        # 5. Missing aoc-config.txt AND raw index image tail truncation on an UNVISITED entry must both fail closed!
        cfg_path = app / 'Contents/Resources/totk/build/game-data/bw2/aoc-config.txt'
        orig_cfg = cfg_path.read_text()
        with self.assertRaises(ValueError):
            make_mod_manifest.read_index(idx_path, image_size=len(orig_img) - 1)
        cfg_path.unlink()
        try:
            with self.assertRaises(mod_botw.MergeFailed):
                mod_botw.Game(ROOT, app, 'bw2')
            with patch.dict(os.environ, MNG_LANG='en'):
                applied = tabs.call('mods', 'apply', app, {}, home=home)
                self.assertFalse(applied['result']['ok'], applied)
                self.assertEqual(applied['result']['reason'], 'botw_failed')
            self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
        finally:
            cfg_path.write_text(orig_cfg)

        # 6. Mismatched aoc-config.txt (wrong AOC3_INDEX_SHA256 or AOC3_IMAGE_SIZE) must fail closed on both mod_botw and mod_tools.
        for label, bad_cfg in (
            ('bad_index_sha', orig_cfg[:orig_cfg.index('AOC3_INDEX_SHA256 ')] + 'AOC3_INDEX_SHA256 ' + '0' * 64 + '\n'),
            ('bad_image_size', orig_cfg.replace('AOC3_IMAGE_SIZE ', 'AOC3_IMAGE_SIZE 99999999#')),
        ):
            with self.subTest(config_case=label):
                cfg_path.write_text(bad_cfg)
                try:
                    with self.assertRaises(mod_botw.MergeFailed):
                        mod_botw.Game(ROOT, app, 'bw2')
                    with patch.dict(os.environ, MNG_LANG='en'):
                        applied = tabs.call('mods', 'apply', app, {}, home=home)
                        self.assertFalse(applied['result']['ok'], applied)
                        self.assertEqual(applied['result']['reason'], 'botw_failed')
                    self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
                finally:
                    cfg_path.write_text(orig_cfg)

        # 7. Equal-length tampered AOC3 image (even with os.utime preserving mtime_ns after warming cache!) MUST fail AOC3_IMAGE_SHA256 check!
        mod_botw.Game(ROOT, app, 'bw2')  # warm _AOC_SHA_CACHE for original img_path
        orig_st = img_path.stat()
        texh_off, texh_sz = make_mod_manifest.read_index(idx_path)['Model/Armor_001.TexH.sbfres']
        tampered_img = bytearray(orig_img)
        tampered_img[texh_off] ^= 0xFF
        for replace_mode in ('in_place_utime', 'atomic_replace_utime'):
            with self.subTest(tamper_mode=replace_mode):
                if replace_mode == 'in_place_utime':
                    img_path.write_bytes(bytes(tampered_img))
                else:
                    tmp_img = img_path.with_name('romfs.bin.new')
                    tmp_img.write_bytes(bytes(tampered_img))
                    tmp_img.replace(img_path)
                os.utime(img_path, ns=(orig_st.st_atime_ns, orig_st.st_mtime_ns))
                try:
                    with self.assertRaises(ValueError):
                        mod_tools.verify_aocup(make_mod_manifest, app, 'bw2', required=True)
                    with self.assertRaises(mod_botw.MergeFailed):
                        mod_botw.Game(ROOT, app, 'bw2')
                    with patch.dict(os.environ, MNG_LANG='en'):
                        applied = tabs.call('mods', 'apply', app, {}, home=home)
                        self.assertFalse(applied['result']['ok'], applied)
                        self.assertEqual(applied['result']['reason'], 'botw_failed')
                    self.assertEqual((load / 'manifest.tsv').read_text(), before_manifest)
                finally:
                    img_path.write_bytes(orig_img)

        # 8. Corrupt RSTB payload inside aoc/3/romfs.bin (matching aoc-config.txt hashes too!) must still fail closed!
        rstb_off, rstb_sz = make_mod_manifest.read_index(idx_path)[mod_botw.RSTB_PATH]
        corrupt_img = bytearray(orig_img)
        corrupt_img[rstb_off:rstb_off + rstb_sz] = b'X' * rstb_sz
        img_path.write_bytes(bytes(corrupt_img))
        cfg_path.write_text(
            f'AOC_PRESENT_MASK 4\nAOC3_IMAGE_SIZE {len(corrupt_img)}\n'
            f'AOC3_IMAGE_SHA256 {sha256_bytes(bytes(corrupt_img))}\n'
            f'AOC3_INDEX_SHA256 {sha256_bytes(orig_idx)}\n'
        )
        try:
            with self.assertRaises(mod_botw.MergeFailed):
                mod_botw.Game(ROOT, app, 'bw2')
        finally:
            img_path.write_bytes(orig_img)
            cfg_path.write_text(orig_cfg)

    def test_r3_botw_formats_unified_format_error_and_merge_failed(self):
        """R3 Fix 1/2/3 [P1]: malformed Yaz0/SARC/RSTB/AAMP, oversized Yaz0, SFAT 24-bit high offset, and DAG bombs raise FormatError/MergeFailed cleanly."""
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        app = self._make_bw2_app(tmp)

        # Oversized declared Yaz0 (1 GiB in 20 bytes) rejected BEFORE allocating memory!
        huge_yaz0 = b'Yaz0' + struct.pack('>III', 1 << 30, 0, 0) + b'\x00\x00\x00\x00'
        # Back-reference overshooting declared uncompressed size (4 bytes declared, 1 literal + 5-byte copy)
        overshoot_yaz0 = b'Yaz0' + struct.pack('>III', 4, 0, 0) + bytes([0x80, ord('A'), 0x30, 0x00])
        # Truncated 4-byte Yaz0
        short_yaz0 = b'Yaz0'
        # SARC with bad BOM, header size mismatch, high 24-bit SFAT offset, and overlapping slices
        bad_bom_sarc = bytearray(make_sarc({'a.bxml': b'ok'}))
        bad_bom_sarc[6:8] = b'\x12\x34'
        bad_size_sarc = make_sarc({'a.bxml': b'ok'}) + b'\0\0\0\0'
        high_off_sarc = bytearray(make_sarc({'a.bxml': b'ok'}))
        struct.pack_into('<I', high_off_sarc, 0x14 + 0xC + 4, 0x01010000)
        # Overlapping 2-node SARC
        inner = b'OVERLAP_DATA'
        sfnt = b'a.bxml\0\0b.bxml\0\0'
        data_off = 0x14 + 0xC + 32 + 8 + len(sfnt)
        overlap_sarc = (b'SARC' + struct.pack('<HHIIHH', 0x14, 0xFEFF, data_off + len(inner), data_off, 0x100, 0) +
                        b'SFAT' + struct.pack('<HHI', 0xC, 2, F.SARC_KEY) +
                        struct.pack('<IIII', F.sarc_hash('a.bxml'), 0x01000000, 0, len(inner)) +
                        struct.pack('<IIII', F.sarc_hash('b.bxml'), 0x01000002, 0, len(inner)) +
                        b'SFNT' + struct.pack('<HH', 8, 0) + sfnt + inner)

        # 4096-node overlapping SARC pointing all 4096 nodes at the same 256 KiB payload (1 GiB nominal!):
        # MUST be rejected in Pass 1 BEFORE slicing any payload (zero GiB allocation!).
        big_slice = b'X' * (256 * 1024)
        bomb_names = [f'n{k:04d}.bxml' for k in range(4096)]
        bomb_sfnt, bomb_offs = bytearray(), []
        for nm in bomb_names:
            bomb_offs.append(len(bomb_sfnt))
            bomb_sfnt += nm.encode() + b'\0'
            while len(bomb_sfnt) % 4:
                bomb_sfnt += b'\0'
        bomb_doff = 0x14 + 0xC + 16 * len(bomb_names) + 8 + len(bomb_sfnt)
        bomb_nodes = b''.join(struct.pack('<IIII', F.sarc_hash(nm), 0x01000000 | (off // 4), 0, len(big_slice))
                              for nm, off in zip(bomb_names, bomb_offs))
        bomb_4096 = (b'SARC' + struct.pack('<HHIIHH', 0x14, 0xFEFF, bomb_doff + len(big_slice), bomb_doff, 0x100, 0) +
                     b'SFAT' + struct.pack('<HHI', 0xC, len(bomb_names), F.SARC_KEY) + bomb_nodes +
                     b'SFNT' + struct.pack('<HH', 8, 0) + bomb_sfnt + big_slice)
        # Truncated non-SARC .szs (16-byte prefix is valid 'FRES...', truncated at byte 40 of 200)
        trunc_non_sarc_szs = F.yaz0_compress(b'FRES' + b'Z' * 196)[:40]

        for label, fn, blob in (
            ('huge_yaz0', F.yaz0_decompress, huge_yaz0),
            ('overshoot_yaz0', F.yaz0_decompress, overshoot_yaz0),
            ('short_yaz0_size', F.yaz0_size, short_yaz0),
            ('short_yaz0_decomp', F.yaz0_decompress, short_yaz0),
            ('trunc_non_sarc_szs', F.yaz0_decompress, trunc_non_sarc_szs),
            ('bad_bom_sarc', F.sarc_read, bytes(bad_bom_sarc)),
            ('bad_size_sarc', F.sarc_read, bad_size_sarc),
            ('high_off_sarc', F.sarc_read, bytes(high_off_sarc)),
            ('overlap_sarc', F.sarc_read, overlap_sarc),
            ('bomb_4096_pre_slice', F.sarc_read, bomb_4096),
            ('overlong_name_sarc', F.sarc_read, make_sarc({'A' * 4100: b'ok'})),
            ('short_rstb', F.rstb_read, b'RSTB\x01'),
            ('short_aamp', F.aamp_read, b'AAMP\x02\x00'),
        ):
            with self.subTest(format_case=label):
                with self.assertRaises(F.FormatError):
                    fn(blob)

        # Every malformed payload in a bw2 mod must raise mod_botw.MergeFailed (never struct.error or plain ValueError).
        for label, rel, blob in (
            ('short_yaz0_pack', 'Pack/TitleBG.pack', short_yaz0),
            ('huge_yaz0_pack', 'Pack/TitleBG.pack', huge_yaz0),
            ('trunc_non_sarc_szs', 'UI/Custom.szs', trunc_non_sarc_szs),
            ('corrupt_sbfres', 'Model/Armor_001.TexH.sbfres', b'NOT_YAZ0_OR_ZSTD'),
            ('corrupt_szs', 'UI/Custom.szs', b'NOT_YAZ0'),
            ('overlap_dag_pack', 'Pack/TitleBG.pack', overlap_sarc),
            ('bomb_4096_pack', 'Pack/TitleBG.pack', bomb_4096),
            ('high_off_pack', 'Pack/TitleBG.pack', bytes(high_off_sarc)),
            ('backslash_member', 'Pack/TitleBG.pack', make_sarc({'System\\Version.txt': b'0.0.0'})),
        ):
            with self.subTest(merge_case=label):
                mod_dir = tmp / f'bad_mod_{label}'
                p = mod_dir / 'romfs' / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(blob)
                with self.assertRaises(mod_botw.MergeFailed):
                    mod_botw.merge(ROOT, app, 'bw2', [mod_dir], tmp / f'out_{label}')

    def test_tk2_legacy_gamedata_fallback_and_bw2_strict_folder(self):
        """R2 Fix 3 [P2]: tk2 falls back to legacy TOTK/GameData/tk2 only when no explicit override and TOTK2 lacks it; bw2 never falls back."""
        with tempfile.TemporaryDirectory() as td:
            home = Path(td) / 'home'
            app = Path(td) / 'Game.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({}))

            with patch.dict(os.environ, HOME=str(home)):
                legacy_tk2 = home / 'Library/Application Support/MacNativeGames/TOTK/GameData/tk2'
                new_tk2 = home / 'Library/Application Support/MacNativeGames/TOTK2/GameData/tk2'
                legacy_tk2.mkdir(parents=True)
                (legacy_tk2 / 'romfs.bin').write_bytes(b'legacy')

                # 1. tk2 without TOTK2/GameData/tk2 and no explicit override -> falls back to TOTK/GameData/tk2.
                self.assertEqual(make_mod_manifest.app_image_dir(app, 'tk2'), legacy_tk2)

                # 2. Once TOTK2/GameData/tk2/romfs.bin exists -> prefers TOTK2/GameData/tk2.
                new_tk2.mkdir(parents=True)
                (new_tk2 / 'romfs.bin').write_bytes(b'new')
                self.assertEqual(make_mod_manifest.app_image_dir(app, 'tk2'), new_tk2)

                # 3. With explicit MNGGameDataFolder override (even if missing romfs.bin) -> never falls back to legacy TOTK/GameData/tk2.
                (new_tk2 / 'romfs.bin').unlink()
                explicit = Path(td) / 'custom_data'
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'MNGGameDataFolder': str(explicit)}))
                self.assertEqual(make_mod_manifest.app_image_dir(app, 'tk2'), explicit / 'tk2')

                # 4. bw2 stays strictly under BotW2/GameData/bw2 (never falls back to BotW or TOTK).
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({}))
                legacy_bw2 = home / 'Library/Application Support/MacNativeGames/BotW/GameData/bw2'
                legacy_bw2.mkdir(parents=True)
                (legacy_bw2 / 'romfs.bin').write_bytes(b'wrong')
                want_bw2 = home / 'Library/Application Support/MacNativeGames/BotW2/GameData/bw2'
                self.assertEqual(make_mod_manifest.app_image_dir(app, 'bw2'), want_bw2)

    def test_frontend_state_report_labels_botw2_as_botw(self):
        """R2 Fix 3 [P2]: frontend.m reports 'botw' (not 'totk') when GAME_BOTW2 is defined."""
        src = (RUNTIME / 'frontend.m').read_text()
        self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2)\n  if(totk_sr_start)totk_sr_start("botw",TOTK_GAME_VERSION);', src)


if __name__ == '__main__':
    unittest.main()
