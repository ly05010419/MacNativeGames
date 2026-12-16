// TOTK: runtime shader translation. A shader is identified by SHA-256(control section + code area) (nvn_mtl.m ctl_key_len: 0x880 of control, or its own smaller size); each
// translation ("variant") also records the translator answers it depended on (texture slot types, vertex
// input and colour output component types). A variant is reused only when those answers match the current
// bound state; otherwise a new one is produced by the translation service and cached on disk: the native program
// build/shader-service/totk_xlate --service when it is there (tools/totk_xlate/Service.cs, NativeAOT: no Python, no .NET
// runtime; 2026-10-17), else scripts/shader_service.py with the .NET translator. Same requests, replies and cache files.
#import <Foundation/Foundation.h>
#include "compute_shared.h"
#include <os/lock.h>
#include <stdatomic.h>
#include <unistd.h>
#include "totk_ui_lang.h"
#include "dm_wait_stats.h"
#include <TargetConditionals.h>
#include "totk_shader_rt.h"
#include "totk_variant_rows.h"
#include "totk_rt_carry.h"
#include "totk_rt_translator.h"
#include "dmsh_chain.h"
static NSUInteger rt_list_put_on_seed(void);   // below totk_rt_row_prefer_seed; called once the seed is known
/* Test launch preflight reads the compiled identity, never a source header
   standing in for the binary it is about to execute. */
__attribute__((used)) static const char g_test_shader_chain[] = "MNG_SHADER_CHAIN=" DMSH_CHAIN;
#include "nvn_blend_zero.h"
#include "../../host/hle.h"
#include "../../host/service_exit.h"   /* the service's exit code or signal when its answers stop (#2559) */
#include <CommonCrypto/CommonDigest.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <stdatomic.h>
#include "totk_shader_seed.h"
#include "totk_seed_image.h"
#include "totk_shader_observed.h"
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
typedef struct { FILE *in, *out; } rt_svc;   // one translator service process
/* The iPhone / iPad build that links the translator (TOTK_DEVICE_XLATE, build_ipa.py: games/totk/prebuilt/ios-arm64/
   libtotk_xlate.a, the Mac's totk_xlate service as a NativeAOT static library, LibExports.cs): no process can be started
   there, so service_start sets the library up once and translate calls it; the rest (background jobs, Metal library,
   variant index, contributions) is the Mac's. Same translator, same files: what the device translates is what the Mac
   would have (2026-11-03, after PR #1468). */
#if TARGET_OS_IPHONE && defined(TOTK_DEVICE_XLATE)
#define DEVICE_XLATE 1
int totk_xlate_init(const char *out_dir, const char *chain, int debug_mode);
int totk_xlate_request(const char *json, char *reply, int size);
#endif
static rt_svc g_svc;   // the caller's (the submit thread); background jobs have their own (bg_translate)
static NSString *g_root, *g_dir;
/* iOS: the seed inside the signed app is read where it is instead of being copied into the cache (totk_shader_seed.h
   totk_seed_sealed). Its files are taken from there; the cache holds the rest (fill packs, pso_collected.tsv), and a
   shader's .variants lists of both places are joined. nil on the Mac, where the seed is cloned into the cache. */
static NSString *g_seed_dir;
static NSSet<NSString *> *g_seed_names;
static seed_image g_seed_img;   // the seed's per-shader files when it came as an image (<seed>.img.000 ...), opened with g_seed_dir
static _Atomic(seed_image_preloaded *) g_seed_pre;   // its variant indexes copied into memory in the background (seed_image_preload), NULL until done
static NSString *g_seed_prefix;   // g_seed_dir + "/"
/* Seed files found broken (an empty or entry-less MSL, 2026-10-30: a translation cut short on 10-26 left a 0-byte
   5e0447ea... in the packaging cache, and the warm-up ended the game on it): read from the cache instead, where the
   translation made again goes. Also every seed name the cache already has a file for (made again in an earlier run). */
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
static BOOL g_seed_all_default;   // seed-manifest.json all_default: every shader has its default variant (contrib_wanted)
/* The seed is the app's own, sealed by its signature (totk_shader_seed.h totk_seed_sealed): its Metal sources are whole, and
   packaging compiled every one of them into its library (OOT 2026-11-17: libraries-manifest.json complete, failed.log
   empty), so variant_lookup takes its variants without reading their source again. */
static BOOL g_seed_sealed;
static uint64_t g_translated;
/* The bottom-left box (nvn_mtl.m shader_overlay_prepare): variants new to the cache this run, when the last one came,
   and the variants in the cache (counted once in the background, plus the new ones since). */
static _Atomic uint64_t g_new_variants, g_new_variant_ns, g_new_at_count;
static _Atomic int64_t g_cached_variants = -1;

