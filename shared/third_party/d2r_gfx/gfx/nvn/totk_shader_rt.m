#if defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
// TOTK: runtime shader translation. A shader is identified by SHA-256(control 0x880 + code area); each
#else
// TOTK: runtime shader translation. A shader is identified by SHA-256(control section + code area) (nvn_mtl.m ctl_key_len: 0x880 of control, or its own smaller size); each
#endif
// translation ("variant") also records the translator answers it depended on (texture slot types, vertex
// input and colour output component types). A variant is reused only when those answers match the current
// bound state; otherwise a new one is produced by the translation service and cached on disk: the native program
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
// build/shader-service/totk_xlate --service (tools/totk_xlate/Service.cs, NativeAOT).
// Runtime translation needs neither Python nor .NET; a missing native tool stops with a diagnostic.
#else
// build/shader-service/totk_xlate --service when it is there (tools/totk_xlate/Service.cs, NativeAOT: no Python, no .NET
// runtime; 2026-10-17), else scripts/shader_service.py with the .NET translator. Same requests, replies and cache files.
#endif
#import <Foundation/Foundation.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include "compute_shared.h"
#include "totk_ui_lang.h"
#include "dm_wait_stats.h"
#elif defined(GAME_LM3) || defined(GAME_UNICORN)
#include "compute_shared.h"
#include "totk_ui_lang.h"
#elif defined(GAME_ORI)
#include "totk_ui_lang.h"
#elif defined(GAME_TOMODACHI)
#else
#if defined(GAME_W3)
#include "compute_shared.h"
#else
#if defined(GAME_OT0) || defined(GAME_XC3)
#else
#include "compute_shared.h"
#endif
#endif
#include "totk_ui_lang.h"
#endif
#include <TargetConditionals.h>
#include "totk_shader_rt.h"
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_W3)
#include "dm_signpost.h"
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#include "dm_signpost.h"
#endif
#endif
#endif
#endif
#include "dmsh_chain.h"
#include "../../host/hle.h"
#include "../../host/service_exit.h"   /* the service's exit code or signal when its answers stop (#2559) */
#include <CommonCrypto/CommonDigest.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <signal.h>
#include <spawn.h>
#elif defined(GAME_LM3) || defined(GAME_ORI)
#include <spawn.h>
#include <signal.h>
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#include <spawn.h>
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#include <signal.h>
#endif
#endif
#include <spawn.h>
#endif
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <stdatomic.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_W3)
#include <os/lock.h>
#define TOTK_SEED_OVERLAY 1   // this runtime reads a sealed seed where it is (totk_rt_file), as games/totk's
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#include <os/lock.h>
#define TOTK_SEED_OVERLAY 1   // this runtime reads a sealed seed where it is (totk_rt_file), as games/totk's
#endif
#endif
#endif
#endif
#include "totk_shader_seed.h"
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include "totk_shader_observed.h"
#include "totk_shader_contrib.h"
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_UNICORN)
#include "totk_shader_contrib.h"
#elif defined(GAME_TOMODACHI)
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
#include "totk_shader_observed.h"
#endif
#endif
#include "totk_shader_contrib.h"
#if defined(GAME_W3)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* Distinct variants missed this run (the iPhone's shader box, hud_panel.inc), as Tears of the Kingdom's totk_shader_rt.m. */
_Atomic uint64_t g_missed;
uint64_t totk_rt_missed(void) { return atomic_load(&g_missed); }
#endif
#endif
#endif
#endif
#endif
extern void runtime_boot_status(const char *,const char *) __attribute__((weak_import));
#if defined(GAME_TOMODACHI)
#else
extern void runtime_boot_count(const char *,uint64_t,uint64_t) __attribute__((weak_import));
static void seed_progress(int pass, NSUInteger done, NSUInteger total) {   // the bar under "Checking the shader cache"
    if (runtime_boot_count) runtime_boot_count(pass ? TOTK_UI("导入随 App 准备的着色器","Importing the app's shaders")
                                                    : TOTK_UI("校验随 App 准备的着色器","Verifying the app's shaders"), done, total);
}
#endif
int totk_depth_near_minus_w(void);   // hle_nvn.c: 1 when the game selected NVN_DEPTH_MODE_NEAR_IS_MINUS_W
uint64_t dm_nvn_frame_count(void);

extern char **environ;
static pthread_mutex_t g_rt_lock = PTHREAD_MUTEX_INITIALIZER;
static NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *g_variants;
static NSMutableSet<NSString *> *g_msl_checked;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
typedef struct { FILE *in, *out; } rt_svc;   // one translator service process
static rt_svc g_svc;   // the caller's (the submit thread); background jobs have their own (bg_translate)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static FILE *g_svc_in, *g_svc_out;
#else
#if defined(GAME_W3)
static FILE *g_svc_in, *g_svc_out;
#else
#if defined(GAME_SSBU)
typedef struct { FILE *in, *out; } rt_svc;   // one translator service process
static rt_svc g_svc;   // the caller's (the submit thread); background jobs have their own (bg_translate)
#elif defined(GAME_TMNT)
typedef struct { FILE *in, *out; } rt_svc;   // one translator service process
#if TARGET_OS_IPHONE && defined(TMNT_DEVICE_XLATE)
int totk_xlate_init(const char *out_dir, const char *chain, int debug_mode);
int totk_xlate_request(const char *json, char *reply, int size);
#endif
static rt_svc g_svc;   // the caller's (the submit thread); background jobs have their own (bg_translate)
#else
static FILE *g_svc_in, *g_svc_out;
#endif
#endif
#endif
static NSString *g_root, *g_dir;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* iOS: the seed inside the signed app is read where it is instead of being copied into the cache (totk_shader_seed.h
   totk_seed_sealed). Its files are taken from there; the cache holds the rest (fill packs, pso_collected.tsv), and a
   shader's .variants lists of both places are joined. nil on the Mac, where the seed is cloned into the cache. */
static NSString *g_seed_dir;
static NSSet<NSString *> *g_seed_names;
static BOOL g_seed_all_default;   // seed-manifest.json all_default: every shader has its default variant (contrib_wanted)
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_W3)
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
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* iOS: the seed inside the signed app is read where it is instead of being copied into the cache (totk_shader_seed.h
   totk_seed_sealed). Its files are taken from there; the cache holds the rest (fill packs, pso_collected.tsv), and a
   shader's .variants lists of both places are joined. nil on the Mac, where the seed is cloned into the cache. */
static NSString *g_seed_dir;
static NSSet<NSString *> *g_seed_names;
static BOOL g_seed_all_default;   // seed-manifest.json all_default: every shader has its default variant (contrib_wanted)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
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
#endif
#endif
#endif
#endif
static uint64_t g_translated;
/* The bottom-left box (nvn_mtl.m shader_overlay_prepare): variants new to the cache this run, when the last one came,
   and the variants in the cache (counted once in the background, plus the new ones since). */
static _Atomic uint64_t g_new_variants, g_new_variant_ns, g_new_at_count;
static _Atomic int64_t g_cached_variants = -1;

static NSString *root_dir(void) {   // native-port/ (the executable lives in native-port/build/)
    if (g_root) return g_root;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#elif defined(GAME_TOMODACHI)
    const char *external = getenv("TOTK_NATIVE_ROOT");
    if (external && *external) { g_root = [@(external) stringByResolvingSymlinksInPath]; return g_root; }
#else
#if defined(GAME_W3)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_XCX)
    const char *work=getenv("XCX_SHADER_ROOT");
    if(work&&*work){g_root=@(work);return g_root;}
#endif
#endif
#endif
#endif
    char path[4096]; uint32_t n = sizeof path;
    if (_NSGetExecutablePath(path, &n)) die("executable path too long");
    g_root = [[[@(path) stringByResolvingSymlinksInPath] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent];
    return g_root;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
}
static NSString *seed_dir(void) {   // the prepared startup shaders that come with the app (build_app.py)
    const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
    return seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
}
static NSString *seed_dir(void) {   // the prepared startup shaders that come with the app (build_app.py)
    const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
    return seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
#endif
#endif
#endif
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
        if (!dm_make_folder(g_dir)) LOG("[shader-cache] [RED] cannot make the cache folder %s: %s (every translation written there fails)", g_dir.UTF8String, dm_file_why());
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status(TOTK_UI("检查着色器缓存","Checking the shader cache"),TOTK_UI("校验 App 附带的着色器，并按需导入本机缓存","Verifying the shaders bundled with the app and importing them into the local cache if needed"));
            NSString *source = seed_dir();
            totk_seed_progress = seed_progress;
            NSDictionary *seed = totk_seed_import(source, g_dir, &error);
            totk_seed_progress = NULL;
            if ([seed[@"overlay"] isKindOfClass:NSArray.class]) { g_seed_dir = source; g_seed_names = [NSSet setWithArray:seed[@"overlay"]]; }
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
#if TARGET_OS_IPHONE
        // Variants that ios/tools/fill_shaders.py translated on the Mac for this device's earlier misses (shader-requests/).
        NSDictionary *fill = totk_fill_import(@"shader-fill", g_dir);
        if ([fill[@"packs"] unsignedIntegerValue]) LOG("[shader-fill] 合并 Mac 补译的着色器包 %lu 个，导入 %lu 个文件",
            (unsigned long)[fill[@"packs"] unsignedIntegerValue], (unsigned long)[fill[@"imported_files"] unsignedIntegerValue]);
        for (NSString *why in fill[@"rejected"]) LOG("【红】[shader-fill] 丢弃不完整的着色器包 %s（请在 Mac 上重新运行 fill_shaders.py）", why.UTF8String);
#endif
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_UNICORN)
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status(TOTK_UI("检查着色器缓存","Checking the shader cache"),TOTK_UI("校验 App 附带的着色器，并按需导入本机缓存","Verifying the shaders bundled with the app and importing them into the local cache if needed"));
            const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
            NSString *source = seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
            totk_seed_progress = seed_progress;
            NSDictionary *seed = totk_seed_import(source, g_dir, &error);
            totk_seed_progress = NULL;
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
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported);
                if (runtime_boot_status) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),imported
                    ? [NSString stringWithFormat:@(TOTK_UI("已导入 %llu 个预置文件，开始预热","Imported %llu prepared files; starting warm-up")),imported].UTF8String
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
#elif defined(GAME_TOMODACHI)
#if !TARGET_OS_IPHONE
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status("检查着色器缓存","校验 App 附带的着色器，并按需导入本机缓存");
            NSDictionary *seed = totk_seed_import([root_dir() stringByAppendingPathComponent:@"build/shader-seed"], g_dir, &error);
            if (!seed) die("startup shader preparation: %s", error.localizedDescription.UTF8String);
            if ([seed[@"available"] boolValue]) {
                unsigned long long imported=[seed[@"imported_files"] unsignedLongLongValue];
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported);
                if (runtime_boot_status) runtime_boot_status("着色器缓存已就绪",imported
                    ? [NSString stringWithFormat:@"已导入 %llu 个预置文件，开始预热",imported].UTF8String
                    : "本机缓存已存在，无需重新导入；开始预热");
            } else if (runtime_boot_status) runtime_boot_status("着色器缓存已就绪","没有内置着色器种子，继续初始化图形");
        }
#endif
#else
#if defined(GAME_W3)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC)
        /* The shader seed the app carries (Contents/Resources/shader-seed, the launcher sets TOTK_SHADER_SEED_DIR): the
           translations and their per-shader index files, copied once into this session's cache — the same "import into
           the local cache if needed" step as the TotK tree's packed seed, in the loose form this fork's translator
           writes (a marker file keeps later starts from walking the folder again). */
        { const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
          if (seedPath && *seedPath) {
            NSString *marker = [g_dir stringByAppendingPathComponent:@".seed-imported"];
            if (![NSFileManager.defaultManager fileExistsAtPath:marker]) {
                NSFileManager *fm = NSFileManager.defaultManager;
                NSUInteger imported = 0, seen = 0;
                for (NSString *name in [fm contentsOfDirectoryAtPath:@(seedPath) error:nil]) {
                    NSString *from = [@(seedPath) stringByAppendingPathComponent:name];
                    NSString *to = [g_dir stringByAppendingPathComponent:name];
                    seen++;
                    if ([fm fileExistsAtPath:to]) continue;
                    if ([fm copyItemAtPath:from toPath:to error:nil]) imported++;
                }
                [[@"" dataUsingEncoding:NSUTF8StringEncoding] writeToFile:marker atomically:YES];
                LOG("[shader-seed] 导入 App 附带的着色器文件 %lu / %lu 个（%s）；首次启动即可预热", (unsigned long)imported, (unsigned long)seen, seedPath);
            }
          } }
#endif
#endif
#endif
        const char *seedMode = getenv("TOTK_SHADER_SEED");
        if (!(seedMode && !strcmp(seedMode, "off"))) {
            NSError *error = nil;
            if (runtime_boot_status) runtime_boot_status(TOTK_UI("检查着色器缓存","Checking the shader cache"),TOTK_UI("校验 App 附带的着色器，并按需导入本机缓存","Verifying the shaders bundled with the app and importing them into the local cache if needed"));
#if defined(GAME_W3)
            const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
            NSString *source = seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
            NSString *source = seed_dir();
#else
            const char *seedPath = getenv("TOTK_SHADER_SEED_DIR");
            NSString *source = seedPath ? @(seedPath) : [root_dir() stringByAppendingPathComponent:@"build/shader-seed"];
#endif
#endif
            totk_seed_progress = seed_progress;
            NSDictionary *seed = totk_seed_import(source, g_dir, &error);
            totk_seed_progress = NULL;
#if defined(GAME_W3)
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
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
            if ([seed[@"overlay"] isKindOfClass:NSArray.class]) { g_seed_dir = source; g_seed_names = [NSSet setWithArray:seed[@"overlay"]]; }
            if ([seed[@"available"] boolValue]) {
                NSData *md = [NSData dataWithContentsOfFile:[source stringByAppendingPathComponent:@"seed-manifest.json"]];
                NSDictionary *m = md ? [NSJSONSerialization JSONObjectWithData:md options:0 error:nil] : nil;
                g_seed_all_default = [m isKindOfClass:NSDictionary.class] && [m[@"all_default"] isEqual:@YES];
            }
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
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
#endif
#endif
#endif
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
#if defined(GAME_W3)
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件%s；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported,
                    g_seed_dir ? "（App 包已签名，原地读取，不校验也不复制）" : "");
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件%s%s；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported,
                    [seed[@"cloned_folder"] boolValue] ? "（整个文件夹一次克隆）" : "",
                    g_seed_dir ? "（App 包已签名，原地读取，不校验也不复制）" : "");
                if ([seed[@"folder_skipped"] length]) LOG("[shader-seed] 缓存里已有文件（例如 %s），逐个导入", [seed[@"folder_skipped"] UTF8String]);
                if ([seed[@"clone_errno"] intValue]) LOG("[shader-seed] 【红】克隆失败（%s），改为复制文件", strerror([seed[@"clone_errno"] intValue]));
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported);
#else
                LOG("[shader-seed] 发现随 App 准备的着色器 %llu 个，导入 %llu 个文件%s；首次启动即可预热",
                    [seed[@"shaders"] unsignedLongLongValue], imported,
                    g_seed_dir ? "（App 包已签名，原地读取，不校验也不复制）" : "");
