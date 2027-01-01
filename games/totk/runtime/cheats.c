/* Atmosphère cheat files (cheat_vm.c runs their programs) for this game's build, switched on and off in the settings
   panel's 金手指 page (cheat_tab.h). On Mac, cheats may write both guest data/heap and verified retail words of main's
   code (via a writable mach_vm_remap view). On iOS (TARGET_OS_IPHONE), W^X forbids remapping or writing R-X/RO pages,
   so the engine runs in Data-Only safe mode: Documents/cheats/<build id>.txt and built-in cheats_mng.h are loaded,
   data/heap cheats run via guarded vm_* calls, and any cheat that writes main's code or read-only pages is refused as
   CHEAT_REFUSED (Mac-only) so the UI grays it out.

   The app's own cheats for 1.4.3 / NS2 / BotW 1.9.0 / BotW NS2 (cheats_mng.h, written by scripts/make_mng_cheats.py;
   user 2026-12-11: "金手指 做完") come first, then the player's file: <data>/cheats/<build id>.txt, the first 16 hex
   digits of main's build id in capitals, as Atmosphère names it (extracted/<version>/exefs/main.build-id on Mac;
   TOTK_GAME_DATA/main.build-id or compiled build-id fallback on iOS). The chosen cheats: <build id>.enabled beside it,
   one name a line. The first time one is switched on the profile/save folder is copied to <dir>-before-cheats.

   Where a cheat may write in main's image below its data (Mac only; the code, the padding after it, the read-only data):
   only a word that is still the game's own retail word there. Two records say which are not:
   - the rewrite (third_party/d2r/patch_nso.py): extracted/<version>/exefs/main.rewritten-words, made by the build
     (scripts/rewritten_words.py) from the retail main and the rewritten image, bound to that image's SHA-256 (the
     loader's m->digest). 1.4.3: 43,496 words (43,488 branches into the patch area, 8 "blr x18" made "blr x30").
   - the runtime's own patches (game_patches*.c write main directly, there is no one writer to ask): the image is copied
     just before runtime_game_patches and compared just after (runtime_cheats_snapshot / runtime_cheats_patched).
   Without the rewrite record (an app built before it), no cheat writes there; cheats on the heap still run.
   Those writes go through a second, writable mapping of the same pages (mach_vm_remap), so the code stays executable
   the whole time; the instruction cache is cleared for what changed. What a cheat wrote there is put back when it is
   switched off (cheat files carry "Restore Code" entries because Atmosphère does not). Reads and writes elsewhere go
   through vm_read_overwrite / vm_write, and only into main's image, the heap and the alias region: a pointer chain that
   is not set up yet fails instead of crashing the game. The cheats run about 60 times a second on their own thread. */
#include <TargetConditionals.h>
#ifdef CHEATS_RUNTIME_HEADER
#include CHEATS_RUNTIME_HEADER
#else
#include "runtime.h"
#endif
#include "cheat_vm.h"
#include "cheat_names_zh.h"
#include "cheats_mng.h"
#ifndef CHEATS_GAME_DIR
#include "game_version.h"
#define CHEATS_GAME_DIR TOTK_GAME_DIR
#endif
#ifndef CHEATS_WORDS_PATH
#define CHEATS_WORDS_PATH "extracted/" CHEATS_GAME_DIR "/exefs/main.rewritten-words"
#endif
#include <copyfile.h>
#include <dirent.h>
#include <errno.h>
#include <mach/mach.h>
#if !TARGET_OS_IPHONE
#include <libkern/OSCacheControl.h>
#include <mach/mach_vm.h>
#endif
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if !TARGET_OS_IPHONE
#define WORDS_MAGIC "MNGWORD1"
#endif
enum { CHEAT_ON = 1, CHEAT_REFUSED = 2, CHEAT_CODE = 4, CHEAT_TITLE = 8, CHEAT_MASTER = 16 };
enum { TICK_US = 16000, PROBLEM = 160 };

#if !TARGET_OS_IPHONE
typedef struct { uint32_t off; uint8_t n; uint8_t orig[8], last[8]; } Written;   /* a write into main's read-only part */
typedef struct { Written *w; unsigned n, cap; } WriteLog;
#endif

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static Cheat *cheats;
static int ncheat;
static _Atomic int state[CHEAT_MAX];
static char problem[CHEAT_MAX][PROBLEM];
static uint64_t saved[CHEAT_MAX][16];
#if !TARGET_OS_IPHONE
static WriteLog logs[CHEAT_MAX];
#endif
static int current = -1;   /* the cheat running now (its writes are logged to it) */
static unsigned long writes[CHEAT_MAX];   /* the writes each cheat made while on (the log says them when it is switched off) */

static uint8_t *main_base;
static uint64_t main_size, ro_size;   /* ro_size: main's code, padding and read-only data, below its data */
#if !TARGET_OS_IPHONE
static uint8_t *main_alias, *snapshot;
static uint64_t main_rx;              /* main's code and the padding after it, up to its next 4 KiB segment (the Switch's) */
static const char *main_digest;
static uint8_t *owned;                /* one bit per word of ro_size: not the retail word (the rewrite or the runtime) */
static int rewrite_known;             /* main.rewritten-words read and bound to this image */
#endif
static char build_id[17], data_dir[1024];
static _Atomic int started;

