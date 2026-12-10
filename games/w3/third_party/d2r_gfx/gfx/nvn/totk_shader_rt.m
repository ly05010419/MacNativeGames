// TOTK: runtime shader translation. A shader is identified by SHA-256(control section + code area) (nvn_mtl.m ctl_key_len: 0x880 of control, or its own smaller size); each
// translation ("variant") also records the translator answers it depended on (texture slot types, vertex
// input and colour output component types). A variant is reused only when those answers match the current
// bound state; otherwise a new one is produced by the translation service and cached on disk: the native program
// build/shader-service/totk_xlate --service when it is there (tools/totk_xlate/Service.cs, NativeAOT: no Python, no .NET
// runtime; 2026-10-17), else scripts/shader_service.py with the .NET translator. Same requests, replies and cache files.
#import <Foundation/Foundation.h>
#include "compute_shared.h"
#include "totk_ui_lang.h"
#include <TargetConditionals.h>
#include "totk_shader_rt.h"
#include "dm_signpost.h"
#include "dmsh_chain.h"
#include "../../host/hle.h"
#include <CommonCrypto/CommonDigest.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <stdatomic.h>
#include <os/lock.h>
#define TOTK_SEED_OVERLAY 1   // this runtime reads a sealed seed where it is (totk_rt_file), as games/totk's
#include "totk_shader_seed.h"
#include "totk_shader_contrib.h"
extern void runtime_boot_status(const char *,const char *) __attribute__((weak_import));
extern void runtime_boot_count(const char *,uint64_t,uint64_t) __attribute__((weak_import));
static void seed_progress(int pass, NSUInteger done, NSUInteger total) {   // the bar under "Checking the shader cache"
    if (runtime_boot_count) runtime_boot_count(pass ? TOTK_UI("导入随 App 准备的着色器","Importing the app's shaders")
                                                    : TOTK_UI("校验随 App 准备的着色器","Verifying the app's shaders"), done, total);
}
int totk_depth_near_minus_w(void);   // hle_nvn.c: 1 when the game selected NVN_DEPTH_MODE_NEAR_IS_MINUS_W
uint64_t dm_nvn_frame_count(void);

extern char **environ;
static pthread_mutex_t g_rt_lock = PTHREAD_MUTEX_INITIALIZER;
static NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *g_variants;
static NSMutableSet<NSString *> *g_msl_checked;
static FILE *g_svc_in, *g_svc_out;
static NSString *g_root, *g_dir;
/* The seed inside the signed app is read where it is instead of being copied into the cache (totk_shader_seed.h
   totk_seed_sealed), as games/totk's (user 2026-12-09: "必须和 塞尔达 统一"; Mario Kart 8 Deluxe's first start spent 29 s
   checking and cloning 90,997 seed files). Its files are taken from there (totk_rt_file); the cache holds the rest
   (translations made in play, pso_collected.tsv), and a shader's .variants lists of both places are joined, the seed's
   rows first (totk_variants_join). nil when the seed is imported (outside a signed app: a work folder, a development tree). */
static NSString *g_seed_dir;
static NSSet<NSString *> *g_seed_names;
static seed_image g_seed_img;   // the seed's per-shader files when it came as an image (<seed>.img.000 ...), opened with g_seed_dir
static _Atomic(seed_image_preloaded *) g_seed_pre;   // its variant indexes copied into memory in the background (seed_image_preload), NULL until done
static NSString *g_seed_prefix;   // g_seed_dir + "/"
/* Seed files found broken (an empty or entry-less MSL: games/totk 2026-10-30, a translation cut short): read from the cache
   instead, where the translation made again goes. Also every seed name the cache already has a file for (made again in an
   earlier run, or imported before the seed was read in place). */
static os_unfair_lock g_seed_broken_lock = OS_UNFAIR_LOCK_INIT; static NSMutableSet<NSString *> *g_seed_broken; static _Atomic int g_seed_broken_n;
static int seed_broken(NSString *name) {
    if (!atomic_load_explicit(&g_seed_broken_n, memory_order_acquire)) return 0;
    os_unfair_lock_lock(&g_seed_broken_lock); int b = [g_seed_broken containsObject:name]; os_unfair_lock_unlock(&g_seed_broken_lock);
    return b;
}
static void seed_mark_broken(NSString *name) {
    os_unfair_lock_lock(&g_seed_broken_lock);
    if (!g_seed_broken) g_seed_broken = [NSMutableSet set];
    [g_seed_broken addObject:name]; atomic_store_explicit(&g_seed_broken_n, (int)g_seed_broken.count, memory_order_release);
    os_unfair_lock_unlock(&g_seed_broken_lock);
}
/* The seed is the app's own, sealed by its signature: its Metal sources are whole, and packaging compiled them into its
   libraries, so the variant lookup takes its variants without reading their source again (games/totk: reading the whole
   source on the replay's thread held replays over 100 ms, 2026-11-17). */