#endif
#endif
#endif
                if (runtime_boot_status) runtime_boot_status(TOTK_UI("着色器缓存已就绪","Shader cache ready"),imported
                    ? [NSString stringWithFormat:@(TOTK_UI("已导入 %llu 个预置文件，开始预热","Imported %llu prepared files; starting warm-up")),imported].UTF8String
#if defined(GAME_W3)
                    : g_seed_dir ? TOTK_UI("直接读取 App 附带的着色器，无需导入；开始预热","Reading the shaders bundled with the app in place, nothing to import; starting warm-up")
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
                    : g_seed_dir ? TOTK_UI("直接读取 App 附带的着色器，无需导入；开始预热","Reading the shaders bundled with the app in place, nothing to import; starting warm-up")
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
                    : g_seed_dir ? TOTK_UI("直接读取 App 附带的着色器，无需导入；开始预热","Reading the shaders bundled with the app in place, nothing to import; starting warm-up")
#endif
#endif
#endif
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
#endif
    });
    return g_dir;
}

#if defined(GAME_MVDK) || defined(GAME_WONDER)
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
    if (svc->in) return;
    pthread_mutex_lock(&g_svc_start_lock);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
static void service_start(void) {
    if (g_svc_in) return;
#else
#if defined(GAME_W3)
static void service_spawn(FILE **svc_in, FILE **svc_out) {
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
static void service_start(void) {
    if (g_svc_in) return;
#elif defined(GAME_SSBU)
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
    if (svc->in) return;
    pthread_mutex_lock(&g_svc_start_lock);
#elif defined(GAME_TMNT)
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
#if TARGET_OS_IPHONE && defined(TMNT_DEVICE_XLATE)
    (void)svc;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        const char *dm = getenv("TOTK_SHADER_DEBUGMODE");
        if (totk_xlate_init(totk_rt_dir().fileSystemRepresentation, DMSH_CHAIN,
                            dm && *dm ? atoi(dm) : 1))
            die("linked shader translator initialization failed");
        LOG("[shader] TMNT translator linked in app, cache %s", totk_rt_dir().UTF8String);
    });
    return;
#endif
    if (svc->in) return;
    pthread_mutex_lock(&g_svc_start_lock);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
static void service_start(void) {
    if (g_svc_in) return;
#else
static void service_spawn(FILE **svc_in, FILE **svc_out) {
#endif
#endif
#endif
#endif
    NSString *r = root_dir();
    int to[2], from[2];
    if (pipe(to) || pipe(from)) die("shader service pipes");
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, to[0], 0); posix_spawn_file_actions_adddup2(&fa, from[1], 1);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    posix_spawn_file_actions_adddup2(&fa, 2, 2);   // the same descriptor: only clears close-on-exec
    /* An empty signal mask: a child inherits the spawning thread's, and a GCD worker (bg_translate) blocks SIGCHLD among
       others. The .NET translator then never learns that its spirv-cross child exited and waits forever (2026-10-21). */
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); sigset_t none; sigemptyset(&none); posix_spawnattr_setsigmask(&sa, &none);
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    posix_spawn_file_actions_addclose(&fa, to[1]); posix_spawn_file_actions_addclose(&fa, from[0]);
#else
#if defined(GAME_W3)
    posix_spawn_file_actions_addclose(&fa, to[1]); posix_spawn_file_actions_addclose(&fa, from[0]);
    /* Only stdin / stdout (its own pipes) and stderr reach the service. Without this every worker inherited the earlier
       workers' pipe ends, so after the game exited each kept another's stdin open, never read EOF and lived on (35
       orphaned translators by 22 October 08:20, all holding Metal's shader cache open). */
    posix_spawn_file_actions_addinherit_np(&fa, 2);
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); sigset_t none; sigemptyset(&none); posix_spawnattr_setsigmask(&sa, &none);
    // From games/totk: a service started from a GCD thread would inherit its blocked SIGCHLD and wait for spirv-cross for ever
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    posix_spawn_file_actions_addclose(&fa, to[1]); posix_spawn_file_actions_addclose(&fa, from[0]);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    posix_spawn_file_actions_adddup2(&fa, 2, 2);   // the same descriptor: only clears close-on-exec
    /* An empty signal mask: a child inherits the spawning thread's, and a GCD worker (bg_translate) blocks SIGCHLD among
       others. The .NET translator then never learns that its spirv-cross child exited and waits forever (2026-10-21). */
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); sigset_t none; sigemptyset(&none); posix_spawnattr_setsigmask(&sa, &none);
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
#else
    posix_spawn_file_actions_addclose(&fa, to[1]); posix_spawn_file_actions_addclose(&fa, from[0]);
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
    /* Only stdin / stdout (its own pipes) and stderr reach the service. Without this every worker inherited the earlier
       workers' pipe ends, so after the game exited each kept another's stdin open, never read EOF and lived on (35
       orphaned translators by 22 October 08:20, all holding Metal's shader cache open). */
    posix_spawn_file_actions_addinherit_np(&fa, 2);
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT);
#else
    posix_spawnattr_t sa; posix_spawnattr_init(&sa); sigset_t none; sigemptyset(&none); posix_spawnattr_setsigmask(&sa, &none);
    // From games/totk: a service started from a GCD thread would inherit its blocked SIGCHLD and wait for spirv-cross for ever
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
#endif
#endif
#endif
#endif
#endif
    NSString *sc = [r stringByAppendingString:@"/build/spirv-cross/spirv-cross"];
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
    // The translator is the native program build/shader-service/totk_xlate (build_app.py / this game's packaging puts it
    // there). TOTK_SHADER_XLATE=<program> runs another build of that program instead (a trial translator, same arguments);
    // TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment. The Python + .NET service (scripts/shader_service.py)
    // is gone, so TOTK_SHADER_SERVICE takes only "native" (scripts still set it) and a missing program stops here.
#else
#if defined(GAME_W3)
    // The translator is the native program build/shader-service/totk_xlate (build_app.py / this game's packaging puts it
    // there). TOTK_SHADER_XLATE=<program> runs another build of that program instead (a trial translator, same arguments);
    // TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment. The Python + .NET service (scripts/shader_service.py)
    // is gone, so TOTK_SHADER_SERVICE takes only "native" (scripts still set it) and a missing program stops here.
#else
#if defined(GAME_TMNT)
    // The translator is the native program build/shader-service/totk_xlate. TOTK_SHADER_XLATE=<program> runs another build of
    // that program instead (a trial translator, same arguments); TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment.
    // The Python + .NET service was removed from every game (4eeecb39; tests/test_shader_service_native_only.py), so
    // TOTK_SHADER_SERVICE takes only "native" and a missing program stops here (as Tears of the Kingdom's copy, after PR #2125).
#else
    // The translator is the native program build/shader-service/totk_xlate (build_app.py / this game's packaging puts it
    // there). TOTK_SHADER_XLATE=<program> runs another build of that program instead (a trial translator, same arguments);
    // TOTK_SHADER_DEBUGMODE=0|1 reaches it through the environment. The Python + .NET service (scripts/shader_service.py)
    // is gone, so TOTK_SHADER_SERVICE takes only "native" (scripts still set it) and a missing program stops here.
#endif
#endif
#endif
    const char *xe = getenv("TOTK_SHADER_XLATE"), *want = getenv("TOTK_SHADER_SERVICE"), *dm = getenv("TOTK_SHADER_DEBUGMODE");
    if (want && *want && strcmp(want, "native")) die("TOTK_SHADER_SERVICE=%s: only the native translator exists (the Python service was removed); unset it", want);
    NSString *native = xe && *xe ? @(xe) : [r stringByAppendingString:@"/build/shader-service/totk_xlate"];
    if (access(native.fileSystemRepresentation, X_OK)) die("shader translator %s is missing (make shader-service, or build the app again)", native.UTF8String);
#if defined(GAME_LM3) || defined(GAME_ORI)
    /* The service inherits the spawning thread's signal mask and ignored signals. Started from a thread that blocks
       SIGCHLD (a GCD worker: LM3's background pre-translation), the .NET service never saw its spirv-cross child exit
       and waited on the zombie forever. Start it with an empty mask and default dispositions from any thread. */
    posix_spawnattr_t sa; posix_spawnattr_init(&sa);
    sigset_t none, all; sigemptyset(&none); sigfillset(&all);
    posix_spawnattr_setsigmask(&sa, &none); posix_spawnattr_setsigdefault(&sa, &all);
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
#endif
    pid_t pid;
    const char *argv[] = {native.UTF8String, "--service", "--spirv-cross", sc.UTF8String, "--out", totk_rt_dir().UTF8String,
                          "--chain", DMSH_CHAIN, NULL};
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    if (posix_spawn(&pid, argv[0], &fa, &sa, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    if (posix_spawn(&pid, argv[0], &fa, NULL, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#else
#if defined(GAME_W3)
    if (posix_spawn(&pid, argv[0], &fa, &sa, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    if (posix_spawn(&pid, argv[0], &fa, NULL, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (posix_spawn(&pid, argv[0], &fa, &sa, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    if (posix_spawn(&pid, argv[0], &fa, NULL, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#else
    if (posix_spawn(&pid, argv[0], &fa, &sa, (char *const *)argv, environ)) die("start shader service %s", argv[0]);
#endif
#endif
#endif
#endif
    if ((xe && *xe) || dm) LOG("[shader] translator %s, DebugMode %s", native.UTF8String, dm ? dm : "default");
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&sa);
#elif defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    posix_spawn_file_actions_destroy(&fa);
#else
#if defined(GAME_W3)
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&sa);
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    posix_spawn_file_actions_destroy(&fa);
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&sa);
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    posix_spawn_file_actions_destroy(&fa);
#else
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&sa);
#endif
#endif
#endif
#endif
    close(to[0]); close(from[1]);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    svc->in = fdopen(to[1], "w"); svc->out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!svc->in || !svc->out) die("shader service streams");
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    g_svc_in = fdopen(to[1], "w"); g_svc_out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!g_svc_in || !g_svc_out) die("shader service streams");
#else
#if defined(GAME_W3)
    *svc_in = fdopen(to[1], "w"); *svc_out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!*svc_in || !*svc_out) die("shader service streams");
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    g_svc_in = fdopen(to[1], "w"); g_svc_out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!g_svc_in || !g_svc_out) die("shader service streams");
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    svc->in = fdopen(to[1], "w"); svc->out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!svc->in || !svc->out) die("shader service streams");
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    g_svc_in = fdopen(to[1], "w"); g_svc_out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!g_svc_in || !g_svc_out) die("shader service streams");
#else
    *svc_in = fdopen(to[1], "w"); *svc_out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    if (!*svc_in || !*svc_out) die("shader service streams");
#endif
#endif
#endif
#endif
    LOG("[shader] runtime translation service started (pid %d, %s), cache %s", pid, native.UTF8String, totk_rt_dir().UTF8String);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    pthread_mutex_unlock(&g_svc_start_lock);
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    pthread_mutex_unlock(&g_svc_start_lock);
#endif
#endif
#endif
}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_W3)
static void service_start(void) { if (!g_svc_in) service_spawn(&g_svc_in, &g_svc_out); }

#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
static void service_start(void) { if (!g_svc_in) service_spawn(&g_svc_in, &g_svc_out); }

#endif
#endif
#endif
#endif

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
#if defined(GAME_MVDK) || defined(GAME_WONDER)
NSString *totk_rt_file(NSString *name) {
    NSString *dir = totk_rt_dir();
    return g_seed_dir && [g_seed_names containsObject:name] ? [g_seed_dir stringByAppendingPathComponent:name]
                                                             : [dir stringByAppendingPathComponent:name];
}
NSArray<NSString *> *totk_rt_list(void) {
    NSArray<NSString *> *cached = [NSFileManager.defaultManager contentsOfDirectoryAtPath:totk_rt_dir() error:nil] ?: @[];
    if (!g_seed_dir) return [cached sortedArrayUsingSelector:@selector(compare:)];
    NSMutableSet<NSString *> *all = [g_seed_names mutableCopy]; [all addObjectsFromArray:cached];
    return [all.allObjects sortedArrayUsingSelector:@selector(compare:)];
}
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_W3)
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
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
NSString *totk_rt_file(NSString *name) {
    NSString *dir = totk_rt_dir();
    return g_seed_dir && [g_seed_names containsObject:name] ? [g_seed_dir stringByAppendingPathComponent:name]
                                                             : [dir stringByAppendingPathComponent:name];
}
NSArray<NSString *> *totk_rt_list(void) {
    NSArray<NSString *> *cached = [NSFileManager.defaultManager contentsOfDirectoryAtPath:totk_rt_dir() error:nil] ?: @[];
    if (!g_seed_dir) return [cached sortedArrayUsingSelector:@selector(compare:)];
    NSMutableSet<NSString *> *all = [g_seed_names mutableCopy]; [all addObjectsFromArray:cached];
    return [all.allObjects sortedArrayUsingSelector:@selector(compare:)];
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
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
#endif
#endif
#endif
#endif
static NSString *index_path(NSString *shader) { return [totk_rt_dir() stringByAppendingFormat:@"/%@.variants", shader]; }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static NSMutableArray *variants_of(NSString *shader);
static NSArray *variants_file(NSString *path) {
    NSData *d = [NSData dataWithContentsOfFile:path];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    return [a isKindOfClass:[NSArray class]] ? a : @[];
}
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#else
#if defined(GAME_W3)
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
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static NSMutableArray *variants_of(NSString *shader);
static NSArray *variants_file(NSString *path) {
    NSData *d = [NSData dataWithContentsOfFile:path];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    return [a isKindOfClass:[NSArray class]] ? a : @[];
}
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
#else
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
#endif
#endif
#endif
#endif
static NSMutableArray *variants_of(NSString *shader) {
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    NSMutableArray *v = g_variants[shader];
    if (v) return v;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    v = [NSMutableArray arrayWithArray:variants_file(index_path(shader))];
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];
    if (g_seed_dir && [g_seed_names containsObject:seedIndex]) {   // the cache's own rows (fill packs) first, then the seed's
        NSMutableSet *known = [NSMutableSet set];
        for (NSDictionary *row in v) if ([row isKindOfClass:NSDictionary.class] && row[@"variant"]) [known addObject:row[@"variant"]];
        for (NSDictionary *row in variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]))
            if ([row isKindOfClass:NSDictionary.class] && row[@"variant"] && ![known containsObject:row[@"variant"]]) [v addObject:row];
    }
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    NSData *d = [NSData dataWithContentsOfFile:index_path(shader)];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    v = [NSMutableArray arrayWithArray:[a isKindOfClass:[NSArray class]] ? a : @[]];
#else
#if defined(GAME_W3)
    NSData *d = [NSData dataWithContentsOfFile:index_path(shader)];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    v = unique_variants([a isKindOfClass:NSArray.class] ? a : @[]);
    if ([a isKindOfClass:NSArray.class] && v.count != a.count)
        [[json_string(v) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];   // the seed read in place: its rows first
    if (g_seed_dir && [g_seed_names containsObject:seedIndex])
        v = [totk_variants_join(variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]), v) mutableCopy];
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_XC3)
    NSData *d = [NSData dataWithContentsOfFile:index_path(shader)];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
    v = [NSMutableArray arrayWithArray:[a isKindOfClass:[NSArray class]] ? a : @[]];
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    v = [NSMutableArray arrayWithArray:variants_file(index_path(shader))];
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];
    if (g_seed_dir && [g_seed_names containsObject:seedIndex]) {   // the cache's own rows (fill packs) first, then the seed's
        NSMutableSet *known = [NSMutableSet set];
        for (NSDictionary *row in v) if ([row isKindOfClass:NSDictionary.class] && row[@"variant"]) [known addObject:row[@"variant"]];
        for (NSDictionary *row in variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]))
            if ([row isKindOfClass:NSDictionary.class] && row[@"variant"] && ![known containsObject:row[@"variant"]]) [v addObject:row];
    }
#else
    NSData *d = [NSData dataWithContentsOfFile:index_path(shader)];
    NSArray *a = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
    v = [NSMutableArray arrayWithArray:[a isKindOfClass:[NSArray class]] ? a : @[]];