static NSString *root_dir(void) {   // native-port/ (the executable lives in native-port/build/)
    if (g_root) return g_root;
    const char *native = getenv("TOTK_NATIVE_DIR");   // the Mac app: its executable is Contents/MacOS/<name> (app/launcher.m)
    if (native && *native) return g_root = [@(native) stringByDeletingLastPathComponent];
    char path[4096]; uint32_t n = sizeof path;
    if (_NSGetExecutablePath(path, &n)) die("executable path too long");
    g_root = [[[@(path) stringByResolvingSymlinksInPath] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent];
    return g_root;
}
static NSString *seed_dir(void) {   // the prepared startup shaders that come with the app (build_app.py)
    const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
    return seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
}
NSString *totk_rt_dir(void) {
    static dispatch_once_t once;
    // Guest threads may keep their outer pool for the whole run; release import metadata now.
    dispatch_once(&once, ^{ @autoreleasepool {
        const char *e = getenv("TOTK_SHADER_CACHE");
        NSString *cacheChain = @DMSH_CHAIN;
        NSData *manifest = [NSData dataWithContentsOfFile:[seed_dir() stringByAppendingPathComponent:@"seed-manifest.json"]];
        NSDictionary *metadata = manifest ? [NSJSONSerialization JSONObjectWithData:manifest options:0 error:nil] : nil;
        NSString *context = [metadata isKindOfClass:NSDictionary.class] ? metadata[@"translation_context_sha256"] : nil;
        if ([context isKindOfClass:NSString.class] && context.length == 64 &&
            [context rangeOfCharacterFromSet:[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet]].location == NSNotFound)
            cacheChain = [cacheChain stringByAppendingFormat:@"-%@", context];
#ifdef GAME_NS2
        else cacheChain = [cacheChain stringByAppendingString:@"-nvn-default-depth-v1-predicated-writes"];   // development runs without a seed; the suffix names the translator semantics such caches hold
#endif
#if TARGET_OS_IPHONE
        g_dir = e ? @(e) : [NSString stringWithFormat:@"shader-cache/rt-%@", cacheChain];   // in Documents (the app's working directory)
#else
        g_dir = e ? @(e) : [root_dir() stringByAppendingFormat:@"/build/shader-cache/rt-%@", cacheChain];
#endif
        if (!dm_make_folder(g_dir)) LOG("[shader-cache] [RED] cannot make the cache folder %s: %s (every translation written there fails)", g_dir.UTF8String, dm_file_why());
#if !TARGET_OS_IPHONE
        { /* The translator that will write into this folder (start_service's program) is the one it records; a folder
             another translator wrote is set aside, its pipeline archive and collected list still carried below
             (totk_rt_translator.h). Ocarina of Time's folders that record none were written by the App's older
             translator after the 2026-11-15 express updates (games/oot/build.py install_translator). */
          const char *xe = getenv("TOTK_SHADER_XLATE");
          NSString *service = xe && *xe ? @(xe) : [root_dir() stringByAppendingString:@"/build/shader-service/totk_xlate"];
          NSString *file = totk_file_sha256(service), *translator = totk_code_sha256(service), *why = nil;   // its code: any signature (2026-11-18)
#ifdef GAME_OOT
          const BOOL unrecorded_untrusted = YES;
#else
          const BOOL unrecorded_untrusted = NO;   // build_app.py clones the repository's translator into every App with its seed
#endif
          NSString *retired = totk_rt_translator_check(g_dir, translator, file, unrecorded_untrusted, &why);
          if (retired) LOG("[shader-cache] 本机缓存目录换新的：%s（%s）；旧的翻译留在 %s，管线存档和收集清单照常接过来",
                           g_dir.lastPathComponent.UTF8String, why.UTF8String, retired.lastPathComponent.UTF8String);
          else if (why) LOG("[shader-cache] 【红】本机缓存目录 %s：%s", g_dir.UTF8String, why.UTF8String);
          NSData *md = [NSData dataWithContentsOfFile:[seed_dir() stringByAppendingPathComponent:@"seed-manifest.json"]];
          NSDictionary *m = md ? [NSJSONSerialization JSONObjectWithData:md options:0 error:nil] : nil;
          NSString *seedTranslator = [m isKindOfClass:NSDictionary.class] ? m[@"translator_sha256"] : nil;
          NSString *seedCode = [m isKindOfClass:NSDictionary.class] ? m[@"translator_code_sha256"] : nil;   // since 2026-11-18: the code, any signature
          BOOL other = [seedCode isKindOfClass:NSString.class] ? ![seedCode isEqualToString:translator]
                     : [seedTranslator isKindOfClass:NSString.class] && ![seedTranslator isEqualToString:file];
          if (translator && other && !(xe && *xe))
              LOG("[shader-cache] 【红】App 的翻译器 %.12s 不是种子用的 %.12s：游玩中翻译的着色器和种子不是同一个翻译器做的，重新打包",
                  ([seedCode isKindOfClass:NSString.class] ? translator : file).UTF8String,
                  ([seedCode isKindOfClass:NSString.class] ? seedCode : seedTranslator).UTF8String);
        }
#endif
        // a new chain or context: this device's pipeline archive and collected list come along (totk_rt_carry.h)
        for (NSString *from in totk_rt_carry_over(g_dir))
            LOG("[shader-cache] 本机的 %s 从上一个缓存目录接过来：%s（翻译链或翻译上下文变了；管线由 Metal 逐条核对，着色器变了的才重编）",
                from.lastPathComponent.UTF8String, from.stringByDeletingLastPathComponent.lastPathComponent.UTF8String);
        uint64_t stale_bytes = 0;
        NSArray<NSString *> *stale = totk_rt_drop_stale_archives(g_dir, &stale_bytes);
        if (stale.count)
            LOG("[shader-cache] 删掉旧缓存目录里没人再读的管线存档 %lu 个（%.1f MB，第一个 %s/%s）：本目录有自己的，旧的不会再接过来",
                (unsigned long)stale.count, stale_bytes / 1048576.0, stale[0].stringByDeletingLastPathComponent.lastPathComponent.UTF8String,
                stale[0].lastPathComponent.UTF8String);
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status(TOTK_UI("检查着色器缓存","Checking the shader cache"),TOTK_UI("校验 App 附带的着色器，并按需导入本机缓存","Verifying the shaders bundled with the app and importing them into the local cache if needed"));
            NSString *source = seed_dir();
            totk_seed_progress = seed_progress;
            NSDictionary *seed = totk_seed_import(source, g_dir, &error);
            totk_seed_progress = NULL;
            if ([seed[@"overlay"] isKindOfClass:NSArray.class]) {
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
                for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:g_dir error:nil] ?: @[])   // made again before: the cache's
                    if ([name hasSuffix:@"_b.metal"] && [g_seed_names containsObject:name]) {
                        seed_mark_broken(name); seed_mark_broken([[name substringToIndex:name.length - 6] stringByAppendingString:@".json"]);
                    }
            }
            if ([seed[@"available"] boolValue]) {
                NSData *md = [NSData dataWithContentsOfFile:[source stringByAppendingPathComponent:@"seed-manifest.json"]];
                NSDictionary *m = md ? [NSJSONSerialization JSONObjectWithData:md options:0 error:nil] : nil;
                g_seed_all_default = [m isKindOfClass:NSDictionary.class] && [m[@"all_default"] isEqual:@YES];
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
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件%s%s；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported,
                    [seed[@"cloned_folder"] boolValue] ? "（整个文件夹一次克隆）" : "",
                    g_seed_dir ? "（App 包已签名，原地读取，不校验也不复制）" : "");
                if ([seed[@"folder_skipped"] length]) LOG("[shader-seed] 缓存里已有文件（例如 %s），逐个导入", [seed[@"folder_skipped"] UTF8String]);
                if ([seed[@"clone_errno"] intValue]) LOG("[shader-seed] 【红】克隆失败（%s），改为复制文件", strerror([seed[@"clone_errno"] intValue]));
                if (runtime_boot_status) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),imported
                    ? [NSString stringWithFormat:@(TOTK_UI("已导入 %llu 个预置文件，开始预热","Imported %llu prepared files; starting warm-up")),imported].UTF8String
                    : g_seed_dir ? TOTK_UI("直接读取 App 附带的着色器，无需导入；开始预热","Reading the shaders bundled with the app in place, nothing to import; starting warm-up")
                    : TOTK_UI("本机缓存已存在，无需重新导入；开始预热","Local cache already present, nothing to import; starting warm-up"));
            } else if (runtime_boot_status && ![seed[@"failed"] boolValue]) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),TOTK_UI("没有内置着色器种子，继续初始化图形","No bundled shader seed; continuing graphics setup"));
        }
        { NSUInteger mapped = rt_list_put_on_seed();   // with the seed known, before the warm-up reads the list
          if (mapped) LOG("[shader-cache] 本机收集清单：%lu 行换成 App 的变体（变体的依赖在旧缓存目录里，与 App 的相同），已写回",
                          (unsigned long)mapped); }
#if TARGET_OS_IPHONE
        // Variants that ios/tools/fill_shaders.py translated on the Mac for this device's earlier misses (shader-requests/).
        NSDictionary *fill = totk_fill_import(@"shader-fill", g_dir);
        if ([fill[@"packs"] unsignedIntegerValue]) LOG("[shader-fill] 合并 Mac 补译的着色器包 %lu 个，导入 %lu 个文件",
            (unsigned long)[fill[@"packs"] unsignedIntegerValue], (unsigned long)[fill[@"imported_files"] unsignedIntegerValue]);
        for (NSString *why in fill[@"rejected"]) LOG("【红】[shader-fill] 丢弃不完整的着色器包 %s（请在 Mac 上重新运行 fill_shaders.py）", why.UTF8String);
#endif
    } });
    return g_dir;
}

/* PR #84 (part A): the seed's shader-keys.json names every shader of this game version; the background warm-up only
   warms cache entries of those shaders (and of shaders this Mac has seen the game use), not other versions' leftovers in
   the same cache. Read once from the seed folder, checked against seed-manifest.json; not in use on iOS (its warm-up and
   memory were not measured with it). nil = no valid scope: warm everything, as before. */
static NSDictionary *shader_scope(void) {
#if TARGET_OS_IPHONE
    return nil;
#else
    static NSDictionary *scope; static dispatch_once_t once;
    dispatch_once(&once, ^{ scope = totk_shader_scope_metadata(seed_dir(), @DMSH_CHAIN); });
    return scope;
#endif
}
static NSMutableDictionary *observed_keys_state(void) {
    static NSMutableDictionary *state; static dispatch_once_t once;
    // Finish cache/seed initialization before entering this once token. Keeping
    // this outside totk_rt_dir's token prevents recursive initialization.
    NSString *cache = totk_rt_dir();
    dispatch_once(&once, ^{ state = totk_shader_observed_open(shader_scope(), cache, @DMSH_CHAIN); });
    return state;
}

NSSet<NSString *> *totk_rt_observed_shader_keys(void) {
    return totk_shader_observed_keys(observed_keys_state());
}

/* A shader the game set (nvnProgramSetShaders) that the app's seed does not hold: its key goes into the player's
   contribution file once as a V row of the default bind state ("V <key> {}"), so the game's shared list names it and the
   next build translates it ahead (prepare_ns2_seed.py takes the RDB shaders the list names). Pokemon Pokopia sets about
   8,000 of its 131,000 shaders while it loads; the list started from those one run met (2026-11-04). Nothing without a
   seed scope (a development run) or without a contribution file. */
void totk_rt_note_set(NSString *shader) {
    static NSSet<NSString *> *seeded; static NSMutableSet<NSString *> *noted; static dispatch_once_t once;
    dispatch_once(&once, ^{ NSArray *k = shader_scope()[@"keys"]; seeded = [k isKindOfClass:NSArray.class] ? [NSSet setWithArray:k] : nil;
                            noted = [NSMutableSet set]; });
    if (!seeded || [seeded containsObject:shader]) return;
    pthread_mutex_lock(&g_rt_lock);   // totk_contrib_add is called under the translation lock
    if (![noted containsObject:shader]) { [noted addObject:shader]; totk_contrib_add(shader, @{}); }
    pthread_mutex_unlock(&g_rt_lock);
}
NSSet<NSString *> *totk_rt_shader_scope(void) {
    const char *all = getenv("TOTK_WARM_ALL");
    NSDictionary *scope = shader_scope();
    if (!scope || (all && atoi(all))) return nil;
    return [[NSSet setWithArray:scope[@"keys"]] setByAddingObjectsFromSet:totk_rt_observed_shader_keys()];
}

/* Several services can start at once (async shaders): one at a time, and each child keeps only its own stdin / stdout and
   the shared stderr (POSIX_SPAWN_CLOEXEC_DEFAULT). A child holding another's pipe ends would keep that service alive after
   the game exits and hide its crash from the reader (fgets would wait instead of seeing EOF). */
static pthread_mutex_t g_svc_start_lock = PTHREAD_MUTEX_INITIALIZER;
static void service_start(rt_svc *svc) {
#ifdef DEVICE_XLATE
    (void)svc;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *dm = getenv("TOTK_SHADER_DEBUGMODE");   // as the service reads it (Service.cs Run), default 1
        if (totk_xlate_init(totk_rt_dir().fileSystemRepresentation, DMSH_CHAIN, dm && *dm ? atoi(dm) : 1))
            die("shader translator (linked) could not start");
        LOG("[shader] runtime translation in the app (linked totk_xlate), cache %s", totk_rt_dir().UTF8String);
    });
    return;