static BOOL g_seed_sealed;
static uint64_t g_translated;
/* The bottom-left box (nvn_mtl.m shader_overlay_prepare): variants new to the cache this run, when the last one came,
   and the variants in the cache (counted once in the background, plus the new ones since). */
static _Atomic uint64_t g_new_variants, g_new_variant_ns, g_new_at_count;
static _Atomic int64_t g_cached_variants = -1;

static NSString *root_dir(void) {   // native-port/ (the executable lives in native-port/build/)
    if (g_root) return g_root;
    char path[4096]; uint32_t n = sizeof path;
    if (_NSGetExecutablePath(path, &n)) die("executable path too long");
    g_root = [[[@(path) stringByResolvingSymlinksInPath] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent];
    return g_root;
}
NSString *totk_rt_dir(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *e = getenv("TOTK_SHADER_CACHE");
#if TARGET_OS_IPHONE
        g_dir = e ? @(e) : [NSString stringWithFormat:@"shader-cache/rt-%s", DMSH_CHAIN];   // in Documents (the app's working directory)
#else
        g_dir = e ? @(e) : [root_dir() stringByAppendingFormat:@"/build/shader-cache/rt-%s", DMSH_CHAIN];
#endif
        [NSFileManager.defaultManager createDirectoryAtPath:g_dir withIntermediateDirectories:YES attributes:nil error:nil];
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status(TOTK_UI("检查着色器缓存","Checking the shader cache"),TOTK_UI("校验 App 附带的着色器，并按需导入本机缓存","Verifying the shaders bundled with the app and importing them into the local cache if needed"));
            const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
            NSString *source = seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
            totk_seed_progress = seed_progress;
            NSDictionary *seed = totk_seed_import(source, g_dir, &error);
            totk_seed_progress = NULL;
            if ([seed[@"overlay"] isKindOfClass:NSArray.class]) {   // read in place (totk_seed_sealed)
                g_seed_dir = source; g_seed_names = [NSSet setWithArray:seed[@"overlay"]]; g_seed_sealed = [seed[@"sealed"] boolValue];
                g_seed_prefix = [source stringByAppendingString:@"/"]; seed_image_open(&g_seed_img, source);
                if (g_seed_img.parts) { uint64_t files = 0; for (int i = 0; i < g_seed_img.parts; i++) files += g_seed_img.p[i].count;
                    LOG("[shader-seed] 着色器文件在镜像里：%d 份，%llu 个文件（原地读取，不解包）", g_seed_img.parts, (unsigned long long)files);
                    /* The variant indexes into memory, off the replay thread (totk_seed_image.h seed_image_preload) */
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                        uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
                        seed_image_preloaded *pre = seed_image_preload(&g_seed_img, ".variants");
                        atomic_store(&g_seed_pre, pre);
                        if (pre) LOG("[shader-seed] 变体索引预读进内存：%zu 个，%.1f MB，%.0f ms", pre->files, pre->len / 1048576.0, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e6);
                        else LOG("[shader-seed] 【红】变体索引预读失败：照旧从镜像映射读");
                    }); }
                NSUInteger cached = 0;
                for (NSString *name in totk_seed_list(g_dir))   // made again before, or imported before it was read in place: the cache's
                    if ([name hasSuffix:@"_b.metal"] && [g_seed_names containsObject:name]) {
                        seed_mark_broken(name); seed_mark_broken([[name substringToIndex:name.length - 6] stringByAppendingString:@".json"]); cached++;
                    }
                if (cached) LOG("[shader-seed] 本机缓存里已有 %lu 个同名变体（以前导入的或重新翻译的）：这些读缓存里的", (unsigned long)cached);
            }
            if (!seed) {   // 2026-10-18: a damaged bundle or a full disk used to end the game here with nothing on screen. The
                           // cache stays usable (totk_seed_import writes shader files before the indexes that name them),
                           // so play on and translate shaders as they first appear, as before the prepared shaders existed.
                LOG("[shader-seed] 【红】导入 App 附带的着色器失败：%s；改为边玩边翻译",
                    error ? error.localizedDescription.UTF8String : "unknown error");
                if (runtime_boot_status) runtime_boot_status(TOTK_UI("着色器缓存未就绪","Shader cache not ready"),TOTK_UI("App 附带的着色器导入失败，改为边玩边翻译","Could not import the shaders bundled with the app; shaders are translated during play"));
                seed = @{@"available": @NO, @"failed": @YES};
            }
            if ([seed[@"available"] boolValue]) {
                unsigned long long imported=[seed[@"imported_files"] unsignedLongLongValue];
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件%s；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported,
                    g_seed_dir ? "（App 包已签名，原地读取，不校验也不复制）" : "");
                if (runtime_boot_status) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),imported
                    ? [NSString stringWithFormat:@(TOTK_UI("已导入 %llu 个预置文件，开始预热","Imported %llu prepared files; starting warm-up")),imported].UTF8String
                    : g_seed_dir ? TOTK_UI("直接读取 App 附带的着色器，无需导入；开始预热","Reading the shaders bundled with the app in place, nothing to import; starting warm-up")
                    : TOTK_UI("本机缓存已存在，无需重新导入；开始预热","Local cache already present, nothing to import; starting warm-up"));
            } else if (runtime_boot_status && ![seed[@"failed"] boolValue]) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),TOTK_UI("没有内置着色器种子，继续初始化图形","No bundled shader seed; continuing graphics setup"));
        }
