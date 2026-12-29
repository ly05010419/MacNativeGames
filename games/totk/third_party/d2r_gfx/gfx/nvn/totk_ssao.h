// TOTK_SSAO=1 (Mac only, off by default): a tunable version of the screen-space ambient occlusion both games compute in
// their shadow pre-pass. Game-specific and never needed to run the game; included by nvn_mtl.m after totk_msl_library.
// Its hooks there: the NvShader field ssao_slot, dm_gfx_set_flag (ssao_flag), shader_load (ssao_patch, ssao_put),
// variant_library (SSAO_MARK: patched sources stay out of the recorded variants) and pso_archive_key (patched pipelines
// stay out of the pipeline archive).
// Why the shader and not the game's settings: the AO the player sees is computed inside the shadow pre-pass fragment
// shader (TOTK 1.4.3 9a5e3335514e4cbb / abbbf48f9b5e6598 and TotK 1.2.1 dd93068627010533 / 67acb7c322ece44d at render/4,
// BotW 1.9.0 0eeb23f2b287a638 at render/2) and written to the shadow mask's .z. Pair count, radius and strength are
// literals or the shader's own c1 constants, so the game's ssao_parameter data and its agl::sdw::SSAO fields do not reach
// the screen.

/* On the Mac those shaders are rebuilt when they load (shader_load) with a tunable AO, always (user 2026-10-30: the
   settings panel's level acts at once, also from off), unless TOTK_SSAO=0 keeps the shipped ones. Its parameters sit in a free
   float4 of the shader's own c1 (TOTK c1[48], BotW c1[3]): x strength, y radius scale, z extra pairs; all 0 = the stock
   result, bit for bit. TOTK_SSAO_STRENGTH / TOTK_SSAO_RADIUS (percent) / TOTK_SSAO_PAIRS
   set the start values, "flag ssao_strength_pct | ssao_radius_pct | ssao_pairs <n>" change them in play (the draw reads
   c1 from that memory, so no pipeline is rebuilt: an A/B on one frozen view). */
/* The settings panel's choice (Mac, runtime/settings_panel.h, ssao.txt): strength and radius in percent, 0 = off (the
   parameters all 0: the stock AO, bit for bit). Given before the guest starts (dm_gfx_ssao_start): the start values when
   TOTK_SSAO_STRENGTH / TOTK_SSAO_RADIUS are unset. */
static _Atomic int g_ssao_saved;
static int ssao_on(void) {
#if TARGET_OS_IPHONE
    return 0;   // iOS loads prebuilt libraries: no source to rebuild
#else
    static int on; static dispatch_once_t once;   // shader_load runs on the warm-up threads at once
    /* Not for a device's libraries (the iPhone / iPad pipeline-archive tool on the Mac): the device draws the stock AO. */
    dispatch_once(&once, ^{ const char *e = getenv("TOTK_SSAO"); on = e ? strcmp(e, "0") != 0 : !shader_device_libs();
        MLOG("[ssao] %s", on ? "the AO shaders are rebuilt with tunable parameters (the settings panel, flag ssao_strength_pct / ssao_radius_pct / ssao_pairs; TOTK_SSAO=0 keeps the shipped ones)"
                             : "the shipped AO shaders (TOTK_SSAO=0 or a device's libraries)"); });
    return on;
#endif
}
/* Locked atomic SSAO configuration snapshot: strength %, radius %, extra pairs, and off-bitmask are published together
   under g_ssao_lock with a single monotonic generation bump so concurrent drawers never observe torn strength/radius pairs. */
static struct { int v[3], off, inited; uint64_t gen; } g_ssao_cfg = {{-1, -1, -1}, 0, 0, 1};
static const char *const k_ssao_env[3] = {"TOTK_SSAO_STRENGTH", "TOTK_SSAO_RADIUS", "TOTK_SSAO_PAIRS"};
static const int k_ssao_max[3] = {800, 400, 8};
static os_unfair_lock g_ssao_lock = OS_UNFAIR_LOCK_INIT;
static _Atomic uint64_t g_ssao_gen = 1;
static _Atomic int g_ssao_failed_n;   // > 0 if any AO shader failed patch/compile and fell back to stock
static void ssao_init_locked(void) {
    if (g_ssao_cfg.inited) return;
    int saved = atomic_load(&g_ssao_saved);
    for (int i = 0; i < 3; i++) {
        const char *e = getenv(k_ssao_env[i]);
        int v = e ? atoi(e) : (i < 2 ? saved : 0);
        g_ssao_cfg.v[i] = v < 0 ? 0 : v > k_ssao_max[i] ? k_ssao_max[i] : v;
    }
    g_ssao_cfg.inited = 1;
}
static void ssao_snapshot_locked(float p[4], uint64_t *gen_out) {
    ssao_init_locked();
    p[0] = g_ssao_cfg.v[0] / 100.0f; p[1] = g_ssao_cfg.v[1] / 100.0f;
    p[2] = (float)g_ssao_cfg.v[2]; p[3] = (float)g_ssao_cfg.off;
    if (gen_out) *gen_out = g_ssao_cfg.gen;
}
static void ssao_snapshot(float p[4], uint64_t *gen_out) {
    os_unfair_lock_lock(&g_ssao_lock);
    ssao_snapshot_locked(p, gen_out);
    os_unfair_lock_unlock(&g_ssao_lock);
}
#define SSAO_MARK "// totk-ssao\n"   // first line of a patched source and of every variant made from it (variant_library)

/* GPU-safe c1 ring slot selector: never overwrites a slot whose last bound submission fence > done (still in flight on GPU).
   Returns the slot index [0..3] and sets *evict_out = 1 if all 4 slots are still in flight (caller allocates a fresh buffer
   and retires the old slot via defer_obj_release). Pure C for deterministic concurrency / ring-rotation tests. */