#else
    v = unique_variants([a isKindOfClass:NSArray.class] ? a : @[]);
    if ([a isKindOfClass:NSArray.class] && v.count != a.count)
        [[json_string(v) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    NSString *seedIndex = [shader stringByAppendingString:@".variants"];   // the seed read in place: its rows first
    if (g_seed_dir && [g_seed_names containsObject:seedIndex])
        v = [totk_variants_join(variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]), v) mutableCopy];
#endif
#endif
#endif
#endif
    g_variants[shader] = v;
    return v;
}
#if defined(GAME_MVDK)
/* Whether a variant translated with deps serves these answers. A texture slot whose kind the translator took from the
   sampling instruction records only whether a depth-format texture sits there: "*" (any other) or "*_depth"
   (Service.cs, docs/shader-variants.md). A vertex input the answers leave out is unbound: the replay feeds it a constant
   of the declared type (nvn_mtl.m pso_desc), so any variant serves it. prepare_shader_seed.py deps_match is the same. */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
#elif defined(GAME_WONDER)
/* Whether a variant translated with deps serves these answers. A texture slot whose kind the translator took from the
   sampling instruction records only whether a depth-format texture sits there: "*" (any other) or "*_depth"
   (Service.cs, docs/shader-variants.md). Vertex input and colour output types do not matter: the pipeline redeclares an
   input whose type differs from its bound format's (nvn_mtl.m vs_vin, 2026-10-25) and an output whose type differs from
   its render target's (fn_retype_outputs, 2026-10-26), and an unbound input gets a constant of the declared type
   (pso_desc), so any variant serves them. prepare_shader_seed.py deps_match is the same. */
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
/* Whether a variant translated with deps serves these answers. A texture slot whose kind the translator took from the
   sampling instruction records only whether a depth-format texture sits there: "*" (any other) or "*_depth"
   (Service.cs, docs/shader-variants.md). A vertex input the answers leave out is unbound: the replay feeds it a constant
   of the declared type (nvn_mtl.m pso_desc), so any variant serves it. prepare_shader_seed.py deps_match is the same. */
#endif
#endif
#endif
static int deps_match(NSDictionary *deps, NSDictionary *ans) {
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
    NSDictionary *defaults = @{@"tex": @"2d", @"img": @{}, @"attr": @"float", @"fout": @"float"};
#elif defined(GAME_WONDER)
    NSDictionary *defaults = @{@"tex": @"2d", @"img": @{}};
#else
#if defined(GAME_W3)
#else
#if defined(GAME_XC3)
    { id w = deps[@"tfb"], h = ans[@"tfb"]; if ((w || h) && ![w isEqual:h]) return 0; }   // transform feedback layout: exact, or neither has one
#endif
#endif
    NSDictionary *defaults = @{@"tex": @"2d", @"img": @{}, @"attr": @"float", @"fout": @"float"};
#endif
    for (NSString *kind in defaults) {
        NSDictionary *want = deps[kind], *have = ans[kind];
#if defined(GAME_MVDK)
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
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN)
        for (NSString *slot in want) { id h = have[slot] ?: defaults[kind]; if (![h isEqual:want[slot]]) return 0; }
#elif defined(GAME_WONDER)
        for (NSString *slot in want) {
            id w = want[slot], h = have[slot];
            if (!h) h = defaults[kind];
            if ([w isEqual:@"*"] || [w isEqual:@"*_depth"]) {
                if (![h isKindOfClass:NSString.class] || [h hasSuffix:@"_depth"] != [w isEqual:@"*_depth"]) return 0;
                continue;
            }
            if (![h isEqual:w]) return 0;
        }
#else
#if defined(GAME_W3)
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
#else
#if defined(GAME_OT0) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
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
#elif defined(GAME_PLA)
        for (NSString *slot in want) { id h = have[slot] ?: defaults[kind]; if (![h isEqual:want[slot]]) return 0; }
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_EOW) || defined(GAME_XCX)
        for (NSString *slot in want) { id h = have[slot] ?: defaults[kind]; if (![h isEqual:want[slot]]) return 0; }
#else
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
#endif
#endif
#endif
#endif
    }
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_WONDER)
#else
#if defined(GAME_W3)
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT)
    /* Q61: the alpha test ("<function>:<reference>", nvn_mtl.m alpha_answer) is translated into the fragment shader, so a
       variant serves only answers with the same one; a variant without it only answers without it. */
    id wa = deps[@"alpha"], ha = ans[@"alpha"];
    if ((wa || ha) && ![wa isEqual:ha]) return 0;
#endif
#endif
#endif
    return 1;
}

#if defined(GAME_MVDK)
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
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:totk_rt_file([found stringByAppendingString:@"_b.metal"])
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                         !totk_rt_msl_shared_ok(msl.UTF8String, need_shared))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            return nil;
        }
        [g_msl_checked addObject:found];
        return found;
    }
    return nil;
}
static NSString *stage_name(int stage) { return stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil; }
/* The translation request for these answers; the guest code is written to <variant>.code (the translator reads it there).
   code_out: the code is handed back instead, to be written by the job that translates it (rt_job_run): an atomic file
   write on the submit thread took 10-30 ms, 0.42 s of the long frames of a session that met 1,670 new variants. */
/* compute_shared.h: a compute kernel above 4 KiB of shared memory gets its own variant name (the size is in its request). */
static NSDictionary *shared_key(NSDictionary *answers, int stage, const uint8_t *control) {
    uint32_t sh = stage == 5 ? totk_rt_compute_shared_request(control) : 0;
    if (!sh) return answers;
    NSMutableDictionary *k = [answers mutableCopy]; k[@"shared"] = @(sh); return k;
}
static NSMutableDictionary *variant_request(NSString *shader, int stage, const uint8_t *control, const uint8_t *code,
                                            NSDictionary *answers, NSArray *local, NSData **code_out) {
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    if (!stage_name(stage)) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSData *ad = [json_string(shared_key(answers, stage, control)) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    NSData *bytes = [NSData dataWithBytes:code + skip length:c1t - skip];
    if (code_out) *code_out = bytes;
    else if (!dm_write_file(bytes, code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name(stage), @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    /* A fragment shader's early fragment tests: control byte +0x718 of the 0x880-byte sections (the NVN driver reads it as
       a fragment flag and the Switch tests depth before the shader). Breath of the Wild's shorter sections (the size word
       at +0x20 between 0x7cc and 0x880, as for the key) are not read. Same rule as prepare_shader_seed.py. */
    { uint32_t size; memcpy(&size, control + 0x20, 4);
      if (stage == 1 && !(size >= 0x7cc && size < 0x880) && (control[0x718] & 1)) rq[@"early_fragment_tests"] = @YES; }
    if (no_translator()) rq[@"code_hex"] = hex(code + skip, c1t - skip);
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
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:builtin]) return YES;
    return NO;
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only); any other is named as a build names a list row with its deps
   (totk_contrib_listed_name), which the row the same variant added to the contribution file makes. */
NSString *totk_rt_portable_variant(NSString *name) {
    if (name.length < 66 || ![name hasSuffix:@"_b"]) return name;
    NSString *variant = [name substringToIndex:name.length - 2], *shader = [variant substringToIndex:64];
    if ([variant isEqualToString:default_variant(shader)]) return name;
    pthread_mutex_lock(&g_rt_lock);
    NSDictionary *deps = nil;
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:variant]) { deps = v[@"deps"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    if (![deps isKindOfClass:NSDictionary.class]) return name;
    NSMutableDictionary *depth = [NSMutableDictionary dictionary];
    NSDictionary *tex = [deps[@"tex"] isKindOfClass:NSDictionary.class] ? deps[@"tex"] : @{};
    for (NSString *slot in tex) if ([tex[slot] isEqual:@"*_depth"]) depth[slot] = @"*_depth";
    if (depth.count && [variant isEqualToString:totk_contrib_listed_name(shader, @{@"tex": depth})]) return name;
    return [totk_contrib_listed_name(shader, deps) stringByAppendingString:@"_b"];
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
static void record_miss(NSString *shader, NSDictionary *rq, NSDictionary *answers) {   // g_rt_lock held
    NSString *variant = rq[@"variant"];
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if ([missed containsObject:variant]) return;
    [missed addObject:variant]; atomic_fetch_add(&g_missed, 1);
    [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
    if (contrib_wanted(shader, variant)) totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
    LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
        [rq[@"stage"] UTF8String], variant.UTF8String, (unsigned long)missed.count);
}
/* One request through a translator service; the reflection of the new variant. */
static NSDictionary *translate(rt_svc *svc, NSDictionary *rq, uint64_t started) {
    NSString *variant = rq[@"variant"]; const char *stage = [rq[@"stage"] UTF8String];
    service_start(svc);
    fprintf(svc->in, "%s\n", json_string(rq).UTF8String); fflush(svc->in);
    char line[2048];
    if (!fgets(line, sizeof line, svc->out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(svc->out));
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    return refl;
}
/* A translated variant into the shader's index, the counters and the contribution file (g_rt_lock held). */
static void variant_record(NSString *shader, NSDictionary *rq, NSDictionary *refl, BOOL existed, uint64_t started, uint64_t queued) {   // queued: 0, or when a background job was queued
    NSString *variant = rq[@"variant"];
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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
#define RT_BG_DEFAULT 4   // 2 left draws waiting to be shown for 13-15 s after flying into an area; 4 halved the skipped draws (2026-10-22)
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
    if (!n) { const char *e = getenv("TOTK_RT_URGENT_WORKERS"); n = e ? atoi(e) : 4; n = n < 1 ? 1 : n > RT_URGENT_MAX ? RT_URGENT_MAX : n; }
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
    if (g_rt_ready_hook) g_rt_ready_hook(rq[@"variant"], stage);   // the Metal library too, off the submit thread
    pthread_mutex_lock(&g_rt_lock);
    variant_record(shader, rq, refl, existed, started, queued);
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
void totk_rt_urgent_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_rt_urgent_n); *ns = atomic_load(&g_rt_urgent_ns); }

/* What the submit thread spends on translation itself (may_defer 0): waiting for a job already running
   elsewhere, and translating on the spot. Per-frame differences go to the frame TSV (hle_nvn.c @xl_wait_ms / @xl_sync_ms). */
static _Atomic uint64_t g_rt_wait_n, g_rt_wait_ns, g_rt_sync_n, g_rt_sync_ns;
void totk_rt_submit_stats(uint64_t *wait_n, uint64_t *wait_ns, uint64_t *sync_n, uint64_t *sync_ns) {
    *wait_n = atomic_load(&g_rt_wait_n); *wait_ns = atomic_load(&g_rt_wait_ns); *sync_n = atomic_load(&g_rt_sync_n); *sync_ns = atomic_load(&g_rt_sync_ns);
}

NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    // Called for the game's actual shader bytes, including when a prepared
    // variant already exists. Old cache files alone never become observed keys.
    totk_shader_observed_note(observed_keys_state(), shader);
    NSString *found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0);
    for (NSMutableArray *job; !found && !may_defer && (job = g_rt_pending[shader]); found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0)) {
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
    if (found || g_rt_pending[shader]) { pthread_mutex_unlock(&g_rt_lock); return found; }
    NSData *code_bytes = nil;   // written by the job when it is not translated here
    NSMutableDictionary *rq = variant_request(shader, stage, control, code, answers, local, may_defer && !no_translator() ? &code_bytes : NULL);
    if (no_translator()) { record_miss(shader, rq, answers); pthread_mutex_unlock(&g_rt_lock); return nil; }
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", rq[@"variant"]]];   // a re-translation of a broken variant is not a new one
    if (may_defer == 2) { urgent_translate(shader, rt_job_new(shader, stage, rq, existed, code_bytes)); pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (may_defer) { bg_translate(shader, stage, rq, existed, code_bytes); pthread_mutex_unlock(&g_rt_lock); return nil; }
    uint64_t s0 = dm_wait_stats_enabled() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
    variant_record(shader, rq, translate(&g_svc, rq, started), existed, started, 0);
    if (s0) { atomic_fetch_add(&g_rt_sync_n, 1); atomic_fetch_add(&g_rt_sync_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - s0); }
    pthread_mutex_unlock(&g_rt_lock);
    return rq[@"variant"];
}

NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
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
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { found = v[@"variant"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    return found;
}
void totk_rt_probe_index(NSString *shader, NSArray<NSDictionary *> *rows) {   // probe-gfx: a variant index without cache files
    pthread_mutex_lock(&g_rt_lock);
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    g_variants[shader] = rows ? [rows mutableCopy] : nil;
    pthread_mutex_unlock(&g_rt_lock);
}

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
#elif defined(GAME_LM3)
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
static __thread int g_rt_soft;   /* background pre-translation: a failed translation is logged and skipped, not fatal */
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, totk_rt_compute_shared_request(control))))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *skey = [answers mutableCopy]; if (stage == 5 && totk_rt_compute_shared_request(control)) skey[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h: its own variant name
    NSData *ad = [json_string(skey) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    NSString *rqs = json_string(rq); static int trace = -1; if (trace < 0) trace = getenv("LM3_RT_TRACE") != NULL;
    if (trace) { LOG("[rt-trace] send %s soft=%d len=%lu nil=%d", variant.UTF8String, g_rt_soft, (unsigned long)rqs.length, rqs == nil); }
    fprintf(g_svc_in, "%s\n", rqs.UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
    if (trace) LOG("[rt-trace] reply %.200s", line);
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        if (g_rt_soft) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage_name.UTF8String, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}

/* Pre-translation at program creation (Luigi's Mansion 3 creates all of its ~5,000 programs while loading, long before it
   draws with them). Each new program stage is translated in the background for the default bind state (2D textures,
   float attributes and outputs), as prepare_shader_seed.py does for TOTK's RomFS (upstream PR #146 for every shader).
   A variant records the bindings it really depends on, so a draw whose state matches reuses it; the start-up warm-up
   compiles the translated variants to Metal on the next launch. A failed pre-translation is only logged.
   The key is prog_get's: SHA-256 of the 0x880-byte control section and the code length at control+0x704. */
void totk_rt_pretranslate(const uint8_t *control, const uint8_t *code) {
    if (!control || !code) return;
    uint32_t len = 0, stage = 0; memcpy(&len, control + 0x704, 4); memcpy(&stage, control + 0x714, 4);
    if (!len || len > 16u << 20 || (stage != 0 && stage != 1 && stage != 5)) return;
    uint8_t md[32]; CC_SHA256_CTX ctx; CC_SHA256_Init(&ctx); CC_SHA256_Update(&ctx, control, 0x880); CC_SHA256_Update(&ctx, code, len); CC_SHA256_Final(md, &ctx);
    NSString *key = hex(md, 32);
    static NSMutableSet *queued; static dispatch_queue_t q; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static _Atomic uint64_t done, failed;
    pthread_mutex_lock(&mu);
    if (!queued) { queued = [NSMutableSet set]; q = dispatch_queue_create("lm3.pretranslate", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0)); }
    BOOL fresh = ![queued containsObject:key]; if (fresh) [queued addObject:key];
    pthread_mutex_unlock(&mu);
    if (!fresh) return;
    NSData *ctl = [NSData dataWithBytes:control length:0x880], *cd = [NSData dataWithBytes:code length:len];
    dispatch_async(q, ^{ @autoreleasepool {
        while (dm_nvn_frame_count() < 120) usleep(100000);   /* after the game's start-up translations and warm-up */
        const uint8_t *c = ctl.bytes; NSArray *local = nil;
        if (stage == 5) { uint32_t l[3]; memcpy(l, c + 0x748, 12); if (!l[0] || !l[1] || !l[2] || (uint64_t)l[0] * l[1] * l[2] > 1024) return; local = @[@(l[0]), @(l[1]), @(l[2])]; }
        g_rt_soft = 1;
        NSString *v = totk_rt_variant(key, (int)stage, c, cd.bytes, @{@"tex": @{}, @"img": @{}, @"attr": @{}, @"fout": @{}}, local);
        g_rt_soft = 0;
        uint64_t n = atomic_fetch_add(&done, 1) + 1; if (!v) atomic_fetch_add(&failed, 1);
        if ((n & (n - 1)) == 0 || n % 500 == 0) LOG("[shader] pre-translated %llu program stages at creation (%llu failed)", (unsigned long long)n, (unsigned long long)atomic_load(&failed));
    } });
}
#elif defined(GAME_ORI)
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
static __thread int g_rt_soft;   /* background pre-translation: a failed translation is logged and skipped, not fatal */
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    /* Compute shared memory size in bytes: control+0x754, non-zero exactly in the kernels that use STS/LDS (Ori and the
       Blind Forest's light blur: 0x800..0x2400). The translator sized shared memory 0 without it, so each thread group's
       tile read garbage at its edges (horizontal light bands). It names the variant, so old translations are not reused. */
    uint32_t shared = 0; if (stage == 5) memcpy(&shared, control + 0x754, 4);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        if (shared && ![v[@"shared"] isEqual:@(shared)]) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"])) {
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    NSDictionary *named = answers; if (shared) { NSMutableDictionary *m = [answers mutableCopy]; m[@"shared"] = @(shared); named = m; }
    uint8_t md[32]; NSData *ad = [json_string(named) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (shared) rq[@"shared"] = @(shared);
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    NSString *rqs = json_string(rq); static int trace = -1; if (trace < 0) trace = getenv("LM3_RT_TRACE") != NULL;
    if (trace) { LOG("[rt-trace] send %s soft=%d len=%lu nil=%d", variant.UTF8String, g_rt_soft, (unsigned long)rqs.length, rqs == nil); }
    fprintf(g_svc_in, "%s\n", rqs.UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
    if (trace) LOG("[rt-trace] reply %.200s", line);
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        if (g_rt_soft) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage_name.UTF8String, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    [vs addObject:shared ? @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}, @"shared": @(shared)} : @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}

/* Pre-translation at program creation (Luigi's Mansion 3 creates all of its ~5,000 programs while loading, long before it
   draws with them). Each new program stage is translated in the background for the default bind state (2D textures,
   float attributes and outputs), as prepare_shader_seed.py does for TOTK's RomFS (upstream PR #146 for every shader).
   A variant records the bindings it really depends on, so a draw whose state matches reuses it; the start-up warm-up
   compiles the translated variants to Metal on the next launch. A failed pre-translation is only logged.
   The key is prog_get's: SHA-256 of the 0x880-byte control section and the code length at control+0x704. */
void totk_rt_pretranslate(const uint8_t *control, const uint8_t *code) {
    if (!control || !code) return;
    uint32_t len = 0, stage = 0; memcpy(&len, control + 0x704, 4); memcpy(&stage, control + 0x714, 4);
    if (!len || len > 16u << 20 || (stage != 0 && stage != 1 && stage != 5)) return;
    uint8_t md[32]; CC_SHA256_CTX ctx; CC_SHA256_Init(&ctx); CC_SHA256_Update(&ctx, control, 0x880); CC_SHA256_Update(&ctx, code, len); CC_SHA256_Final(md, &ctx);
    NSString *key = hex(md, 32);
    static NSMutableSet *queued; static dispatch_queue_t q; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static _Atomic uint64_t done, failed;
    pthread_mutex_lock(&mu);
    if (!queued) { queued = [NSMutableSet set]; q = dispatch_queue_create("lm3.pretranslate", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0)); }
    BOOL fresh = ![queued containsObject:key]; if (fresh) [queued addObject:key];
    pthread_mutex_unlock(&mu);
    if (!fresh) return;
    NSData *ctl = [NSData dataWithBytes:control length:0x880], *cd = [NSData dataWithBytes:code length:len];
    dispatch_async(q, ^{ @autoreleasepool {
        while (dm_nvn_frame_count() < 120) usleep(100000);   /* after the game's start-up translations and warm-up */
        const uint8_t *c = ctl.bytes; NSArray *local = nil;
        if (stage == 5) { uint32_t l[3]; memcpy(l, c + 0x748, 12); if (!l[0] || !l[1] || !l[2] || (uint64_t)l[0] * l[1] * l[2] > 1024) return; local = @[@(l[0]), @(l[1]), @(l[2])]; }
        g_rt_soft = 1;
        NSString *v = totk_rt_variant(key, (int)stage, c, cd.bytes, @{@"tex": @{}, @"img": @{}, @"attr": @{}, @"fout": @{}}, local);
        g_rt_soft = 0;
        uint64_t n = atomic_fetch_add(&done, 1) + 1; if (!v) atomic_fetch_add(&failed, 1);
        if ((n & (n - 1)) == 0 || n % 500 == 0) LOG("[shader] pre-translated %llu program stages at creation (%llu failed)", (unsigned long long)n, (unsigned long long)atomic_load(&failed));
    } });
}
#elif defined(GAME_TOMODACHI)
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    /* NVN compute shared-memory bytes (Ori upstream PR #693). Keep it in
       variant identity so an older zero-sized translation cannot be reused. */
    uint32_t shared = 0;
    if (stage == 5) memcpy(&shared, control + 0x754, sizeof shared);
    if (stage == 5 && getenv("TOTK_COMPUTE_SHARED_LOG")) {
        static NSMutableSet *seen;
        if (!seen) seen = [NSMutableSet set];
        if (![seen containsObject:shader]) {
            [seen addObject:shader];
            LOG("[compute-shared] shader=%s bytes=%u local=%s", shader.UTF8String, shared, local.description.UTF8String);
        }
    }
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        if (shared && ![v[@"shared"] isEqual:@(shared)]) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        /* Old bindless translations clamp every user-buffer lookup to entry 31.
           Regenerate only variants containing those resource arrays; ordinary
           shaders retain their cache. The translator now covers all 64 KiB. */
        BOOL short_handles = NO;
        if (!checked && msl) for (NSString *line in [msl componentsSeparatedByString:@"\n"])
            if (([line containsString:@"array<texture"] || [line containsString:@"array<sampler"])
                && [line containsString:@", 32>"]) { short_handles = YES; break; }
        if (!checked && (!msl || short_handles || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"])) {
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSDictionary *named = answers;
    if (shared) { NSMutableDictionary *m = [answers mutableCopy]; m[@"shared"] = @(shared); named = m; }
    NSData *ad = [json_string(named) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (shared) rq[@"shared"] = @(shared);
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
#if TARGET_OS_IPHONE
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
        LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
            stage_name.UTF8String, variant.UTF8String, (unsigned long)missed.count);
    }
    pthread_mutex_unlock(&g_rt_lock);
    return nil;
#endif
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
    [vs addObject:shared ? @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}, @"shared": @(shared)} : @{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
    [g_msl_checked addObject:variant];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    g_translated++;
    if (!existed) { atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }   // discovered, translated, in the cache
    if (getenv("TOTK_SURVEY_SHADER_LOG")) LOG("[survey-shader] frame %llu translated %s %s in %.2f ms%s",
        (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
        (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6,
        [refl[@"softfloat64"] boolValue] ? " (FP64 fallback)" : "");
    if (g_translated <= 8 || g_translated % 100 == 0) LOG("[shader] translated %llu: %s %s", (unsigned long long)g_translated, stage_name.UTF8String, variant.UTF8String);
    pthread_mutex_unlock(&g_rt_lock);
    return variant;
}

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_UNICORN)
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
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, totk_rt_compute_shared_request(control))))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *skey = [answers mutableCopy]; if (stage == 5 && totk_rt_compute_shared_request(control)) skey[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h: its own variant name
    NSData *ad = [json_string(skey) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_WONDER)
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
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:totk_rt_file([found stringByAppendingString:@"_b.metal"])
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                         !totk_rt_msl_shared_ok(msl.UTF8String, need_shared))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            return nil;
        }
        [g_msl_checked addObject:found];
        return found;
    }
    return nil;
}
static NSString *stage_name(int stage) { return stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil; }
/* The translation request for these answers; the guest code is written to <variant>.code (the translator reads it there).
   code_out: the code is handed back instead, to be written by the job that translates it (rt_job_run): an atomic file
   write on the submit thread took 10-30 ms, 0.42 s of the long frames of a session that met 1,670 new variants. */