#if TARGET_OS_IPHONE
        // Variants that ios/tools/fill_shaders.py translated on the Mac for this device's earlier misses (shader-requests/).
        NSDictionary *fill = totk_fill_import(@"shader-fill", g_dir);
        if ([fill[@"packs"] unsignedIntegerValue]) LOG("[shader-fill] 合并 Mac 补译的着色器包 %lu 个，导入 %lu 个文件",
            (unsigned long)[fill[@"packs"] unsignedIntegerValue], (unsigned long)[fill[@"imported_files"] unsignedIntegerValue]);
        for (NSString *why in fill[@"rejected"]) LOG("【红】[shader-fill] 丢弃不完整的着色器包 %s（请在 Mac 上重新运行 fill_shaders.py）", why.UTF8String);
#endif
    });
    return g_dir;
}

static void service_spawn(FILE **svc_in, FILE **svc_out) {
    NSString *r = root_dir();
    int to[2], from[2];
    if (pipe(to) || pipe(from)) die("shader service pipes");
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, to[0], 0); posix_spawn_file_actions_adddup2(&fa, from[1], 1);
    posix_spawn_file_actions_addclose(&fa, to[1]); posix_spawn_file_actions_addclose(&fa, from[0]);
    /* Only stdin / stdout (its own pipes) and stderr reach the service. Without this every worker inherited the earlier
       workers' pipe ends, so after the game exited each kept another's stdin open, never read EOF and lived on (35
       orphaned translators by 22 October 08:20, all holding Metal's shader cache open). */
    posix_spawn_file_actions_addinherit_np(&fa, 2);
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); sigset_t none; sigemptyset(&none); posix_spawnattr_setsigmask(&sa, &none);
    // From games/totk: a service started from a GCD thread would inherit its blocked SIGCHLD and wait for spirv-cross for ever
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
    NSString *sc = [r stringByAppendingString:@"/build/spirv-cross/spirv-cross"];
    // The translator is the native program build/shader-service/totk_xlate (build_app.py / this game's packaging puts it
    // there). TOTK_SHADER_XLATE=<program> runs another build of that program instead (a trial translator, same arguments);
    // TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment. The Python + .NET service (scripts/shader_service.py)
    // is gone, so TOTK_SHADER_SERVICE takes only "native" (scripts still set it) and a missing program stops here.
    const char *xe = getenv("TOTK_SHADER_XLATE"), *want = getenv("TOTK_SHADER_SERVICE"), *dm = getenv("TOTK_SHADER_DEBUGMODE");
    if (want && *want && strcmp(want, "native")) die("TOTK_SHADER_SERVICE=%s: only the native translator exists (the Python service was removed); unset it", want);
    NSString *native = xe && *xe ? @(xe) : [r stringByAppendingString:@"/build/shader-service/totk_xlate"];
    if (access(native.fileSystemRepresentation, X_OK)) die("shader translator %s is missing (make shader-service, or build the app again)", native.UTF8String);
    pid_t pid;
    const char *argv[] = {native.UTF8String, "--service", "--spirv-cross", sc.UTF8String, "--out", totk_rt_dir().UTF8String,
                          "--chain", DMSH_CHAIN, NULL};
    if (posix_spawn(&pid, argv[0], &fa, &sa, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
    if ((xe && *xe) || dm) LOG("[shader] translator %s, DebugMode %s", native.UTF8String, dm ? dm : "default");
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&sa);
    close(to[0]); close(from[1]);
    *svc_in = fdopen(to[1], "w"); *svc_out = fdopen(from[0], "r");
    if (!*svc_in || !*svc_out) die("shader service streams");
    LOG("[shader] runtime translation service started (pid %d, %s), cache %s", pid, native.UTF8String, totk_rt_dir().UTF8String);
}
static void service_start(void) { if (!g_svc_in) service_spawn(&g_svc_in, &g_svc_out); }