/* --- paths ------------------------------------------------------------------------------------------------------- */
static int read_build_id_file(const char *path) {
    char hex[41] = "";
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fscanf(f, "%40[0-9A-Fa-f]", hex) == 1 && strlen(hex) >= 16;
    fclose(f);
    if (!ok) return 0;
    for (int i = 0; i < 16; i++) build_id[i] = (char)(hex[i] >= 'a' ? hex[i] - 32 : hex[i]);
    build_id[16] = 0;
    return 1;
}
static int read_build_id(void) {
    char path[1024];
#if TARGET_OS_IPHONE
    const char *gd = getenv("TOTK_GAME_DATA");
    if (gd && *gd && snprintf(path, sizeof path, "%s/main.build-id", gd) < (int)sizeof path && read_build_id_file(path))
        return 1;
    if (snprintf(path, sizeof path, "extracted/%s/exefs/main.build-id", CHEATS_GAME_DIR) < (int)sizeof path && read_build_id_file(path))
        return 1;
#if defined(GAME_TOTK2) || defined(GAME_BOTW190) || defined(GAME_BOTW2) || defined(TOTK_GAME_V143)
    snprintf(build_id, sizeof build_id, "%s", MNG_CHEATS_BID);
    return 1;
#elif defined(GAME_BOTW160)
    snprintf(build_id, sizeof build_id, "%s", "8E9978D50BDD20B4");
    return 1;
#else
    return 0;
#endif
#else
    snprintf(path, sizeof path, "extracted/%s/exefs/main.build-id", CHEATS_GAME_DIR);
    return read_build_id_file(path);
#endif
}
static int find_data_dir(void) {
    const char *p = getenv("TOTK_PROFILE_DIR");   /* Mac: <data>/profile (app/launcher.m); iOS: <Documents>/save (main.m) */
    if (!p || !*p || strlen(p) >= sizeof data_dir) return 0;
    snprintf(data_dir, sizeof data_dir, "%s", p);
    size_t n = strlen(data_dir);
    while (n > 1 && data_dir[n - 1] == '/') data_dir[--n] = 0;
    char *slash = strrchr(data_dir, '/');
    if (!slash || slash == data_dir) return 0;
    *slash = 0;
    return 1;
}
const char *runtime_cheats_build_id(void) { return build_id; }
/* The cheat's Chinese name (cheat_names_zh.h), or NULL: the page then shows the file's own name. */
const char *runtime_cheats_name_zh(int i) {
    if (i < 0 || i >= ncheat || !build_id[0]) return NULL;
    if (!strcmp(build_id, MNG_CHEATS_BID))
        for (size_t k = 0; k < sizeof mng_cheat_names_zh / sizeof *mng_cheat_names_zh; k++)
            if (!strcmp(mng_cheat_names_zh[k].name, cheats[i].name)) return mng_cheat_names_zh[k].zh;
    return cheat_name_zh(build_id, cheats[i].name);
}
/* <data>/cheats/<build id><suffix>; "" when the run has no data folder (a test run without the launcher). */
int runtime_cheats_path(char *out, size_t n, const char *suffix) {
    if (!data_dir[0] || !build_id[0]) { if (n) out[0] = 0; return 0; }
    return snprintf(out, n, "%s/cheats/%s%s", data_dir, build_id, suffix) < (int)n;
}
int runtime_cheats_dir(char *out, size_t n) {
    if (!data_dir[0]) { if (n) out[0] = 0; return 0; }
    return snprintf(out, n, "%s/cheats", data_dir) < (int)n;
}

#if !TARGET_OS_IPHONE
/* --- which words of main's read-only part are not the retail ones ------------------------------------------------ */
static void own(uint64_t off) { if (off < ro_size) owned[off >> 5] |= (uint8_t)(1u << (off >> 2 & 7)); }
static int is_owned(uint64_t off) { return off < ro_size && owned[off >> 5] >> (off >> 2 & 7) & 1; }

/* main.rewritten-words: "MNGWORD1", the rewritten image's SHA-256 in 64 hex digits, the count (u32), the word offsets
   (u32, ascending), all little-endian (scripts/rewritten_words.py). */
static int read_rewritten_words(void) {
    char path[256], digest[65] = "";
    snprintf(path, sizeof path, "%s", CHEATS_WORDS_PATH);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[cheats] no %s: cheats do not write main's code (update the app once)\n", path); return 0; }
    char magic[8]; uint32_t count = 0;
    int ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, WORDS_MAGIC, 8) && fread(digest, 1, 64, f) == 64 &&
             fread(&count, 4, 1, f) == 1 && main_digest && !strncmp(digest, main_digest, 64);
    uint32_t off = 0, last = 0, k = 0;
    for (; ok && k < count; k++) {
        ok = fread(&off, 4, 1, f) == 1 && !(off & 3) && (k == 0 || off > last);
        if (ok) { own(off); last = off; }
    }
    fclose(f);
    if (!ok) fprintf(stderr, "[cheats] %s is not this app's rewrite record: cheats do not write main's code\n", path);
    else fprintf(stderr, "[cheats] rewrite record: %u words of main are the app's own\n", count);
    return ok;
}

/* The loader calls these two around runtime_game_patches (main only, a game start only). */
void runtime_cheats_snapshot(Module *m) {
    if (!read_build_id()) { fprintf(stderr, "[cheats] off: no extracted/%s/exefs/main.build-id (update the app once)\n", CHEATS_GAME_DIR); return; }
    if (!find_data_dir()) { fprintf(stderr, "[cheats] off: no TOTK_PROFILE_DIR (the app's launcher sets it)\n"); return; }
    main_base = m->base; main_size = m->key_off; main_digest = m->digest;   /* the game's own image: not the key page, the patch area or the runtime's veneers */
    ro_size = m->data_off & ~3ull;
    main_rx = (m->text_end + 0xFFF) & ~0xFFFull;
    snapshot = malloc(ro_size);
    owned = calloc(ro_size / 32 + 1, 1);
    if (!snapshot || !owned) { free(snapshot); free(owned); snapshot = owned = NULL; ro_size = 0; return; }
    memcpy(snapshot, m->base, ro_size);
}
void runtime_cheats_patched(Module *m) {
    if (!snapshot || m->base != main_base) return;
    unsigned changed = 0;
    for (uint64_t off = 0; off < ro_size; off += 4)
        if (memcmp(snapshot + off, m->base + off, 4)) { own(off); changed++; }
    free(snapshot); snapshot = NULL;
    rewrite_known = read_rewritten_words();
    fprintf(stderr, "[cheats] the runtime's patches changed %u words of main\n", changed);
}
#endif