enum { SSAO_C1_RING = 4 };
static inline int ssao_ring_pick(const uint64_t fences[SSAO_C1_RING], int cur, uint64_t done, int *evict_out) {
    for (int k = 1; k < SSAO_C1_RING; k++) {
        int j = (cur + k) % SSAO_C1_RING;
        if (fences[j] <= done) { *evict_out = 0; return j; }
    }
    if (cur >= 0 && cur < SSAO_C1_RING && fences[cur] <= done) { *evict_out = 0; return cur; }
    *evict_out = 1;
    return (cur + 1) % SSAO_C1_RING;
}
#ifdef NVN_SHADER_HAS_SSAO_RING
static id<MTLBuffer> ssao_alloc_c1(NvShader *o, const float p[4]) {
    id<MTLBuffer> b = [g_dev newBufferWithLength:C1_DECL_SIZE options:MTLResourceStorageModeShared];
    if (!b) MDIE("ssao c1 缓冲分配失败");
    res_add(b);
    memset(b.contents, 0, C1_DECL_SIZE);
    size_t len = o->rf.c1_len;
    if (len > C1_DECL_SIZE) len = C1_DECL_SIZE;
    if (o->rf.c1 && len) memcpy(b.contents, o->rf.c1, len);
    memcpy((uint8_t *)b.contents + 16u * (unsigned)o->ssao_slot, p, 16);
    return b;
}
static void ssao_put(NvShader *o) {   // after c1_store, before any draw can read the slot
    float p[4]; uint64_t gen = 0; ssao_snapshot(p, &gen);
    id<MTLBuffer> b = ssao_alloc_c1(o, p);
    o->ssao_ring[0] = b; o->ssao_gpu[0] = b.gpuAddress; o->ssao_fence[0] = 0; o->ssao_gen[0] = gen; o->ssao_cur = 0;
    for (int k = 1; k < SSAO_C1_RING; k++) { o->ssao_ring[k] = nil; o->ssao_gpu[k] = 0; o->ssao_fence[k] = 0; o->ssao_gen[k] = 0; }
    o->c1buf = b; o->c1_gpu = b.gpuAddress; o->c1off = 0;
    MLOG("[ssao] %s: GPU-safe c1 ring (%d slots), parameters at +%zu", o->key, SSAO_C1_RING, 16u * (size_t)o->ssao_slot);
}
/* Draw-time c1 bind for patched SSAO shaders (submit thread): rotates across GPU-idle ring slots whenever g_ssao_gen
   advances, retiring overflow buffers via defer_obj_release so in-flight GPU reads are never mutated in place. */
static void ssao_c1_bind(NvShader *o, __unsafe_unretained id<MTLBuffer> *cb_out, uint64_t *gpu_out) {
    uint64_t sub_fence = g_fence + 1;
    uint64_t cur_gen = atomic_load_explicit(&g_ssao_gen, memory_order_acquire);
    int cur = o->ssao_cur;
    if (cur >= 0 && cur < SSAO_C1_RING && o->ssao_ring[cur] && o->ssao_gen[cur] == cur_gen) {
        o->ssao_fence[cur] = sub_fence;
        *cb_out = o->ssao_ring[cur]; *gpu_out = o->ssao_gpu[cur];
        return;
    }
    float p[4]; uint64_t gen = 0; ssao_snapshot(p, &gen);
    uint64_t done = __atomic_load_n(&g_done, __ATOMIC_ACQUIRE);
    int evict = 0;
    int j = ssao_ring_pick(o->ssao_fence, cur, done, &evict);
    if (!o->ssao_ring[j] || evict) {
        id<MTLBuffer> nb = ssao_alloc_c1(o, p);
        if (o->ssao_ring[j]) defer_obj_release(o->ssao_ring[j]);
        o->ssao_ring[j] = nb; o->ssao_gpu[j] = nb.gpuAddress;
    } else {
        memcpy((uint8_t *)o->ssao_ring[j].contents + 16u * (unsigned)o->ssao_slot, p, 16);
    }
    o->ssao_gen[j] = gen; o->ssao_fence[j] = sub_fence; o->ssao_cur = j;
    *cb_out = o->ssao_ring[j]; *gpu_out = o->ssao_gpu[j];
}
#else
static void ssao_put(NvShader *o) {   // fallback for symlinked graphics layers whose NvShader predates ssao_ring
    float p[4]; ssao_snapshot(p, NULL);
    memcpy((uint8_t *)o->c1buf.contents + o->c1off + 16u * (unsigned)o->ssao_slot, p, 16);
}
#endif

/* "flag ssao_strength_pct | ssao_radius_pct | ssao_pairs <n>" (dm_gfx_set_flag): 1 when the name is one of them. */
static int ssao_flag(const char *name, int v) {
    if (strcmp(name, "ssao_strength_pct") && strcmp(name, "ssao_radius_pct") && strcmp(name, "ssao_pairs")) return 0;
    int i = name[5] == 's' ? 0 : name[5] == 'r' ? 1 : 2;
    if (v < 0 || v > k_ssao_max[i]) { MLOG("[flag] %s requires 0..%d (0 = stock)", name, k_ssao_max[i]); return 1; }
    float p[4];
    os_unfair_lock_lock(&g_ssao_lock);
    ssao_init_locked();
    g_ssao_cfg.v[i] = v;
    uint64_t gen = ++g_ssao_cfg.gen;
    atomic_store_explicit(&g_ssao_gen, gen, memory_order_release);
    ssao_snapshot_locked(p, NULL);
    os_unfair_lock_unlock(&g_ssao_lock);
    if (!ssao_on()) { MLOG("【红】[flag] %s = %d kept, but the game started without TOTK_SSAO=1: no shader carries the parameters", name, v); return 1; }
    MLOG("[flag] %s = %d: AO strength %.2f, radius %.2f, extra pairs %.0f (gen %llu; 0 = stock)", name, v, p[0], p[1], p[2], (unsigned long long)gen); return 1;
}

/* The settings panel's row (Mac): dm_gfx_ssao_start before the guest starts, with the saved strength / radius percent
   (0 = off); dm_gfx_ssao_locked when the environment decides; dm_gfx_ssao_live whether this run's shaders carry the
   parameters (0 with TOTK_SSAO=0 or when any AO shader fell back to stock); dm_gfx_ssao_set updates strength & radius
   atomically in a single snapshot so no draw can observe a torn pair. */
void dm_gfx_ssao_start(int pct) { atomic_store(&g_ssao_saved, pct > 0 ? pct : 0); }
int dm_gfx_ssao_locked(void) { return getenv("TOTK_SSAO") || getenv("TOTK_SSAO_STRENGTH") || getenv("TOTK_SSAO_RADIUS"); }
int dm_gfx_ssao_live(void) { return ssao_on() && atomic_load(&g_ssao_failed_n) == 0; }
/* The effect switches (totk_fx.h): the AO (bit 0; TOTK and BotW 1.9.0/NS2) or the sun's shadows (bit 1; TOTK 1.4.3). */
static void ssao_set_off_bit(int bit, int off) {
    os_unfair_lock_lock(&g_ssao_lock);
    ssao_init_locked();
    if (off) g_ssao_cfg.off |= bit; else g_ssao_cfg.off &= ~bit;
    uint64_t gen = ++g_ssao_cfg.gen;
    atomic_store_explicit(&g_ssao_gen, gen, memory_order_release);
    os_unfair_lock_unlock(&g_ssao_lock);
}
static void ssao_set_off(int off) { ssao_set_off_bit(1, off); }
static void ssao_set_shadow_off(int off) { ssao_set_off_bit(2, off); }
void dm_gfx_ssao_set(int pct) {
    if (!ssao_on()) return;
    int s = pct < 0 ? 0 : pct > k_ssao_max[0] ? k_ssao_max[0] : pct;
    int r = pct < 0 ? 0 : pct > k_ssao_max[1] ? k_ssao_max[1] : pct;
    float p[4];
    os_unfair_lock_lock(&g_ssao_lock);
    ssao_init_locked();
    g_ssao_cfg.v[0] = s;
    g_ssao_cfg.v[1] = r;
    uint64_t gen = ++g_ssao_cfg.gen;
    atomic_store_explicit(&g_ssao_gen, gen, memory_order_release);
    ssao_snapshot_locked(p, NULL);
    os_unfair_lock_unlock(&g_ssao_lock);
    MLOG("[ssao] panel set %d%%: AO strength %.2f, radius %.2f, extra pairs %.0f (gen %llu)", pct, p[0], p[1], p[2], (unsigned long long)gen);
}