/* compute_shared.h: a compute kernel above 4 KiB of shared memory gets its own variant name (the size is in its request). */
static NSDictionary *shared_key(NSDictionary *answers, int stage, const uint8_t *control) {
    uint32_t sh = stage == 5 ? totk_rt_compute_shared_request(control) : 0;
    if (!sh) return answers;
    NSMutableDictionary *k = [answers mutableCopy]; k[@"shared"] = @(sh); return k;
}
static NSMutableDictionary *variant_request(NSString *shader, int stage, const uint8_t *control, const uint8_t *code,
                                            NSDictionary *answers, NSArray *local, NSData **code_out) {
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    if (!stage_name(stage)) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSData *ad = [json_string(shared_key(answers, stage, control)) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    NSData *bytes = [NSData dataWithBytes:code + skip length:c1t - skip];
    if (code_out) *code_out = bytes;
    else if (!dm_write_file(bytes, code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name(stage), @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    /* A fragment shader's early fragment tests: control byte +0x718 of the 0x880-byte sections (the NVN driver reads it as
       a fragment flag and the Switch tests depth before the shader). Breath of the Wild's shorter sections (the size word
       at +0x20 between 0x7cc and 0x880, as for the key) are not read. Same rule as prepare_shader_seed.py. */
    { uint32_t size; memcpy(&size, control + 0x20, 4);
      if (stage == 1 && !(size >= 0x7cc && size < 0x880) && (control[0x718] & 1)) rq[@"early_fragment_tests"] = @YES; }
    if (no_translator()) rq[@"code_hex"] = hex(code + skip, c1t - skip);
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
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:builtin]) return YES;
    return NO;
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only); any other is named as a build names a list row with its deps
   (totk_contrib_listed_name), which the row the same variant added to the contribution file makes. */
NSString *totk_rt_portable_variant(NSString *name) {
    if (name.length < 66 || ![name hasSuffix:@"_b"]) return name;
    NSString *variant = [name substringToIndex:name.length - 2], *shader = [variant substringToIndex:64];
    if ([variant isEqualToString:default_variant(shader)]) return name;
    pthread_mutex_lock(&g_rt_lock);
    NSDictionary *deps = nil;
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:variant]) { deps = v[@"deps"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    if (![deps isKindOfClass:NSDictionary.class]) return name;
    NSMutableDictionary *depth = [NSMutableDictionary dictionary];
    NSDictionary *tex = [deps[@"tex"] isKindOfClass:NSDictionary.class] ? deps[@"tex"] : @{};
    for (NSString *slot in tex) if ([tex[slot] isEqual:@"*_depth"]) depth[slot] = @"*_depth";
    if (depth.count && [variant isEqualToString:totk_contrib_listed_name(shader, @{@"tex": depth})]) return name;
    return [totk_contrib_listed_name(shader, deps) stringByAppendingString:@"_b"];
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
static void record_miss(NSString *shader, NSDictionary *rq, NSDictionary *answers) {   // g_rt_lock held
    NSString *variant = rq[@"variant"];
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if ([missed containsObject:variant]) return;
    [missed addObject:variant]; atomic_fetch_add(&g_missed, 1);
    [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
    if (contrib_wanted(shader, variant)) totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
    LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
        [rq[@"stage"] UTF8String], variant.UTF8String, (unsigned long)missed.count);
}
/* One request through a translator service; the reflection of the new variant. */
static NSDictionary *translate(rt_svc *svc, NSDictionary *rq, uint64_t started) {
    NSString *variant = rq[@"variant"]; const char *stage = [rq[@"stage"] UTF8String];
    service_start(svc);
    fprintf(svc->in, "%s\n", json_string(rq).UTF8String); fflush(svc->in);
    char line[2048];
    if (!fgets(line, sizeof line, svc->out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(svc->out));
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage, [[reply[@"error"] description] UTF8String]);
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    return refl;
}
/* A translated variant into the shader's index, the counters and the contribution file (g_rt_lock held). */
static void variant_record(NSString *shader, NSDictionary *rq, NSDictionary *refl, BOOL existed, uint64_t started, uint64_t queued) {   // queued: 0, or when a background job was queued
    NSString *variant = rq[@"variant"];
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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
#define RT_BG_DEFAULT 4   // 2 left draws waiting to be shown for 13-15 s after flying into an area; 4 halved the skipped draws (2026-10-22)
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
    if (!n) { const char *e = getenv("TOTK_RT_URGENT_WORKERS"); n = e ? atoi(e) : 4; n = n < 1 ? 1 : n > RT_URGENT_MAX ? RT_URGENT_MAX : n; }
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
    if (g_rt_ready_hook) g_rt_ready_hook(rq[@"variant"], stage);   // the Metal library too, off the submit thread
    pthread_mutex_lock(&g_rt_lock);
    variant_record(shader, rq, refl, existed, started, queued);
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
void totk_rt_urgent_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_rt_urgent_n); *ns = atomic_load(&g_rt_urgent_ns); }

/* What the submit thread spends on translation itself (may_defer 0): waiting for a job already running
   elsewhere, and translating on the spot. Per-frame differences go to the frame TSV (hle_nvn.c @xl_wait_ms / @xl_sync_ms). */
static _Atomic uint64_t g_rt_wait_n, g_rt_wait_ns, g_rt_sync_n, g_rt_sync_ns;
void totk_rt_submit_stats(uint64_t *wait_n, uint64_t *wait_ns, uint64_t *sync_n, uint64_t *sync_ns) {
    *wait_n = atomic_load(&g_rt_wait_n); *wait_ns = atomic_load(&g_rt_wait_ns); *sync_n = atomic_load(&g_rt_sync_n); *sync_ns = atomic_load(&g_rt_sync_ns);
}

NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    // Called for the game's actual shader bytes, including when a prepared
    // variant already exists. Old cache files alone never become observed keys.
    totk_shader_observed_note(observed_keys_state(), shader);
    NSString *found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0);
    for (NSMutableArray *job; !found && !may_defer && (job = g_rt_pending[shader]); found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0)) {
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
    if (found || g_rt_pending[shader]) { pthread_mutex_unlock(&g_rt_lock); return found; }
    NSData *code_bytes = nil;   // written by the job when it is not translated here
    NSMutableDictionary *rq = variant_request(shader, stage, control, code, answers, local, may_defer && !no_translator() ? &code_bytes : NULL);
    if (no_translator()) { record_miss(shader, rq, answers); pthread_mutex_unlock(&g_rt_lock); return nil; }
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", rq[@"variant"]]];   // a re-translation of a broken variant is not a new one
    if (may_defer == 2) { urgent_translate(shader, rt_job_new(shader, stage, rq, existed, code_bytes)); pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (may_defer) { bg_translate(shader, stage, rq, existed, code_bytes); pthread_mutex_unlock(&g_rt_lock); return nil; }
    uint64_t s0 = dm_wait_stats_enabled() ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
    variant_record(shader, rq, translate(&g_svc, rq, started), existed, started, 0);
    if (s0) { atomic_fetch_add(&g_rt_sync_n, 1); atomic_fetch_add(&g_rt_sync_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - s0); }
    pthread_mutex_unlock(&g_rt_lock);
    return rq[@"variant"];
}

NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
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
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { found = v[@"variant"]; break; }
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
#else
#if defined(GAME_W3)
/* No translator: the iPhone / iPad, or TOTK_SHADER_NO_TRANSLATE=1 on the Mac (tests: what a device with only the prepared
   shaders would skip, with the same miss records and skipped draws). */
#else
#if defined(GAME_TMNT)
/* A device with the linked NativeAOT translator can generate missing variants
   in-process. Other iOS builds retain the request-and-fill fallback. */
#else
/* No translator: the iPhone / iPad, or TOTK_SHADER_NO_TRANSLATE=1 on the Mac (tests: what a device with only the prepared
   shaders would skip, with the same miss records and skipped draws). */
#endif
#endif
static int no_translator(void) {
#if defined(GAME_W3)
#if TARGET_OS_IPHONE
    return 1;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_NO_TRANSLATE"); v = e && !strcmp(e, "1"); }
    return v;
#endif
#else
#if defined(GAME_TMNT)
#if TARGET_OS_IPHONE && !defined(TMNT_DEVICE_XLATE)
    return 1;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_NO_TRANSLATE"); v = e && !strcmp(e, "1"); }
    return v;
#endif
#else
#if TARGET_OS_IPHONE
    return 1;
#else
    static int v = -1;
    if (v < 0) { const char *e = getenv("TOTK_SHADER_NO_TRANSLATE"); v = e && !strcmp(e, "1"); }
    return v;
#endif
#endif
#endif
}
#if defined(GAME_W3)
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
        if (!fgets(line, sizeof line, out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(out));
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
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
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
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
#else
#if defined(GAME_OT0)
int totk_rt_fix_bindless(NSString *base) {
    NSString *mp = [base stringByAppendingString:@".metal"], *jp = [base stringByAppendingString:@".json"];
    NSString *msl = [NSString stringWithContentsOfFile:mp encoding:NSUTF8StringEncoding error:nil];
    if (!msl || ![msl containsString:@"_cb0_"] || ![msl containsString:@"array<"]) return 0;
    NSData *jd = [NSData dataWithContentsOfFile:jp];
    NSMutableDictionary *j = jd ? [NSJSONSerialization JSONObjectWithData:jd options:NSJSONReadingMutableContainers error:nil] : nil;
    if (![j isKindOfClass:[NSMutableDictionary class]] || ![j[@"bindings"] isKindOfClass:[NSArray class]]) return 0;
    if (j[@"bindless_slots"]) {
        int changed = 0;
        for (NSMutableDictionary *b in j[@"bindings"]) {
            NSString *name = b[@"msl_name"], *type = b[@"msl_type"];
            if (![name containsString:@"_cb0_"] || ![name containsString:@"["]) continue;
            NSString *kind = [type isEqualToString:@"sampler"] ? @"samp" : [type hasPrefix:@"texture_buffer"] ? @"tbuf" : @"tex";
            if (![b[@"kind"] isEqual:kind]) { b[@"kind"] = kind; changed = 1; }
        }
        if (!changed) return 0;
        NSData *jo = [NSJSONSerialization dataWithJSONObject:j options:NSJSONWritingPrettyPrinted error:nil];
        if (!dm_write_file(jo, jp)) die("bindless fix: cannot write %s: %s", jp.UTF8String, dm_file_why());
        return 1;
    }
    NSRegularExpression *decl = [NSRegularExpression regularExpressionWithPattern:@"array<((?:texture\\w*<[^>]*>)|sampler), (\\d+)> ([vfc]p_(?:t|tb|s)_cb0_[0-9A-Fa-f]+) \\[\\[id\\((\\d+)\\)\\]\\];" options:0 error:nil];
    NSArray<NSTextCheckingResult *> *decls = [decl matchesInString:msl options:0 range:NSMakeRange(0, msl.length)];
    if (!decls.count) return 0;
    NSRegularExpression *rd = [NSRegularExpression regularExpressionWithPattern:@"[vfc]p_c2\\)\\._m0\\[(\\d+)\\]" options:0 error:nil];
    for (NSTextCheckingResult *r in [rd matchesInString:msl options:0 range:NSMakeRange(0, msl.length)]) {
        unsigned off = (unsigned)[[msl substringWithRange:[r rangeAtIndex:1]] intValue] * 16;
        if (off < 0x160) return 0;
    }
    NSMutableDictionary<NSString *, NSTextCheckingResult *> *arrays = [NSMutableDictionary dictionary];
    for (NSTextCheckingResult *r in decls) arrays[[msl substringWithRange:[r rangeAtIndex:3]]] = r;
    NSMutableArray *bindings = [NSMutableArray array]; int expanded = 0;
    for (NSMutableDictionary *b in j[@"bindings"]) {
        NSTextCheckingResult *r = arrays[b[@"msl_name"]];
        if (!r) { [bindings addObject:b]; continue; }
        NSString *type = [msl substringWithRange:[r rangeAtIndex:1]];
        int n = [[msl substringWithRange:[r rangeAtIndex:2]] intValue], id0 = [[msl substringWithRange:[r rangeAtIndex:4]] intValue];
        if (n <= 0 || n > 32 || [b[@"arg_id"] intValue] != id0) return 0;
        for (int i = 0; i < n; i++) {
            NSMutableDictionary *e = [b mutableCopy];
            e[@"msl_name"] = [NSString stringWithFormat:@"%@[%d]", b[@"msl_name"], i]; e[@"msl_type"] = type; e[@"arg_id"] = @(id0 + i); e[@"reg"] = @(i);
            e[@"kind"] = [type isEqualToString:@"sampler"] ? @"samp" : [type hasPrefix:@"texture_buffer"] ? @"tbuf" : @"tex";
            [bindings addObject:e];
        }
        expanded++;
    }
    if (expanded != (int)decls.count) return 0;
    j[@"bindings"] = bindings; j[@"bindless_slots"] = @YES;
    NSData *jo = [NSJSONSerialization dataWithJSONObject:j options:NSJSONWritingPrettyPrinted error:nil];
    if (!dm_write_file(jo, jp)) die("bindless fix: cannot write %s: %s", jp.UTF8String, dm_file_why());
    LOG("[shader] bindless arrays bound by slot (handles in c2 are slot numbers for this shader): %s", base.lastPathComponent.UTF8String);
    return 1;
}
static pthread_mutex_t g_svc_lock = PTHREAD_MUTEX_INITIALIZER;
static dispatch_queue_t rt_queue(void) {
    static dispatch_queue_t queue; static dispatch_once_t once;
    dispatch_once(&once, ^{ queue = dispatch_queue_create("shader-translation", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INITIATED, 0)); });
    return queue;
}
static dispatch_semaphore_t rt_slots(void) {
    static dispatch_semaphore_t slots; static dispatch_once_t once;
    dispatch_once(&once, ^{
        long n = (long)NSProcessInfo.processInfo.activeProcessorCount / 2;
        const char *e = getenv("OT0_SHADER_THREADS"); if (e && atoi(e) > 0) n = atoi(e);
        if (n < 2) n = 2;
        slots = dispatch_semaphore_create(n);
        LOG("[shader] background shader builds run %ld at a time", n);
    });
    return slots;
}
static NSMutableSet<NSString *> *g_rt_spec;
static pthread_cond_t g_rt_cond = PTHREAD_COND_INITIALIZER;
static int g_rt_async_allowed = 1;
void totk_rt_set_async_allowed(int allowed) { g_rt_async_allowed = allowed; }
static NSMutableSet<NSString *> *g_rt_pending;
static _Atomic uint64_t g_rt_ready_gen = 1;
static void (*g_rt_ready_hook)(NSString *variant, int stage);
void totk_rt_set_ready_hook(void (*hook)(NSString *variant, int stage)) { g_rt_ready_hook = hook; }
uint64_t totk_rt_ready_gen(void) { return atomic_load(&g_rt_ready_gen); }
int totk_rt_async_on(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("TOTK_ASYNC_SHADERS");
        v = !(e && !strcmp(e, "0")) && !no_translator();
        LOG("[shader] new graphics shaders are %s", v ? "translated and compiled in the background; their draws are skipped until ready (TOTK_ASYNC_SHADERS=0 waits instead)" : "translated and compiled while the frame waits");
    }
    return v;
}
static NSString *rt_translate(NSDictionary *rq, NSString *shader, NSString *variant, NSString *stage_name, uint64_t started, int fatal) {
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];
    pthread_mutex_lock(&g_svc_lock);
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
    pthread_mutex_unlock(&g_svc_lock);
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue] && !fatal) {
        LOG("[shader] early build of %s %s failed; it is translated when first used instead", stage_name.UTF8String, variant.UTF8String);
        return nil;
    }
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage_name.UTF8String, [[reply[@"error"] description] UTF8String]);
    }
    totk_rt_fix_bindless([totk_rt_dir() stringByAppendingFormat:@"/%@_b", variant]);
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]] && !fatal) return nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
    if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
    [g_msl_checked addObject:variant];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    g_translated++;
    uint64_t translated = g_translated;
    if (!existed) totk_contrib_add(shader, refl[@"deps"] ?: @{});
    pthread_mutex_unlock(&g_rt_lock);
    if (!existed) { atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
    if (getenv("TOTK_SURVEY_SHADER_LOG")) LOG("[survey-shader] frame %llu translated %s %s in %.2f ms%s",
        (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
        (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6,
        [refl[@"softfloat64"] boolValue] ? " (FP64 fallback)" : "");
    if (translated <= 8 || translated % 100 == 0) LOG("[shader] translated %llu: %s %s", (unsigned long long)translated, stage_name.UTF8String, variant.UTF8String);
    return variant;
}
static NSMutableDictionary *rt_request(NSString *shader, NSString *variant, NSString *stage_name, int stage, const uint8_t *control, const uint8_t *code, uint32_t c1o, uint32_t c1t, NSDictionary *answers, NSArray *local) {
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5) { uint32_t shared; memcpy(&shared, control + 0x754, 4); if (shared) rq[@"shared"] = @(shared); }
    { uint32_t size; memcpy(&size, control + 0x20, 4); if (stage == 1 && !(size >= 0x7cc && size < 0x880) && (control[0x718] & 1)) rq[@"early_fragment_tests"] = @YES; }
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;
    return rq;
}
static void rt_background(NSDictionary *job, NSString *shader, NSString *variant, NSString *stage_name, int stage, uint64_t started, int spec) {
    dispatch_async(rt_queue(), ^{ @autoreleasepool {
        dispatch_semaphore_wait(rt_slots(), DISPATCH_TIME_FOREVER);
        NSString *done = rt_translate(job, shader, variant, stage_name, started, !spec);
        if (done && g_rt_ready_hook) g_rt_ready_hook(variant, stage);
        dispatch_semaphore_signal(rt_slots());
        pthread_mutex_lock(&g_rt_lock);
        [g_rt_pending removeObject:variant];
        if (spec) [g_rt_spec removeObject:shader];
        pthread_cond_broadcast(&g_rt_cond);
        pthread_mutex_unlock(&g_rt_lock);
        atomic_fetch_add(&g_rt_ready_gen, 1);
    } });
}
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if ([g_rt_pending containsObject:found]) {
            if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
            while ([g_rt_pending containsObject:found]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
            pthread_mutex_unlock(&g_rt_lock);
            return totk_rt_variant(shader, stage, control, code, answers, local);
        }
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"])) {
            [vs removeObjectAtIndex:i];
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) {
        if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        while ([g_rt_pending containsObject:variant]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
        pthread_mutex_unlock(&g_rt_lock);
        return totk_rt_variant(shader, stage, control, code, answers, local);
    }
    if ([g_rt_spec containsObject:shader]) {
        if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        while ([g_rt_spec containsObject:shader]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
        pthread_mutex_unlock(&g_rt_lock);
        return totk_rt_variant(shader, stage, control, code, answers, local);
    }
    size_t skip = stage == 5 ? 0 : 0x30;
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (no_translator()) {
        rq[@"code_hex"] = hex(code + skip, c1t - skip);
        [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
        static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
        if (![missed containsObject:variant]) {
            [missed addObject:variant];
            [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
            totk_contrib_add(shader, answers);
            LOG("[shader-miss] %s %s is not in this device's translation cache: draws that need it are skipped; request saved in shader-requests/ (%lu so far)",
                stage_name.UTF8String, variant.UTF8String, (unsigned long)missed.count);
        }
        pthread_mutex_unlock(&g_rt_lock);
        return nil;
    }
    if (stage != 5 && g_rt_async_allowed && totk_rt_async_on()) {
        if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
        [g_rt_pending addObject:variant];
        pthread_mutex_unlock(&g_rt_lock);
        rt_background([rq copy], shader, variant, stage_name, stage, started, 0);
        return nil;
    }
    pthread_mutex_unlock(&g_rt_lock);
    return rt_translate(rq, shader, variant, stage_name, started, 1);
}
void totk_rt_prefetch_answers(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSArray *local, NSDictionary *answers) {
    if (no_translator() || !totk_rt_async_on()) return;
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!stage_name || !c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) return;
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    if ([g_rt_spec containsObject:shader]) { pthread_mutex_unlock(&g_rt_lock); return; }
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { pthread_mutex_unlock(&g_rt_lock); return; }
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) { pthread_mutex_unlock(&g_rt_lock); return; }
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
    if (!g_rt_spec) g_rt_spec = [NSMutableSet set];
    [g_rt_pending addObject:variant];
    [g_rt_spec addObject:shader];
    pthread_mutex_unlock(&g_rt_lock);
    rt_background([rq copy], shader, variant, stage_name, stage, started, 1);
}
void totk_rt_prefetch(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSArray *local) {
    if (no_translator() || !totk_rt_async_on()) return;
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!stage_name || !c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) return;
    static NSDictionary *answers;
    if (!answers) {
        NSMutableDictionary *tex = [NSMutableDictionary dictionary];
        for (int r = 0; r < 32; r++) tex[@(r).stringValue] = @"buffer";
        answers = @{@"tex": tex, @"img": @{}, @"attr": @{}, @"fout": @{}};
    }
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    if (variants_of(shader).count || [g_rt_spec containsObject:shader]) { pthread_mutex_unlock(&g_rt_lock); return; }
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) { pthread_mutex_unlock(&g_rt_lock); return; }
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
    if (!g_rt_spec) g_rt_spec = [NSMutableSet set];
    [g_rt_pending addObject:variant];
    [g_rt_spec addObject:shader];
    pthread_mutex_unlock(&g_rt_lock);
    rt_background([rq copy], shader, variant, stage_name, stage, started, 1);
}

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_XC3)
int totk_rt_fix_bindless(NSString *base) {
    NSString *mp = [base stringByAppendingString:@".metal"], *jp = [base stringByAppendingString:@".json"];
    NSString *msl = [NSString stringWithContentsOfFile:mp encoding:NSUTF8StringEncoding error:nil];
    if (!msl || ![msl containsString:@"_cb0_"] || ![msl containsString:@"array<"]) return 0;
    NSData *jd = [NSData dataWithContentsOfFile:jp];
    NSMutableDictionary *j = jd ? [NSJSONSerialization JSONObjectWithData:jd options:NSJSONReadingMutableContainers error:nil] : nil;
    if (![j isKindOfClass:[NSMutableDictionary class]] || ![j[@"bindings"] isKindOfClass:[NSArray class]]) return 0;
    if (j[@"bindless_slots"]) {
        int changed = 0;
        for (NSMutableDictionary *b in j[@"bindings"]) {
            NSString *name = b[@"msl_name"], *type = b[@"msl_type"];
            if (![name containsString:@"_cb0_"] || ![name containsString:@"["]) continue;
            NSString *kind = [type isEqualToString:@"sampler"] ? @"samp" : [type hasPrefix:@"texture_buffer"] ? @"tbuf" : @"tex";
            if (![b[@"kind"] isEqual:kind]) { b[@"kind"] = kind; changed = 1; }
        }
        if (!changed) return 0;
        NSData *jo = [NSJSONSerialization dataWithJSONObject:j options:NSJSONWritingPrettyPrinted error:nil];
        if (!dm_write_file(jo, jp)) die("bindless fix: cannot write %s: %s", jp.UTF8String, dm_file_why());
        return 1;
    }
    NSRegularExpression *decl = [NSRegularExpression regularExpressionWithPattern:@"array<((?:texture\\w*<[^>]*>)|sampler), (\\d+)> ([vfc]p_(?:t|tb|s)_cb0_[0-9A-Fa-f]+) \\[\\[id\\((\\d+)\\)\\]\\];" options:0 error:nil];
    NSArray<NSTextCheckingResult *> *decls = [decl matchesInString:msl options:0 range:NSMakeRange(0, msl.length)];
    if (!decls.count) return 0;
    NSRegularExpression *rd = [NSRegularExpression regularExpressionWithPattern:@"[vfc]p_c2\\)\\._m0\\[(\\d+)\\]" options:0 error:nil];
    for (NSTextCheckingResult *r in [rd matchesInString:msl options:0 range:NSMakeRange(0, msl.length)]) {
        unsigned off = (unsigned)[[msl substringWithRange:[r rangeAtIndex:1]] intValue] * 16;
        if (off < 0x160) return 0;
    }
    NSMutableDictionary<NSString *, NSTextCheckingResult *> *arrays = [NSMutableDictionary dictionary];
    for (NSTextCheckingResult *r in decls) arrays[[msl substringWithRange:[r rangeAtIndex:3]]] = r;
    NSMutableArray *bindings = [NSMutableArray array]; int expanded = 0;
    for (NSMutableDictionary *b in j[@"bindings"]) {
        NSTextCheckingResult *r = arrays[b[@"msl_name"]];
        if (!r) { [bindings addObject:b]; continue; }
        NSString *type = [msl substringWithRange:[r rangeAtIndex:1]];
        int n = [[msl substringWithRange:[r rangeAtIndex:2]] intValue], id0 = [[msl substringWithRange:[r rangeAtIndex:4]] intValue];
        if (n <= 0 || n > 32 || [b[@"arg_id"] intValue] != id0) return 0;
        for (int i = 0; i < n; i++) {
            NSMutableDictionary *e = [b mutableCopy];
            e[@"msl_name"] = [NSString stringWithFormat:@"%@[%d]", b[@"msl_name"], i]; e[@"msl_type"] = type; e[@"arg_id"] = @(id0 + i); e[@"reg"] = @(i);
            e[@"kind"] = [type isEqualToString:@"sampler"] ? @"samp" : [type hasPrefix:@"texture_buffer"] ? @"tbuf" : @"tex";
            [bindings addObject:e];
        }
        expanded++;
    }
    if (expanded != (int)decls.count) return 0;
    j[@"bindings"] = bindings; j[@"bindless_slots"] = @YES;
    NSData *jo = [NSJSONSerialization dataWithJSONObject:j options:NSJSONWritingPrettyPrinted error:nil];
    if (!dm_write_file(jo, jp)) die("bindless fix: cannot write %s: %s", jp.UTF8String, dm_file_why());
    LOG("[shader] bindless arrays bound by slot (handles in c2 are slot numbers for this shader): %s", base.lastPathComponent.UTF8String);
    return 1;
}
static pthread_mutex_t g_svc_lock = PTHREAD_MUTEX_INITIALIZER;
static dispatch_queue_t rt_queue(void) {
    static dispatch_queue_t queue; static dispatch_once_t once;
    dispatch_once(&once, ^{ queue = dispatch_queue_create("shader-translation", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INITIATED, 0)); });
    return queue;
}
static dispatch_semaphore_t rt_slots(void) {
    static dispatch_semaphore_t slots; static dispatch_once_t once;
    dispatch_once(&once, ^{
        long n = (long)NSProcessInfo.processInfo.activeProcessorCount / 2;
        const char *e = getenv("XC3_SHADER_THREADS"); if (e && atoi(e) > 0) n = atoi(e);
        if (n < 2) n = 2;
        slots = dispatch_semaphore_create(n);
        LOG("[shader] background shader builds run %ld at a time", n);
    });
    return slots;
}
static NSMutableSet<NSString *> *g_rt_spec;
static pthread_cond_t g_rt_cond = PTHREAD_COND_INITIALIZER;
static int g_rt_async_allowed = 1;
void totk_rt_set_async_allowed(int allowed) { g_rt_async_allowed = allowed; }
static NSMutableSet<NSString *> *g_rt_pending;
static _Atomic uint64_t g_rt_ready_gen = 1;
static void (*g_rt_ready_hook)(NSString *variant, int stage);
void totk_rt_set_ready_hook(void (*hook)(NSString *variant, int stage)) { g_rt_ready_hook = hook; }
uint64_t totk_rt_ready_gen(void) { return atomic_load(&g_rt_ready_gen); }
int totk_rt_async_on(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("TOTK_ASYNC_SHADERS");
        v = !(e && !strcmp(e, "0")) && !no_translator();
        LOG("[shader] new graphics shaders are %s", v ? "translated and compiled in the background; their draws are skipped until ready (TOTK_ASYNC_SHADERS=0 waits instead)" : "translated and compiled while the frame waits");
    }
    return v;
}
static NSString *rt_translate(NSDictionary *rq, NSString *shader, NSString *variant, NSString *stage_name, uint64_t started, int fatal) {
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];
    pthread_mutex_lock(&g_svc_lock);
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
    pthread_mutex_unlock(&g_svc_lock);
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    if (![reply[@"ok"] boolValue] && !fatal) {
        LOG("[shader] early build of %s %s failed; it is translated when first used instead", stage_name.UTF8String, variant.UTF8String);
        return nil;
    }
    if (![reply[@"ok"] boolValue]) {
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, [[reply[@"error"] description] UTF8String]);
        die("shader %s (%s) translation failed: %s", variant.UTF8String, stage_name.UTF8String, [[reply[@"error"] description] UTF8String]);
    }
    totk_rt_fix_bindless([totk_rt_dir() stringByAppendingFormat:@"/%@_b", variant]);
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]] && !fatal) return nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
    if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
    [g_msl_checked addObject:variant];
    [[json_string(vs) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:index_path(shader) atomically:YES];
    g_translated++;
    uint64_t translated = g_translated;
    if (!existed) totk_contrib_add(shader, refl[@"deps"] ?: @{});
    pthread_mutex_unlock(&g_rt_lock);
    if (!existed) { atomic_fetch_add(&g_new_variants, 1); atomic_store(&g_new_variant_ns, clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
    if (getenv("TOTK_SURVEY_SHADER_LOG")) LOG("[survey-shader] frame %llu translated %s %s in %.2f ms%s",
        (unsigned long long)dm_nvn_frame_count(), stage_name.UTF8String, variant.UTF8String,
        (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6,
        [refl[@"softfloat64"] boolValue] ? " (FP64 fallback)" : "");
    if (translated <= 8 || translated % 100 == 0) LOG("[shader] translated %llu: %s %s", (unsigned long long)translated, stage_name.UTF8String, variant.UTF8String);
    return variant;
}
static NSMutableDictionary *rt_request(NSString *shader, NSString *variant, NSString *stage_name, int stage, const uint8_t *control, const uint8_t *code, uint32_t c1o, uint32_t c1t, NSDictionary *answers, NSArray *local) {
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5) { uint32_t shared; memcpy(&shared, control + 0x754, 4); if (shared) rq[@"shared"] = @(shared); }
    { uint32_t size; memcpy(&size, control + 0x20, 4); if (stage == 1 && !(size >= 0x7cc && size < 0x880) && (control[0x718] & 1)) rq[@"early_fragment_tests"] = @YES; }
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;
    return rq;
}
static void rt_background(NSDictionary *job, NSString *shader, NSString *variant, NSString *stage_name, int stage, uint64_t started, int spec) {
    dispatch_async(rt_queue(), ^{ @autoreleasepool {
        dispatch_semaphore_wait(rt_slots(), DISPATCH_TIME_FOREVER);
        NSString *done = rt_translate(job, shader, variant, stage_name, started, !spec);
        if (done && g_rt_ready_hook) g_rt_ready_hook(variant, stage);
        dispatch_semaphore_signal(rt_slots());
        pthread_mutex_lock(&g_rt_lock);
        [g_rt_pending removeObject:variant];
        if (spec) [g_rt_spec removeObject:shader];
        pthread_cond_broadcast(&g_rt_cond);
        pthread_mutex_unlock(&g_rt_lock);
        atomic_fetch_add(&g_rt_ready_gen, 1);
    } });
}
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if ([g_rt_pending containsObject:found]) {
            if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
            while ([g_rt_pending containsObject:found]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
            pthread_mutex_unlock(&g_rt_lock);
            return totk_rt_variant(shader, stage, control, code, answers, local);
        }
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"])) {
            [vs removeObjectAtIndex:i];
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) {
        if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        while ([g_rt_pending containsObject:variant]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
        pthread_mutex_unlock(&g_rt_lock);
        return totk_rt_variant(shader, stage, control, code, answers, local);
    }
    if ([g_rt_spec containsObject:shader]) {
        if (g_rt_async_allowed) { pthread_mutex_unlock(&g_rt_lock); return nil; }
        while ([g_rt_spec containsObject:shader]) pthread_cond_wait(&g_rt_cond, &g_rt_lock);
        pthread_mutex_unlock(&g_rt_lock);
        return totk_rt_variant(shader, stage, control, code, answers, local);
    }
    size_t skip = stage == 5 ? 0 : 0x30;
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (no_translator()) {
        rq[@"code_hex"] = hex(code + skip, c1t - skip);
        [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
        static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
        if (![missed containsObject:variant]) {
            [missed addObject:variant];
            [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
            totk_contrib_add(shader, answers);
            LOG("[shader-miss] %s %s is not in this device's translation cache: draws that need it are skipped; request saved in shader-requests/ (%lu so far)",
                stage_name.UTF8String, variant.UTF8String, (unsigned long)missed.count);
        }
        pthread_mutex_unlock(&g_rt_lock);
        return nil;
    }
    if (stage != 5 && g_rt_async_allowed && totk_rt_async_on()) {
        if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
        [g_rt_pending addObject:variant];
        pthread_mutex_unlock(&g_rt_lock);
        rt_background([rq copy], shader, variant, stage_name, stage, started, 0);
        return nil;
    }
    pthread_mutex_unlock(&g_rt_lock);
    return rt_translate(rq, shader, variant, stage_name, started, 1);
}
/* Geometry shaders as compute (Xenoblade Chronicles 3; games/xc3/docs/reference/nvn-geometry-shaders.md): one of the three
   translations of a program with a geometry stage, "vsc" (its vertex shader as a kernel), "gsc" (its geometry shader as a
   kernel) or "vpt" (the vertex shader drawing the geometry output), for one input topology. Translated synchronously the
   first time; the variant name hashes the part, the topology and the answers, so an existing file is the right one. */
NSString *totk_rt_vtg(NSString *gs_shader, NSString *part, const uint8_t *vs_ctl, const uint8_t *vs_code, const uint8_t *gs_ctl, const uint8_t *gs_code,
                      NSString *topology, NSDictionary *answers) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    uint8_t md[32]; NSData *ad = [json_string(@{@"a": answers ?: @{}, @"part": part, @"topology": topology}) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@-%@", gs_shader, part, hex(md, 6)], *dir = totk_rt_dir();
    NSFileManager *fm = NSFileManager.defaultManager;
    if ([fm fileExistsAtPath:[dir stringByAppendingFormat:@"/%@_b.json", variant]] && [fm fileExistsAtPath:[dir stringByAppendingFormat:@"/%@_b.metal", variant]]) return variant;
    if (no_translator()) { LOG("[shader-miss] geometry part %s %s is not in the translation cache", part.UTF8String, variant.UTF8String); return nil; }
    int vs = [part isEqualToString:@"vsc"];
    const uint8_t *ctl = vs ? vs_ctl : gs_ctl, *code = vs ? vs_code : gs_code;
    uint32_t c1o, c1t; memcpy(&c1o, ctl + 0x700, 4); memcpy(&c1t, ctl + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || c1o < 0x30) die("geometry part %s: code area %#x / c1 %#x", variant.UTF8String, c1t, c1o);
    NSString *code_path = [dir stringByAppendingFormat:@"/%@.code", variant];
    if (!dm_write_file([NSData dataWithBytes:code + 0x30 length:c1t - 0x30], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": part, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o), @"topology": topology}];
    [rq addEntriesFromDictionary:answers ?: @{}];
    if (!vs) {
        uint32_t v1o, v1t; memcpy(&v1o, vs_ctl + 0x700, 4); memcpy(&v1t, vs_ctl + 0x704, 4);
        if (!v1t || v1t > 16u << 20 || v1o > v1t || v1o < 0x30) die("geometry part %s: vertex code area %#x / c1 %#x", variant.UTF8String, v1t, v1o);
        NSString *vs_path = [dir stringByAppendingFormat:@"/%@.vs.code", variant];
        if (!dm_write_file([NSData dataWithBytes:vs_code + 0x30 length:v1t - 0x30], vs_path)) die("write shader code %s: %s", vs_path.UTF8String, dm_file_why());
        rq[@"vs_code"] = vs_path;
        rq[@"vs_c1"] = hex(vs_code + v1o, v1t - v1o);
    }
    return rt_translate(rq, gs_shader, variant, part, started, 1);
}
void totk_rt_prefetch_answers(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSArray *local, NSDictionary *answers) {
    if (no_translator() || !totk_rt_async_on()) return;
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!stage_name || !c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) return;
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    if ([g_rt_spec containsObject:shader]) { pthread_mutex_unlock(&g_rt_lock); return; }
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { pthread_mutex_unlock(&g_rt_lock); return; }
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) { pthread_mutex_unlock(&g_rt_lock); return; }
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
    if (!g_rt_spec) g_rt_spec = [NSMutableSet set];
    [g_rt_pending addObject:variant];
    [g_rt_spec addObject:shader];
    pthread_mutex_unlock(&g_rt_lock);
    rt_background([rq copy], shader, variant, stage_name, stage, started, 1);
}
void totk_rt_prefetch(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSArray *local) {
    if (no_translator() || !totk_rt_async_on()) return;
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!stage_name || !c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) return;
    static NSDictionary *answers;
    if (!answers) {
        NSMutableDictionary *tex = [NSMutableDictionary dictionary];
        for (int r = 0; r < 32; r++) tex[@(r).stringValue] = @"buffer";
        answers = @{@"tex": tex, @"img": @{}, @"attr": @{}, @"fout": @{}};
    }
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    if (variants_of(shader).count || [g_rt_spec containsObject:shader]) { pthread_mutex_unlock(&g_rt_lock); return; }
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    if ([g_rt_pending containsObject:variant]) { pthread_mutex_unlock(&g_rt_lock); return; }
    NSMutableDictionary *rq = rt_request(shader, variant, stage_name, stage, control, code, c1o, c1t, answers, local);
    if (!g_rt_pending) g_rt_pending = [NSMutableSet set];
    if (!g_rt_spec) g_rt_spec = [NSMutableSet set];
    [g_rt_pending addObject:variant];
    [g_rt_spec addObject:shader];
    pthread_mutex_unlock(&g_rt_lock);
    rt_background([rq copy], shader, variant, stage_name, stage, started, 1);
}

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_PLA)
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, totk_rt_compute_shared_request(control))))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy];
    if (stage == 5 && totk_rt_compute_shared_request(control)) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // its own variant name
    NSData *ad = [json_string(key) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_SSBU)