/* --- guarded guest memory ---------------------------------------------------------------------------------------- */
void runtime_guest_regions(uint64_t base[3], uint64_t size[3]);   /* services.c: the heap, the alias region, the ASLR region */
static int inside(uint64_t a, unsigned n, uint64_t base, uint64_t size) { return base && a >= base && a - base <= size && n <= size - (a - base); }
/* main's image, the heap and the alias region; not the ASLR region (it is the host's whole address space here). */
static int region_ok(uint64_t a, unsigned n) {
    if (inside(a, n, (uintptr_t)main_base, main_size)) return 1;
    uint64_t b[3], s[3];
    runtime_guest_regions(b, s);
    return inside(a, n, b[0], s[0]) || inside(a, n, b[1], s[1]);
}
static int guest_read(void *ctx, uint64_t a, void *out, unsigned n) {
    (void)ctx;
    vm_size_t got = 0;
    return n > 0 && n <= 8 && region_ok(a, n) &&
           vm_read_overwrite(mach_task_self(), (vm_address_t)a, n, (vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == n;
}
/* Before the game has made its objects, a cheat's pointer chain runs through memory other things still use, and where it
   ends can be writable: with "999999 Rupee" on, Breath of the Wild ended 0.7-1.0 s after the start, following the number
   999999 as a pointer (fault 0x1000f424f; crashes 1584-1593, 2026-12-24). So nothing is written outside main's image
   until the world is entered; a place that draws too little to be recognized as the world (a small interior) has it
   after HEAP_FRAMES presented frames, long after the title's objects are made. */
enum { HEAP_FRAMES = 1800 };
uint64_t mtl_world_frame(void);      /* nvn_mtl.m: the frame the world was entered on, 0 before */
uint64_t dm_nvn_frame_count(void);   /* hle_nvn.c: frames presented */
static int early_now;   /* the running cheat's write outside main came before that: silent, tried again next tick */
static int game_ready(void) {
    static int ready;
    if (!ready) ready = mtl_world_frame() || dm_nvn_frame_count() >= HEAP_FRAMES;
    return ready;
}
static int refused_now;   /* the running cheat's write into main was refused (ro_write): it is switched off */
__attribute__((format(printf, 1, 2))) static void say_problem(const char *fmt, ...) {
    if (current < 0) return;
    char text[PROBLEM];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (strcmp(text, problem[current])) {
        snprintf(problem[current], PROBLEM, "%s", text);
        fprintf(stderr, "[cheats] \"%s\": %s\n", cheats[current].name, text);
    }
}
/* Weak fallback for standalone cheat probes that do not link loader.c; real builds override strongly. */
int runtime_module_write_if_writable(uint64_t addr, const void *in, size_t n);
__attribute__((weak)) int runtime_module_write_if_writable(uint64_t addr, const void *in, size_t n) {
    if (!in || !n || n > UINT32_MAX) return 0;
    return vm_write(mach_task_self(), (vm_address_t)addr, (vm_offset_t)(uintptr_t)in, (mach_msg_type_number_t)n) == KERN_SUCCESS ? 1 : -1;
}

#if !TARGET_OS_IPHONE
static void log_write(uint32_t off, const uint8_t *in, unsigned n) {
    WriteLog *l = &logs[current];
    for (unsigned i = 0; i < l->n; i++)
        if (l->w[i].off == off && l->w[i].n == n) { memcpy(l->w[i].last, in, n); return; }
    if (l->n == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 16;
        Written *w = realloc(l->w, cap * sizeof *w);
        if (!w) return;
        l->w = w; l->cap = cap;
    }
    Written *w = &l->w[l->n++];
    w->off = off; w->n = (uint8_t)n;
    memcpy(w->orig, main_base + off, n);
    memcpy(w->last, in, n);
}
/* A write into main's code, padding or read-only data: only over retail words, through the writable second mapping. */
static int ro_write(uint64_t off, const uint8_t *in, unsigned n) {
    if (!rewrite_known || !main_alias) {
        say_problem("这个 App 还没有改写记录，不能改游戏代码：更新一次 App（极速更新即可）");
        refused_now = 1;
        return 0;
    }
    for (uint64_t w = off & ~3ull; w < off + n; w += 4)
        if (is_owned(w)) { say_problem("main+%#llx 是 App 自己改过的代码，不能写", (unsigned long long)w); refused_now = 1; return 0; }
    if (!memcmp(main_base + off, in, n)) return 1;
    log_write((uint32_t)off, in, n);
    writes[current]++;
    memcpy(main_alias + off, in, n);
    sys_icache_invalidate(main_base + off, n);
    return 1;
}
#else
/* iOS W^X data-only safe mode: main's code, padding and read-only pages are never remapped or written. */
static int ro_write(uint64_t off, const uint8_t *in, unsigned n) {
    (void)in; (void)n;
    say_problem("需修改游戏代码或只读内存（main+%#llx），iOS 仅支持修改数据类金手指（仅 Mac 支持）", (unsigned long long)off);
    refused_now = 1;
    return 0;
}
#endif
static int guest_write(void *ctx, uint64_t a, const void *in, unsigned n) {
    (void)ctx;
    if (!n || n > 8 || !region_ok(a, n)) return 0;
    uint64_t lo = (uintptr_t)main_base;
    if (inside(a, n, lo, ro_size)) return ro_write(a - lo, in, n);
    if (a >= lo && a < lo + ro_size && a + n > lo + ro_size) {
#if TARGET_OS_IPHONE
        return ro_write(a - lo, in, n);
#else
        return 0;   /* across the end of the read-only part */
#endif
    }
    if (inside(a, n, lo, main_size)) {
        int wr = runtime_module_write_if_writable(a, in, n);
        if (wr == 0) {
#if TARGET_OS_IPHONE
            return ro_write(a - lo, in, n);
#else
            return 0;
#endif
        }
        if (wr < 0) return 0;
        if (current >= 0) writes[current]++;
        return 1;
    }
    if (!game_ready()) { early_now = 1; return 0; }
    if (vm_write(mach_task_self(), (vm_address_t)a, (vm_offset_t)(uintptr_t)in, n) != KERN_SUCCESS) return 0;
    if (current >= 0) writes[current]++;
    return 1;
}
#if !TARGET_OS_IPHONE
/* Puts back what cheat k wrote into main's read-only part, newest first; a place changed since (by another cheat) stays. */
static void restore(int k) {
    WriteLog *l = &logs[k];
    for (unsigned i = l->n; i-- > 0;) {
        Written *w = &l->w[i];
        if (memcmp(main_base + w->off, w->last, w->n)) {
            fprintf(stderr, "[cheats] \"%s\": main+%#x was changed since, left as it is\n", cheats[k].name, w->off);
            continue;
        }
        memcpy(main_alias + w->off, w->orig, w->n);
        sys_icache_invalidate(main_base + w->off, w->n);
    }
    if (l->n) fprintf(stderr, "[cheats] \"%s\": %u places of main put back\n", cheats[k].name, l->n);
    l->n = 0;
}
static int map_alias(void) {
    mach_vm_address_t at = 0;
    mach_vm_size_t size = (ro_size + 0x3fff) & ~0x3fffull;
    vm_prot_t cur, max;
    kern_return_t kr = mach_vm_remap(mach_task_self(), &at, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                                     (mach_vm_address_t)(uintptr_t)main_base, FALSE, &cur, &max, VM_INHERIT_NONE);
    if (kr == KERN_SUCCESS && mach_vm_protect(mach_task_self(), at, size, FALSE, VM_PROT_READ | VM_PROT_WRITE) != KERN_SUCCESS) {
        mach_vm_deallocate(mach_task_self(), at, size);
        kr = KERN_PROTECTION_FAILURE;
    }
    if (kr != KERN_SUCCESS) { fprintf(stderr, "[cheats] no writable view of main (%d): cheats do not write its code\n", kr); return 0; }
    main_alias = (uint8_t *)(uintptr_t)at;
    return 1;
}

/* --- what each cheat writes into main, known before it runs ------------------------------------------------------ */
enum { TARGETS = 64 };
typedef struct { uint32_t off; uint8_t n, v[8]; } Target;
static Target targets[CHEAT_MAX][TARGETS];
static unsigned ntargets[CHEAT_MAX];

static int branch_target(uint32_t insn, uint64_t at, uint64_t *to) {   /* B / BL imm26, as shared/runtime/cheats.c */
    if ((insn & 0x7C000000) != 0x14000000) return 0;
    *to = at + (uint64_t)((int64_t)((uint64_t)(insn & 0x03FFFFFF) << 38) >> 36);   /* sign-extended words, times 4 */
    return 1;
}
#endif
/* Static stores into main's read-only part (type 0, memory 0, its offset register never loaded before): checked against
   the words that are the app's own before the cheat can be switched on, and kept to find two cheats writing one place.
   Stores through registers are checked when they happen (ro_write). Returns 0, or -1 with problem[k] set.
   A cheat file names main+offset as the Switch lays the modules out: past main's image (its code, data and bss) comes
   the next module there, and here something else (the rewrite's patch area and a key page follow main, the next module
   is further on). So a static store past main's image, or a branch written into main's code that leaves the code, is
   refused before the cheat runs: refused then, none of it is written. Run, its stores inside main went in and the
   others failed, and a branch to a code cave that was never written stayed in the game's code (2026-12-14, crash
   reports 10 and 11: BotW 1.9.0's "武器耐久度不减" wrote "b main+0x21a1bd0" at main+0xb95424, its cave there failed,
   and three threads ran subsdk0's code at main+0x21a1bd0 and crashed; the shared engine refuses such a branch too). */
static int classify(int k) {
    const Cheat *c = &cheats[k];
    unsigned loaded = 0;   /* registers given a value so far */
    for (unsigned i = 0; i < c->n;) {
        unsigned len = cheat_insn_len(c->w, c->n, i);
        if (!len) { snprintf(problem[k], PROBLEM, "无法识别的指令 %08x", c->w[i]); return -1; }
        uint32_t x = c->w[i];
        unsigned op = x >> 28, t = x >> 24 & 0xF, r = x >> 16 & 0xF;
        if (op == 3 && t == 0) loaded |= 1u << r;
        else if (op == 4 || op == 5 || op == 7) loaded |= 1u << r;
        else if (op == 9) loaded |= 1u << (x >> 16 & 0xF);
        else if (op == 0xC && t != 0) loaded = 0xFFFF;   /* restored from the saved values: unknown */
        else if (op == 0 && (x >> 20 & 0xF) == 0 && !(loaded >> r & 1)) {
            uint64_t off = (uint64_t)(x & 0xFF) << 32 | c->w[i + 1];
#if !TARGET_OS_IPHONE
            uint64_t v = t == 8 ? (uint64_t)c->w[i + 2] << 32 | c->w[i + 3] : c->w[i + 2];   /* stored low word first */
#endif
            if (off + t > main_size) {
                snprintf(problem[k], PROBLEM, "要写的 main+%#llx 在游戏主程序之外（文件按 Switch 的模块位置写，这里那里是别的代码），不能用", (unsigned long long)off);
                return -1;
            }
#if TARGET_OS_IPHONE
            if (off < ro_size) {
                atomic_fetch_or(&state[k], CHEAT_CODE);
                snprintf(problem[k], PROBLEM, "需修改游戏代码（main+%#llx），iOS 仅支持修改数据类金手指（仅 Mac 支持）", (unsigned long long)off);
                return -1;
            }
            if (t != 1 && t != 2 && t != 4 && t != 8) {
                snprintf(problem[k], PROBLEM, "写入位置不对（main+%#llx）", (unsigned long long)off);
                return -1;
            }
#else
            for (unsigned j = 0; t >= 4 && !(off & 3) && j < t / 4; j++) {
                uint64_t at = off + 4 * j, to;
                if (at < main_rx && branch_target((uint32_t)(v >> 32 * j), at, &to) && to >= main_rx) {
                    snprintf(problem[k], PROBLEM, "写进 main+%#llx 的跳转跳到游戏代码之外（main+%#llx），不能用", (unsigned long long)at, (unsigned long long)to);
                    return -1;
                }
            }
            if (off < ro_size) {
                atomic_fetch_or(&state[k], CHEAT_CODE);
                if (!rewrite_known || !main_alias) { snprintf(problem[k], PROBLEM, "要改游戏代码：这个 App 还没有改写记录，更新一次 App（极速更新即可）后才能用"); return -1; }
                for (uint64_t w = off & ~3ull; w < off + t; w += 4)
                    if (is_owned(w)) { snprintf(problem[k], PROBLEM, "要改的 main+%#llx 是 App 自己改过的代码，不能用", (unsigned long long)w); return -1; }
                if (off + t > ro_size || (t != 1 && t != 2 && t != 4 && t != 8)) { snprintf(problem[k], PROBLEM, "写入位置不对（main+%#llx）", (unsigned long long)off); return -1; }
                if (ntargets[k] < TARGETS) { Target *g = &targets[k][ntargets[k]++]; g->off = (uint32_t)off; g->n = (uint8_t)t; memcpy(g->v, &v, t); }
            }
#endif
        }
#if TARGET_OS_IPHONE
        else if (op == 0xA) {
            /* ATSRIOxa (aaaaaaaa): static store into main's code/RO (o == 4, or o == 3/5 with unloaded offset register). */
            unsigned o = x >> 8 & 0xF, xx = x >> 4 & 0xF;
            if (xx == 0 && (o == 4 || ((o == 3 || o == 5) && !(loaded >> r & 1)))) {
                uint64_t off = (o == 4 || o == 5) ? ((uint64_t)(x & 0xF) << 32 | c->w[i + 1]) : 0;
                if (off + t > main_size) {
                    snprintf(problem[k], PROBLEM, "要写的 main+%#llx 在游戏主程序之外（文件按 Switch 的模块位置写，这里那里是别的代码），不能用", (unsigned long long)off);
                    return -1;
                }
                if (off < ro_size) {
                    atomic_fetch_or(&state[k], CHEAT_CODE);
                    snprintf(problem[k], PROBLEM, "需修改游戏代码（main+%#llx），iOS 仅支持修改数据类金手指（仅 Mac 支持）", (unsigned long long)off);
                    return -1;
                }
            }
        }
#endif
        i += len;
    }
    return 0;
}
/* Another switched-on cheat writing one of k's places with other bytes: its index, else -1. */
static int conflict(int k) {
#if TARGET_OS_IPHONE
    (void)k;
    return -1;
#else
    for (int j = 0; j < ncheat; j++) {
        if (j == k || !(atomic_load(&state[j]) & CHEAT_ON)) continue;
        for (unsigned a = 0; a < ntargets[k]; a++)
            for (unsigned b = 0; b < ntargets[j]; b++) {
                const Target *p = &targets[k][a], *q = &targets[j][b];
                uint32_t lo = p->off > q->off ? p->off : q->off, hi = p->off + p->n < q->off + q->n ? p->off + p->n : q->off + q->n;
                for (uint32_t o = lo; o < hi; o++) if (p->v[o - p->off] != q->v[o - q->off]) return j;
            }
    }
    return -1;
#endif
}

/* --- the chosen cheats and the profile copy ---------------------------------------------------------------------- */
static void load_choices(void) {
    char path[1100], line[CHEAT_NAME + 4];
    if (!runtime_cheats_path(path, sizeof path, ".enabled")) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        for (int k = 0; k < ncheat; k++)
            if (!(atomic_load(&state[k]) & (CHEAT_REFUSED | CHEAT_TITLE)) && !cheats[k].master && !strcmp(cheats[k].name, line))
                atomic_fetch_or(&state[k], CHEAT_ON);
    }
    fclose(f);
}
static void save_choices(void) {
    char dir[1100], path[1100], tmp[1120];
    if (!runtime_cheats_path(path, sizeof path, ".enabled")) return;
    if (runtime_cheats_dir(dir, sizeof dir)) mkdir(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int k = 0; k < ncheat; k++) if (atomic_load(&state[k]) & CHEAT_ON) fprintf(f, "%s\n", cheats[k].name);
    if (fclose(f) == 0) rename(tmp, path); else unlink(tmp);
}
/* Weak fallbacks for standalone cheat probes that do not link fs_host.c; real builds override strongly. */
int runtime_fs_save_dirty(void);
__attribute__((weak)) int runtime_fs_save_dirty(void) { return 0; }
uint64_t runtime_fs_save_generation(void);
__attribute__((weak)) uint64_t runtime_fs_save_generation(void) { return 0; }

static int remove_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
    DIR *d = opendir(path);
    if (!d) return errno == ENOENT ? 0 : -1;
    struct dirent *e;
    int rc = 0;
    char child[2048];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (snprintf(child, sizeof child, "%s/%s", path, e->d_name) >= (int)sizeof child) { rc = -1; continue; }
        rc |= remove_tree(child);
    }
    closedir(d);
    return rc | (rmdir(path) == 0 || errno == ENOENT ? 0 : -1);
}