/* TOTK_SSAO source rewrite. The helper goes in front of the fragment entry and the one line that stores the AO value
   (into the shadow-mask .z) calls it instead; every other line, including the screen-space shadow march after it that
   reuses the AO temporaries, is untouched. The helper returns the stock value itself while its parameters are all 0. The
   anchors are the translation's temporaries (chains v6 BotW / v7 TOTK, checked on all seven seed and cache variants; chain
   v8 on 2026-10-29: TOTK's four variants patched in play, BotW's two seed sources patched and compiled offline): another
   translation does not match, and the shader stays stock with a red line. */
static const char k_ssao_helper_totk[] =
    "// ---- TOTK_SSAO: tunable variant of the AO computed in the shadow pre-pass (inserted by the AO patch) ----\n"
    "// Stock: Alchemy-style AO, 8 taps along one rotated screen axis at +/-0.005, +/-0.015, +/-0.025, +/-0.035 (c1[34].y..c1[36].x),\n"
    "// per tap clamp((n.v - 0.03) / (v.v + 1e-4)), occlusion = clamp(sum * 2/N) with N = 8 (the stock \"* 0.25\"), AO = 1 - occlusion.\n"
    "// p = this shader's own c1[48]: x strength (multiplier on the occlusion term, <= 0 -> 1, at most 8), y radius scale\n"
    "// (<= 0 -> 1, else 0.25 .. 4),\n"
    "// z extra +/- tap pairs on the perpendicular axis (0..8, rounded), w the effect switches (bit 0 no AO here; bit 1 no\n"
    "// shadows, at the shadow store). p.xyz == 0 returns the stock value untouched.\n"
    "static inline float totk_ssao_tap(float2 uv, float2 dir, float d, float2 fr, float3 pc, float3 nrm,\n"
    "                                  float zs, float zb, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    // Same operations, in the same order, as one stock tap (view position from linear depth, v = tap - centre).\n"
    "    float2 t = float2(fma(dir.x, d, uv.x), fma(dir.y, d, uv.y));\n"
    "    float z = fma(tex.sample(smp, select(t, float2(0.0), isnan(t))).x, zs, zb);\n"
    "    float vx = fma(z, -((t.x + (-0.5)) * fr.x), -pc.x);\n"
    "    float vy = fma(z, -((t.y + (-0.5)) * fr.y), -pc.y);\n"
    "    float vz = pc.z + (-z);\n"
    "    float nv = fma(nrm.z, vz, fma(nrm.y, vy, nrm.x * vx));\n"
    "    float vv = fma(vz, vz, fma(vy, vy, vx * vx));\n"
    "    return fast::clamp((nv + (-0.02999999932944774627685546875)) * (1.0 / spvFAdd(vv, 9.9999997473787516355514526367188e-05)), 0.0, 1.0);\n"
    "}\n"
    "\n"
    "static inline float totk_ssao_ao(float stock_ao, float stock_sum, float4 p, float2 uv, float2 dir, float2 fr, float3 pc,\n"
    "                                 float3 nrm, float zs, float zb, constant float4* c1, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    p = select(p, float4(0.0), isnan(p));                 // a NaN parameter counts as 0\n"
    "    if (fmod(p.w, 2.0) >= 0.5)\n"
    "        return 1.0;                                        // the effect switch: nothing occluded\n"
    "    if (all(p.xyz == float3(0.0)))\n"
    "        return stock_ao;                                   // all zero: the stock value, bit for bit\n"
    "    const float s = p.x > 0.0 ? min(p.x, 8.0) : 1.0;\n"
    "    const float r = p.y > 0.0 ? clamp(p.y, 0.25, 4.0) : 1.0;\n"
    "    const int n = p.z >= 0.5 ? int(min(p.z, 8.0) + 0.5) : 0;\n"
    "    float sum = stock_sum;                                 // the stock 8-tap sum (before \"* 0.25\")\n"
    "    if (r != 1.0)\n"
    "    {\n"
    "        // Re-sample the stock axis at scaled distances; summed in the stock association order.\n"
    "        float a1 = totk_ssao_tap(uv, dir, c1[34].z * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a2 = totk_ssao_tap(uv, dir, c1[34].y * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a3 = totk_ssao_tap(uv, dir, c1[35].x * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a4 = totk_ssao_tap(uv, dir, c1[34].w * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a5 = totk_ssao_tap(uv, dir, c1[35].z * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a6 = totk_ssao_tap(uv, dir, c1[35].y * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a7 = totk_ssao_tap(uv, dir, c1[35].w * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        float a8 = totk_ssao_tap(uv, dir, c1[36].x * r, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        sum = (a8 + a7) + (((a1 + a2) + (a3 + a4)) + (a5 + a6));\n"
    "    }\n"
    "    if (n > 0)\n"
    "    {\n"
    "        // Extra pairs on the perpendicular axis, evenly spaced over the full radius R = c1[36].x + c1[34].z (0.04) at\n"
    "        // R (k - 0.5) / n: n = 4 gives the stock distances +/-0.005 .. 0.035, so more pairs smooth without lightening.\n"
    "        const float2 perp = float2(-dir.y, dir.x);\n"
    "        const float R = (c1[36].x + c1[34].z) * r;\n"
    "        float e = 0.0;\n"
    "        for (int k = 1; k <= n; k++)\n"
    "        {\n"
    "            const float d = R * ((float(k) - 0.5) / float(n));\n"
    "            e += totk_ssao_tap(uv, perp, d, fr, pc, nrm, zs, zb, tex, smp) + totk_ssao_tap(uv, perp, -d, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        }\n"
    "        sum += e;\n"
    "    }\n"
    "    // Stock normalisation 2/N (N = 8 -> 0.25), then strength, then radius (a tap's term falls about as 1/distance, so\n"
    "    // without * r a wider radius would read lighter), then the stock clamp and 1 - x.\n"
    "    const float occ = fast::clamp(sum * (2.0 / float(8 + 2 * n)) * s * r, 0.0, 1.0);\n"
    "    return (-occ) + 1.0;\n"
    "}\n"
    "// ---- end TOTK_SSAO ----\n";