int totk_rt_can_translate(void) { return !no_translator(); }

/* The cached variant whose deps match the answers, or nil (g_rt_lock held). A variant whose Metal source is missing or
   could not be compiled before is dropped from the index, so it is translated again. */
static NSString *variant_lookup(NSString *shader, NSDictionary *answers, uint32_t need_shared) {   // need_shared: compute_shared.h (0 = any)
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:totk_rt_file([found stringByAppendingString:@"_b.metal"])
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                         !totk_rt_msl_shared_ok(msl.UTF8String, need_shared))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            return nil;
        }
        [g_msl_checked addObject:found];
        return found;
    }
    return nil;
}
static NSString *stage_name(int stage) { return stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil; }
static NSString *variant_name(NSString *shader, NSDictionary *answers) {   // <shader>-<the first 6 bytes of SHA-256 of the answers' JSON>
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    return [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
}
/* The translation request for these answers; the guest code is written to <variant>.code (the translator reads it there).
   code_out: the code is handed back instead, to be written by the job that translates it (rt_job_run): an atomic file
   write on the submit thread took 10-30 ms, 0.42 s of the long frames of a session that met 1,670 new variants. */
/* compute_shared.h: a compute kernel above 4 KiB of shared memory gets its own variant name (the size is in its request). */
static NSDictionary *shared_key(NSDictionary *answers, int stage, const uint8_t *control) {
    uint32_t sh = stage == 5 ? totk_rt_compute_shared_request(control) : 0;
    if (!sh) return answers;
    NSMutableDictionary *k = [answers mutableCopy]; k[@"shared"] = @(sh); return k;
}
static NSMutableDictionary *variant_request(NSString *shader, int stage, const uint8_t *control, const uint8_t *code,
                                            NSDictionary *answers, NSArray *local, NSData **code_out) {
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    if (!stage_name(stage)) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    NSString *variant = variant_name(shader, shared_key(answers, stage, control));
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    NSData *bytes = [NSData dataWithBytes:code + skip length:c1t - skip];
    if (code_out) *code_out = bytes;
    else if (!dm_write_file(bytes, code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name(stage), @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    if (no_translator()) rq[@"code_hex"] = hex(code + skip, c1t - skip);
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
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:builtin]) return YES;
    return NO;
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only); any other is named as a build names a list row with its deps
   (totk_contrib_listed_name), which the row the same variant added to the contribution file makes. */
NSString *totk_rt_portable_variant(NSString *name) {
    if (name.length < 66 || ![name hasSuffix:@"_b"]) return name;
    NSString *variant = [name substringToIndex:name.length - 2], *shader = [variant substringToIndex:64];
    if ([variant isEqualToString:default_variant(shader)]) return name;
    pthread_mutex_lock(&g_rt_lock);
    NSDictionary *deps = nil;
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:variant]) { deps = v[@"deps"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    if (![deps isKindOfClass:NSDictionary.class]) return name;
    NSMutableDictionary *depth = [NSMutableDictionary dictionary];
    NSDictionary *tex = [deps[@"tex"] isKindOfClass:NSDictionary.class] ? deps[@"tex"] : @{};
    for (NSString *slot in tex) if ([tex[slot] isEqual:@"*_depth"]) depth[slot] = @"*_depth";
    if (depth.count && [variant isEqualToString:totk_contrib_listed_name(shader, @{@"tex": depth})]) return name;
    return [totk_contrib_listed_name(shader, deps) stringByAppendingString:@"_b"];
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
static void record_miss(NSString *shader, NSDictionary *rq, NSDictionary *answers) {   // g_rt_lock held
    NSString *variant = rq[@"variant"];
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if ([missed containsObject:variant]) return;
    [missed addObject:variant];
    [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
    if (contrib_wanted(shader, variant)) totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
    LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
        [rq[@"stage"] UTF8String], variant.UTF8String, (unsigned long)missed.count);
}
/* Q92 (Smash, 2026-10-25): a variant the translator cannot translate ended the game (die) after 73 minutes on 2K: ps
   9dcc392f…-b2d176086b60, "depth texture fp_t_tcb_12 declared as texture3d: no depth equivalent". Such a variant now
   answers nil like one still being translated, so its draws are skipped; it is tried once per session (g_rt_failed), and
   its request goes to <cache>/failed/<variant>.json, where tools/totk_xlate can be run on it again. TOTK_SHADER_FAIL_TEST=<n>:
   the first n translations count as failed, to drive this path. */
static NSMutableSet<NSString *> *g_rt_failed;   // g_rt_lock
static _Atomic uint64_t g_rt_failed_n;
static void rt_failed_add(NSString *variant) {   // g_rt_lock held
    if (!g_rt_failed) g_rt_failed = [NSMutableSet set];
    [g_rt_failed addObject:variant];
}
/* One request through a translator service; the reflection of the new variant, or nil when it could not be translated. */
static NSDictionary *translate(rt_svc *svc, NSDictionary *rq, uint64_t started) {
    NSString *variant = rq[@"variant"]; const char *stage = [rq[@"stage"] UTF8String];
    service_start(svc);
    fprintf(svc->in, "%s\n", json_string(rq).UTF8String); fflush(svc->in);
    char line[2048];
    if (!fgets(line, sizeof line, svc->out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(svc->out));
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    static _Atomic int fail_test = -1, fail_tested; if (fail_test < 0) { const char *e = getenv("TOTK_SHADER_FAIL_TEST"); fail_test = e ? atoi(e) : 0; }
    BOOL forced = fail_test > 0 && atomic_fetch_add(&fail_tested, 1) < fail_test;
    if (![reply[@"ok"] boolValue] || forced) {
        NSString *why = forced ? @"TOTK_SHADER_FAIL_TEST" : [reply[@"error"] description];
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, why.UTF8String);
        NSString *dir = [totk_rt_dir() stringByAppendingPathComponent:@"failed"], *kept = [dir stringByAppendingFormat:@"/%@.json", variant];
        [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        BOOL saved = [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:kept atomically:YES];
        LOG("【红】[shader-failed] %s %s could not be translated (%s): its draws are skipped; request %s %s (%llu this session)",
            stage, variant.UTF8String, why.UTF8String, saved ? "kept in" : "NOT written to", kept.UTF8String,
            (unsigned long long)atomic_fetch_add(&g_rt_failed_n, 1) + 1);
        return nil;
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    return refl;
}
/* A translated variant into the shader's index, the counters and the contribution file (g_rt_lock held). */
static void variant_record(NSString *shader, NSDictionary *rq, NSDictionary *refl, BOOL existed, uint64_t started, uint64_t queued) {   // queued: 0, or when a background job was queued
    NSString *variant = rq[@"variant"];
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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
#define RT_BG_DEFAULT 4   // 2 left draws waiting to be shown for 13-15 s after flying into an area; 4 halved the skipped draws (2026-10-22)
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
    if (!n) { const char *e = getenv("TOTK_RT_URGENT_WORKERS"); n = e ? atoi(e) : 4; n = n < 1 ? 1 : n > RT_URGENT_MAX ? RT_URGENT_MAX : n; }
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
    if (refl) variant_record(shader, rq, refl, existed, started, queued); else rt_failed_add(rq[@"variant"]);   // Q92: not again this session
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
void totk_rt_urgent_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_rt_urgent_n); *ns = atomic_load(&g_rt_urgent_ns); }

NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    // Called for the game's actual shader bytes, including when a prepared
    // variant already exists. Old cache files alone never become observed keys.
    totk_shader_observed_note(observed_keys_state(), shader);
    NSString *found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0);
    for (NSMutableArray *job; !found && !may_defer && (job = g_rt_pending[shader]); found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0)) {
        if ([job[0] intValue] == RT_JOB_QUEUED) { job[0] = @(RT_JOB_TAKEN); [g_rt_pending removeObjectForKey:shader]; break; }
        pthread_cond_wait(&g_rt_done, &g_rt_lock);
    }
    if (!found && may_defer == 2 && g_rt_pending[shader]) {   // urgent: a job of this shader still in line runs now
        NSMutableArray *job = g_rt_pending[shader];
        if ([job[0] intValue] == RT_JOB_QUEUED) urgent_translate(shader, job);
        pthread_mutex_unlock(&g_rt_lock); return nil;
    }
    if (found || g_rt_pending[shader]) { pthread_mutex_unlock(&g_rt_lock); return found; }
    if (g_rt_failed.count && [g_rt_failed containsObject:variant_name(shader, shared_key(answers, stage, control))]) { pthread_mutex_unlock(&g_rt_lock); return nil; }   // Q92: failed once, its draws stay skipped
    NSData *code_bytes = nil;   // written by the job when it is not translated here
    NSMutableDictionary *rq = variant_request(shader, stage, control, code, answers, local, may_defer && !no_translator() ? &code_bytes : NULL);
    if (no_translator()) { record_miss(shader, rq, answers); pthread_mutex_unlock(&g_rt_lock); return nil; }
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", rq[@"variant"]]];   // a re-translation of a broken variant is not a new one
    if (may_defer == 2) { urgent_translate(shader, rt_job_new(shader, stage, rq, existed, code_bytes)); pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (may_defer) { bg_translate(shader, stage, rq, existed, code_bytes); pthread_mutex_unlock(&g_rt_lock); return nil; }
    NSDictionary *refl = translate(&g_svc, rq, started);
    if (!refl) { rt_failed_add(rq[@"variant"]); pthread_mutex_unlock(&g_rt_lock); return nil; }   // Q92
    variant_record(shader, rq, refl, existed, started, 0);
    pthread_mutex_unlock(&g_rt_lock);
    return rq[@"variant"];
}

NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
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
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { found = v[@"variant"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    return found;
}
void totk_rt_probe_index(NSString *shader, NSArray<NSDictionary *> *rows) {   // probe-gfx: a variant index without cache files
    pthread_mutex_lock(&g_rt_lock);
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    g_variants[shader] = rows ? [rows mutableCopy] : nil;
    pthread_mutex_unlock(&g_rt_lock);
}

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
#elif defined(GAME_TMNT)
int totk_rt_can_translate(void) { return !no_translator(); }

/* The cached variant whose deps match the answers, or nil (g_rt_lock held). A variant whose Metal source is missing or
   could not be compiled before is dropped from the index, so it is translated again. */
static NSString *variant_lookup(NSString *shader, NSDictionary *answers, uint32_t need_shared) {   // need_shared: compute_shared.h (0 = any)
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:totk_rt_file([found stringByAppendingString:@"_b.metal"])
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                         !totk_rt_msl_shared_ok(msl.UTF8String, need_shared))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            return nil;
        }
        [g_msl_checked addObject:found];
        return found;
    }
    return nil;
}
static NSString *stage_name(int stage) { return stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil; }
static NSString *variant_name(NSString *shader, NSDictionary *answers) {   // <shader>-<the first 6 bytes of SHA-256 of the answers' JSON>
    uint8_t md[32]; NSData *ad = [json_string(answers) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    return [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
}
/* The translation request for these answers; the guest code is written to <variant>.code (the translator reads it there).
   code_out: the code is handed back instead, to be written by the job that translates it (rt_job_run): an atomic file
   write on the submit thread took 10-30 ms, 0.42 s of the long frames of a session that met 1,670 new variants. */
/* compute_shared.h: a compute kernel above 4 KiB of shared memory gets its own variant name (the size is in its request). */
static NSDictionary *shared_key(NSDictionary *answers, int stage, const uint8_t *control) {
    uint32_t sh = stage == 5 ? totk_rt_compute_shared_request(control) : 0;
    if (!sh) return answers;
    NSMutableDictionary *k = [answers mutableCopy]; k[@"shared"] = @(sh); return k;
}
static NSMutableDictionary *variant_request(NSString *shader, int stage, const uint8_t *control, const uint8_t *code,
                                            NSDictionary *answers, NSArray *local, NSData **code_out) {
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    if (!stage_name(stage)) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    NSString *variant = variant_name(shader, shared_key(answers, stage, control));
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    NSData *bytes = [NSData dataWithBytes:code + skip length:c1t - skip];
    if (code_out) *code_out = bytes;
    else if (!dm_write_file(bytes, code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name(stage), @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
    if (no_translator()) rq[@"code_hex"] = hex(code + skip, c1t - skip);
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
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:builtin]) return YES;
    return NO;
}
/* nvn_mtl.m pso_contribute: the name a pipeline row gives "<variant>_b" so that another player's build has that variant.
   A variant the seed makes from the code alone keeps its name (the default bind state; the depth-bound one of a shadow-map
   shader, named after its depth slots only); any other is named as a build names a list row with its deps
   (totk_contrib_listed_name), which the row the same variant added to the contribution file makes. */
NSString *totk_rt_portable_variant(NSString *name) {
    if (name.length < 66 || ![name hasSuffix:@"_b"]) return name;
    NSString *variant = [name substringToIndex:name.length - 2], *shader = [variant substringToIndex:64];
    if ([variant isEqualToString:default_variant(shader)]) return name;
    pthread_mutex_lock(&g_rt_lock);
    NSDictionary *deps = nil;
    for (NSDictionary *v in variants_of(shader)) if ([v[@"variant"] isEqual:variant]) { deps = v[@"deps"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    if (![deps isKindOfClass:NSDictionary.class]) return name;
    NSMutableDictionary *depth = [NSMutableDictionary dictionary];
    NSDictionary *tex = [deps[@"tex"] isKindOfClass:NSDictionary.class] ? deps[@"tex"] : @{};
    for (NSString *slot in tex) if ([tex[slot] isEqual:@"*_depth"]) depth[slot] = @"*_depth";
    if (depth.count && [variant isEqualToString:totk_contrib_listed_name(shader, @{@"tex": depth})]) return name;
    return [totk_contrib_listed_name(shader, deps) stringByAppendingString:@"_b"];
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
static void record_miss(NSString *shader, NSDictionary *rq, NSDictionary *answers) {   // g_rt_lock held
    NSString *variant = rq[@"variant"];
    [NSFileManager.defaultManager createDirectoryAtPath:@"shader-requests" withIntermediateDirectories:YES attributes:nil error:nil];
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if ([missed containsObject:variant]) return;
    [missed addObject:variant];
    [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:[NSString stringWithFormat:@"shader-requests/%@.json", variant] atomically:YES];
    if (contrib_wanted(shader, variant)) totk_contrib_add(shader, answers);   // not in the prepared seed, so not in the shared shader list yet
    LOG("[shader-miss] %s %s 不在手机的翻译缓存里：跳过用到它的绘制，请求已存 shader-requests/（第 %lu 个；在 Mac 上 ios/tools/fill_shaders.py 补上后下次启动预热）",
        [rq[@"stage"] UTF8String], variant.UTF8String, (unsigned long)missed.count);
}
/* Q92 (Smash, 2026-10-25): a variant the translator cannot translate ended the game (die) after 73 minutes on 2K: ps
   9dcc392f…-b2d176086b60, "depth texture fp_t_tcb_12 declared as texture3d: no depth equivalent". Such a variant now
   answers nil like one still being translated, so its draws are skipped; it is tried once per session (g_rt_failed), and
   its request goes to <cache>/failed/<variant>.json, where tools/totk_xlate can be run on it again. TOTK_SHADER_FAIL_TEST=<n>:
   the first n translations count as failed, to drive this path. */
static NSMutableSet<NSString *> *g_rt_failed;   // g_rt_lock
static _Atomic uint64_t g_rt_failed_n;
static void rt_failed_add(NSString *variant) {   // g_rt_lock held
    if (!g_rt_failed) g_rt_failed = [NSMutableSet set];
    [g_rt_failed addObject:variant];
}
/* One request through a translator service; the reflection of the new variant, or nil when it could not be translated. */
static NSDictionary *translate(rt_svc *svc, NSDictionary *rq, uint64_t started) {
    NSString *variant = rq[@"variant"]; const char *stage = [rq[@"stage"] UTF8String];
    service_start(svc);
#if TARGET_OS_IPHONE && defined(TMNT_DEVICE_XLATE)
    char line[2048];
    if (totk_xlate_request(json_string(rq).UTF8String, line, sizeof line) < 0)
        die("linked shader translator reply too large for %s", variant.UTF8String);
#else
    fprintf(svc->in, "%s\n", json_string(rq).UTF8String); fflush(svc->in);
    char line[2048];
    if (!fgets(line, sizeof line, svc->out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(svc->out));
#endif
    NSDictionary *reply = [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:line length:strlen(line)] options:0 error:nil];
    static _Atomic int fail_test = -1, fail_tested; if (fail_test < 0) { const char *e = getenv("TOTK_SHADER_FAIL_TEST"); fail_test = e ? atoi(e) : 0; }
    BOOL forced = fail_test > 0 && atomic_fetch_add(&fail_tested, 1) < fail_test;
    if (![reply[@"ok"] boolValue] || forced) {
        NSString *why = forced ? @"TOTK_SHADER_FAIL_TEST" : [reply[@"error"] description];
        LOG("[survey-shader] frame %llu translation FAILED %s %s after %.2f ms: %s",
            (unsigned long long)dm_nvn_frame_count(), stage, variant.UTF8String,
            (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1e6, why.UTF8String);
        NSString *dir = [totk_rt_dir() stringByAppendingPathComponent:@"failed"], *kept = [dir stringByAppendingFormat:@"/%@.json", variant];
        [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        BOOL saved = [[json_string(rq) dataUsingEncoding:NSUTF8StringEncoding] writeToFile:kept atomically:YES];
        LOG("【红】[shader-failed] %s %s could not be translated (%s): its draws are skipped; request %s %s (%llu this session)",
            stage, variant.UTF8String, why.UTF8String, saved ? "kept in" : "NOT written to", kept.UTF8String,
            (unsigned long long)atomic_fetch_add(&g_rt_failed_n, 1) + 1);
        return nil;
    }
    NSData *jd = [NSData dataWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.json", variant]];
    NSDictionary *refl = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (![refl isKindOfClass:[NSDictionary class]]) die("shader %s: reflection missing", variant.UTF8String);
    return refl;
}
/* A translated variant into the shader's index, the counters and the contribution file (g_rt_lock held). */
static void variant_record(NSString *shader, NSDictionary *rq, NSDictionary *refl, BOOL existed, uint64_t started, uint64_t queued) {   // queued: 0, or when a background job was queued
    NSString *variant = rq[@"variant"];
    NSMutableArray *vs = variants_of(shader);
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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
#define RT_BG_DEFAULT 4   // 2 left draws waiting to be shown for 13-15 s after flying into an area; 4 halved the skipped draws (2026-10-22)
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
    if (!n) { const char *e = getenv("TOTK_RT_URGENT_WORKERS"); n = e ? atoi(e) : 4; n = n < 1 ? 1 : n > RT_URGENT_MAX ? RT_URGENT_MAX : n; }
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
    if (refl) variant_record(shader, rq, refl, existed, started, queued); else rt_failed_add(rq[@"variant"]);   // Q92: not again this session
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
void totk_rt_urgent_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load(&g_rt_urgent_n); *ns = atomic_load(&g_rt_urgent_ns); }

NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    // Called for the game's actual shader bytes, including when a prepared
    // variant already exists. Old cache files alone never become observed keys.
    totk_shader_observed_note(observed_keys_state(), shader);
    NSString *found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0);
    for (NSMutableArray *job; !found && !may_defer && (job = g_rt_pending[shader]); found = variant_lookup(shader, answers, stage == 5 ? totk_rt_compute_shared_request(control) : 0)) {
        if ([job[0] intValue] == RT_JOB_QUEUED) { job[0] = @(RT_JOB_TAKEN); [g_rt_pending removeObjectForKey:shader]; break; }
        pthread_cond_wait(&g_rt_done, &g_rt_lock);
    }
    if (!found && may_defer == 2 && g_rt_pending[shader]) {   // urgent: a job of this shader still in line runs now
        NSMutableArray *job = g_rt_pending[shader];
        if ([job[0] intValue] == RT_JOB_QUEUED) urgent_translate(shader, job);
        pthread_mutex_unlock(&g_rt_lock); return nil;
    }
    if (found || g_rt_pending[shader]) { pthread_mutex_unlock(&g_rt_lock); return found; }
    if (g_rt_failed.count && [g_rt_failed containsObject:variant_name(shader, shared_key(answers, stage, control))]) { pthread_mutex_unlock(&g_rt_lock); return nil; }   // Q92: failed once, its draws stay skipped
    NSData *code_bytes = nil;   // written by the job when it is not translated here
    NSMutableDictionary *rq = variant_request(shader, stage, control, code, answers, local, may_defer && !no_translator() ? &code_bytes : NULL);
    if (no_translator()) { record_miss(shader, rq, answers); pthread_mutex_unlock(&g_rt_lock); return nil; }
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", rq[@"variant"]]];   // a re-translation of a broken variant is not a new one
    if (may_defer == 2) { urgent_translate(shader, rt_job_new(shader, stage, rq, existed, code_bytes)); pthread_mutex_unlock(&g_rt_lock); return nil; }
    if (may_defer) { bg_translate(shader, stage, rq, existed, code_bytes); pthread_mutex_unlock(&g_rt_lock); return nil; }
    NSDictionary *refl = translate(&g_svc, rq, started);
    if (!refl) { rt_failed_add(rq[@"variant"]); pthread_mutex_unlock(&g_rt_lock); return nil; }   // Q92
    variant_record(shader, rq, refl, existed, started, 0);
    pthread_mutex_unlock(&g_rt_lock);
    return rq[@"variant"];
}

NSArray<NSString *> *totk_rt_known_variants(NSString *shader) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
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
    for (NSDictionary *v in variants_of(shader)) if (deps_match(v[@"deps"], answers)) { found = v[@"variant"]; break; }
    pthread_mutex_unlock(&g_rt_lock);
    return found;
}
void totk_rt_probe_index(NSString *shader, NSArray<NSDictionary *> *rows) {   // probe-gfx: a variant index without cache files
    pthread_mutex_lock(&g_rt_lock);
    if (!g_variants) g_variants = [NSMutableDictionary dictionary];
    g_variants[shader] = rows ? [rows mutableCopy] : nil;
    pthread_mutex_unlock(&g_rt_lock);
}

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
#else
#if defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_XCX)
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, totk_rt_compute_shared_request(control))))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *skey = [answers mutableCopy]; if (stage == 5 && totk_rt_compute_shared_request(control)) skey[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h: its own variant name
    NSData *ad = [json_string(skey) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#elif defined(GAME_EOW)
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local) {
    uint64_t started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    pthread_mutex_lock(&g_rt_lock);
    NSMutableArray *vs = variants_of(shader);
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (!deps_match(v[@"deps"], answers)) continue;
        NSString *found = v[@"variant"];
        if (!g_msl_checked) g_msl_checked = [NSMutableSet set];
        BOOL checked = [g_msl_checked containsObject:found];
        NSString *msl = checked ? nil :
            [NSString stringWithContentsOfFile:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", found]
                                             encoding:NSUTF8StringEncoding error:nil];
        if (!checked && (!msl || [msl containsString:@"double "] || [msl containsString:@"unsupported_GLSLstd450"] ||
                          (stage == 5 && !totk_rt_msl_shared_ok(msl.UTF8String, totk_rt_compute_shared_request(control))))) {   // compute_shared.h: a threadgroup array too small for the kernel
            [vs removeObjectAtIndex:i];  /* regenerate missing or previously un-compilable Metal variant */
            break;
        }
        [g_msl_checked addObject:found];
        pthread_mutex_unlock(&g_rt_lock);
        return found;
    }
    uint32_t c1o, c1t; memcpy(&c1o, control + 0x700, 4); memcpy(&c1t, control + 0x704, 4);
    if (!c1t || c1t > 16u << 20 || c1o > c1t || (stage != 5 && c1o < 0x30)) die("shader %s: code area %#x / c1 %#x", shader.UTF8String, c1t, c1o);
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy];
    if (stage == 5 && totk_rt_compute_shared_request(control)) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // its own variant name
    NSData *ad = [json_string(key) dataUsingEncoding:NSUTF8StringEncoding]; CC_SHA256(ad.bytes, (CC_LONG)ad.length, md);
    NSString *variant = [NSString stringWithFormat:@"%@-%@", shader, hex(md, 6)];
    NSString *code_path = [totk_rt_dir() stringByAppendingFormat:@"/%@.code", variant];
    // Graphics code drops the 0x30-byte NVN header (the translator wants SPH + instructions); compute keeps it, as in D2R's build.
    size_t skip = stage == 5 ? 0 : 0x30;
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
    NSMutableDictionary *rq = [NSMutableDictionary dictionaryWithDictionary:@{@"variant": variant, @"stage": stage_name, @"code": code_path, @"c1": hex(code + c1o, c1t - c1o)}];
    [rq addEntriesFromDictionary:answers];
    if (local) rq[@"local"] = local;
    if (stage == 5 && totk_rt_compute_shared_request(control)) rq[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h
    rq[@"depth_minus_w"] = totk_depth_near_minus_w() ? @YES : @NO;   // nvnDeviceSetDepthMode: NEAR_IS_MINUS_W needs the GL -> Metal clip-z conversion in every vertex shader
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
    BOOL existed = [NSFileManager.defaultManager fileExistsAtPath:[totk_rt_dir() stringByAppendingFormat:@"/%@_b.metal", variant]];   // a re-translation of a broken variant is not a new one
    service_start();
    fprintf(g_svc_in, "%s\n", json_string(rq).UTF8String); fflush(g_svc_in);
    char line[2048];
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
    [vs addObject:@{@"variant": variant, @"deps": refl[@"deps"] ?: @{}}];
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

void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString *dir = totk_rt_dir();
        atomic_store(&g_new_at_count, atomic_load(&g_new_variants));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{   // ~45,000 directory entries: not on the present thread
            int64_t n = 0; DIR *d = opendir(dir.fileSystemRepresentation); struct dirent *e;
            if (d) { while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l > 8 && !strcmp(e->d_name + l - 8, "_b.metal")) n++; } closedir(d); }
            atomic_store(&g_cached_variants, n);
        });
    });
    uint64_t f = atomic_load(&g_new_variants); int64_t t = atomic_load(&g_cached_variants);
    if (fresh) *fresh = f;
    if (total) *total = t < 0 ? -1 : t + (int64_t)(f - atomic_load(&g_new_at_count));
    if (last_new_ns) *last_new_ns = atomic_load(&g_new_variant_ns);
}
#else
#if defined(GAME_ACNH)
/* Odyssey (2026-10-22): TOTK_SHADER_ASYNC=1 translates a variant that is not in the cache on background services instead
   of the submit thread, which otherwise stops presenting for ~0.3 s per new variant (a scene load needed 100+). Default on
   for Odyssey builds. Only a caller that may skip its draw (may_defer: nvn_mtl.m draw_may_skip) gets nil while the job
   runs; it looks again whenever totk_rt_completed() has moved. A caller whose result outlives the frame takes a queued job
   back and translates it in place, or waits for a running one (upstream bfdd085; without this a cold cache left Cap
   Kingdom black: a cube map drawn once at load was skipped and never redrawn). TOTK_SHADER_WORKERS services (default 4).
   A failed variant stays skipped. */