#endif
    if (svc->in) return;
    pthread_mutex_lock(&g_svc_start_lock);
    NSString *r = root_dir();
    int to[2], from[2];
    if (pipe(to) || pipe(from)) die("shader service pipes");
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, to[0], 0); posix_spawn_file_actions_adddup2(&fa, from[1], 1);
    posix_spawn_file_actions_adddup2(&fa, 2, 2);   // the same descriptor: only clears close-on-exec
    /* Empty mask and default dispositions. A GCD worker blocks SIGCHLD, so the translator never saw spirv-cross exit
       (2026-10-21). macOS also keeps SA_SIGINFO across exec after clearing the handler, and NativeAOT calls that null
       SIGUSR1 pointer on the first GC (dotnet/runtime 132581). */
    posix_spawnattr_t sa; posix_spawnattr_init(&sa);
    sigset_t none, all; sigemptyset(&none); sigfillset(&all);
    posix_spawnattr_setsigmask(&sa, &none); posix_spawnattr_setsigdefault(&sa, &all);
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    NSString *sc = [r stringByAppendingString:@"/build/spirv-cross/spirv-cross"];
    // The translator is the native program build/shader-service/totk_xlate (the app carries it: build_app.py). TOTK_SHADER_XLATE=
    // <program> runs another build of that program instead (a trial translator, same arguments) without replacing the shared
    // one; TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment. The Python + .NET service (scripts/shader_service.py)
    // was removed in 4eeecb39, so TOTK_SHADER_SERVICE takes only "native" (scripts still set it) and a missing program stops here.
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
    svc->in = fdopen(to[1], "w"); svc->out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!svc->in || !svc->out) die("shader service streams");
    LOG("[shader] runtime translation service started (pid %d, %s), cache %s", pid, native.UTF8String, totk_rt_dir().UTF8String);
    pthread_mutex_unlock(&g_svc_start_lock);
}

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
    /* TOTK_RT_READ_LOG=1 (diagnostic, default off; 2026-11-17 OOT: replays held the replay section 120-245 ms in an
       open() under totk_rt_read on the external drive): reads over 20 ms, by file kind and source. */
    static int slow_log = -1; if (slow_log < 0) { const char *e = getenv("TOTK_RT_READ_LOG"); slow_log = e && atoi(e) > 0; }
    uint64_t t0 = slow_log ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
    NSData *d = seed_image_file(path); int from_image = d != nil;
    if (!d) d = [NSData dataWithContentsOfFile:path];
    if (slow_log) {
        uint64_t ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0;
        if (ns >= 20000000ull) {
            NSString *name = path.lastPathComponent; NSRange us = [name rangeOfString:@"_" options:NSBackwardsSearch];
            NSString *kind = [name hasSuffix:@".variants"] ? @".variants" : us.location != NSNotFound ? [name substringFromIndex:us.location] : name.pathExtension;
            LOG("[rt-read] frame %llu %s %s %s: %.1f ms (%lu bytes)", (unsigned long long)dm_nvn_frame_count(), kind.UTF8String,
                from_image ? "seed image" : g_seed_prefix && [path hasPrefix:g_seed_prefix] ? "seed file" : "cache file",
                d ? "found" : "missing", ns / 1e6, (unsigned long)d.length);
        }
    }
    return d;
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
NSArray<NSString *> *totk_rt_list(void) {
    NSArray<NSString *> *cached = [NSFileManager.defaultManager contentsOfDirectoryAtPath:totk_rt_dir() error:nil] ?: @[];
    if (!g_seed_dir) return [cached sortedArrayUsingSelector:@selector(compare:)];
    NSMutableSet<NSString *> *all = [g_seed_names mutableCopy]; [all addObjectsFromArray:cached];
    return [all.allObjects sortedArrayUsingSelector:@selector(compare:)];
}
static NSString *index_path(NSString *shader) { return [totk_rt_dir() stringByAppendingFormat:@"/%@.variants", shader]; }
static NSMutableArray *variants_of(NSString *shader);
static NSArray *variants_file(NSString *path) {
    NSData *d = totk_rt_read(path);
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    return [a isKindOfClass:[NSArray class]] ? a : @[];
}
/* The seed's rows first, then the cache's own ones the seed lacks: variant_lookup takes the first whose deps match, and
   the app's pipeline archive is made from the seed's variants. Until 2026-11-15 the cache's came first (user: "为什么有
   这么多 新管线？？？"): a quick start, whose seed holds only the title's shaders, translated 1,040 shaders during play into
   the cache the full app shares (same chain and context), each as a variant named after all its answers (…-90d07effe7fb)
   beside the seed's default one (…-b7530f698e76) with the very same deps. The full app then took the cache's, so its
   pipelines had other keys than its archive's: 866 render and 36 mesh pipelines of the app's own warm-up lists compiled
   at every start; with an empty cache, 0. */
NSArray *totk_variants_join(NSArray *seed, NSArray *cache) {
    NSMutableArray *v = [NSMutableArray array]; NSMutableSet *known = [NSMutableSet set];
    for (NSArray *rows in @[seed ?: @[], cache ?: @[]])
        for (NSDictionary *row in rows)
            if ([row isKindOfClass:NSDictionary.class] && row[@"variant"] && ![known containsObject:row[@"variant"]]) {
                [known addObject:row[@"variant"]]; [v addObject:row];
            }
    return v;
}
static NSMutableArray *variants_of(NSString *shader) {
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    NSMutableArray *v = g_variants[shader];
    if (v) return v;
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];
    NSArray *seed = g_seed_dir && [g_seed_names containsObject:seedIndex]
        ? variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]) : @[];
    v = [totk_variants_join(seed, variants_file(index_path(shader))) mutableCopy];
    g_variants[shader] = v;
    return v;
}
/* No translator: an iPhone / iPad build without the linked one (visionOS), or TOTK_SHADER_NO_TRANSLATE=1 (tests: what a
   device with only the prepared shaders would skip, with the same miss records and skipped draws; on the device, the
   way it was before the linked translator). */
static int no_translator(void) {
#if TARGET_OS_IPHONE && !defined(DEVICE_XLATE)
    return 1;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_NO_TRANSLATE"); v = e && !strcmp(e, "1"); }
    return v;
#endif
}
int totk_rt_can_translate(void) { return !no_translator(); }
/* The submit thread's service, started in the background when the warm-up starts: with a seed holding every default
   variant the first translation can come minutes into play, and it paid the service start there (BotW 1.6.0: 455 / 498 ms
   in one frame, 72 ms for the same variant with the service running; 2026-10-23). Stalls in the first 20 s after the
   start do not count (user 2026-10-23). */
void totk_rt_service_prestart(void) {
    if (no_translator()) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        pthread_mutex_lock(&g_rt_lock);   // g_svc is used under it (totk_rt_variant)
        service_start(&g_svc);
        pthread_mutex_unlock(&g_rt_lock);
    });
}

/* The cached variant whose deps match the answers, or nil (g_rt_lock held). A variant whose Metal source is missing or
   could not be compiled before is dropped from the index, so it is translated again. */
static NSString *variant_lookup(NSString *shader, NSDictionary *answers, uint32_t need_shared) {   // need_shared: compute_shared.h (0 = any)
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!totk_deps_match(v[@"deps"], answers)) continue;   // totk_shader_contrib.h: the contribution file's pruning picks so too
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        /* A sealed seed's variant (g_seed_sealed) is taken as it is: reading its whole Metal source into a string here, on the
           replay's thread, was the first cause of replays held over 100 ms in the world (img-1, 2026-11-17: 9 of 53). */
        NSString *msl_name = [found stringByAppendingString:@"_b.metal"];
        BOOL checked = [g_msl_checked containsObject:found] ||
            (!need_shared && g_seed_sealed && [g_seed_names containsObject:msl_name] && !seed_broken(msl_name));   // a kernel above 4 KiB of shared memory is always read
        NSString *msl = checked ? nil :
            totk_rt_text(totk_rt_file([found stringByAppendingString:@"_b.metal"]));
        /* missing, empty (a translation cut short: 0 bytes, 2026-10-30) or previously un-compilable: translated again */
        if (!checked && (!msl || msl.length < 64 || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                         !totk_rt_msl_shared_ok(msl.UTF8String, need_shared))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];
            if (msl && msl.length < 64) { LOG("[shader] 【红】%s 的 Metal 源是空的（翻译当时没写完）：重新翻译", found.UTF8String);
                seed_mark_broken([found stringByAppendingString:@"_b.metal"]); seed_mark_broken([found stringByAppendingString:@"_b.json"]); }
            return nil;
        }
        [g_msl_checked addObject:found];
        return found;
    }
    return nil;
}
/* A seed run (nvn_mtl.m runtime_shader_seed) asks for every shader of the game once, on one thread, under g_rt_lock; each
   ask read the shader's index and its variant's Metal source from the cache on disk (variants_of, variant_lookup): 42,848
   shaders took 95 s of every express update, the thread waiting on the external disk (2026-11-16: 649 us for one index
   read alone, 73 us with 16 threads; scratch/runs/2026-11/express-speed/io-probe.log). Here, before that loop and before
   any translation runs, the same files are read on all cores and the same checks made: each shader's index, and the
   Metal source of the variant variant_lookup would take for each ask's answers. The loop then finds them in g_variants
   and g_msl_checked. A source that fails the check is left out of g_msl_checked, so variant_lookup reads it again and
   drops it as before: the variants taken and translated again are exactly the ones without this.
   asks: (shader key, answers) pairs, every shader once with the default answers and the shader list's other states. */