static const char k_ssao_helper_botw[] =
    "// ---- TOTK_SSAO (BotW AO in shadow pre-pass 0eeb23f2b287a638, written to .z): live parameters in this shader's c1[3] ----\n"
    "// p = c1[3]: x strength (multiplier on the occlusion term, 0 -> 1, at most 8), y radius scale (tap distances, 0 -> 1,\n"
    "// else 0.25 .. 4), z extra rotated copies of the stock inner/outer pair set (1..3; 0 -> none), each thresholded and\n"
    "// clamped on its own and averaged with the stock set afterwards (so the mean darkness stays and the noise drops), w the\n"
    "// effect switch (bit 0 no AO: nothing occluded, whatever x, y, z say; totk_fx.h).\n"
    "// p == 0 returns the stock value untouched. The pair maths repeats the stock code operation for operation, so any p with\n"
    "// x in {0,1}, y in {0,1}, z == 0 also gives the stock value bit for bit (same 4 tap depths, same order of operations).\n"
    "static inline float totk_ssao_tap(texture2d<float> t, sampler s, float2 uv)\n"
    "{\n"
    "    return t.sample(s, select(uv, float2(0.0), isnan(uv))).x;\n"
    "}\n"
    "// Offset of a pair with base vector k = (along, across) rotated by the noise direction (nx, ny); x is scaled by asp.\n"
    "// Same expressions as stock _873/_871 (pair 0) and _877/_875 (pair 1).\n"
    "static inline float2 totk_ssao_off(float nx, float ny, float asp, float2 k)\n"
    "{\n"
    "    float ay = asp * ny;\n"
    "    float ax = asp * nx;\n"
    "    return float2(fma(ax, k.x, ay * -k.y), fma(ny, k.x, nx * k.y));\n"
    "}\n"
    "// One pair (tm = depth at centre - offset, tp = centre + offset); returns (A, B) exactly as stock _1021/_1023.\n"
    "static inline float2 totk_ssao_pair(float c, float tm, float tp, float K, float F, float g, float4 q0, float4 q1)\n"
    "{\n"
    "    float dm = fma(c, q0.w, -tm);\n"
    "    float dp = fma(c, q0.w, -tp);\n"
    "    float sm = fast::clamp(fma(K * dm, g, 0.5), 0.0, 1.0);\n"
    "    float sp = fast::clamp(fma(K * dp, g, 0.5), 0.0, 1.0);\n"
    "    float fm = fast::clamp(fma(F, -dm, q1.y), 0.0, 1.0);\n"
    "    float fp = fast::clamp(fma(F, -dp, q1.y), 0.0, 1.0);\n"
    "    float am = fma(-sm + 0.5, fm, q1.z);\n"
    "    float ap = fma(-sp + 0.5, fp, q1.z);\n"
    "    return float2(fma(fp, sp + -am, am), fma(fm, sm + -ap, ap));\n"
    "}\n"
    "static inline float totk_ssao_botw(float stock, float4 p, float4 q0, float4 q1, float4 q2, float c3_16x,\n"
    "                                   texture2d<float> dt, sampler ds, float u, float v, float nzx, float nzw, float asp,\n"
    "                                   float c, float t0m, float t0p, float t1m, float t1p)\n"
    "{\n"
    "    p = select(p, float4(0.0), isnan(p));\n"
    "    if (fmod(p.w, 2.0) >= 0.5) return 1.0;                   // the effect switch: nothing occluded\n"
    "    if (all(p == float4(0.0))) return stock;\n"
    "    const float w0 = 0.2545439898967742919921875;            // stock inner-pair weight (literal)\n"
    "    const float w1 = q2.y;                                     // stock outer-pair weight c1[2].y\n"
    "    const float s = p.x > 0.0 ? min(p.x, 8.0) : 1.0;\n"
    "    const float r = p.y > 0.0 ? clamp(p.y, 0.25, 4.0) : 1.0;\n"
    "    const int n = int(clamp(rint(p.z), 0.0, 3.0));   // extra rotated sets (BotW: at most 3)\n"
    "    const float K = c3_16x * 20.0;                             // stock _911\n"
    "    const float F = c3_16x * 0.833333313465118408203125;       // stock _939\n"
    "    const float nx = fma(nzx, 2.0, -1.0);                      // stock _857\n"
    "    const float ny = fma(nzw, 2.0, -1.0);                      // stock _855\n"
    "    float2 k0 = float2(q0.z, 0.00199665012769401073455810546875);   // inner pair, |k| 0.0200 at 5.7 deg\n"
    "    float2 k1 = float2(q1.w, 0.0364835001528263092041015625);       // outer pair, |k| 0.0367 at 95.7 deg\n"
    "    if (r != 1.0) {\n"
    "        k0 *= r;\n"
    "        k1 *= r;\n"
    "        float2 o0 = totk_ssao_off(nx, ny, asp, k0);\n"
    "        float2 o1 = totk_ssao_off(nx, ny, asp, k1);\n"
    "        t0m = totk_ssao_tap(dt, ds, float2(u + -o0.x, v + -o0.y));\n"
    "        t0p = totk_ssao_tap(dt, ds, float2(u + o0.x, v + o0.y));\n"
    "        t1m = totk_ssao_tap(dt, ds, float2(u + -o1.x, v + -o1.y));\n"
    "        t1p = totk_ssao_tap(dt, ds, float2(u + o1.x, v + o1.y));\n"
    "    }\n"
    "    float2 P0 = totk_ssao_pair(c, t0m, t0p, K, F, q1.x, q0, q1);   // gain c1[1].x\n"
    "    float2 P1 = totk_ssao_pair(c, t1m, t1p, K, F, q2.x, q0, q1);   // gain c1[2].x\n"
    "    float sum = fma(P1.x, w1, P0.x * w0) + fma(P1.y, w1, P0.y * w0);   // stock _1037 + _1039 = _1041\n"
    "    float occ = fast::clamp((sum + -0.4321855008602142333984375) * 6.0 * s, 0.0, 1.0);\n"
    "    if (n > 0) {   // m extra full stock pair sets rotated by 90 b / (m + 1) deg; occlusion averaged after the threshold / clamp\n"
    "        const int m = n;\n"
    "        for (int b = 1; b <= m; b++) {\n"
    "            const float a = 1.57079632679 * float(b) / float(m + 1);\n"
    "            const float cr = cos(a), sr = sin(a);\n"
    "            const float rx = fma(nx, cr, -(ny * sr)); const float ry = fma(nx, sr, ny * cr);\n"
    "            float2 o0 = totk_ssao_off(rx, ry, asp, k0), o1 = totk_ssao_off(rx, ry, asp, k1);\n"
    "            float2 A = totk_ssao_pair(c, totk_ssao_tap(dt, ds, float2(u - o0.x, v - o0.y)), totk_ssao_tap(dt, ds, float2(u + o0.x, v + o0.y)), K, F, q1.x, q0, q1);\n"
    "            float2 B = totk_ssao_pair(c, totk_ssao_tap(dt, ds, float2(u - o1.x, v - o1.y)), totk_ssao_tap(dt, ds, float2(u + o1.x, v + o1.y)), K, F, q2.x, q0, q1);\n"
    "            float sb = fma(B.x, w1, A.x * w0) + fma(B.y, w1, A.y * w0);\n"
    "            occ += fast::clamp((sb + -0.4321855008602142333984375) * 6.0 * s, 0.0, 1.0);\n"
    "        }\n"
    "        occ *= 1.0 / float(m + 1);\n"
    "    }\n"
    "    return -occ + 1.0;\n"
    "}\n";