static NSString *hex(const uint8_t *p, size_t n) {
    NSMutableString *s = [NSMutableString stringWithCapacity:n * 2];
    for (size_t i = 0; i < n; i++) [s appendFormat:@"%02x", p[i]];
    return s;
}
static NSString *json_string(id obj) {
    NSData *d = [NSJSONSerialization dataWithJSONObject:obj options:NSJSONWritingSortedKeys error:nil];
    if (!d) die("shader request JSON");
    return [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding];
}
/* A file of the translation cache by name, as games/totk's: the seed's own file while the seed is read in place (and the
   file is not one found broken or made again in the cache), else the cache's. */
NSString *totk_rt_file(NSString *name) {
    NSString *dir = totk_rt_dir();
    return g_seed_dir && [g_seed_names containsObject:name] && !seed_broken(name) ? [g_seed_dir stringByAppendingPathComponent:name]
                                                             : [dir stringByAppendingPathComponent:name];
}
/* A seed file in the image, by its path under the seed folder (what totk_rt_file gave): nil when it is not there. */
static NSData *seed_image_file(NSString *path) {
    if (!g_seed_img.parts || ![path hasPrefix:g_seed_prefix]) return nil;
    NSString *name = [path substringFromIndex:g_seed_prefix.length];
    if ([name containsString:@"/"]) return nil;
    NSData *pre = seed_image_preloaded_data(atomic_load(&g_seed_pre), &g_seed_img, name);   // a variant index: from memory once preloaded
    return pre ?: seed_image_data(&g_seed_img, name);
}
NSData *totk_rt_read(NSString *path) {
    if (!path) return nil;
    NSData *d = seed_image_file(path);
    return d ?: [NSData dataWithContentsOfFile:path];
}
int totk_rt_exists(NSString *path) {
    if (!path) return 0;
    if (g_seed_img.parts && [path hasPrefix:g_seed_prefix]) {
        const seed_image_part *p; const seed_image_ent *x; NSString *name = [path substringFromIndex:g_seed_prefix.length];
        if (![name containsString:@"/"] && seed_image_find(&g_seed_img, name, &p, &x)) return 1;
    }
    return [NSFileManager.defaultManager fileExistsAtPath:path];
}
NSString *totk_rt_text(NSString *path) {
    NSData *d = totk_rt_read(path);
    return d ? [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] : nil;
}
/* Every file name of the cache and of the seed read in place, sorted; readdir, not NSFileManager (7.7 s against 0.9 s for
   the 134k entries of a seeded Odyssey cache, 22 October 2026), dot files left out as nvn_mtl.m cache_names did. */
NSArray<NSString *> *totk_rt_list(void) {
    NSMutableSet<NSString *> *all = totk_seed_list(totk_rt_dir());
    for (NSString *name in all.allObjects) if ([name hasPrefix:@"."]) [all removeObject:name];
    if (g_seed_dir) [all unionSet:g_seed_names];
    return [all.allObjects sortedArrayUsingSelector:@selector(compare:)];
}
static NSString *index_path(NSString *shader) { return [totk_rt_dir() stringByAppendingFormat:@"/%@.variants", shader]; }
static NSArray *variants_file(NSString *path) {
    NSData *d = totk_rt_read(path);
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    return [a isKindOfClass:[NSArray class]] ? a : @[];
}
/* The seed's rows first, then the cache's own ones the seed lacks, as games/totk's totk_variants_join (2026-11-15): the
   lookup takes the first whose deps match, and the app's pipeline archive is made from the seed's variants. A variant
   translated in play for the same deps is named after all of that Mac's answers (and a vertex shader's depth mode);
   taken first, its pipelines had other keys than the archive's and were compiled at every start (games/totk: 866 render
   pipelines of the app's own warm-up lists). */