void totk_rt_prefetch(NSArray<NSArray *> *asks) {
    NSUInteger n = asks.count;
    if (!n) return;
    (void)totk_rt_dir();   // made once (dispatch_once) before the threads
    NSMutableOrderedSet<NSString *> *unique = [NSMutableOrderedSet orderedSetWithCapacity:n];
    for (NSArray *ask in asks) [unique addObject:ask[0]];   // not valueForKey: on arrays of arrays it asks each inner element
    NSArray<NSString *> *shaders = unique.array;
    NSMutableDictionary<NSString *, NSMutableArray *> *rows = [NSMutableDictionary dictionaryWithCapacity:shaders.count];
    NSMutableSet<NSString *> *ok = [NSMutableSet set];
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER, *mup = &mu;
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    dispatch_apply(shaders.count, q, ^(size_t i) { @autoreleasepool {   // each shader's index, as variants_of joins it
        NSString *shader = shaders[i], *seedIndex = [shader stringByAppendingString:@".variants"];
        NSArray *seed = g_seed_dir && [g_seed_names containsObject:seedIndex]
            ? variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]) : @[];
        NSMutableArray *v = [totk_variants_join(seed, variants_file(index_path(shader))) mutableCopy];
        pthread_mutex_lock(mup); rows[shader] = v; pthread_mutex_unlock(mup);
    }});
    dispatch_apply(n, q, ^(size_t i) { @autoreleasepool {   // each ask's variant's source, checked as variant_lookup checks it
        NSString *shader = asks[i][0]; NSDictionary *answers = asks[i][1];
        pthread_mutex_lock(mup); NSArray *v = [rows[shader] copy]; pthread_mutex_unlock(mup);
        for (NSDictionary *row in v) {   // the first whose deps match: the one variant_lookup takes
            if (!totk_deps_match(row[@"deps"], answers)) continue;
            NSString *found = row[@"variant"], *msl = totk_rt_text(totk_rt_file([found stringByAppendingString:@"_b.metal"]));
            if (msl && msl.length >= 64 && ![msl containsString:@"double "] && ![msl containsString:@"unsupported_GLSLstd450"]) {
                pthread_mutex_lock(mup); [ok addObject:found]; pthread_mutex_unlock(mup);
            }
            break;
        }
    }});
    pthread_mutex_lock(&g_rt_lock);
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
    [rows enumerateKeysAndObjectsUsingBlock:^(NSString *shader, NSMutableArray *v, BOOL *stop) { (void)stop; if (!g_variants[shader]) g_variants[shader] = v; }];
    [g_msl_checked unionSet:ok];
    pthread_mutex_unlock(&g_rt_lock);
}
#include "nvn_ctl.h"
/* Diagnostic, off unless TOTK_SHADER_DUMP_UNSEEDED names a folder (2026-11-12, Pokopia): a shader the game sets whose key is
   not among the game's shaders (the seed's game-shader-keys.json, prepare_ns2_seed.py) is written there once, its control
   section (0xe0 bytes NVN2, 0x880 NVN) as <key>.ctl and its code area as <key>.code, with a line in index.tsv (key, stage,
   control +0x30 / +0x38 / +0x40 / +0x44, the addresses). Of the 80 such shaders this Mac's Pokopia met in play, 20 have
   the instructions and c1 of a shader in the game files: what differs is in the control section or the padding, which
   these bytes show; the other 60 are in no game file. */
void totk_rt_dump_unseeded(const uint8_t *control, const void *code, uint32_t length, NSString *key) {
    static NSString *dir; static NSSet<NSString *> *game; static NSMutableSet<NSString *> *done;
    static dispatch_once_t once; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    dispatch_once(&once, ^{
        const char *e = getenv("TOTK_SHADER_DUMP_UNSEEDED");
        if (!e || !*e) return;
        NSData *data = [NSData dataWithContentsOfFile:[seed_dir() stringByAppendingPathComponent:@"game-shader-keys.json"]];
        NSDictionary *ident = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        NSArray *keys = [ident isKindOfClass:NSDictionary.class] ? ident[@"keys"] : nil;
        if (![keys isKindOfClass:NSArray.class]) { LOG("[shader-dump] no game-shader-keys.json in the seed: nothing is dumped"); return; }
        if (![NSFileManager.defaultManager createDirectoryAtPath:@(e) withIntermediateDirectories:YES attributes:nil error:nil]) {
            LOG("[shader-dump] cannot make %s: nothing is dumped", e); return; }
        game = [NSSet setWithArray:keys]; done = [NSMutableSet set]; dir = @(e);
        LOG("[shader-dump] shaders outside the game's %lu go to %s", (unsigned long)game.count, e);
    });
    if (!dir || !control || !code || !key || [game containsObject:key]) return;
    pthread_mutex_lock(&mu);
    BOOL fresh = ![done containsObject:key];
    if (fresh) [done addObject:key];
    pthread_mutex_unlock(&mu);
    if (!fresh) return;
    size_t clen = nvn2_ctl(control) ? 0xe0 : 0x880;
    [[NSData dataWithBytes:control length:clen] writeToFile:[dir stringByAppendingFormat:@"/%@.ctl", key] atomically:YES];
    [[NSData dataWithBytes:code length:length] writeToFile:[dir stringByAppendingFormat:@"/%@.code", key] atomically:YES];
    uint32_t w[4];   /* control +0x30 (its size), +0x38 (instructions), +0x40 (c1 start), +0x44 (code area) */
    memcpy(&w[0], control + 0x30, 4); memcpy(&w[1], control + 0x38, 4); memcpy(&w[2], control + 0x40, 4); memcpy(&w[3], control + 0x44, 4);
    NSString *line = [NSString stringWithFormat:@"%@\t%d\t%#x\t%#x\t%#x\t%#x\t%p\t%p\n", key, ctl_stage(control, code), w[0], w[1], w[2], w[3],
                      (const void *)control, code];
    pthread_mutex_lock(&mu);
    FILE *f = fopen([dir stringByAppendingPathComponent:@"index.tsv"].fileSystemRepresentation, "a");
    if (f) { fputs(line.UTF8String, f); fclose(f); }
    pthread_mutex_unlock(&mu);
}
static NSString *stage_name(int stage) { return stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 2 ? @"gs" : stage == 3 ? @"ts" : stage == 4 ? @"ms" : stage == 5 ? @"cs" : nil; }   // gs: run as compute (nvn_geometry_rt.inc)
/* The translation request for these answers; the guest code is written to <variant>.code (the translator reads it there).
   code_out: the code is handed back instead, to be written by the job that translates it (rt_job_run): an atomic file
   write on the submit thread took 10-30 ms, 0.42 s of the long frames of a session that met 1,670 new variants. */