/* The NS2 Edition's shadow pre-pass (f44b332c5b9fd797 / bb440a94a646f921, 1.4.3's 9a5e3335 / abbbf48f built for its GPU:
   the same three or four colour targets, the same five shadow-map comparisons into .x, 2026-12-12): its compiler folded
   the tap distances into literals (+/-0.005 .. +/-0.035, no c1[34..36]) and takes the view position's first term from
   the tap's y, so its own tap; the rest is 1.4.3's helper. */
static const char k_ssao_helper_tk2[] =
    "// ---- TOTK_SSAO (the NS2 Edition's AO in the shadow pre-pass): live parameters in this shader's c1[48] ----\n"
    "static inline float tk2_ssao_tap(float2 uv, float2 dir, float d, float2 fr, float3 pc, float3 nrm,\n"
    "                                 float zs, float zb, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    // One stock tap: view position from linear depth, v = tap - centre (its first term from the tap's y).\n"
    "    float2 t = float2(fma(dir.x, d, uv.x), fma(dir.y, d, uv.y));\n"
    "    float z = fma(tex.sample(smp, select(t, float2(0.0), isnan(t))).x, zs, zb);\n"
    "    float vx = fma(-z, fr.y * (t.y + (-0.5)), -pc.x);\n"
    "    float vy = fma(-z, fr.x * (t.x + (-0.5)), -pc.y);\n"
    "    float vz = pc.z + (-z);\n"
    "    float nv = fma(nrm.z, vz, fma(nrm.y, vy, nrm.x * vx));\n"
    "    float vv = fma(vz, vz, fma(vy, vy, vx * vx));\n"
    "    return fast::clamp((nv + (-0.02999999932944774627685546875)) * (1.0 / spvFAdd(vv, 9.9999997473787516355514526367188e-05)), 0.0, 1.0);\n"
    "}\n"
    "\n"
    "static inline float tk2_ssao_ao(float stock_ao, float stock_sum, float4 p, float2 uv, float2 dir, float2 fr, float3 pc,\n"
    "                                float3 nrm, float zs, float zb, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    p = select(p, float4(0.0), isnan(p));                 // a NaN parameter counts as 0\n"
    "    if (fmod(p.w, 2.0) >= 0.5)\n"
    "        return 1.0;                                        // the effect switch: nothing occluded\n"
    "    if (all(p.xyz == float3(0.0)))\n"
    "        return stock_ao;                                   // all zero: the stock value, bit for bit\n"
    "    const float s = p.x > 0.0 ? min(p.x, 8.0) : 1.0;\n"
    "    const float r = p.y > 0.0 ? clamp(p.y, 0.25, 4.0) : 1.0;\n"
    "    const int n = p.z >= 0.5 ? int(min(p.z, 8.0) + 0.5) : 0;\n"
    "    float sum = stock_sum;                                 // the stock 8-tap sum (before \"* 0.25\")\n"
    "    if (r != 1.0)\n"
    "    {\n"
    "        sum = 0.0;                                         // the stock axis at scaled distances\n"
    "        for (int k = 0; k < 4; k++)\n"
    "        {\n"
    "            const float d = (0.004999999888241291046142578125 + 0.00999999977648258209228515625 * float(k)) * r;\n"
    "            sum += tk2_ssao_tap(uv, dir, d, fr, pc, nrm, zs, zb, tex, smp) + tk2_ssao_tap(uv, dir, -d, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        }\n"
    "    }\n"
    "    if (n > 0)\n"
    "    {\n"
    "        // Extra pairs on the perpendicular axis over the full radius R = 0.04 at R (k - 0.5) / n, as 1.4.3's helper.\n"
    "        const float2 perp = float2(-dir.y, dir.x);\n"
    "        const float R = 0.039999999105930328369140625 * r;\n"
    "        float e = 0.0;\n"
    "        for (int k = 1; k <= n; k++)\n"
    "        {\n"
    "            const float d = R * ((float(k) - 0.5) / float(n));\n"
    "            e += tk2_ssao_tap(uv, perp, d, fr, pc, nrm, zs, zb, tex, smp) + tk2_ssao_tap(uv, perp, -d, fr, pc, nrm, zs, zb, tex, smp);\n"
    "        }\n"
    "        sum += e;\n"
    "    }\n"
    "    const float occ = fast::clamp(sum * (2.0 / float(8 + 2 * n)) * s * r, 0.0, 1.0);\n"
    "    return (-occ) + 1.0;\n"
    "}\n"
    "// ---- end TOTK_SSAO ----\n";
/* Breath of the Wild NS2's shadow pre-pass (9cdb346fa26cfe73, uking_sys.product.sbfsha uking_deferred_enable_direct_ssao=1):
   Nintendo replaced 1.9.0's 4-tap pair AO with 8-tap Alchemy AO using a 4x4 dither table in c1[0..7], radius in c4[64].w,
   material bias in _1283 (c4[64].x or 0.03) and strength gain in _1675 (c4[64].y[*c4[64].z]). c1[8] is zero-filled and unread. */