static uint64_t backup_retry_after_ms;
static unsigned backup_fail_streak;
static char backup_fail_msg[PROBLEM];

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000l);
}

static void backup_reset_backoff(void) {
    backup_retry_after_ms = 0;
    backup_fail_streak = 0;
    backup_fail_msg[0] = 0;
}

/* Before the first cheat: profile -> profile-before-cheats on Mac, save -> save-before-cheats on iOS (once). */
static int backup_profile(int k, int *transient) {
    if (transient) *transient = 0;
    const char *p = getenv("TOTK_PROFILE_DIR");
    char src[1024], backup[1100], tmp[1120];
    struct stat st;
    if (!p || !*p) { backup_reset_backoff(); return 1; }
    if (strlen(p) >= sizeof src) {
        if (k >= 0) snprintf(problem[k], PROBLEM, "存档路径过长，未能备份存档，没有打开");
        return 0;
    }
    snprintf(src, sizeof src, "%s", p);
    size_t n = strlen(src);
    while (n > 1 && src[n - 1] == '/') src[--n] = 0;
    if (stat(src, &st) != 0) {
        if (errno == ENOENT) { backup_reset_backoff(); return 1; }
        int err = errno;
        if (k >= 0) snprintf(problem[k], PROBLEM, "没能检查存档目录（%s），没有打开", strerror(err));
        return 0;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (k >= 0) snprintf(problem[k], PROBLEM, "存档路径不是目录，未能备份存档，没有打开");
        return 0;
    }
    if (snprintf(backup, sizeof backup, "%s-before-cheats", src) >= (int)sizeof backup) {
        if (k >= 0) snprintf(problem[k], PROBLEM, "备份路径过长，未能备份存档，没有打开");
        return 0;
    }
    if (stat(backup, &st) == 0) {
        if (S_ISDIR(st.st_mode)) { backup_reset_backoff(); return 1; }
        if (k >= 0) snprintf(problem[k], PROBLEM, "备份路径不是目录，未能备份存档，没有打开");
        return 0;
    } else if (errno != ENOENT) {
        int err = errno;
        if (k >= 0) snprintf(problem[k], PROBLEM, "没能检查备份目录（%s），没有打开", strerror(err));
        return 0;
    }
    if (runtime_fs_save_busy() || runtime_fs_save_dirty()) {
        if (transient) *transient = 1;
        if (k >= 0) snprintf(problem[k], PROBLEM, "游戏正在存档（或存档尚未提交），稍等再开");
        return 0;
    }
    uint64_t gen_before = runtime_fs_save_generation();
    if (runtime_fs_save_busy() || runtime_fs_save_dirty() || runtime_fs_save_generation() != gen_before) {
        if (transient) *transient = 1;
        if (k >= 0) snprintf(problem[k], PROBLEM, "游戏正在存档（或存档尚未提交），稍等再开");
        return 0;
    }
    if (snprintf(tmp, sizeof tmp, "%s.copy-%d", backup, getpid()) >= (int)sizeof tmp) {
        if (k >= 0) snprintf(problem[k], PROBLEM, "临时备份路径过长，未能备份存档，没有打开");
        return 0;
    }
    remove_tree(tmp);
    if (copyfile(src, tmp, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE) != 0) {
        int err = errno;
        remove_tree(tmp);
        if (k >= 0) snprintf(problem[k], PROBLEM, "没能先备份存档（%s），没有打开", strerror(err));
        return 0;
    }
    if (runtime_fs_save_busy() || runtime_fs_save_dirty() || runtime_fs_save_generation() != gen_before) {
        remove_tree(tmp);
        if (transient) *transient = 1;
        if (k >= 0) snprintf(problem[k], PROBLEM, "备份期间游戏写入了存档，已取消备份，稍等再开");
        return 0;
    }
    if (rename(tmp, backup) != 0) {
        int err = errno;
        remove_tree(tmp);
        if (k >= 0) snprintf(problem[k], PROBLEM, "没能先备份存档（%s），没有打开", strerror(err));
        return 0;
    }
    backup_reset_backoff();
    if (k >= 0) problem[k][0] = 0;
    fprintf(stderr, "[cheats] profile copied to %s\n", backup);
    return 1;
}