static int rt_async(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    static int v = -1;
#ifdef GAME_ODYSSEY   /* default on: without it the post-intro load stops presenting (22 October); TOTK_SHADER_ASYNC=0 for the old path */
    if (v < 0) { const char *e = getenv("TOTK_SHADER_ASYNC"); v = !e || atoi(e) > 0; }
#else
    if (v < 0) { const char *e = getenv("TOTK_SHADER_ASYNC"); v = e && atoi(e) > 0; }
#endif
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
        if (!fgets(line, sizeof line, out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(out));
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
    BOOL depth_minus_w = stage == 0 && totk_depth_near_minus_w();
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (stage == 0 && [v[@"depth_minus_w"] boolValue] != depth_minus_w) continue;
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
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy];
    if (stage == 5 && totk_rt_compute_shared_request(control)) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // its own variant name
    if (stage == 0) key[@"depth_minus_w"] = @(depth_minus_w);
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
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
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
    extern _Atomic uint64_t g_missed;
    static NSMutableSet<NSString *> *missed; if (!missed) missed = [NSMutableSet set];
    if (![missed containsObject:variant]) {
        [missed addObject:variant]; atomic_fetch_add(&g_missed, 1);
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
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
#elif defined(GAME_KIRBY)
/* Odyssey (2026-10-22): TOTK_SHADER_ASYNC=1 translates a variant that is not in the cache on background services instead
   of the submit thread, which otherwise stops presenting for ~0.3 s per new variant (a scene load needed 100+). Default on
   for Odyssey builds. Only a caller that may skip its draw (may_defer: nvn_mtl.m draw_may_skip) gets nil while the job
   runs; it looks again whenever totk_rt_completed() has moved. A caller whose result outlives the frame takes a queued job
   back and translates it in place, or waits for a running one (upstream bfdd085; without this a cold cache left Cap
   Kingdom black: a cube map drawn once at load was skipped and never redrawn). TOTK_SHADER_WORKERS services (default 4).
   A failed variant stays skipped. */
static int rt_async(void) {
#if TARGET_OS_IPHONE
    return 0;
#else
    static int v = -1;
#ifdef GAME_ODYSSEY   /* default on: without it the post-intro load stops presenting (22 October); TOTK_SHADER_ASYNC=0 for the old path */
    if (v < 0) { const char *e = getenv("TOTK_SHADER_ASYNC"); v = !e || atoi(e) > 0; }
#else
    if (v < 0) { const char *e = getenv("TOTK_SHADER_ASYNC"); v = e && atoi(e) > 0; }
#endif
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
        if (!fgets(line, sizeof line, out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(out));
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
    BOOL depth_minus_w = stage == 0 && totk_depth_near_minus_w();
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (stage == 0 && [v[@"depth_minus_w"] boolValue] != depth_minus_w) continue;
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
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy]; if (stage == 5 ? totk_rt_compute_shared_request(control) : 0) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // compute_shared.h: its own variant name
    if (stage == 0) key[@"depth_minus_w"] = @(depth_minus_w);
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
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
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
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
#else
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
        if (!fgets(line, sizeof line, out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(out));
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
    BOOL depth_minus_w = stage == 0 && totk_depth_near_minus_w();
    for (NSUInteger i = 0; i < vs.count; i++) {
        NSDictionary *v = vs[i];
        if (stage == 0 && [v[@"depth_minus_w"] boolValue] != depth_minus_w) continue;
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
    NSString *stage_name = stage == 0 ? @"vs" : stage == 1 ? @"ps" : stage == 5 ? @"cs" : nil;
    if (!stage_name) die("shader %s: NVN stage %d has no translation chain (tessellation/geometry)", shader.UTF8String, stage);
    uint8_t md[32]; NSMutableDictionary *key = [answers mutableCopy];
    if (stage == 5 && totk_rt_compute_shared_request(control)) key[@"shared"] = @(totk_rt_compute_shared_request(control));   // its own variant name
    if (stage == 0) key[@"depth_minus_w"] = @(depth_minus_w);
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
    if (!dm_write_file([NSData dataWithBytes:code + skip length:c1t - skip], code_path)) die("write shader code %s: %s", code_path.UTF8String, dm_file_why());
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
    if (!fgets(line, sizeof line, g_svc_out)) die("shader service exited while translating %s (%s)", variant.UTF8String, mng_service_why(g_svc_out));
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
#endif
#endif
#endif
#endif
#endif
