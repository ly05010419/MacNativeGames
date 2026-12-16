/* The effects page's game-code patches on the NS2 main (games/totk/runtime/effects_patch.h through tk2_patches.h), for
   tests/test_tk2_patches.c: each site's branch is decoded here and its stub run by a small interpreter of the words the
   stubs may hold (written from the Arm encodings, not with the patch's own encoders), on the values the game's code has
   there: the result, where it goes on and which registers it touched. Included after the harness's Module m, word_at,
   b_target, adrp_page and CHECK. */
#pragma once

/* The verified words (tk2_patches.h TK2_EFFECTS_SITES, from rewritten/tk2/main.patched.bin, 2026-12-12). */
static const struct { uint64_t off; uint32_t original; } EFFECT_SITES[] = {
    /* LOD: each fadd and the load of the renderer's limit after it */
    {0x28e16c, 0x1e212800}, {0x28e170, 0xbd4da101}, {0x28f070, 0x1e212800}, {0x28f074, 0xbd4da101},
    {0x28fc70, 0x1e212800}, {0x28fc74, 0xbd4da101}, {0x291278, 0x1e212800}, {0x29127c, 0xbd4da001},
    {0x2914e4, 0x1e212800}, {0x2914e8, 0xbd4da101}, {0x1f71db4, 0x1e212800}, {0x1f71db8, 0xbd4da101},
    {0x294d3d8, 0x1e232842}, {0x294d3dc, 0xbd4da143}, {0x294ef00, 0x1e212800}, {0x294ef04, 0xbd4da101},
    {0x294f92c, 0x1e212800}, {0x294f930, 0xbd4da101}, {0x29517ec, 0x1e212800}, {0x29517f0, 0xbd4da101},
    {0x2951bb8, 0x1e212800}, {0x2951bbc, 0xbd4da101}, {0x295c694, 0x1e212800}, {0x295c698, 0xbd4da121},
    /* render distance and field of view, and the camera words around them */
    {0x6e0704, 0xbd413a60}, {0x6e0710, 0xbd413e60}, {0x6e070c, 0xbd009e80}, {0x6e0714, 0x1e210808},
    {0x6e0718, 0xbd00a280}, {0x6e0740, 0x91051268},
    /* shadow cascades, the sun's size, depth of field */
    {0x2dabb4, 0x1e220801}, {0x2dabb8, 0x1e380029}, {0x2dabd4, 0x1e210800}, {0x2dabd8, 0x1e38000a},
    {0x929208, 0x11001dce}, {0x92920c, 0x121d71d3},
    {0x1f4ef40, 0xb9400808}, {0x1f4ef44, 0x7100007f}, {0x1f4f030, 0xd503237f}, {0x1f4f034, 0xa9ba7bfd},
};
static void place_effect_words(void) { for (unsigned i = 0; i < sizeof EFFECT_SITES / sizeof *EFFECT_SITES; i++) memcpy(m.base + EFFECT_SITES[i].off, &EFFECT_SITES[i].original, 4); }
static uint32_t effect_original(uint64_t off) {
    for (unsigned i = 0; i < sizeof EFFECT_SITES / sizeof *EFFECT_SITES; i++) if (EFFECT_SITES[i].off == off) return EFFECT_SITES[i].original;
    return 0;
}
static const uint64_t EFFECT_LOD[12] = {0x28e16c, 0x28f070, 0x28fc70, 0x291278, 0x2914e4, 0x1f71db4,
                                        0x294d3d8, 0x294ef00, 0x294f92c, 0x29517ec, 0x2951bb8, 0x295c694};
enum { EFFECT_FAR = 0x6e0704, EFFECT_FOV = 0x6e0710, EFFECT_SHADOW_A = 0x2dabb4, EFFECT_SHADOW_B = 0x2dabd4,
       EFFECT_SUN = 0x929208, EFFECT_DOF_A = 0x1f4ef40, EFFECT_DOF_B = 0x1f4f030,
       EFFECT_STUBS = BLOCK + 992, EFFECT_STUBS_END = BLOCK + 1408, EFFECT_RET = -2 };

