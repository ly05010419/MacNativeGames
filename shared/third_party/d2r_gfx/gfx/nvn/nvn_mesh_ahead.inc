/* Mesh pipelines built ahead of their first draw (user 2026-11-30: "游戏经常 卡 3秒" -> "最好的办法").
 *
 * Why: a mesh pipeline the archive does not hold is compiled at its first draw on the submit thread (mtk_pso), and the
 * frame waits: in the user's 22-minute Ocarina of Time session 40 were compiled there, 67.3 s in all, 8 of them 1 s or
 * more (11.7 s the longest), each a freeze of that length (qo_drain of the next present). None of the 8 was in any list:
 * the places were new. The game sets a mesh program's shaders long before it draws it: on the user's route (TOTK_PROG_TIMING
 * 2026-11-30, scratch/runs/2026-11/oot-route/mesh-lead-1) 335 mesh programs were set, 35 drawn, the first draw 22.4 s to
 * 31.7 s after nvnProgramSetShaders (median 30.7 s); the 9.4 s one of the session was among the 300 set and not drawn.
 *
 * What: when the game sets a program with a mesh stage (mtl_prog_prefetch, the game's thread), its task / mesh / fragment
 * shaders' variants (each shader of these games has one translation) and pass states from the lists' M rows make pipeline
 * keys, built on background queues through the draw's own path (mtk_row_variant -> mtk_build: the same archive key and
 * variant bits) and written into the archive, as the start-up warm-up writes. Nothing is skipped or guessed at the draw: a
 * pipeline not built yet, or another state, is compiled there as before.
 *
 * Second version (user 2026-11-30 "改123", the user's own session: 338 programs set, the background 190 behind, and the
 * one new pipeline drawn 320 ms after its ahead build had started, compiled twice side by side):
 *  1. the states a fragment shader was recorded with (53 of the device's 55 fragment shaders have one), the most used ones
 *     only for a fragment shader no list names;
 *  2. a draw whose pipeline the background is compiling waits for it (mtk_ahead_wait, at most 15 s) and takes it;
 *  3. a key the archive's index already holds is passed over without building it (325 of 796 were built only to be
 *     dropped).
 *
 * On an M1 or M2 (no MTLGPUFamilyApple9) it is off unless OOT_MESH_AHEAD=1: on an M2 Pro with macOS 27.2.1 the same build
 * froze in Ocarina of Time's forest with it and played on without it, Metal's compiler service busy at 86-140 % of a core
 * and ended by SIGBUS four times inside Apple's compiler (#2582). There a new pipeline is compiled at its first draw.
 *
 * OOT_MESH_AHEAD=0 turns it off; OOT_MESH_AHEAD_STATES=<n> (default 2) is how many of the most used states are built for
 * a fragment shader the lists do not name. The Mac only: the phone compiles no mesh pipeline (mtk_device_compiles). */
static int mtk_ahead_choice(const char *asked, int apple9) { return asked && *asked ? strcmp(asked, "0") != 0 : apple9; }
static int mtk_ahead_on(void) {
    static _Atomic int on = -1; int v = atomic_load_explicit(&on, memory_order_relaxed);
    if (v < 0) { int apple9 = [g_dev supportsFamily:MTLGPUFamilyApple9];
        v = mtk_ahead_choice(getenv("OOT_MESH_AHEAD"), apple9) && mtk_device_compiles();
        if (atomic_exchange(&on, v) < 0 && !v) MLOG("[mesh-ahead] off (%s)", apple9 ? "OOT_MESH_AHEAD=0 or no mesh compiles here" : "an M1 or M2, or no mesh compiles here; OOT_MESH_AHEAD=1 turns it on"); }
    return v;
}
static unsigned mtk_ahead_state_count(void) {
    static unsigned n; static dispatch_once_t once;
    dispatch_once(&once, ^{ const char *e = getenv("OOT_MESH_AHEAD_STATES"); long v = e ? strtol(e, NULL, 10) : 2; n = v < 1 ? 1 : v > 8 ? 8 : (unsigned)v; });
    return n;
}
static _Atomic uint64_t g_ahead_progs, g_ahead_rows, g_ahead_archived, g_ahead_built, g_ahead_failed, g_ahead_skipped, g_ahead_ns, g_ahead_last,
                        g_ahead_own, g_ahead_handed, g_ahead_wait_ns, g_ahead_timeouts;