static const char k_ssao_helper_bw2[] =
    "// ---- TOTK_SSAO (BotW NS2's Alchemy AO in the shadow pre-pass 9cdb346fa26cfe73): live parameters in c1[8] ----\n"
    "static inline float bw2_ssao_tap(float2 uv, float2 dir, float d, float2 fr, float2 pj, float3 pc, float3 nrm,\n"
    "                                 float zs, float zb, float bias, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    float2 t = float2(fma(dir.x, d, uv.x), fma(dir.y, d, uv.y));\n"
    "    float z = fma(tex.sample(smp, select(t, float2(0.0), isnan(t))).x, zs, zb);\n"
    "    float tx = fma(pj.x, 0.5, t.x + (-0.5));\n"
    "    float ty = fma(pj.y, -0.5, t.y + (-0.5));\n"
    "    float vx = fma(-z, fr.x * tx, -pc.x);\n"
    "    float vy = fma(-z, fr.y * ty, -pc.y);\n"
    "    float vz = pc.z + (-z);\n"
    "    float nv = fma(nrm.z, vz, fma(nrm.x, vx, nrm.y * vy));\n"
    "    float vv = fma(vz, vz, fma(vx, vx, vy * vy));\n"
    "    return precise::clamp((nv + (-bias)) * (1.0 / spvFAdd(vv, 9.9999997473787516355514526367188e-05)), 0.0, 1.0);\n"
    "}\n"
    "\n"
    "static inline float bw2_ssao_ao(float stock_ao, float stock_sum, float gain, float bias, float rad, float4 p,\n"
    "                                float2 uv, float2 dir, float2 fr, float2 pj, float3 pc, float3 nrm,\n"
    "                                float zs, float zb, texture2d<float> tex, sampler smp)\n"
    "{\n"
    "    p = select(p, float4(0.0), isnan(p));\n"
    "    if (fmod(p.w, 2.0) >= 0.5)\n"
    "        return 1.0;\n"
    "    if (all(p.xyz == float3(0.0)))\n"
    "        return stock_ao;\n"
    "    const float s = p.x > 0.0 ? min(p.x, 8.0) : 1.0;\n"
    "    const float r = p.y > 0.0 ? clamp(p.y, 0.25, 4.0) : 1.0;\n"
    "    const int n = p.z >= 0.5 ? int(min(p.z, 8.0) + 0.5) : 0;\n"
    "    float sum = stock_sum;\n"
    "    if (r != 1.0)\n"
    "    {\n"
    "        sum = 0.0;\n"
    "        for (int k = 0; k < 4; k++)\n"
    "        {\n"
    "            const float d = (0.125 + 0.25 * float(k)) * rad * r;\n"
    "            sum += bw2_ssao_tap(uv, dir, d, fr, pj, pc, nrm, zs, zb, bias, tex, smp)\n"
    "                 + bw2_ssao_tap(uv, dir, -d, fr, pj, pc, nrm, zs, zb, bias, tex, smp);\n"
    "        }\n"
    "    }\n"
    "    if (n > 0)\n"
    "    {\n"
    "        const float2 perp = float2(-dir.y, dir.x);\n"
    "        const float R = rad * r;\n"
    "        float e = 0.0;\n"
    "        for (int k = 1; k <= n; k++)\n"
    "        {\n"
    "            const float d = R * ((float(k) - 0.5) / float(n));\n"
    "            e += bw2_ssao_tap(uv, perp, d, fr, pj, pc, nrm, zs, zb, bias, tex, smp)\n"
    "               + bw2_ssao_tap(uv, perp, -d, fr, pj, pc, nrm, zs, zb, bias, tex, smp);\n"
    "        }\n"
    "        sum += e;\n"
    "    }\n"
    "    const float occ = precise::clamp(gain * sum * (1.0 / float(8 + 2 * n)) * s * r, 0.0, 1.0);\n"
    "    return (-occ) + 1.0;\n"
    "}\n"
    "// ---- end TOTK_SSAO ----\n";
/* shadow_store / shadow_call (TOTK): the sun's shadow term, the colour target's .x (traced to the five shadow-map
   sample_compare taps of fp_t_tcb_14, 2026-10-30; its own default is 1.0, lit): 1.0 while the shadows switch is off. */