typedef struct { uint64_t x[32]; uint64_t v[32]; uint64_t sp; int n, z, c, vf; } FpCpu;   /* v: each vector register's low 64 bits */
static float fp_s(const FpCpu *c, unsigned r) { float f; uint32_t b = (uint32_t)c->v[r]; memcpy(&f, &b, 4); return f; }
static void fp_set_s(FpCpu *c, unsigned r, float f) { uint32_t b; memcpy(&b, &f, 4); c->v[r] = b; }   /* a scalar write clears the rest */
static int fp_mem(uint64_t a, unsigned n, const uint8_t *object, size_t size) {
    return (a >= (uintptr_t)m.base && a + n <= (uintptr_t)m.base + m.size) || (object && a >= (uintptr_t)object && a + n <= (uintptr_t)object + size);
}
static _Alignas(16) uint8_t fp_stack[256], fp_object[0x200];
/* Runs from main+from until a branch leaves the stubs (its target) or a ret (EFFECT_RET); -1 after a failure. */
static int64_t run_effect(FpCpu *c, int64_t from) {
    int64_t at = from;
    for (unsigned step = 0; step < 32; step++) {
        if (at < EFFECT_STUBS || at >= EFFECT_STUBS_END) { CHECK(0, "an effects stub ran outside its block at main+%#llx", (unsigned long long)at); return -1; }
        const uint32_t w = word_at((uint64_t)at);
        const unsigned rd = w & 31, rn = w >> 5 & 31, rm = w >> 16 & 31, ra = w >> 10 & 31;
        const uint64_t base = rn == 31 ? c->sp : c->x[rn];
        int64_t next = at + 4;
        if ((w & 0xfc000000u) == 0x14000000u) {                                      /* b */
            const int64_t to = b_target((uint64_t)at);
            if (to < EFFECT_STUBS || to >= EFFECT_STUBS_END) return to;
            next = to;
        } else if (w == 0xd65f03c0u) return EFFECT_RET;                               /* ret */
        else if (w == 0xd503237fu) {}                                                 /* pacibsp: a hint here */
        else if ((w & 0x9f000000u) == 0x90000000u) {                                  /* adrp */
            unsigned reg; c->x[rd] = (uintptr_t)m.base + (uint64_t)adrp_page((uint64_t)at, &reg);
        } else if ((w & 0xff000000u) == 0x1c000000u) {                                /* ldr s, literal */
            int64_t imm = w >> 5 & 0x7ffff; if (imm & (1 << 18)) imm -= 1 << 19;
            const int64_t a = at + imm * 4;
            if (a < 0 || (uint64_t)a + 4 > m.size) { CHECK(0, "a literal outside main at main+%#llx", (unsigned long long)at); return -1; }
            uint32_t b; memcpy(&b, m.base + a, 4); c->v[rd] = b;
        } else if ((w & 0xffc00000u) == 0xbd400000u || (w & 0xffc00000u) == 0xbd000000u ||   /* ldr / str s, [xn, #imm] */
                   (w & 0xffc00000u) == 0xb9400000u) {                                       /* ldr w, [xn, #imm] */
            const uint64_t a = base + (uint64_t)(w >> 10 & 0xfff) * 4;
            if (!fp_mem(a, 4, fp_object, sizeof fp_object)) { CHECK(0, "an effects stub reached %#llx at main+%#llx", (unsigned long long)a, (unsigned long long)at); return -1; }
            uint32_t b;
            if ((w & 0xffc00000u) == 0xbd000000u) { b = (uint32_t)c->v[rd]; memcpy((void *)(uintptr_t)a, &b, 4); }
            else { memcpy(&b, (const void *)(uintptr_t)a, 4); if (w & 1u << 26) c->v[rd] = b; else if (rd != 31) c->x[rd] = b; }
        } else if ((w & 0xffe00c00u) == 0xfc000c00u || (w & 0xffe00c00u) == 0xfc400400u) {   /* str d pre-index / ldr d post-index */
            int64_t imm = w >> 12 & 0x1ff; if (imm & 0x100) imm -= 0x200;
            const int load = (w >> 22) & 1;
            const uint64_t a = load ? base : base + (uint64_t)imm;
            if (rn != 31 || a < (uintptr_t)fp_stack || a + 8 > (uintptr_t)fp_stack + sizeof fp_stack) { CHECK(0, "a d-register save off the stack at main+%#llx", (unsigned long long)at); return -1; }
            if (load) memcpy(&c->v[rd], (const void *)(uintptr_t)a, 8); else memcpy((void *)(uintptr_t)a, &c->v[rd], 8);
            c->sp = base + (uint64_t)imm;
        } else if ((w & 0xffe08000u) == 0x1f000000u) fp_set_s(c, rd, fmaf(fp_s(c, rn), fp_s(c, rm), fp_s(c, ra)));   /* fmadd s */
        else if ((w & 0xffe0fc00u) == 0x1e200800u) fp_set_s(c, rd, fp_s(c, rn) * fp_s(c, rm));                        /* fmul s */
        else if ((w & 0xfffffc00u) == 0x1e220000u) fp_set_s(c, rd, (float)(int32_t)c->x[rn]);                          /* scvtf s, w */
        else if ((w & 0xfffffc00u) == 0x1e380000u) c->x[rd] = (uint32_t)(int32_t)fp_s(c, rn);                          /* fcvtzs w, s */
        else if ((w & 0xff800000u) == 0x52800000u) c->x[rd] = (uint32_t)(w >> 5 & 0xffff) << (w >> 21 & 3) * 16;      /* movz w */
        else if ((w & 0xffe0fc1fu) == 0x6b00001fu) {                                                                  /* cmp w, w */
            const uint32_t a = (uint32_t)c->x[rn], b = (uint32_t)c->x[rm], r = a - b;
            c->n = (int32_t)r < 0; c->z = r == 0; c->c = a >= b; c->vf = (((a ^ b) & (a ^ r)) >> 31) & 1;
        } else if ((w & 0xffe00c00u) == 0x1a800000u) {                                                                /* csel w */
            const unsigned cond = w >> 12 & 15;
            if (cond != 11) { CHECK(0, "condition %u at main+%#llx", cond, (unsigned long long)at); return -1; }
            c->x[rd] = (uint32_t)(c->n != c->vf ? c->x[rn] : c->x[rm]);                                             /* lt */
        } else if ((w & 0xffc00000u) == 0x11000000u) c->x[rd] = (uint32_t)(c->x[rn] + (w >> 10 & 0xfff));             /* add w, #imm */
        else if ((w & 0xff000000u) == 0x35000000u) {                                                                  /* cbnz w */
            int64_t imm = w >> 5 & 0x7ffff; if (imm & (1 << 18)) imm -= 1 << 19;
            if ((uint32_t)c->x[rd]) next = at + imm * 4;
        } else { CHECK(0, "a word the effects stubs do not use: %#x at main+%#llx", w, (unsigned long long)at); return -1; }
        at = next;
    }
    CHECK(0, "an effects stub ran 32 words from main+%#llx", (unsigned long long)from);
    return -1;
}
static void fp_fill(FpCpu *c) {
    for (unsigned i = 0; i < 32; i++) { c->x[i] = 0x5a5a5a5a00000000ULL + i; c->v[i] = 0x3c3c3c3c00000000ULL + i; }
    c->sp = (uintptr_t)fp_stack + 128; c->n = c->z = c->c = c->vf = 0;
}
/* Which x / v registers (bit masks) a stub may change; sp must come back. */
static void fp_only(const FpCpu *b, const FpCpu *a, uint32_t xs, uint32_t vs, const char *what) {
    for (unsigned i = 0; i < 31; i++) {
        if (!(xs >> i & 1)) CHECK(b->x[i] == a->x[i], "%s changed x%u", what, i);
        if (!(vs >> i & 1)) CHECK(b->v[i] == a->v[i], "%s changed v%u", what, i);
    }
    CHECK(b->v[31] == a->v[31] || (vs >> 31 & 1), "%s changed v31", what);
    CHECK(b->sp == a->sp, "%s moved sp", what);
}
static float page_float(unsigned off) { float f; memcpy(&f, m.base + DATA_PAGE + off, 4); return f; }