static NSArray *totk_variants_join(NSArray *seed, NSArray *cache) {
    NSMutableArray *v = [NSMutableArray array]; NSMutableSet *known = [NSMutableSet set];
    for (NSArray *rows in @[seed ?: @[], cache ?: @[]])
        for (NSDictionary *row in rows)
            if ([row isKindOfClass:NSDictionary.class] && row[@"variant"] && ![known containsObject:row[@"variant"]]) {
                [known addObject:row[@"variant"]]; [v addObject:row];
            }
    return v;
}
/* Keep one record per variant. Last record wins: it contains the newest dependency metadata. */
static NSMutableArray *unique_variants(NSArray *records) {
    NSMutableArray *out = [NSMutableArray array]; NSMutableDictionary *positions = [NSMutableDictionary dictionary];
    for (id record in records) {
        if (![record isKindOfClass:NSDictionary.class]) continue;
        id key = record[@"variant"]; if (![key isKindOfClass:NSString.class] || ![key length]) continue;
        NSNumber *position = positions[key];
        if (position) out[position.unsignedIntegerValue] = record;
        else { positions[key] = @(out.count); [out addObject:record]; }
    }
    return out;
}
static void variant_put(NSMutableArray *records, NSDictionary *record) {
    for (NSUInteger i = 0; i < records.count; i++) if ([records[i][@"variant"] isEqual:record[@"variant"]]) { records[i] = record; return; }
    [records addObject:record];
}
static NSMutableArray *variants_of(NSString *shader) {
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    NSMutableArray *v = g_variants[shader];
    if (v) return v;
    NSData *d = [NSData dataWithContentsOfFile:index_path(shader)];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    v = unique_variants([a isKindOfClass:NSArray.class] ? a : @[]);
    if ([a isKindOfClass:NSArray.class] && v.count != a.count)
        [[json_string(v) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];   // the seed read in place: its rows first
    if (g_seed_dir && [g_seed_names containsObject:seedIndex])
        v = [totk_variants_join(variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]), v) mutableCopy];
    g_variants[shader] = v;
    return v;
}
static int deps_match(NSDictionary *deps, NSDictionary *ans) {
    NSDictionary *defaults = @{@"tex": @"2d", @"img": @{}, @"attr": @"float", @"fout": @"float"};
    for (NSString *kind in defaults) {
        NSDictionary *want = deps[kind], *have = ans[kind];
        for (NSString *slot in want) {
            id w = want[slot], h = have[slot];
            if (!h && [kind isEqualToString:@"attr"]) continue;
            if (!h) h = defaults[kind];
            if ([w isEqual:@"*"] || [w isEqual:@"*_depth"]) {
                if (![h isKindOfClass:NSString.class] || [h hasSuffix:@"_depth"] != [w isEqual:@"*_depth"]) return 0;
                continue;
            }
            if (![h isEqual:w]) return 0;
        }
    }
    return 1;
}

/* No translator: the iPhone / iPad, or TOTK_SHADER_NO_TRANSLATE=1 on the Mac (tests: what a device with only the prepared
   shaders would skip, with the same miss records and skipped draws). */
static int no_translator(void) {
#if TARGET_OS_IPHONE
    return 1;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_NO_TRANSLATE"); v = e && !strcmp(e, "1"); }
    return v;
#endif
}
/* Odyssey (2026-10-22): TOTK_SHADER_ASYNC=1 translates a variant that is not in the cache on background services instead
   of the submit thread, which otherwise stops presenting for ~0.3 s per new variant (a scene load needed 100+). Default on
   until the pipeline warm lists were packaged. Off by default now, as in TOTK commit 22a4aae: skipping draws can leave
   incomplete pictures or flashes. TOTK_SHADER_ASYNC=1 opts back in. Only a caller that may skip its draw
   (may_defer: nvn_mtl.m draw_may_skip) gets nil while the job
   runs; it looks again whenever totk_rt_completed() has moved. A caller whose result outlives the frame takes a queued job
   back and translates it in place, or waits for a running one (upstream bfdd085; without this a cold cache left Cap
   Kingdom black: a cube map drawn once at load was skipped and never redrawn). TOTK_SHADER_WORKERS services (default 4).
   A failed variant stays skipped. */