static const struct { const char *prefix; int slot; const char *helper, *store, *call, *shadow_store, *shadow_call; } k_ssao_keys[] = {
    {"9a5e3335514e4cbb", 48, k_ssao_helper_totk,
     "_455 = as_type<int>(_2366);",
     "_455 = as_type<int>(totk_ssao_ao(_2366, _2358, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_1870, _88), float2(_1874, _1872), float2(_1900, _1902), float3(_252, _248, _232), float3(_439, _427, _431), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, (*spvDescriptorSet0.fp_c1)._m0, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));",
     "out.m_71.x = as_type<float>(_2598);", "out.m_71.x = (*spvDescriptorSet0.fp_c1)._m0[48].w >= 1.5 ? 1.0 : as_type<float>(_2598);"},
    {"abbbf48f9b5e6598", 48, k_ssao_helper_totk,
     "_461 = as_type<int>(_2370);",
     "_461 = as_type<int>(totk_ssao_ao(_2370, _2362, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_1874, _92), float2(_1878, _1876), float2(_1904, _1908), float3(_252, _244, _228), float3(_433, _437, _441), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, (*spvDescriptorSet0.fp_c1)._m0, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));",
     "out.m_73.x = as_type<float>(_2764);", "out.m_73.x = (*spvDescriptorSet0.fp_c1)._m0[48].w >= 1.5 ? 1.0 : as_type<float>(_2764);"},
    /* TotK 1.2.1: the same two shaders as 1.4.3 with new keys (the 1.4.3 rebuild kept the compiled code, only the NVN
       control section's metadata changed), so their translations and every anchor here are identical to the pair above:
       checked against all four seed sources of the two 1.2.1 keys (v121 seed, chain v8) and the c1 data (tap offsets
       c1[34].y .. c1[36].x = +/-0.005 .. +/-0.035, c1[48] zero-filled, the store line exactly once per source). No shadow
       anchors: 1.2.1 has no shadows switch (the effects page's are 1.4.3's), and an older 1.2.1 seed of 67acb7c3 stores
       its shadow term from _2750, not 1.4.3's _2764. */
    {"dd93068627010533", 48, k_ssao_helper_totk,
     "_455 = as_type<int>(_2366);",
     "_455 = as_type<int>(totk_ssao_ao(_2366, _2358, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_1870, _88), float2(_1874, _1872), float2(_1900, _1902), float3(_252, _248, _232), float3(_439, _427, _431), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, (*spvDescriptorSet0.fp_c1)._m0, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));"},
    {"67acb7c322ece44d", 48, k_ssao_helper_totk,
     "_461 = as_type<int>(_2370);",
     "_461 = as_type<int>(totk_ssao_ao(_2370, _2362, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_1874, _92), float2(_1878, _1876), float2(_1904, _1908), float3(_252, _244, _228), float3(_433, _437, _441), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, (*spvDescriptorSet0.fp_c1)._m0, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));"},
    /* The NS2 Edition (helper above): its two shadow pre-passes, the anchors checked in both seed variants of each. */
    {"f44b332c5b9fd797", 48, k_ssao_helper_tk2,
     "_559 = as_type<int>(_2424);",
     "_559 = as_type<int>(tk2_ssao_ao(_2424, _2416, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_126, _124), float2(_812, _814), float2(_1992, _1994), float3(_350, _346, _336), float3(_537, _535, _539), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));",
     "out.m_73.x = as_type<float>(_2666);", "out.m_73.x = (*spvDescriptorSet0.fp_c1)._m0[48].w >= 1.5 ? 1.0 : as_type<float>(_2666);"},
    {"bb440a94a646f921", 48, k_ssao_helper_tk2,
     "_593 = as_type<int>(_2468);",
     "_593 = as_type<int>(tk2_ssao_ao(_2468, _2456, (*spvDescriptorSet0.fp_c1)._m0[48], float2(_128, _130), float2(_1086, _1088), float2(_2006, _2008), float3(_356, _352, _342), float3(_549, _553, _555), (*spvDescriptorSet0.fp_c4)._m0[16].x, (*spvDescriptorSet0.fp_c4)._m0[14].x, spvDescriptorSet0.fp_t_tcb_A, spvDescriptorSet0.fp_t_tcb_ASmplr));",
     "out.m_75.x = as_type<float>(_2824);", "out.m_75.x = (*spvDescriptorSet0.fp_c1)._m0[48].w >= 1.5 ? 1.0 : as_type<float>(_2824);"},
    {"0eeb23f2b287a638", 3, k_ssao_helper_botw,
     "_302 = as_type<int>(_1051);",
     "_302 = as_type<int>(totk_ssao_botw(_1051, (*spvDescriptorSet0.fp_c1)._m0[3], (*spvDescriptorSet0.fp_c1)._m0[0], (*spvDescriptorSet0.fp_c1)._m0[1], (*spvDescriptorSet0.fp_c1)._m0[2], (*spvDescriptorSet0.fp_c3)._m0[16].x, spvDescriptorSet0.fp_t_tcb_20, spvDescriptorSet0.fp_t_tcb_20Smplr, _853, _851, _847, _849, _839, _78, _891, _893, _905, _909));", NULL, NULL},
    /* Breath of the Wild NS2 (helper above): checked on both seed variants (-b7530f698e76_b and -8b961ecd903b_b) and compiled offline. */
    {"9cdb346fa26cfe73", 8, k_ssao_helper_bw2,
     "_294 = as_type<int>(_1687);",
     "_294 = as_type<int>(bw2_ssao_ao(_1687, _1677, _1675, _1283, (*spvDescriptorSet0.fp_c4)._m0[64].w, (*spvDescriptorSet0.fp_c1)._m0[8], float2(_96, _98), float2(_1103, _1105), float2(_1181, _1183), float2((*spvDescriptorSet0.fp_c3)._m0[7].z, (*spvDescriptorSet0.fp_c3)._m0[8].z), float3(_179, _185, _191), float3(_277, _279, _281), (*spvDescriptorSet0.fp_c3)._m0[16].x, (*spvDescriptorSet0.fp_c3)._m0[14].x, spvDescriptorSet0.fp_t_tcb_22, spvDescriptorSet0.fp_t_tcb_22Smplr));", NULL, NULL},
};
static int ssao_entry(const char *key) {
    for (int i = 0; i < (int)(sizeof k_ssao_keys / sizeof *k_ssao_keys); i++) if (!strncmp(key, k_ssao_keys[i].prefix, 16)) return i;
    return -1;
}
/* Pure-C c1 slot safety verifier: rejects literal reads of `slot` AND rejects all dynamic `_c1)._m0[...]` indexing
   unless the dynamic expression is mathematically proven from the preceding SPIRV-Cross 4x4 dither bitmask chain to stay
   strictly within 0..7 (< slot). Any unproven, altered, or out-of-range dynamic index is rejected. */