static NSMutableDictionary *variant_request(NSString *shader, int stage, const uint8_t *control, const uint8_t *code,
                                            NSDictionary *answers, NSArray *local, NSData **code_out) {
    /* NVN2 (Switch 2, nvn_ctl.h): Ampere code with no header, the instructions control +0x38 long (SPH included), the c1
       segment between +0x40 and +0x44; translated with the translator's Ampere frontend (arch sm86, docs/ns2-port.md). */
    int nvn2 = nvn2_ctl(control);
    uint32_t c1o, c1t; memcpy(&c1o, control + (nvn2 ? 0x40 : 0x700), 4); memcpy(&c1t, control + (nvn2 ? 0x44 : 0x704), 4);
    uint32_t ninst = c1t; if (nvn2) memcpy(&ninst, control + 0x38, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (nvn2 && ninst > c1o) || (!nvn2 && stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x / instructions %#x", shader.UTF8String, c1t, c1o, ninst);
    if (!stage_name(stage)) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint32_t big_shared = stage == 5 && !nvn2 ? totk_rt_compute_shared_request(control) : 0;   // compute_shared.h (Switch 2 kernels: +0x64 below)
    NSMutableDictionary *key = [answers mutableCopy]; if (big_shared) key[@"shared"] = @(big_shared);   // its own variant name
    uint8_t md[32]; NSData *ad = [json_string(key) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 || nvn2 ? 0 : 0x30, end = nvn2 ? ninst : c1t;
    NSData *bytes = [NSData dataWithBytes:code + skip length:end - skip];
    if (code_out) *code_out = bytes;
    else if (!dm_write_file(bytes, code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name(stage), @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (big_shared) rq[@"shared"] = @(big_shared);
    if (nvn2) {
        rq[@"arch"] = @"sm86";
        if (stage == 3 || stage == 4) rq[@"mesh_ctl"] = hex(control, 0xe0);
        /* Compute lays out its driver constants in c[0] per shader: its push-constant words (+0xa9), its uniform buffer,
           storage buffer and texture entry counts (+0xb1..+0xb3) and its c[0] size (+0xba); the translator maps them
           (InstEmitAmpere.cs AMapC0). Shared memory at +0x64. From seedds/nxnative dmsh_build.py job_for (MIT). */
        if (stage == 5) {
            uint16_t c0; memcpy(&c0, control + 0xba, 2);
            rq[@"nvn2_cs"] = @[@(control[0xb1]), @(control[0xb2]), @(control[0xb3]), @(c0), @(control[0xa9] * 4)];
            uint32_t shared; memcpy(&shared, control + 0x64, 4);
            if (shared) rq[@"shared"] = @((shared + 15) / 16 * 16);
        }
    }
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    /* A fragment shader's early fragment tests: control byte +0x718 of the 0x880-byte sections (the NVN driver reads it as
       a fragment flag and the Switch tests depth before the shader). Breath of the Wild's shorter sections (the size word
       at +0x20 between 0x7cc and 0x880, as for the key) are not read. Same rule as prepare_shader_seed.py. */
    { uint32_t size; memcpy(&size, control + 0x20, 4);
      if (!nvn2 && stage == 1 && !(size >= 0x7cc && size < 0x880) && (control[0x718] & 1)) rq[@"early_fragment_tests"] = @YES;
      /* NVN2 (Switch 2) keeps the flag at control byte +0x5b: the NVN2 driver reads a pixel shader's flags one byte each
         at +0x58..+0x62, and Ampere's shader header has no such bit. A shader whose header writes depth (word 19 bit 1,
         +0x4c of the code) is left as it is: tested early, the depth it computes would not be the one tested. From
         seedds/nxnative dmsh_ampere.early_fragment_tests / dmsh_build.early_fragment_tests (MIT, a888e668), which counted
         746 of Ocarina of Time's 22,352 pixel shaders; before 2026-11-10 no NVN2 shader here got the attribute. */
      if (nvn2 && stage == 1 && control[0x5b] && ninst >= 0x50) { uint32_t omap; memcpy(&omap, code + 0x4c, 4); if (!(omap & 2)) rq[@"early_fragment_tests"] = @YES; }
    }
    /* What decides this translation, kept with it (variant_record) so a seed run of another runtime keeps every translation
       whose request is the same and makes only the others again (seed_verified; user 2026-11-11: "如何让 快速更新 不要这么容易
       失效"): the request as sent, with the code's bytes instead of its file's path. Neither key is sent (request_sent). */
    { NSMutableDictionary *what = [rq mutableCopy]; [what removeObjectForKey:@"code"];
      uint8_t cd[32]; CC_SHA256(bytes.bytes, (CC_LONG)bytes.length, cd); what[@"code_sha256"] = hex(cd, 32);
      NSData *wd = [json_string(what) dataUsingEncoding:NSUTF8StringEncoding]; uint8_t rd[32]; CC_SHA256(wd.bytes, (CC_LONG)wd.length, rd);
      rq[@"_request"] = hex(rd, 32); rq[@"_answers"] = answers; }
    if (no_translator()) rq[@"code_hex"] = hex(code + skip, end - skip);
    return rq;
}
/* Whether a new variant goes into the contribution file (totk_shader_contrib.h). With a seed that translated every shader
   for the default bind state (all_default, prepare_shader_seed.py), the shared list keeps only the states those variants
   do not serve (user 2026-10-22): the shader's default variant is there and this is another one. A shader the build did
   not find or could not translate is left out too: the list cannot make a build find it. Older seeds (Breath of the
   Wild's): every new variant, as before. g_rt_lock held. */
static NSString *default_variant(NSString *shader) {   // the default bind state's name, as prepare_shader_seed.py SUFFIX (no answers at all)
    static NSString *suffix;
    if (!suffix) {
        uint8_t md[32]; NSData *ad = [json_string(@{@"tex": @{}, @"img": @{}, @"attr": @{}, @"fout": @{}}) dataUsingEncoding:NSUTF8StringEncoding];
        CC_SHA256(ad.bytes, (CC_LONG)ad.length, md); suffix = [@"-" stringByAppendingString:hex(md, 6)];
    }
    return [shader stringByAppendingString:suffix];
}
static BOOL contrib_wanted(NSString *shader, NSString *variant) {
    if (!g_seed_all_default) return YES;
    NSString *builtin = default_variant(shader);
    if ([variant isEqualToString:builtin]) return NO;
    // by the default suffix: a shader another one's translations serve (prepare_shader_seed.py translation_input) names that one's
    NSString *suffix = [builtin substringFromIndex:shader.length];
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isKindOfClass:NSString.class] && [v[@"variant"] hasSuffix:suffix]) return YES;
    return NO;
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only); any other is named as a build names a list row with its deps
   (totk_contrib_listed_name). Every name but the default one also writes the V row of the deps it stands for, so the
   shared list keeps the bind state behind it (shader_list.py A rows; 2026-10-30: rows naming variants whose bind states
   the list had dropped could not be built, 6,855 of the Tears of the Kingdom list's). */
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
/* No translator on the phone (Python + .NET + SPIRV-Cross): the variant cache is translated on the Mac and copied over.
   A miss records the complete request (with the guest code bytes) under shader-requests/ for ios/tools/fill_shaders.py.
   A miss no longer stops the game: the caller skips the draws / dispatches that need this variant (draw-skip reason
   "shader-missing"). The request is written once per variant; after fill_shaders.py pushed the translation, the next
   start compiles it in the background (totk_rt_warm_filled) and moves the request to shader-requests/done/. */
static _Atomic uint64_t g_missed;   // distinct variants missed this run (the iPhone's shader box)
uint64_t totk_rt_missed(void) { return atomic_load(&g_missed); }
/* The request the translator (or a phone's shader-requests/) gets: without the keys from "_" variant_request keeps for the
   cache index (the request's digest and its answers), so it is byte for byte the request sent before 2026-11-11. */
static NSDictionary *request_sent(NSDictionary *rq) {
    NSMutableDictionary *out = [rq mutableCopy];
    for (NSString *k in rq) if ([k hasPrefix:@"_"]) [out removeObjectForKey:k];
    return out;
}
/* Seed runs (prepare_ns2_seed.py sets TOTK_SEED_VERIFY=1): a cached translation counts only once the request this runtime
   would send for it is the one it was made from (seed_verified); the ones checked or made in this run are written out at
   the end (TOTK_SEED_VERIFIED_OUT, nvn_mtl.m runtime_shader_seed) and only they go into the seed. */
static int seed_verify(void) { static int on = -1; if (on < 0) { const char *e = getenv("TOTK_SEED_VERIFY"); on = e && !strcmp(e, "1"); } return on; }
static NSMutableSet<NSString *> *g_seed_verified;   // g_rt_lock
static uint64_t g_seed_kept, g_seed_dropped;        // g_rt_lock
static void record_miss(NSString *shader, NSDictionary *rq, NSDictionary *answers) {   // g_rt_lock held
    NSString *variant = rq[@"variant"];
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if ([missed containsObject:variant]) return;
    [missed addObject:variant]; atomic_fetch_add(&g_missed, 1);
    [[json_string(request_sent(rq)) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
    if (contrib_wanted(shader, variant)) totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
    LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
        [rq[@"stage"] UTF8String], variant.UTF8String, (unsigned long)missed.count);
}
/* A translation the service refuses (an instruction the translator does not know yet) ends Tears of the Kingdom and
   Breath of the Wild, whose every shader translates. A Switch 2 game (GAME_NS2), whose Ampere coverage is still growing,
   and a seed (seed-shaders) name the shader in red instead: no variant is returned, so its draws are skipped
   (nvn_mtl.m prog_get), and it is not asked for again in this run. */
#if defined(GAME_NS2) && !defined(GAME_OOT)
static int g_rt_fail_soft = 1;
#else
static int g_rt_fail_soft;
#endif
static NSMutableSet<NSString *> *g_rt_failed;   // shaders whose translation failed (g_rt_lock)
void totk_rt_fail_soft(void) { g_rt_fail_soft = 1; }
static void rt_failed(NSString *shader) { if (!g_rt_failed) g_rt_failed = [NSMutableSet set]; [g_rt_failed addObject:shader]; }   // g_rt_lock held
#if defined(GAME_OOT)
/* NVIDIA's "zero times anything is zero" blend (nvn_blend_zero.h): a translated pixel shader of Ocarina of Time gets the
   guard in its MSL before anything reads it (the libraries are named by the MSL's SHA-256, so the seed, the Metal libraries
   and the runtime all see the guarded source), and its reflection says so ("blend_zero": nvn_mtl.m binds the word for it).
   A shader of another shape keeps its MSL and has no word (blend_zero_skipped counts them, logged at the seed's end). */
static _Atomic uint64_t g_bz_guarded, g_bz_skipped;
static NSDictionary *blend_zero_guard(NSString *variant, NSDictionary *refl) {
    NSString *path = [totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant];
    NSString *msl = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    int guarded = 0; NSString *out = msl_blend_zero(msl, &guarded);
    if (!guarded) { if (msl && [msl containsString:@"[[color("]) atomic_fetch_add(&g_bz_skipped, 1); return refl; }
    if (!dm_write_file([out dataUsingEncoding:NSUTF8StringEncoding], path)) die("shader %s: cannot write the blend guard: %s", variant.UTF8String, dm_file_why());
    NSMutableDictionary *r = [refl mutableCopy]; r[@"blend_zero"] = @YES;
    NSData *jd = [NSJSONSerialization dataWithJSONObject:r options:NSJSONWritingSortedKeys error:nil];
    if (!dm_write_file(jd, [totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant])) die("shader %s: cannot write its reflection: %s", variant.UTF8String, dm_file_why());
    atomic_fetch_add(&g_bz_guarded, 1);
    return r;
}
void totk_rt_blend_zero_counts(uint64_t *guarded, uint64_t *skipped) { *guarded = atomic_load(&g_bz_guarded); *skipped = atomic_load(&g_bz_skipped); }
#endif
/* One request through a translator service; the reflection of the new variant (nil: refused, with g_rt_fail_soft). */
static NSDictionary *translate(rt_svc *svc, NSDictionary *rq, uint64_t started) {
    NSString *variant = rq[@"variant"]; const char *stage = [rq[@"stage"] UTF8String];
    // One capture point covers synchronous and background translation alike.
    // Explicit diagnostics only: ordinary player starts do not collect requests.
    if (getenv("OOT_SHADER_REQUEST_DUMP")) {
        NSData *code=[NSData dataWithContentsOfFile:rq[@"code"]];
        if (!code) die("read shader request evidence %s",[rq[@"code"]UTF8String]);
        NSMutableDictionary *evidence=[request_sent(rq) mutableCopy];
        unsigned char digest[32];CC_SHA256(code.bytes,(CC_LONG)code.length,digest);evidence[@"code_sha256"]=hex(digest,32);
        NSData *request=[NSJSONSerialization dataWithJSONObject:evidence options:NSJSONWritingSortedKeys error:nil];
        NSString *path=[totk_rt_dir() stringByAppendingFormat:@"/%@.request.json",variant];
        if(!dm_write_file(request, path))die("write shader request %s: %s",path.UTF8String, dm_file_why());
    }
    service_start(svc);
    char line[2048];
#ifdef DEVICE_XLATE
    totk_xlate_request(json_string(request_sent(rq)).UTF8String, line, sizeof line);   // the service's reply line, as below
#else
    fprintf(svc->in, "%s\n", json_string(request_sent(rq)).UTF8String); fflush(svc->in);
    if (!fgets(line, sizeof line, svc->out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(svc->out));
#endif
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        if (g_rt_fail_soft) { LOG("[shader] [RED] %s (%s) translation failed: its draws are skipped: %s", variant.UTF8String, stage, [[reply[@"error"] description] UTF8String]); return nil; }
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
#if defined(GAME_OOT)
    if (!strcmp(stage, "ps")) refl = blend_zero_guard(variant, refl);
    /* The SPIR-V is the translator's intermediate (Service.cs: spirv-cross makes _b.metal from it within the request);
       nothing reads it afterwards (the seed takes .variants / _b.metal / _b.json, the runtime those and _b.metallib), and
       at about 136 KB a shader it was half of each 9 GB translation folder (user 2026-11-17: "spv 一开始就不保留"). */
    for (NSString *end in @[@".spv", @".reader.spv"])
        unlink([totk_rt_dir() stringByAppendingFormat:@"/%@%@", variant, end].fileSystemRepresentation);
#endif
    return refl;
}
/* A translated variant into the shader's index, the counters and the contribution file (g_rt_lock held). */
static void variant_record(NSString *shader, NSDictionary *rq, NSDictionary *refl, BOOL existed, uint64_t started, uint64_t queued) {   // queued: 0, or when a background job was queued
    NSString *variant = rq[@"variant"];
    NSMutableArray *vs = variants_of(shader);
    NSMutableDictionary *entry = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
    if (rq[@"_request"]) entry[@"request"] = rq[@"_request"];   // what it was made from (seed_verified)
    if (rq[@"_answers"]) entry[@"answers"] = rq[@"_answers"];
    [vs addObject:entry];
    if (seed_verify()) { if (!g_seed_verified) g_seed_verified = [NSMutableSet set]; [g_seed_verified addObject:variant]; }
    if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
    [g_msl_checked addObject:variant];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    g_translated++;
    if (!existed) { atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }   // discovered, translated, in the cache
    if (!existed && contrib_wanted(shader, variant)) totk_contrib_add(shader, refl[@"deps"] ?: @{});   // the seed would have had it if the shared list named it
    if (getenv("TOTK_SURVEY_SHADER_LOG")) LOG("[survey-shader] frame %llu translated %s %s in %.2f ms%s%s",
        (unsigned long long)dm_nvn_frame_count(), [rq[@"stage"] UTF8String], variant.UTF8String,
        (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6,
        [refl[@"softfloat64"] boolValue] ? " (FP64 fallback)" : "",
        queued ? [NSString stringWithFormat:@" (background, with its Metal library; queued %.2f ms before)", (started - queued) / 1e6].UTF8String : "");
    if (g_translated <= 8 || g_translated % 100 == 0) LOG("[shader] translated %llu: %s %s", (unsigned long long)g_translated, [rq[@"stage"] UTF8String], variant.UTF8String);
}

/* Background translation (Mac, user 2026-10-21: new shaders are prepared the way games stream their content): a variant
   the caller does not wait for (may_defer) goes to one of rt_bg_workers() translator services of their own, and nil is
   returned; nvn_mtl.m skips the draws that need it. One job per shader at a time: while it is queued or running, a
   request for the same shader defers again. One that may not wait for long (may_defer 0) takes a job still queued back
   and translates on the spot (a new area can queue dozens before it), or waits for a running one and looks again, since
   its deps may already cover these answers. The worker also compiles the Metal library (g_rt_ready_hook), then records
   the variant and moves g_rt_gen.
   Urgent jobs (may_defer 2, nvn_mtl.m shader_predict_rest): the variants that draws further on in this submission cannot
   go without. They run at once on rt_urgent_workers() services of their own (4; the background line waits meanwhile,
   TOTK_RT_URGENT_FIRST=0 lets it run on), a queued job of the same shader taken out of
   its line, so those draws wait in parallel instead of translating and compiling one after another on the submit
   thread behind the background line (entering an area: 157 libraries, 6.3 s on the submit thread, 2026-10-22). */
#define RT_BG_MAX 8
#if TARGET_OS_IPHONE
#define RT_BG_DEFAULT 2       // the device: its startup shaders hold almost everything, and each worker translates in the app's own memory
#define RT_URGENT_DEFAULT 2
#else
#define RT_BG_DEFAULT 4   // 2 left draws waiting to be shown for 13-15 s after flying into an area; 4 halved the skipped draws (2026-10-22)
#define RT_URGENT_DEFAULT 4
#endif
/* Background translator services (each its own translator process and serial queue): TOTK_RT_BG_WORKERS, 1-8. */
static int rt_bg_workers(void) {
    static int n;
    if (!n) { const char *e = getenv("TOTK_RT_BG_WORKERS"); n = e ? atoi(e) : RT_BG_DEFAULT; n = n < 1 ? 1 : n > RT_BG_MAX ? RT_BG_MAX : n; }
    return n;
}
#define RT_URGENT_MAX 8
/* Urgent translator services: TOTK_RT_URGENT_WORKERS, 1-8. */
static int rt_urgent_workers(void) {
    static int n;
    if (!n) { const char *e = getenv("TOTK_RT_URGENT_WORKERS"); n = e ? atoi(e) : RT_URGENT_DEFAULT; n = n < 1 ? 1 : n > RT_URGENT_MAX ? RT_URGENT_MAX : n; }
    return n;
}
static _Atomic int g_rt_urgent_busy;   // urgent jobs queued or running: the background line does not start new jobs meanwhile
enum { RT_JOB_QUEUED, RT_JOB_RUNNING, RT_JOB_TAKEN };
static NSMutableDictionary<NSString *, NSMutableArray *> *g_rt_pending;   // shader -> its job: @[@RT_JOB_*, request, @stage, @existed, code] (g_rt_lock)
static _Atomic uint64_t g_rt_urgent_n, g_rt_urgent_ns;
static pthread_cond_t g_rt_done = PTHREAD_COND_INITIALIZER;
static _Atomic uint64_t g_rt_gen;
static void (*g_rt_ready_hook)(NSString *variant, int stage);
void totk_rt_set_ready_hook(void (*hook)(NSString *variant, int stage)) { g_rt_ready_hook = hook; }
uint64_t totk_rt_ready_gen(void) { return atomic_load(&g_rt_gen); }
/* One job: translate on svc, compile its Metal library (the ready hook), record it and wake the waiters. */
static void rt_job_run(NSString *shader, NSMutableArray *job, rt_svc *svc, uint64_t queued) {
    NSDictionary *rq = job[1]; int stage = [job[2] intValue]; BOOL existed = [job[3] boolValue]; NSData *code = job[4];
    if (!dm_write_file(code, rq[@"code"])) die("write shader code %s: %s", [rq[@"code"] UTF8String], dm_file_why());
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    NSDictionary *refl = translate(svc, rq, started);
    if (refl && g_rt_ready_hook) g_rt_ready_hook(rq[@"variant"], stage);   // the Metal library too, off the submit thread
    pthread_mutex_lock(&g_rt_lock);
    if (refl) variant_record(shader, rq, refl, existed, started, queued);
    else rt_failed(shader);
    if (g_rt_pending[shader] == job) [g_rt_pending removeObjectForKey:shader];
    atomic_fetch_add(&g_rt_gen, 1);
    pthread_cond_broadcast(&g_rt_done);
    pthread_mutex_unlock(&g_rt_lock);
}
static NSMutableArray *rt_job_new(NSString *shader, int stage, NSDictionary *rq, BOOL existed, NSData *code) {   // g_rt_lock held
    if (!g_rt_pending) g_rt_pending = [NSMutableDictionary dictionary];
    NSMutableArray *job = [NSMutableArray arrayWithObjects:@(RT_JOB_QUEUED), rq, @(stage), @(existed), code, nil];
    g_rt_pending[shader] = job;
    return job;
}
static void bg_translate(NSString *shader, int stage, NSDictionary *rq, BOOL existed, NSData *code) {   // g_rt_lock held
    static rt_svc svc[RT_BG_MAX]; static dispatch_queue_t queue[RT_BG_MAX]; static unsigned next; int workers = rt_bg_workers();
    if (!queue[0]) for (int i = 0; i < workers; i++)
        queue[i] = dispatch_queue_create("totk.shader.background", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    NSMutableArray *job = rt_job_new(shader, stage, rq, existed, code);
    rt_svc *own = &svc[next % workers]; dispatch_queue_t q = queue[next++ % workers];
    uint64_t queued = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    dispatch_async(q, ^{ @autoreleasepool {
        static int yield = -1; if (yield < 0) { const char *e = getenv("TOTK_RT_URGENT_FIRST"); yield = !(e && !strcmp(e, "0")); }
        while (yield && atomic_load(&g_rt_urgent_busy) > 0) usleep(2000);   // the CPU to what draws are waiting for
        pthread_mutex_lock(&g_rt_lock);
        int mine = [job[0] intValue] == RT_JOB_QUEUED;   // not taken back by a draw, nor made urgent
        if (mine) job[0] = @(RT_JOB_RUNNING);
        pthread_mutex_unlock(&g_rt_lock);
        if (mine) rt_job_run(shader, job, own, queued);
    } });
}
/* Run a job now on a free urgent service (g_rt_lock held; the job is marked running, so waiters wait for it). */
static void urgent_translate(NSString *shader, NSMutableArray *job) {
    static rt_svc svc[RT_URGENT_MAX]; static int busy[RT_URGENT_MAX]; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static dispatch_semaphore_t free_svc; static dispatch_queue_t q;
    if (!q) { free_svc = dispatch_semaphore_create(rt_urgent_workers());
              // At the game's own level (user interactive, threads.c): one below, the jobs draws were waiting for took 30-49 ms
              // instead of 26 ms and the long frames did not get shorter (2026-10-22).
              q = dispatch_queue_create("totk.shader.urgent", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INTERACTIVE, 0)); }
    job[0] = @(RT_JOB_RUNNING);
    uint64_t queued = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    atomic_fetch_add(&g_rt_urgent_busy, 1);
    dispatch_async(q, ^{ @autoreleasepool {
        dispatch_semaphore_wait(free_svc, DISPATCH_TIME_FOREVER);
        pthread_mutex_lock(&mu); int i = 0; while (busy[i]) i++; busy[i] = 1; pthread_mutex_unlock(&mu);
        rt_job_run(shader, job, &svc[i], queued);
        pthread_mutex_lock(&mu); busy[i] = 0; pthread_mutex_unlock(&mu);
        dispatch_semaphore_signal(free_svc);
        atomic_fetch_sub(&g_rt_urgent_busy, 1);
        atomic_fetch_add(&g_rt_urgent_n, 1); atomic_fetch_add(&g_rt_urgent_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - queued);
    } });
}
/* Translation jobs queued or running (seed-shaders waits for none to be left). */
int totk_rt_pending(void) { pthread_mutex_lock(&g_rt_lock); int n = (int)g_rt_pending.count; pthread_mutex_unlock(&g_rt_lock); return n; }
int totk_rt_pending_of(NSString *shader) { pthread_mutex_lock(&g_rt_lock); int n = g_rt_pending[shader] != nil; pthread_mutex_unlock(&g_rt_lock); return n; }
void totk_rt_urgent_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_rt_urgent_n); *ns = atomic_load(&g_rt_urgent_ns); }

/* What the submit thread spends on translation itself (may_defer 0): waiting for a job already running
   elsewhere, and translating on the spot. Per-frame differences go to the frame TSV (hle_nvn.c @xl_wait_ms / @xl_sync_ms). */
static _Atomic uint64_t g_rt_wait_n, g_rt_wait_ns, g_rt_sync_n, g_rt_sync_ns;
void totk_rt_submit_stats(uint64_t *wait_n, uint64_t *wait_ns, uint64_t *sync_n, uint64_t *sync_ns) {
    *wait_n = atomic_load(&g_rt_wait_n); *wait_ns = atomic_load(&g_rt_wait_ns); *sync_n = atomic_load(&g_rt_sync_n); *sync_ns = atomic_load(&g_rt_sync_ns);
}

/* A seed run's cached variant, gone from the index and the cache: made again from this runtime's request. g_rt_lock held. */
static void seed_forget(NSString *shader, NSString *variant) {
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = vs.count; i-- > 0;) if ([vs[i] isKindOfClass:NSDictionary.class] && [vs[i][@"variant"] isEqual:variant]) [vs removeObjectAtIndex:i];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    for (NSString *end in @[@"_b.metal", @"_b.json", @"_b.metallib"])
        unlink([totk_rt_dir() stringByAppendingPathComponent:[variant stringByAppendingString:end]].fileSystemRepresentation);
    [g_msl_checked removeObject:variant];
    if (g_seed_dropped++ < 8) LOG("[seed] %s: made from another request than this runtime's (or before requests were kept): translated again", variant.UTF8String);
}
/* Seed runs (seed_verify): the variant the index found is kept when this runtime, asked for the answers it was made for,
   sends the request it was made from; otherwise it is forgotten and the next one the index has looked at, until none is
   left and this request is translated. The request itself decides, not the code that makes it: a runtime change keeps every
   translation whose request is the same (before 2026-11-11 the source of the request functions decided, and removing a
   fallback for starting the translator made all 42,891 of Ocarina of Time's translate again). g_rt_lock held. */
static NSString *seed_verified(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSArray *local,
                               NSDictionary *answers, NSString *found) {
    if (!g_seed_verified) g_seed_verified = [NSMutableSet set];
    while (found && ![g_seed_verified containsObject:found]) {
        NSDictionary *entry = nil;
        for (NSDictionary *v in variants_of(shader)) if ([v isKindOfClass:NSDictionary.class] && [v[@"variant"] isEqual:found]) { entry = v; break; }
        NSDictionary *made = [entry[@"answers"] isKindOfClass:NSDictionary.class] ? entry[@"answers"] : nil;
        NSData *unused = nil;
        NSString *now = made && [entry[@"request"] isKindOfClass:NSString.class]
            ? variant_request(shader, stage, control, code, made, local, &unused)[@"_request"] : nil;
        if (now && [now isEqualToString:entry[@"request"]]) { [g_seed_verified addObject:found]; g_seed_kept++; break; }
        seed_forget(shader, found);
        found = variant_lookup(shader, answers, stage == 5 && !nvn2_ctl(control) ? totk_rt_compute_shared_request(control) : 0);
    }
    return found;
}
/* The variants a seed run checked or made (TOTK_SEED_VERIFIED_OUT), and how many it kept and made again. */
NSArray<NSString *> *totk_rt_seed_verified(uint64_t *kept, uint64_t *dropped) {
    pthread_mutex_lock(&g_rt_lock);
    NSArray *out = [(g_seed_verified ?: [NSSet set]).allObjects sortedArrayUsingSelector:@selector(compare:)];
    if (kept) *kept = g_seed_kept;
    if (dropped) *dropped = g_seed_dropped;
    pthread_mutex_unlock(&g_rt_lock);
    return out;
}

NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    (void)totk_rt_dir();   // the folder made before the lock (#2267); its dispatch_once no longer takes g_rt_lock either (g_prefer_lock)
    pthread_mutex_lock(&g_rt_lock);
    // Called for the game's actual shader bytes, including when a prepared
    // variant already exists. Old cache files alone never become observed keys.
    totk_shader_observed_note(observed_keys_state(), shader);
    NSString *found = variant_lookup(shader, answers, stage == 5 && !nvn2_ctl(control) ? totk_rt_compute_shared_request(control) : 0);
    if (seed_verify()) found = seed_verified(shader, stage, control, code, local, answers, found);
    for (NSMutableArray *job; !found && !may_defer && (job = g_rt_pending[shader]); found = variant_lookup(shader, answers, stage == 5 && !nvn2_ctl(control) ? totk_rt_compute_shared_request(control) : 0)) {
        if ([job[0] intValue] == RT_JOB_QUEUED) { job[0] = @(RT_JOB_TAKEN); [g_rt_pending removeObjectForKey:shader]; break; }
        uint64_t w0 = dm_wait_stats_enabled() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
        pthread_cond_wait(&g_rt_done, &g_rt_lock);
        if (w0) { atomic_fetch_add(&g_rt_wait_n, 1); atomic_fetch_add(&g_rt_wait_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - w0); }
    }
    if (!found && may_defer == 2 && g_rt_pending[shader]) {   // urgent: a job of this shader still in line runs now
        NSMutableArray *job = g_rt_pending[shader];
        if ([job[0] intValue] == RT_JOB_QUEUED) urgent_translate(shader, job);
        pthread_mutex_unlock(&g_rt_lock); return nil;
    }
    if (found || g_rt_pending[shader] || [g_rt_failed containsObject:shader]) { pthread_mutex_unlock(&g_rt_lock); return found; }
    NSData *code_bytes = nil;   // written by the job when it is not translated here
    NSMutableDictionary *rq = variant_request(shader, stage, control, code, answers, local, may_defer && !no_translator() ? &code_bytes : NULL);
    if (no_translator()) { record_miss(shader, rq, answers); pthread_mutex_unlock(&g_rt_lock); return nil; }
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", rq[@"variant"]]];   // a re-translation of a broken variant is not a new one
    if (may_defer == 2) { urgent_translate(shader, rt_job_new(shader, stage, rq, existed, code_bytes)); pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (may_defer) { bg_translate(shader, stage, rq, existed, code_bytes); pthread_mutex_unlock(&g_rt_lock); return nil; }
    uint64_t s0 = dm_wait_stats_enabled() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
    NSDictionary *refl = translate(&g_svc, rq, started);
    if (!refl) { rt_failed(shader); pthread_mutex_unlock(&g_rt_lock); return nil; }
    variant_record(shader, rq, refl, existed, started, 0);
    if (s0) { atomic_fetch_add(&g_rt_sync_n, 1); atomic_fetch_add(&g_rt_sync_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - s0); }
    pthread_mutex_unlock(&g_rt_lock);
    return rq[@"variant"];
}

/* A variant nvn_mtl.m shader_load could not use (its library has no entry function, or its argument block is not the
   reflection's): forgotten from the index, its files in the cache removed and the seed's not read again, so the next draw
   that needs it translates it again. Before 2026-10-30 the game ended there ("参数块布局异常"; user: "坏了 就重新翻译 不能奔溃"). */
void totk_rt_variant_broken(NSString *key) {
    NSString *variant = [key hasSuffix:@"_b"] ? [key substringToIndex:key.length - 2] : key;
    NSRange dash = [variant rangeOfString:@"-"]; if (dash.location == NSNotFound) return;
    NSString *shader = [variant substringToIndex:dash.location];
    for (NSString *end in @[@"_b.metal", @"_b.json", @"_b.metallib"]) {
        NSString *name = [variant stringByAppendingString:end];
        seed_mark_broken(name);
        unlink([totk_rt_dir() stringByAppendingPathComponent:name].fileSystemRepresentation);
    }
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = vs.count; i-- > 0;) if ([vs[i] isKindOfClass:NSDictionary.class] && [vs[i][@"variant"] isEqual:variant]) [vs removeObjectAtIndex:i];
    [g_msl_checked removeObject:variant];
    pthread_mutex_unlock(&g_rt_lock);
}
/* A row of this device's warm-up lists with its variants put on the app's own (totk_variant_rows.h): the one a draw takes
   now. Each variant is looked up once. A variant's deps come from this folder's index, else from the other rt-* folders
   beside it (totk_rt_siblings): a carried list names the variants of the folder it came from (2026-11-16). */
/* Its own lock, never g_rt_lock (2026-11-18, #2267): it runs inside totk_rt_dir's dispatch_once (rt_list_put_on_seed), so
   g_rt_lock here deadlocked every first totk_rt_dir call made under g_rt_lock (TOTK_SHADER_PREFETCH=1 stopped at boot;
   totk_rt_variant, totk_rt_known_variants, totk_rt_portable_variant). It guards only its own done / siblings: the index
   files it reads are written whole (writeToFile atomically, variant_record) and g_dir / g_seed_* are set before. */
static pthread_mutex_t g_prefer_lock = PTHREAD_MUTEX_INITIALIZER;
NSString *totk_rt_row_prefer_seed(NSString *line) {
    static NSMutableDictionary<NSString *, NSString *> *done;
    static NSArray<NSString *> *siblings;
    return totk_row_map_variants(line, ^NSString *(NSString *variant) {
        pthread_mutex_lock(&g_prefer_lock);
        // g_dir, not a call of totk_rt_dir: this also runs inside its dispatch_once (rt_list_put_on_seed), and a
        // dispatch_once entered again from its own block traps (the 2026-11-16 seed run: signal 5 at start)
        if (!done) { done = [NSMutableDictionary dictionary]; siblings = totk_rt_siblings(g_dir); }
        NSString *now = done[variant];
        if (!now) {
            NSString *shader = [variant substringToIndex:64], *seedIndex = [shader stringByAppendingString:@".variants"];
            NSArray *seed = g_seed_dir && [g_seed_names containsObject:seedIndex]
                ? variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]) : @[];
            NSMutableArray *cache = [variants_file([g_dir stringByAppendingPathComponent:seedIndex]) mutableCopy];   // index_path, without totk_rt_dir
            for (NSString *dir in siblings) [cache addObjectsFromArray:variants_file([dir stringByAppendingPathComponent:seedIndex])];
            now = done[variant] = totk_superseding_variant(variant, seed, cache);
        }
        pthread_mutex_unlock(&g_prefer_lock);
        return now;
    });
}
/* This device's collected list rewritten once with its rows put on the app's variants (totk_rt_row_prefer_seed), before
   the warm-up reads it and before play appends to it: a carried list keeps naming the old folder's variants otherwise,
   and their deps go when that folder is removed. Returns the rows changed. */
static NSUInteger rt_list_put_on_seed(void) {
    NSString *path = [g_dir stringByAppendingPathComponent:@"pso_collected.tsv"];   // inside totk_rt_dir's dispatch_once
    NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    if (!text.length) return 0;
    NSUInteger changed = 0;
    NSString *now = totk_list_map_rows(text, ^NSString *(NSString *row) { return totk_rt_row_prefer_seed(row); }, &changed);
    if (!changed) return 0;
    NSError *e = nil;
    if (![now writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:&e]) {
        LOG("[shader-cache] 【红】本机收集清单改写失败（%s），这一局按原样预热", e.localizedDescription.UTF8String);
        return 0;
    }
    return changed;
}
NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    (void)totk_rt_dir();   // the folder made before the lock (#2267, TOTK_SHADER_PREFETCH=1 lanes); its dispatch_once no longer takes g_rt_lock either (g_prefer_lock)
    pthread_mutex_lock(&g_rt_lock);
    for (NSDictionary *v in variants_of(shader))
        if ([v isKindOfClass:NSDictionary.class] && [v[@"variant"] isKindOfClass:NSString.class]) [out addObject:v[@"variant"]];
    pthread_mutex_unlock(&g_rt_lock);
    return out;
}