static int backup_profile_for_tick(int k) {
    uint64_t now = monotonic_ms();
    if (backup_retry_after_ms && now < backup_retry_after_ms) {
        if (k >= 0 && !problem[k][0] && backup_fail_msg[0])
            snprintf(problem[k], PROBLEM, "%s", backup_fail_msg);
        return 0;
    }
    int transient = 0;
    if (backup_profile(k, &transient)) return 1;
    if (transient) {
        backup_reset_backoff();
    } else {
        unsigned shift = backup_fail_streak < 4 ? backup_fail_streak : 4;
        uint64_t delay = 5000ull << shift;
        if (delay > 60000ull) delay = 60000ull;
        backup_fail_streak++;
        backup_retry_after_ms = monotonic_ms() + delay;
        if (k >= 0) snprintf(backup_fail_msg, sizeof backup_fail_msg, "%s", problem[k]);
    }
    return 0;
}

/* --- reading the file -------------------------------------------------------------------------------------------- */
static void unload(void) {
#if !TARGET_OS_IPHONE
    for (int k = 0; k < ncheat; k++) { if (main_alias) restore(k); free(logs[k].w); }
    memset(logs, 0, sizeof logs); memset(ntargets, 0, sizeof ntargets);
#endif
    memset(saved, 0, sizeof saved); memset(writes, 0, sizeof writes);
    for (int k = 0; k < CHEAT_MAX; k++) { atomic_store(&state[k], 0); problem[k][0] = 0; }
    backup_reset_backoff();
    ncheat = 0;
}
/* A section that does nothing: no instruction, or only the ends of conditions ("[Link]" / 20000000 in 1.4.3's file,
   which opens and closes each group with such a section). It is a heading, not a cheat to switch. */