/* The pass states of the lists' M rows (the app's pso_title.tsv / pso_manifest.tsv and this device's list), the shader
   pointers cleared: the most used first (top), and per fragment shader key the states it was recorded with (byfrag). Read
   once the lists' folder is known (shmap_load); nil until then. */
static NSArray<NSData *> *mtk_ahead_states(NSDictionary<NSString *, NSArray<NSData *> *> *__strong *byfrag_out) {
    static NSArray<NSData *> *top; static NSDictionary<NSString *, NSArray<NSData *> *> *byfrag; static os_unfair_lock lk = OS_UNFAIR_LOCK_INIT;
    os_unfair_lock_lock(&lk); NSArray *have = top; NSDictionary *hf = byfrag; os_unfair_lock_unlock(&lk);
    if (have) { *byfrag_out = hf; return have; }
    NSString *dir = g_shmap_path.stringByDeletingLastPathComponent;
    if (!dir) return nil;
    NSMutableArray<NSString *> *paths = [NSMutableArray arrayWithObjects:[dir stringByAppendingPathComponent:@"pso_title.tsv"],
                                         [dir stringByAppendingPathComponent:@"pso_manifest.tsv"], nil];
    NSString *dev = device_list(); if (dev) [paths addObject:dev];
    NSCountedSet<NSData *> *count = [NSCountedSet set]; NSMutableDictionary<NSString *, NSMutableOrderedSet<NSData *> *> *frag = [NSMutableDictionary dictionary];
    NSUInteger rows = 0;
    for (NSString *path in paths) @autoreleasepool {
        NSString *txt = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        for (NSString *line in [txt componentsSeparatedByString:@"\n"]) {
            if (![line hasPrefix:@"M\t"]) continue;
            NSArray<NSString *> *c = [line componentsSeparatedByString:@"\t"];
            pso_skey sk; if (c.count < 3 || pso_skey_parse(c[2].UTF8String, &sk) || sk.fz || sk.merged) continue;
            pso_key k = sk.k; k.vs = k.fs = k.fsfn = NULL;
            NSData *st = [NSData dataWithBytes:&k length:sizeof k];
            [count addObject:st]; rows++;
            NSString *fk = warm_key(sk.fs, sizeof sk.fs);
            if (fk.length) { if (!frag[fk]) frag[fk] = [NSMutableOrderedSet orderedSet]; [frag[fk] addObject:st]; }
        }
    }
    NSArray<NSData *> *sorted = [count.allObjects sortedArrayUsingComparator:^NSComparisonResult(NSData *a, NSData *b) {
        NSUInteger x = [count countForObject:a], y = [count countForObject:b]; return x > y ? NSOrderedAscending : x < y ? NSOrderedDescending : NSOrderedSame; }];
    unsigned n = mtk_ahead_state_count(); if (sorted.count > n) sorted = [sorted subarrayWithRange:NSMakeRange(0, n)];
    NSMutableDictionary<NSString *, NSArray<NSData *> *> *out = [NSMutableDictionary dictionary];
    NSUInteger one = 0; for (NSString *fk in frag) { out[fk] = frag[fk].array; one += frag[fk].count == 1; }
    NSMutableString *says = [NSMutableString string];
    for (NSData *d in sorted) [says appendFormat:@" %lu", (unsigned long)[count countForObject:d]];
    os_unfair_lock_lock(&lk); if (!top) { top = sorted; byfrag = out; } have = top; hf = byfrag; os_unfair_lock_unlock(&lk);
    MLOG("[mesh-ahead] on: %lu M rows, %lu pass states (the %lu most used, rows each:%s, for a fragment shader no list names); "
         "%lu fragment shaders with their own (%lu with one); OOT_MESH_AHEAD=0 off",
         (unsigned long)rows, (unsigned long)count.count, (unsigned long)sorted.count, says.UTF8String, (unsigned long)out.count, (unsigned long)one);
    *byfrag_out = hf;
    return have;
}
/* A shader's one variant, as the warm-up names it ("<variant>_b"); nil when it has none or more than one. */
static NSString *mtk_ahead_variant(NSString *shader) {
    NSArray<NSString *> *v = totk_rt_known_variants(shader);
    return v.count == 1 ? [v[0] stringByAppendingString:@"_b"] : nil;
}
/* The pipelines being compiled ahead, by archive key: NSNull while compiling, the pipeline once done when a draw is waiting
   for it (handed over in mtk_ahead_wait); removed when nobody waits. */