/* The LOD stub at each site: z * (1 / K) + bias into the fadd's register, d31 kept. */
static void check_lod(double k) {
    for (unsigned i = 0; i < 12; i++) {
        const uint64_t site = EFFECT_LOD[i];
        const uint32_t add = effect_original(site);
        const unsigned d = add & 31, n = add >> 5 & 31, s = add >> 16 & 31;
        const int64_t stub = b_target(site);
        CHECK(stub >= EFFECT_STUBS && stub < EFFECT_STUBS_END, "LOD main+%#llx: not a branch to the stubs", (unsigned long long)site);
        CHECK(word_at(site + 4) == effect_original(site + 4), "LOD main+%#llx: the load after it changed", (unsigned long long)site);
        if (stub < 0) continue;
        FpCpu c, before; fp_fill(&c);
        fp_set_s(&c, n, -800.0f); fp_set_s(&c, s, 120.0f);   /* the depth in front, the table's bias */
        before = c;
        const int64_t to = run_effect(&c, stub);
        const float want = fmaf(-800.0f, (float)(1.0 / k), 120.0f);
        CHECK(to == (int64_t)site + 4, "LOD main+%#llx goes on at %#llx", (unsigned long long)site, (long long)to);
        CHECK(fp_s(&c, d) == want, "LOD main+%#llx at x%g: %g, want %g", (unsigned long long)site, k, fp_s(&c, d), want);
        if (k == 1) CHECK(fp_s(&c, d) == -800.0f + 120.0f, "LOD main+%#llx at x1 differs from the fadd", (unsigned long long)site);
        fp_only(&before, &c, 0, 1u << d, "the LOD stub");
    }
}
/* The far / FOV load: the controller's value (x19 + 0x138 / 0x13c) times the factor into s0; the game's value on the
   data page (slot + 4); only x8, s0 and s2 change. */