static int heading(const Cheat *c) {
    for (unsigned i = 0; i < c->n; i++) if (c->w[i] >> 28 != 2) return 0;
    return 1;
}
/* The app's own cheats for this build (cheats_mng.h: 1.4.3, the NS2 Edition, BotW 1.9.0) first, then the player's file. 1: the file read, 0: no
   file (the app's own are still there), -1: the file is not a cheat file (the app's own are still there). */
static int load_file(void) {
    if (!cheats && !(cheats = calloc(CHEAT_MAX, sizeof *cheats))) return -1;
    char err[128];
    int own = 0;
    if (!strcmp(build_id, MNG_CHEATS_BID)) {
        own = cheat_parse(mng_cheats_text, cheats, CHEAT_MAX, err, sizeof err);
        if (own < 0) { fprintf(stderr, "[cheats] the app's own cheats do not parse: %s\n", err); own = 0; }
    }
    ncheat = own;
    int r = 0;
    char path[1100];
    FILE *f = runtime_cheats_path(path, sizeof path, ".txt") ? fopen(path, "rb") : NULL;
    if (f) {
        static char text[1 << 20];
        size_t got = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[got] = 0;
        int n = cheat_parse(text, cheats + own, CHEAT_MAX - own, err, sizeof err);
        if (n < 0) { fprintf(stderr, "[cheats] %s is not a cheat file: %s\n", path, err); r = -1; }
        else { ncheat = own + n; r = 1; }
    }
    int code = 0, refused = 0;
    for (int k = 0; k < ncheat; k++) {
        if (heading(&cheats[k])) { atomic_fetch_or(&state[k], CHEAT_TITLE); continue; }
        if (classify(k) < 0) { atomic_fetch_or(&state[k], CHEAT_REFUSED); refused++; fprintf(stderr, "[cheats] %d \"%s\" refused: %s\n", k, cheats[k].name, problem[k]); }
        code += (atomic_load(&state[k]) & CHEAT_CODE) != 0;
        if (!(atomic_load(&state[k]) & CHEAT_REFUSED)) fprintf(stderr, "[cheats] %d \"%s\"%s\n", k, cheats[k].name, atomic_load(&state[k]) & CHEAT_CODE ? " (changes code)" : "");
    }
    load_choices();
    fprintf(stderr, "[cheats] %d of the app's own, %s: %d sections, %d change main's code, %d refused\n", own,
            r > 0 ? path : r < 0 ? "the file not read" : "no file", ncheat - own, code, refused);
    return r;
}