static int rt_async(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_ASYNC"); v = e && atoi(e) > 0; }
    return v;
#endif
}
static NSMutableSet<NSString *> *g_pending, *g_failed;   // variants queued or being translated / that failed (g_rt_lock)
static NSMutableArray<NSDictionary *> *g_jobs;            // g_job_lock
static pthread_mutex_t g_job_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_job_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_done_cond = PTHREAD_COND_INITIALIZER;   // signalled (with g_rt_lock) when a background job has been recorded
static _Atomic uint64_t g_completed;
uint64_t totk_rt_completed(void) { return atomic_load(&g_completed); }
int totk_rt_async_on(void) { return rt_async(); }
static NSDictionary *variant_record(NSString *variant, BOOL depth_minus_w) {   // after a translation: its index entry
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    return @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}, @"depth_minus_w": @(depth_minus_w)};
}
static void *async_worker(void *arg) {
    (void)arg;
    FILE *in, *out; service_spawn(&in, &out);
    for (;;) @autoreleasepool {
        pthread_mutex_lock(&g_job_lock);
        while (!g_jobs.count) pthread_cond_wait(&g_job_cond, &g_job_lock);
        NSDictionary *job = g_jobs.firstObject; [g_jobs removeObjectAtIndex:0];
        pthread_mutex_unlock(&g_job_lock);
        NSDictionary *rq = job[@"rq"]; NSString *variant = rq[@"variant"], *shader = job[@"shader"];
        uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        fprintf(in, "%s\n", json_string(rq).UTF8String); fflush(in);
        char line[2048];
        if (!fgets(line, sizeof line, out)) die("shader service exited while translating %s", variant.UTF8String);
        NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
        BOOL ok = [reply[@"ok"] boolValue];
        NSDictionary *rec = ok ? variant_record(variant, [rq[@"depth_minus_w"] boolValue]) : nil;
        pthread_mutex_lock(&g_rt_lock);
        [g_pending removeObject:variant];
        if (ok) {
            NSMutableArray *vs = variants_of(shader);
            variant_put(vs, rec);
            [g_msl_checked addObject:variant];
            [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
            g_translated++;
            if (![job[@"existed"] boolValue]) {
                atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
                totk_contrib_add(shader, rec[@"deps"]);
            }
            if (g_translated <= 8 || g_translated % 100 == 0)
                LOG("[shader] translated %llu (async, %.0f ms, %lu queued): %s %s", (unsigned long long)g_translated,
                    (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, (unsigned long)g_pending.count,
                    [rq[@"stage"] UTF8String], variant.UTF8String);
        } else {
            [g_failed addObject:variant];
            LOG("【红】[shader] async translation FAILED %s %s: %s (its draws stay skipped)", [rq[@"stage"] UTF8String],
                variant.UTF8String, [[reply[@"error"] description] UTF8String]);
        }
        atomic_fetch_add(&g_completed, 1);
        pthread_cond_broadcast(&g_done_cond);
        pthread_mutex_unlock(&g_rt_lock);
    }
    return NULL;
}
static int async_take_back(NSString *variant) {   // called with g_rt_lock held: 1 when the job had not started and is removed
    int taken = 0;
    pthread_mutex_lock(&g_job_lock);
    for (NSUInteger i = 0; i < g_jobs.count; i++)
        if ([g_jobs[i][@"rq"][@"variant"] isEqualToString:variant]) { [g_jobs removeObjectAtIndex:i]; taken = 1; break; }
    pthread_mutex_unlock(&g_job_lock);
    return taken;
}
static void async_enqueue(NSDictionary *job) {   // called with g_rt_lock held
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        g_jobs = [NSMutableArray array];
        const char *e = getenv("TOTK_SHADER_WORKERS"); int n = e ? atoi(e) : 4; if (n < 1) n = 1; if (n > 16) n = 16;
        for (int i = 0; i < n; i++) { pthread_t th; if (pthread_create(&th, NULL, async_worker, NULL)) die("shader worker thread"); pthread_detach(th); }
        LOG("[shader] async translation: %d background services", n);
    });
    pthread_mutex_lock(&g_job_lock); [g_jobs addObject:job]; pthread_cond_signal(&g_job_cond); pthread_mutex_unlock(&g_job_lock);
}
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    BOOL depth_minus_w = (stage == 0 || stage == 4) && totk_depth_near_minus_w();   // 4: the tessellation evaluation stage is the last before the rasterizer
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if ((stage == 0 || stage == 4) && [v[@"depth_minus_w"] boolValue] != depth_minus_w) continue;
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"], *msl_name = [found stringByAppendingString:@"_b.metal"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        uint32_t need_shared = stage == 5 ? totk_rt_compute_shared_request(control) : 0;
        /* A sealed seed's variant is taken as it is (games/totk variant_lookup): its source is whole and packaging compiled
           it (build/shader-libs/compile-failures.log empty). A kernel asking for more shared memory is always read. */
        BOOL checked = [g_msl_checked containsObject:found] ||
            (!need_shared && g_seed_sealed && [g_seed_names containsObject:msl_name] && !seed_broken(msl_name));
        NSString *msl = checked ? nil : totk_rt_text(totk_rt_file(msl_name));
        /* missing, empty (a translation cut short: 0 bytes, games/totk 2026-10-30) or previously un-compilable: translated again */
        if (!checked && (!msl || msl.length < 64 || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, need_shared)))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            if (msl && msl.length < 64) LOG("[shader] 【红】%s 的 Metal 源是空的（翻译当时没写完）：重新翻译", found.UTF8String);
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : stage == 3 ? @"tcs" : stage == 4 ? @"tes" : nil;   // 3 / 4: TessService.cs
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy];
    if (stage == 5 && totk_rt_compute_shared_request(control)) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // its own variant name
    if (stage == 0 || stage == 4) key[@"depth_minus_w"] = @(depth_minus_w);
    NSData *ad = [json_string(key) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if (rt_async() && [g_failed containsObject:variant]) { pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (rt_async() && [g_pending containsObject:variant]) {
        if (may_defer) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        if (async_take_back(variant)) [g_pending removeObject:variant];   // not started: translate it here, now
        else {   // running: wait until it is recorded, then look it up again
            while ([g_pending containsObject:variant]) pthread_cond_wait(&g_done_cond, &g_rt_lock);
            pthread_mutex_unlock(&g_rt_lock);
            return totk_rt_variant(shader, stage, control, code, answers, local, may_defer);
        }
    }
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (![[NSData dataWithBytes:code + skip length:c1t - skip] writeToFile:code_path atomically:YES]) die("write shader code %s", code_path.UTF8String);
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = depth_minus_w ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    if (no_translator()) {
    // No translator on the phone (Python + .NET + SPIRV-Cross): the variant cache is translated on the Mac and copied over.
    // A miss records the complete request (with the guest code bytes) under shader-requests/ for ios/tools/fill_shaders.py.
    rq[@"code_hex"] = hex(code + skip, c1t - skip);
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    /* A miss no longer stops the game: the caller skips the draws / dispatches that need this variant (draw-skip reason
       "shader-missing"). The request is written once per variant; after fill_shaders.py pushed the translation, the next
       start compiles it in the background (totk_rt_warm_filled) and moves the request to shader-requests/done/. */
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if (![missed containsObject:variant]) {
        [missed addObject:variant];
        [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
        totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
        LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
            stage_name.UTF8String, variant.UTF8String, (unsigned long)missed.count);
    }
    pthread_mutex_unlock(&g_rt_lock);
    return nil;
    }
    NSString *msl_name = [variant stringByAppendingString:@"_b.metal"];
    BOOL existed = totk_rt_exists(totk_rt_file(msl_name));   // a re-translation of a broken variant (the cache's or the seed's) is not a new one
    /* The translation goes to the cache (the service's --out): a variant the seed read in place also names is read from
       there from now on. */
    if ([g_seed_names containsObject:msl_name]) { seed_mark_broken(msl_name); seed_mark_broken([variant stringByAppendingString:@"_b.json"]); }
    if (rt_async() && may_defer) {
        if (!g_pending) { g_pending = [NSMutableSet set]; g_failed = [NSMutableSet set]; }
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        [g_pending addObject:variant];
        async_enqueue(@{@"rq": rq, @"shader": shader, @"existed": @(existed)});
        pthread_mutex_unlock(&g_rt_lock);
        return nil;
    }
    service_start();
    DM_SP_BEGIN(sp, "shader-translate", "%{public}s %{public}s", stage_name.UTF8String, variant.UTF8String);   // Odyssey: synchronous translation on the calling thread
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s", variant.UTF8String);
    DM_SP_END(sp, "shader-translate");
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage_name.UTF8String, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    variant_put(vs, @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}, @"depth_minus_w": @(depth_minus_w)});
    [g_msl_checked addObject:variant];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    g_translated++;
    if (!existed) { atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }   // discovered, translated, in the cache
    if (!existed) totk_contrib_add(shader, refl[@"deps"] ?: @{});   // the seed would have had it if the shared list named it
    if (getenv("TOTK_SURVEY_SHADER_LOG")) LOG("[survey-shader] frame %llu translated %s %s in %.2f ms%s",
        (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
        (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6,
        [refl[@"softfloat64"] boolValue] ? " (FP64 fallback)" : "");
    if (g_translated <= 8 || g_translated % 100 == 0) LOG("[shader] translated %llu: %s %s", (unsigned long long)g_translated, stage_name.UTF8String, variant.UTF8String);
    pthread_mutex_unlock(&g_rt_lock);
    return variant;
}

NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    pthread_mutex_lock(&g_rt_lock);
    for (NSDictionary *v in variants_of(shader))
        if ([v isKindOfClass:NSDictionary.class] && [v[@"variant"] isKindOfClass:NSString.class]) [out addObject:v[@"variant"]];
    pthread_mutex_unlock(&g_rt_lock);
    return out;
}