static pthread_mutex_t g_ahead_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_ahead_cv = PTHREAD_COND_INITIALIZER;
static NSMutableDictionary<NSString *, id> *g_ahead_flight; static NSCountedSet<NSString *> *g_ahead_waiters;
static int mtk_ahead_claim(NSString *akey) {
    pthread_mutex_lock(&g_ahead_mu);
    if (!g_ahead_flight) { g_ahead_flight = [NSMutableDictionary dictionary]; g_ahead_waiters = [NSCountedSet set]; }
    int fresh = !g_ahead_flight[akey]; if (fresh) g_ahead_flight[akey] = NSNull.null;
    pthread_mutex_unlock(&g_ahead_mu);
    return fresh;
}
static void mtk_ahead_release(NSString *akey, id<MTLRenderPipelineState> ps) {
    pthread_mutex_lock(&g_ahead_mu);
    if (ps && [g_ahead_waiters countForObject:akey]) g_ahead_flight[akey] = ps; else [g_ahead_flight removeObjectForKey:akey];
    pthread_cond_broadcast(&g_ahead_cv);
    pthread_mutex_unlock(&g_ahead_mu);
}
/* From mtk_build (a draw, the warm-up): nil unless the background is compiling akey; then the pipeline it made, after
   waiting for it (at most 15 s: then the caller compiles it as before). */