/* --- running ----------------------------------------------------------------------------------------------------- */
uint64_t runtime_input_buttons(void);   /* input.c: the buttons the game read last (HID order, as cheat key masks) */
static void switch_off(int k) {
    atomic_fetch_and(&state[k], ~CHEAT_ON);
    fprintf(stderr, "[cheats] \"%s\" off after %lu writes\n", cheats[k].name, writes[k]);
    writes[k] = 0;
#if !TARGET_OS_IPHONE
    if (main_alias) restore(k);
#endif
    memset(saved[k], 0, sizeof saved[k]);
}
static void run_all(void) {
    uint64_t b[3], s[3];
    runtime_guest_regions(b, s);
    CheatEnv env = {.base = {(uintptr_t)main_base, b[0], b[1], b[2]}, .keys = runtime_input_buttons(),
                    .read = guest_read, .write = guest_write};
    int changed = 0, backed_up = 0;
    for (int k = 0; k < ncheat; k++) {
        int st = atomic_load(&state[k]);
        if ((st & (CHEAT_TITLE | CHEAT_REFUSED)) || (!(st & CHEAT_ON) && !cheats[k].master)) continue;
        /* Cover auto-enabled master cheats and .enabled choices loaded at startup, not only runtime_cheats_set(). */
        if (!backed_up) {
            if (!backup_profile_for_tick(k)) return;
            backed_up = 1;
        }
        char err[PROBLEM] = "";
        current = k; refused_now = early_now = 0; env.saved = saved[k];
        int ok = cheat_run(&cheats[k], &env, err, sizeof err);
        current = -1;
        if (ok) { problem[k][0] = 0; continue; }   /* a reason from an earlier tick no longer holds */
        if (!err[0] || early_now) continue;   /* a pointer not set up yet: silent, tried again next tick */
        if (!refused_now) {   /* a write outside the game's memory (a pointer the game has not set yet): said once, tried again */
            if (strcmp(problem[k], err)) { snprintf(problem[k], PROBLEM, "%s", err); fprintf(stderr, "[cheats] \"%s\": %s (tried again)\n", cheats[k].name, err); }
            continue;
        }
        if (!cheats[k].master) { switch_off(k); atomic_fetch_or(&state[k], CHEAT_REFUSED); changed = 1; }   /* code the app rewrote (or iOS R-X): for good */
#if TARGET_OS_IPHONE
        else { atomic_fetch_or(&state[k], CHEAT_REFUSED); }
#endif
    }
    if (changed) save_choices();
}
static void *cheat_thread(void *arg) {
    (void)arg;
    pthread_setname_np("cheats");
    for (;;) {
        usleep(TICK_US);
        pthread_mutex_lock(&mu);
        if (ncheat) run_all();
        pthread_mutex_unlock(&mu);
    }
    return NULL;
}
#if TARGET_OS_IPHONE
extern const Module *runtime_main_module(void);   /* loader.c: main module metadata after seal/modules_ready */
#endif
/* After the modules are sealed, a game start only. */
void runtime_cheats_start(void) {
#if TARGET_OS_IPHONE
    if (atomic_load_explicit(&started, memory_order_acquire)) return;
    if (!read_build_id()) { fprintf(stderr, "[cheats] off: no build id for %s\n", CHEATS_GAME_DIR); return; }
    if (!find_data_dir()) { fprintf(stderr, "[cheats] off: no TOTK_PROFILE_DIR\n"); return; }
    const Module *m = runtime_main_module();
    if (!m || !m->base) { fprintf(stderr, "[cheats] off: main module not ready\n"); return; }
    main_base = m->base; main_size = m->key_off;
    ro_size = m->data_off & ~3ull;
    pthread_mutex_lock(&mu);
    load_file();
    int loaded = ncheat;
    pthread_mutex_unlock(&mu);
    pthread_t th;
    int err = pthread_create(&th, NULL, cheat_thread, NULL);
    if (err != 0) {
        pthread_mutex_lock(&mu);
        unload();
        pthread_mutex_unlock(&mu);
        fprintf(stderr, "[cheats] off: pthread_create failed (%s)\n", strerror(err));
        return;
    }
    pthread_detach(th);
    atomic_store_explicit(&started, 1, memory_order_release);
    fprintf(stderr, "[cheats] iOS data-only mode active (build %s, %d entries)\n", build_id, loaded);
#else
    if (!main_base || atomic_load_explicit(&started, memory_order_acquire)) return;
    if (rewrite_known) map_alias();
    pthread_mutex_lock(&mu);
    load_file();
    pthread_mutex_unlock(&mu);
    pthread_t th;
    int err = pthread_create(&th, NULL, cheat_thread, NULL);
    if (err != 0) {
        pthread_mutex_lock(&mu);
        unload();
        pthread_mutex_unlock(&mu);
        if (main_alias) {
            mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)(uintptr_t)main_alias, (ro_size + 0x3fff) & ~0x3fffull);
            main_alias = NULL;
        }
        fprintf(stderr, "[cheats] off: pthread_create failed (%s)\n", strerror(err));
        return;
    }
    pthread_detach(th);
    atomic_store_explicit(&started, 1, memory_order_release);