/* Pipeline contributions, as games/totk's (totk_shader_rt.m totk_rt_portable_variant; user 2026-12-09: "必须和 塞尔达 统一").
   The default bind state's name, as prepare_shader_seed.py SUFFIX (no answers at all): every build makes it. */
static NSString *default_variant(NSString *shader) {
    static NSString *suffix; static dispatch_once_t once;
    dispatch_once(&once, ^{
        uint8_t md[32]; NSData *ad = [json_string(@{@"tex": @{}, @"img": @{}, @"attr": @{}, @"fout": @{}}) dataUsingEncoding:NSUTF8StringEncoding];
        CC_SHA256(ad.bytes, (CC_LONG)ad.length, md); suffix = [@"-" stringByAppendingString:hex(md, 6)];
    });
    return [shader stringByAppendingString:suffix];
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only, prepare_shader_seed.py builtin_variants); any other is named as a build names
   a list row with its deps (totk_contrib_listed_name): one translated here is named after this Mac's answers (and, for a
   vertex shader, its depth mode), which no build's seed has. Every name but the default one also writes the V row of the
   deps it stands for, so the shared list keeps the bind state behind it. */
NSString *totk_rt_portable_variant(NSString *name) {
    if (name.length < 66 || ![name hasSuffix:@"_b"]) return name;
    NSString *variant = [name substringToIndex:name.length - 2], *shader = [variant substringToIndex:64];
    if ([variant isEqualToString:default_variant(shader)]) return name;
    pthread_mutex_lock(&g_rt_lock);
    NSDictionary *deps = nil;
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:variant]) { deps = v[@"deps"]; break; }
    if (![deps isKindOfClass:NSDictionary.class]) { pthread_mutex_unlock(&g_rt_lock); return name; }
    NSMutableDictionary *depth = [NSMutableDictionary dictionary];
    NSDictionary *tex = [deps[@"tex"] isKindOfClass:NSDictionary.class] ? deps[@"tex"] : @{};
    for (NSString *slot in tex) if ([tex[slot] isEqual:@"*_depth"]) depth[slot] = @"*_depth";
    NSDictionary *named = depth.count && [variant isEqualToString:totk_contrib_listed_name(shader, @{@"tex": depth})] ? @{@"tex": depth} : deps;
    if (totk_contrib_path()) totk_contrib_add(shader, named);   // the bind state behind the name (under the lock its writers hold)
    pthread_mutex_unlock(&g_rt_lock);
    return named == deps ? [totk_contrib_listed_name(shader, deps) stringByAppendingString:@"_b"] : name;
}
int totk_rt_contrib_on(void) { return totk_contrib_path() != nil; }
void totk_rt_contrib_line(NSString *line) {   // totk_contrib_add_line under the lock its other writers hold
    pthread_mutex_lock(&g_rt_lock);
    totk_contrib_add_line(line);
    pthread_mutex_unlock(&g_rt_lock);
}

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0;
            if (g_seed_dir) { for (NSString *name in totk_rt_list()) if ([name hasSuffix:@"_b.metal"]) n++; }   // the seed read in place, and the cache
            else { DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
                   if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); } }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