static id<MTLRenderPipelineState> mtk_ahead_wait(NSString *akey) {
    if (!akey || !mtk_ahead_on()) return nil;
    pthread_mutex_lock(&g_ahead_mu);
    id v = g_ahead_flight[akey];
    if (!v) { pthread_mutex_unlock(&g_ahead_mu); return nil; }
    [g_ahead_waiters addObject:akey];
    uint64_t t0 = bp_now(); struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 15;
    int timed_out = 0;
    while ((v = g_ahead_flight[akey]) == NSNull.null)
        if (pthread_cond_timedwait(&g_ahead_cv, &g_ahead_mu, &until) == ETIMEDOUT) { timed_out = 1; break; }
    [g_ahead_waiters removeObject:akey];
    id<MTLRenderPipelineState> got = v && v != NSNull.null ? v : nil;
    if (got && ![g_ahead_waiters countForObject:akey]) [g_ahead_flight removeObjectForKey:akey];
    pthread_mutex_unlock(&g_ahead_mu);
    uint64_t dt = bp_now() - t0; atomic_fetch_add(&g_ahead_wait_ns, dt);
    if (got) atomic_fetch_add(&g_ahead_handed, 1); else if (timed_out) atomic_fetch_add(&g_ahead_timeouts, 1);
    MLOG("[mesh-ahead] a draw %s %s after waiting %.1f ms", got ? "took the pipeline built ahead" : "compiles it itself", akey.UTF8String, dt / 1e6);
    return got;
}
static int mtk_ahead_archived(NSString *akey) {
    pthread_mutex_lock(&g_par_mu); int have = [g_par_have containsObject:akey]; pthread_mutex_unlock(&g_par_mu);
    return have;
}
static void mtk_ahead_report(void) {
    uint64_t now = bp_now(), last = atomic_load(&g_ahead_last);
    if (now - last < 5000000000ull || !atomic_compare_exchange_strong(&g_ahead_last, &last, now)) return;
    MLOG("[mesh-ahead] 累计：网格程序 %llu 个，管线 %llu 条（存档已有跳过 %llu、新编 %llu、失败 %llu；按片元着色器自己的格式 %llu 个程序），"
         "画的时候接过后台编好的 %llu 条（等了共 %.0f ms，超时 %llu），跳过 %llu 个程序，后台共 %.0f ms",
         (unsigned long long)g_ahead_progs, (unsigned long long)g_ahead_rows, (unsigned long long)g_ahead_archived, (unsigned long long)g_ahead_built,
         (unsigned long long)g_ahead_failed, (unsigned long long)g_ahead_own, (unsigned long long)g_ahead_handed, g_ahead_wait_ns / 1e6,
         (unsigned long long)g_ahead_timeouts, (unsigned long long)g_ahead_skipped, g_ahead_ns / 1e6);
}
/* The program's mesh pipelines, on a background queue. */
static void mtk_ahead_build(NSString *task, NSString *mesh, NSString *frag) {
    if (g_mtk_geometry || mtk_empty_export_on() || mtk_translation_mode()) { atomic_fetch_add(&g_ahead_skipped, 1); return; }   // diagnostics: as mtk_row_parse
    NSDictionary<NSString *, NSArray<NSData *> *> *byfrag = nil; NSArray<NSData *> *top = mtk_ahead_states(&byfrag);
    NSString *tv = task ? mtk_ahead_variant(task) : nil, *mv = mtk_ahead_variant(mesh), *fv = frag ? mtk_ahead_variant(frag) : nil;
    if (!top.count || !mv || (task && !tv) || (frag && !fv)) { atomic_fetch_add(&g_ahead_skipped, 1); return; }
    NSArray<NSData *> *own = fv ? byfrag[fv] : nil, *states = own.count ? own : top;   // 1: the fragment shader's own states
    if (own.count) atomic_fetch_add(&g_ahead_own, 1);
    static NSMutableDictionary<NSString *, NvShader *> *dict; static dispatch_once_t once; dispatch_once(&once, ^{ dict = [NSMutableDictionary dictionary]; });
    mtk_row r = {0};
    r.ms = warm_shader(dict, mv, 4); r.fs = fv ? warm_shader(dict, fv, 1) : nil; r.ts = tv ? warm_shader(dict, tv, 3) : nil;
    if (!r.ms || r.ms->mesh_kind != 2 || (fv && !r.fs) || (tv && (!r.ts || r.ts->mesh_kind != 1))) { atomic_fetch_add(&g_ahead_skipped, 1); return; }
    r.mkey = mv; r.fkey = fv; r.tkey = tv;
    int was_at = par_at; par_at = PAR_AT_AHEAD;   // counted as built ahead, not at a draw (par_lookup_note, par_count)
    g_mtk_in_ahead = 1; par_write_in_place = 1;   // written into the archive here, as the start-up warm-up writes (par_add), then flushed below
    for (NSData *st in states) @autoreleasepool {
        memset(&r.key, 0, sizeof r.key); memcpy(&r.key.p, st.bytes, sizeof r.key.p);
        r.key.p.vs = (__bridge void *)r.ms; r.key.p.fs = (__bridge void *)r.fs; r.key.p.fsfn = NULL;
        r.key.task = (__bridge void *)(r.ts ? r.ts->fn : nil);
        id<MTLFunction> base = nil; int pack = 0; mtk_row_variant(&r, &base, &pack);   // the draw's variant bits (mtk_pso)
        NSString *akey = mtk_archive_key(r.ts, r.ms, r.fs, &r.key);
        atomic_fetch_add(&g_ahead_rows, 1);
        if (!akey) continue;
        if (mtk_ahead_archived(akey)) { atomic_fetch_add(&g_ahead_archived, 1); continue; }   // 3: the archive has it: the draw takes it from there
        if (!mtk_ahead_claim(akey)) continue;   // the other queue is building it
        NSError *error = nil; int archived = 0; uint64_t t0 = bp_now();
        id<MTLRenderPipelineState> ps = mtk_build(r.ts, r.ms, r.fs, &r.key, base, pack, &error, &archived);
        mtk_ahead_release(akey, ps);   // 2: to a draw waiting for it
        uint64_t dt = bp_now() - t0; atomic_fetch_add(&g_ahead_ns, dt);
        if (!ps) { atomic_fetch_add(&g_ahead_failed, 1); continue; }   // one Metal refuses: its draw handles it as before (mtk_pso)
        atomic_fetch_add(archived ? &g_ahead_archived : &g_ahead_built, 1);
        if (!archived && dt > 100000000ull)
            MLOG("[mesh-ahead] built task %s mesh %s fragment %s in %.1f ms ahead of its draw", tv ? tv.UTF8String : "-", mv.UTF8String, fv ? fv.UTF8String : "-", dt / 1e6);
    }
    par_flush_thread(); par_write_in_place = 0; g_mtk_in_ahead = 0; par_at = was_at;
    mtk_ahead_report();
}
/* From mtl_prog_prefetch (nvnProgramSetShaders, the game's thread): a program with a mesh stage is queued once. */
static void mtk_ahead_note(const prog_t *p) {
    if (!p || !p->nstage || !mtk_ahead_on()) return;
    NSString *task = nil, *mesh = nil, *frag = nil;
    for (unsigned i = 0; i < p->nstage && i < 6; i++) {
        const uint8_t *control = p->sd[i].control; const void *code = (const void *)(uintptr_t)p->sd[i].data;
        if (!control || !code || !nvn2_ctl(control)) continue;
        uint32_t length = ctl_code_len(control); if (!length || length > 16 * 1024 * 1024) continue;
        int st = ctl_stage(control, code); if (st != 1 && st != 3 && st != 4) continue;
        char key[65]; shader_key_of(control, code, length, key);
        if (st == 4) mesh = @(key); else if (st == 3) task = @(key); else frag = @(key);
    }
    if (!mesh) return;
    NSString *id_ = [NSString stringWithFormat:@"%@|%@|%@", task ?: @"-", mesh, frag ?: @"-"];
    /* Two serial queues, taken in turn: two builds at a time, each queue on one thread. Not a concurrent queue whose blocks
       wait on a semaphore: every waiting block holds a dispatch worker, and the first version (2026-11-30) held 63 of them
       with 242 programs queued, the process's limit, so the predicted libraries' queue got no thread, its library never
       compiled and the submit thread waited for it in sync_ahead_rest forever (the route's replay froze at frame 2051;
       sample: 61 mesh-ahead threads in semaphore_wait, 2 compiling, 0 on totk.predicted-libraries). */
    enum { MTK_AHEAD_QUEUES = 2 };
    static NSMutableSet<NSString *> *seen; static dispatch_queue_t qs[MTK_AHEAD_QUEUES]; static _Atomic unsigned next; static os_unfair_lock lk = OS_UNFAIR_LOCK_INIT;
    static dispatch_once_t once; dispatch_once(&once, ^{
        seen = [NSMutableSet set];
        for (int i = 0; i < MTK_AHEAD_QUEUES; i++)
            qs[i] = dispatch_queue_create("totk.mesh-ahead", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    });
    os_unfair_lock_lock(&lk); BOOL fresh = ![seen containsObject:id_]; if (fresh) [seen addObject:id_]; os_unfair_lock_unlock(&lk);
    if (!fresh) return;
    atomic_fetch_add(&g_ahead_progs, 1);
    dispatch_async(qs[atomic_fetch_add(&next, 1) % MTK_AHEAD_QUEUES], ^{ @autoreleasepool { mtk_ahead_build(task, mesh, frag); } });
}