#endif
}

/* --- for the 金手指 page (cheat_tab.h), on the main thread ------------------------------------------------------- */
int runtime_cheats_ready(void) { return atomic_load_explicit(&started, memory_order_acquire); }
int runtime_cheats_code_ok(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    return rewrite_known && main_alias;
#endif
}
int runtime_cheats_count(void) { return ncheat; }
const char *runtime_cheats_name(int i) { return i >= 0 && i < ncheat ? cheats[i].name : ""; }
int runtime_cheats_state(int i) { return i >= 0 && i < ncheat ? atomic_load(&state[i]) | (cheats[i].master ? CHEAT_MASTER : 0) : 0; }
/* Copies the cheat's problem (the tick thread may write it) into out. */
void runtime_cheats_problem(int i, char *out, size_t n) {
    pthread_mutex_lock(&mu);
    snprintf(out, n, "%s", i >= 0 && i < ncheat ? problem[i] : "");
    pthread_mutex_unlock(&mu);
}
/* Switches cheat i on or off; returns its state. */
int runtime_cheats_set(int i, int on) {
    if (i < 0 || i >= ncheat || (atomic_load(&state[i]) & CHEAT_TITLE) || cheats[i].master) return 0;
    pthread_mutex_lock(&mu);
    int st = atomic_load(&state[i]);
    if (on && !(st & (CHEAT_ON | CHEAT_REFUSED))) {
        int j = conflict(i);
        if (j >= 0) snprintf(problem[i], PROBLEM, "和“%s”改同一处代码，先关掉它", cheats[j].name);
        else {
            backup_reset_backoff();
            if (backup_profile(i, NULL)) { problem[i][0] = 0; memset(saved[i], 0, sizeof saved[i]); atomic_fetch_or(&state[i], CHEAT_ON); }
        }
    } else if (!on && (st & CHEAT_ON)) {
        switch_off(i);
        problem[i][0] = 0;
    }
    save_choices();
    st = atomic_load(&state[i]);
    pthread_mutex_unlock(&mu);
    fprintf(stderr, "[cheats] \"%s\" %s\n", cheats[i].name, st & CHEAT_ON ? "on" : "off");
    return st;
}
/* Reads the file again (after a download): every cheat off and put back first. 1: read, 0: no file, -1: not a cheat file. */
int runtime_cheats_reload(void) {
    if (!atomic_load_explicit(&started, memory_order_acquire)) return 0;
    pthread_mutex_lock(&mu);
    unload();
    int r = load_file();
    pthread_mutex_unlock(&mu);
    return r;
}