static void check_camera_load(uint64_t site, unsigned field, unsigned slot, float game, double k, const char *what) {
    const int64_t stub = b_target(site);
    CHECK(stub >= EFFECT_STUBS && stub < EFFECT_STUBS_END, "%s: main+%#llx is not a branch to the stubs", what, (unsigned long long)site);
    if (stub < 0) return;
    FpCpu c, before; fp_fill(&c);
    memset(fp_object, 0, sizeof fp_object); memcpy(fp_object + field, &game, 4);
    c.x[19] = (uintptr_t)fp_object; before = c;
    const int64_t to = run_effect(&c, stub);
    CHECK(to == (int64_t)site + 4, "%s goes on at %#llx", what, (long long)to);
    CHECK(fp_s(&c, 0) == game * (float)k, "%s x%g: s0 %g, want %g", what, k, fp_s(&c, 0), game * (float)k);
    CHECK(page_float(slot + 4) == game, "%s: the game's value on the page %g", what, page_float(slot + 4));
    fp_only(&before, &c, 1u << 8, 1u << 0 | 1u << 2, what);
}
/* A cascade's size: the game's multiply, then by K (s3); goes on at the fcvtzs. */
static void check_shadow_site(uint64_t site, double k) {
    const uint32_t mul = effect_original(site);
    const unsigned d = mul & 31, n = mul >> 5 & 31, s = mul >> 16 & 31;
    const int64_t stub = b_target(site);
    CHECK(stub >= EFFECT_STUBS && stub < EFFECT_STUBS_END, "shadow main+%#llx: not a branch to the stubs", (unsigned long long)site);
    if (stub < 0) return;
    FpCpu c, before; fp_fill(&c);
    fp_set_s(&c, n, 1.5f); fp_set_s(&c, s, 800.0f); before = c;
    const int64_t to = run_effect(&c, stub);
    CHECK(to == (int64_t)site + 4, "shadow main+%#llx goes on at %#llx", (unsigned long long)site, (long long)to);
    CHECK(fp_s(&c, d) == 1200.0f * (float)k, "shadow main+%#llx x%g: %g", (unsigned long long)site, k, fp_s(&c, d));
    fp_only(&before, &c, 0, 1u << d | 1u << 3, "the shadow stub");
}
/* The sun's size before its align: times K, at most 8192, then the game's + 7; only w14, w16, s18, s19 and the flags. */
static void check_sun(double k, unsigned size, unsigned want) {
    const int64_t stub = b_target(EFFECT_SUN);
    CHECK(stub >= EFFECT_STUBS && stub < EFFECT_STUBS_END, "the sun's add is not a branch to the stubs");
    if (stub < 0) return;
    FpCpu c, before; fp_fill(&c); c.x[14] = size; before = c;
    const int64_t to = run_effect(&c, stub);
    CHECK(to == EFFECT_SUN + 4, "the sun's stub goes on at %#llx", (long long)to);
    CHECK(c.x[14] == want + 7, "the sun at x%g: %u -> %llu, want %u + 7", k, size, (unsigned long long)c.x[14], want);
    fp_only(&before, &c, 1u << 14 | 1u << 16, 1u << 18 | 1u << 19, "the sun's stub");
}
/* A DOF entry: on, its first word and on into the function; off, back to the caller with nothing stored. */
static void check_dof_entry(uint64_t entry, int on) {
    const int64_t stub = b_target(entry);
    CHECK(stub >= EFFECT_STUBS && stub < EFFECT_STUBS_END, "DOF main+%#llx: not a branch to the stubs", (unsigned long long)entry);
    if (stub < 0) return;
    FpCpu c, before; fp_fill(&c);
    memset(fp_object, 0, sizeof fp_object);
    c.x[0] = (uintptr_t)fp_object; fp_object[8] = 0x2a; before = c;
    const int64_t to = run_effect(&c, stub);
    if (on) {
        CHECK(to == (int64_t)entry + 4, "DOF main+%#llx on goes on at %#llx", (unsigned long long)entry, (long long)to);
        if (effect_original(entry) == 0xb9400808u) CHECK(c.x[8] == 0x2a, "DOF main+%#llx: its first load did not run", (unsigned long long)entry);
    } else CHECK(to == EFFECT_RET, "DOF main+%#llx off does not return (%lld)", (unsigned long long)entry, (long long)to);
    fp_only(&before, &c, 1u << 8 | 1u << 9, 0, "the DOF stub");
}