/* Pipeline prediction (nvn_mtl.m prog_prediction_unseen): the variant variant_lookup (totk_rt_variant) would return for
   these answers when the cache index already names one, else nil. Nothing is translated, read, written or noted; a lock
   held elsewhere answers nil instead of waiting. variant_lookup also reads a variant's MSL the first time and drops the
   variant when it is missing or cannot compile; such a variant is never loaded, and the caller takes loaded shaders only,
   so the answer is the same without that read. */
NSString *totk_rt_variant_cached(NSString *shader, NSDictionary *answers) {
    if (pthread_mutex_trylock(&g_rt_lock)) return nil;
    NSString *found = nil;
    for (NSDictionary *v in variants_of(shader)) if (totk_deps_match(v[@"deps"], answers)) { found = v[@"variant"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    return found;
}
void totk_rt_probe_index(NSString *shader, NSArray<NSDictionary *> *rows) {   // probe-gfx: a variant index without cache files
    pthread_mutex_lock(&g_rt_lock);
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    g_variants[shader] = rows ? [rows mutableCopy] : nil;
    pthread_mutex_unlock(&g_rt_lock);
}

uint64_t totk_rt_new_variants(void) { return atomic_load(&g_new_variants); }
void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0;
            if (g_seed_dir) { for (NSString *name in totk_rt_list()) if ([name hasSuffix:@"_b.metal"]) n++; }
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