static int ssao_var_tok(const char *s, size_t n, char out[32]) {
    if (!n || n >= 32 || s[0] != '_') return 0;
    for (size_t i = 1; i < n; i++) if (s[i] < '0' || s[i] > '9') return 0;
    memcpy(out, s, n); out[n] = 0; return 1;
}
static const char *ssao_find_def(const char *src, const char *limit, const char *type_prefix, const char *var) {
    char pat[64]; snprintf(pat, sizeof pat, "%s %s = ", type_prefix, var);
    size_t plen = strlen(pat);
    for (const char *p = src; (p = strstr(p, pat)) && p < limit; p += plen) {
        if (p == src || p[-1] == ' ' || p[-1] == '\n' || p[-1] == '\t') return p + plen;
    }
    return NULL;
}
static int ssao_prove_u4x4_fidx(const char *src, const char *limit, const char *uvar) {
    /* Prove `uint uvar = uint(int(uint(svar) >> uint(2)));` where `svar = mvar << 3`, `mvar = hi | lo`,
       `hi = 12 & ...` (0,4,8,12) and `lo = (-13) & avar`, `avar = ... & 3` (0..3) => mvar in 0..15, uvar in {0,2..30}. */
    const char *rhs = ssao_find_def(src, limit, "uint", uvar);
    if (!rhs || strncmp(rhs, "uint(int(uint(", 14)) return 0;
    const char *s0 = rhs + 14, *s1 = strstr(s0, ") >> uint(2)));"); if (!s1) return 0;
    char svar[32]; if (!ssao_var_tok(s0, (size_t)(s1 - s0), svar)) return 0;
    const char *sr = ssao_find_def(src, rhs, "int", svar); if (!sr) return 0;
    const char *m1 = strstr(sr, " << 3;"); if (!m1) return 0;
    char mvar[32]; if (!ssao_var_tok(sr, (size_t)(m1 - sr), mvar)) return 0;
    const char *mr = ssao_find_def(src, sr, "int", mvar); if (!mr) return 0;
    const char *bar = strstr(mr, " | "), *semi = bar ? strchr(bar + 3, ';') : NULL; if (!bar || !semi) return 0;
    char hivar[32], lovar[32];
    if (!ssao_var_tok(mr, (size_t)(bar - mr), hivar) || !ssao_var_tok(bar + 3, (size_t)(semi - (bar + 3)), lovar)) return 0;
    const char *hr = ssao_find_def(src, mr, "int", hivar), *lr = ssao_find_def(src, mr, "int", lovar);
    if (!hr || !lr) return 0;
    if (strncmp(hr, "12 & ", 5) != 0) return 0;
    if (strncmp(lr, "(-13) & ", 8) != 0) return 0;
    const char *lsemi = strchr(lr + 8, ';'); if (!lsemi) return 0;
    char avar[32]; if (!ssao_var_tok(lr + 8, (size_t)(lsemi - (lr + 8)), avar)) return 0;
    const char *ar = ssao_find_def(src, lr, "int", avar);
    if (!ar) return 0;
    const char *asemi = strchr(ar, ';'); if (!asemi || asemi - ar < 4 || strncmp(asemi - 4, " & 3", 4) != 0) return 0;
    return 1;
}
static int ssao_prove_dyn_lt8(const char *src, const char *at, const char *expr, size_t elen) {
    if (elen < 7 || strncmp(expr, "int(", 4) != 0 || expr[elen - 1] != ')') return 0;
    char vvar[32]; if (!ssao_var_tok(expr + 4, elen - 5, vvar)) return 0;
    const char *vr = ssao_find_def(src, at, "uint", vvar); if (!vr) return 0;
    if (!strncmp(vr, "uint(int(uint(int(", 18)) {
        const char *u0 = vr + 18, *u1 = strstr(u0, ")) >> uint(2)));");
        char uvar[32];
        return u1 && ssao_var_tok(u0, (size_t)(u1 - u0), uvar) && ssao_prove_u4x4_fidx(src, vr, uvar);
    }
    if (!strncmp(vr, "uint(int(uint(", 14)) {
        const char *p0 = vr + 14, *p1 = strstr(p0, ") >> uint(2)));");
        char pvar[32]; if (!p1 || !ssao_var_tok(p0, (size_t)(p1 - p0), pvar)) return 0;
        const char *pr = ssao_find_def(src, vr, "int", pvar);
        if (!pr || strncmp(pr, "int(", 4) != 0) return 0;
        const char *u0 = pr + 4, *u1 = strstr(u0, ") + 1;");
        char uvar[32];
        return u1 && ssao_var_tok(u0, (size_t)(u1 - u0), uvar) && ssao_prove_u4x4_fidx(src, pr, uvar);
    }
    return 0;
}
static int ssao_c1_slot_safe(const char *src, int slot, const char **why) {
    if (!src) { *why = "no MSL source"; return 0; }
    for (const char *p = src; (p = strstr(p, "_c1)._m0[")); ) {
        const char *idx_s = p + 9;
        const char *rb = strchr(idx_s, ']');
        if (!rb) { *why = "malformed c1 index expression"; return 0; }
        size_t len = (size_t)(rb - idx_s);
        char *end = NULL;
        if (len > 0 && idx_s[0] >= '0' && idx_s[0] <= '9') {
            unsigned long idx = strtoul(idx_s, &end, 10);
            if (end && *end == 'u') end++;
            if (end == rb) {
                if (idx == (unsigned long)slot) { *why = "the stock source reads the parameter slot"; return 0; }
                p = rb + 1; continue;
            }
        }
        /* Dynamic index on c1: reject unless slot >= 8 and mathematically proven in 0..7. */
        if (slot < 8 || !ssao_prove_dyn_lt8(src, p, idx_s, len)) {
            *why = "the stock source indexes c1 dynamically";
            return 0;
        }
        p = rb + 1;
    }
    return 1;
}
static NSString *ssao_patch_src(NvShader *o, NSString *src, int i, const char **why) {
    const int slot = k_ssao_keys[i].slot;
    if (!src) { *why = "no MSL source (a precompiled library)"; return nil; }
    if (!ssao_c1_slot_safe(src.UTF8String, slot, why)) return nil;
    for (int b = 0; b < 16; b++) if (slot * 16 + b < o->rf.c1_len && o->rf.c1[slot * 16 + b]) { *why = "the parameter slot holds constant data"; return nil; }   // past c1_len reads 0
    NSString *entry = @"fragment main0_out main0(", *store = @(k_ssao_keys[i].store);
    if ([src componentsSeparatedByString:entry].count != 2) { *why = "the fragment entry is not there exactly once"; return nil; }
    if ([src componentsSeparatedByString:store].count != 2) { *why = "the AO store line is not there exactly once"; return nil; }
    NSString *sstore = k_ssao_keys[i].shadow_store ? @(k_ssao_keys[i].shadow_store) : nil;
    if (sstore && [src componentsSeparatedByString:sstore].count != 2) { *why = "the shadow store line is not there exactly once"; return nil; }
    /* Chain v8 (upstream ae8f4f4) puts [[ early_fragment_tests ]] before the entry of flagged shaders, the AO ones among
       them: the helpers go before the attribute, which would otherwise apply to the first helper (a compile error). */
    NSString *efe = [@"[[ early_fragment_tests ]] " stringByAppendingString:entry];
    NSString *at = [src rangeOfString:efe].location != NSNotFound ? efe : entry;
    NSString *out = [src stringByReplacingOccurrencesOfString:at withString:[NSString stringWithFormat:@"%s\n%@", k_ssao_keys[i].helper, at]];
    out = [out stringByReplacingOccurrencesOfString:store withString:@(k_ssao_keys[i].call)];
    if (sstore) out = [out stringByReplacingOccurrencesOfString:sstore withString:@(k_ssao_keys[i].shadow_call)];
    return [@SSAO_MARK stringByAppendingString:out];
}

/* shader_load, for a fragment shader with a c1 while TOTK_SSAO=1: one of k_ssao_keys gets its patched source compiled into
   o->fn and o->ssao_slot set, and the patched source is returned (the scans after it -- depth output, driver reads, stores,
   c1 sharing -- and the variants made from it then see it); any other shader, or a failed patch, returns src and records
   g_ssao_failed_n so dm_gfx_ssao_live() surfaces the stock fallback to the settings UI. */
static NSString *ssao_patch(NvShader *o, NSString *src, NSString *entry_name) {
    int i = ssao_entry(o->key); if (i < 0) return src;
    const char *why = "no MSL source (a precompiled library)"; NSError *pe = nil; uint64_t t0 = bp_now();
    NSString *ps = src ? ssao_patch_src(o, src, i, &why) : nil;
    id<MTLLibrary> pl = ps ? totk_msl_library(ps, &pe) : nil;   // not variant_library: never recorded into the packaged variants
    id<MTLFunction> pf = lib_fn(pl, entry_name);
    if (!pf) {
        atomic_fetch_add(&g_ssao_failed_n, 1);
        MLOG("【红】[ssao] %s: %s; this shader stays stock (SSAO UI disabled)", o->key, ps ? (pe ? pe.localizedDescription.UTF8String : "no entry function") : why);
        return src;
    }
    o->fn = pf; o->ssao_slot = k_ssao_keys[i].slot;
    MLOG("[ssao] %s patched: parameters in c1[%d], compiled in %.0f ms", o->key, o->ssao_slot, (bp_now() - t0) / 1e6);
    return ps;
}