double runtime_lod_scale(void); void runtime_lod_scale_set(double k);
double runtime_far_scale(void); void runtime_far_scale_set(double k);
double runtime_fov_scale(void); void runtime_fov_scale_set(double k); int runtime_fov_available(void);
double runtime_shadow_scale(void); void runtime_shadow_scale_set(double k);
void runtime_dof_set(int on); int runtime_dof_on(void);

static void check_effects(void) {
    CHECK(runtime_fov_available(), "the FOV load is taken without Vert+");
    CHECK(page_float(0x180) == 1 && page_float(0x184) == 1 && page_float(0x190) == 1 && page_float(0x198) == 1 &&
          !*(const uint32_t *)(const void *)(m.base + DATA_PAGE + 0x19c), "the effects page's factors do not start at the game's own");
    check_lod(1);
    check_camera_load(EFFECT_FAR, 0x138, 0x184, 25000.0f, 1, "render distance");
    check_camera_load(EFFECT_FOV, 0x13c, 0x190, 0.8726646f, 1, "field of view");
    check_shadow_site(EFFECT_SHADOW_A, 1); check_shadow_site(EFFECT_SHADOW_B, 1);
    check_sun(1, 3072, 3072);
    check_dof_entry(EFFECT_DOF_A, 1); check_dof_entry(EFFECT_DOF_B, 1);

    runtime_lod_scale_set(4); runtime_far_scale_set(3); runtime_fov_scale_set(1.25); runtime_shadow_scale_set(2); runtime_dof_set(0);
    CHECK(runtime_lod_scale() == 4 && runtime_far_scale() == 3 && runtime_fov_scale() == 1.25 && runtime_shadow_scale() == 2 && !runtime_dof_on(),
          "the setters do not read back");
    check_lod(4);
    check_camera_load(EFFECT_FAR, 0x138, 0x184, 25000.0f, 3, "render distance");
    check_camera_load(EFFECT_FOV, 0x13c, 0x190, 0.8726646f, 1.25, "field of view");
    check_shadow_site(EFFECT_SHADOW_A, 2); check_shadow_site(EFFECT_SHADOW_B, 2);
    check_sun(2, 3072, 6144);
    check_sun(2, 6144, 8192);   /* capped: four layers at 16384 overflow the storage size's int */
    check_dof_entry(EFFECT_DOF_A, 0); check_dof_entry(EFFECT_DOF_B, 0);
    runtime_lod_scale_set(1); runtime_far_scale_set(1); runtime_fov_scale_set(1); runtime_shadow_scale_set(1); runtime_dof_set(1);
    check_lod(1);
    check_dof_entry(EFFECT_DOF_B, 1);
}
