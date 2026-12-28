/* Standalone correctness + microbenchmark probe for flat_note / flat_store in hle_nvn.c.
   Compiled with -DFLAT_SORT_INC="<extracted snippet>" by tests/test_flat_store.py so it
   tests the exact production code against the reference libc qsort path. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

enum { OP_BIND_UBO = 1, OP_CALL = 2 };
typedef struct { uint32_t op, size; } op_hdr;
typedef struct { uint32_t stage, index; uint64_t addr, size; } p_bind_buf;
typedef struct {
    uint64_t *ubo, *call;
    uint32_t nubo, ncall;
    uint32_t *ubo_last, *call_off;
    uint32_t len, pad2_;
    uint64_t pad3_;
} copy_prefix;

#include FLAT_SORT_INC

static void free_prefix(copy_prefix *c) {
    if (c->ubo_last && (!c->ubo || c->ubo_last != (uint32_t *)(c->ubo + 2 * (size_t)c->nubo))) free(c->ubo_last);
    free(c->ubo);
    free(c->call);
    free(c->call_off);
    memset(c, 0, sizeof *c);
}

typedef struct { uint64_t addr, size; size_t off; } rec_item;

static uint64_t rng_next(uint64_t *st) {
    uint64_t x = *st;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    *st = x;
    return x * UINT64_C(2685821657736338717);
}

static void run_case(const char *name, const rec_item *items, size_t n) {
    /* Run reference qsort implementation directly */
    uint64_t *ref_triples = n ? malloc(n * 3 * sizeof(uint64_t)) : NULL;
    uint32_t ref_n = 0;
    for (size_t i = 0; i < n; i++) {
        if (!items[i].addr || !items[i].size || items[i].size > 65536) continue;
        ref_triples[3 * ref_n] = items[i].addr;
        ref_triples[3 * ref_n + 1] = items[i].addr + items[i].size;
        ref_triples[3 * ref_n + 2] = items[i].off;
        ref_n++;
    }
    uint32_t *ref_last = NULL;
    uint32_t ref_m = ref_n ? flat_store_ref(ref_triples, ref_n, &ref_last) : 0;

    /* Run production flat_note + flat_store (default mode 1) */
    flat_lists fl = {0};
    for (size_t i = 0; i < n; i++) {
        uint8_t buf[8 + sizeof(p_bind_buf)];
        op_hdr h = {OP_BIND_UBO, (uint32_t)sizeof buf};
        p_bind_buf b = {0, 0, items[i].addr, items[i].size};
        memcpy(buf, &h, 8);
        memcpy(buf + 8, &b, sizeof b);
        flat_note(&fl, &h, buf, items[i].off);
    }
    copy_prefix c = {0};
    flat_store(&c, &fl, n * 32 + 16);

    if (c.nubo != ref_m) {
        fprintf(stderr, "FAIL [%s]: nubo=%u expected=%u\n", name, c.nubo, ref_m);
        exit(1);
    }
    if (ref_m) {
        if (!c.ubo || !c.ubo_last) {
            fprintf(stderr, "FAIL [%s]: NULL output pointers for m=%u\n", name, ref_m);
            exit(1);
        }
        if (memcmp(c.ubo, ref_triples, (size_t)ref_m * 2 * sizeof(uint64_t)) != 0) {
            for (uint32_t i = 0; i < ref_m; i++) {
                if (c.ubo[2 * i] != ref_triples[2 * i] || c.ubo[2 * i + 1] != ref_triples[2 * i + 1]) {
                    fprintf(stderr, "FAIL [%s]: range mismatch at %u: got (%#llx,%#llx) want (%#llx,%#llx)\n",
                            name, i, (unsigned long long)c.ubo[2 * i], (unsigned long long)c.ubo[2 * i + 1],
                            (unsigned long long)ref_triples[2 * i], (unsigned long long)ref_triples[2 * i + 1]);
                    break;
                }
            }
            exit(1);
        }
        if (memcmp(c.ubo_last, ref_last, (size_t)ref_m * sizeof(uint32_t)) != 0) {
            for (uint32_t i = 0; i < ref_m; i++) {
                if (c.ubo_last[i] != ref_last[i]) {
                    fprintf(stderr, "FAIL [%s]: offset mismatch at %u: got %u want %u\n",
                            name, i, c.ubo_last[i], ref_last[i]);
                    break;
                }
            }
            exit(1);
        }
    } else {
        if (c.ubo != NULL || c.ubo_last != NULL) {
            fprintf(stderr, "FAIL [%s]: non-NULL output for empty list\n", name);
            exit(1);
        }
    }
    free_prefix(&c);
    free(ref_triples);
    free(ref_last);
    printf("ok: %s (in=%zu unique=%u)\n", name, n, ref_m);
}

static uint64_t now_ns(void) {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

static void run_bench(const char *name, const rec_item *items, size_t n, int iters) {
    /* Prepare raw op records once so benchmark isolates flat_note + flat_store + free */
    uint8_t *recs = malloc(n * (8 + sizeof(p_bind_buf)));
    size_t stride = 8 + sizeof(p_bind_buf);
    for (size_t i = 0; i < n; i++) {
        op_hdr h = {OP_BIND_UBO, (uint32_t)stride};
        p_bind_buf b = {0, 0, items[i].addr, items[i].size};
        memcpy(recs + i * stride, &h, 8);
        memcpy(recs + i * stride + 8, &b, sizeof b);
    }

    /* Reference timing (qsort path) */
    uint64_t t0 = now_ns();
    uint64_t sink_ref = 0;
    for (int it = 0; it < iters; it++) {
        uint64_t *ubo = NULL;
        uint32_t nubo = 0, cubo = 0;
        for (size_t i = 0; i < n; i++) {
            p_bind_buf b; memcpy(&b, recs + i * stride + 8, sizeof b);
            if (!b.addr || !b.size || b.size > 65536) continue;
            if (nubo == cubo) { cubo = cubo ? cubo * 2 : 16; ubo = realloc(ubo, (size_t)cubo * 3 * sizeof *ubo); }
            ubo[3 * nubo] = b.addr; ubo[3 * nubo + 1] = b.addr + b.size; ubo[3 * nubo + 2] = items[i].off; nubo++;
        }
        uint32_t *last = NULL;
        uint32_t m = nubo ? flat_store_ref(ubo, nubo, &last) : 0;
        sink_ref += m;
        free(ubo);
        free(last);
    }
    uint64_t ref_ns = now_ns() - t0;

    /* Fast path timing */
    t0 = now_ns();
    uint64_t sink_fast = 0;
    for (int it = 0; it < iters; it++) {
        flat_lists fl = {0};
        for (size_t i = 0; i < n; i++) {
            const uint8_t *rec = recs + i * stride;
            op_hdr h; memcpy(&h, rec, 8);
            flat_note(&fl, &h, rec, items[i].off);
        }
        copy_prefix c = {0};
        flat_store(&c, &fl, n * stride + 16);
        sink_fast += c.nubo;
        free_prefix(&c);
    }
    uint64_t fast_ns = now_ns() - t0;

    if (sink_ref != sink_fast) {
        fprintf(stderr, "FAIL bench [%s]: sink mismatch %llu vs %llu\n",
                name, (unsigned long long)sink_ref, (unsigned long long)sink_fast);
        exit(1);
    }
    double ref_us = (double)ref_ns / (1000.0 * iters);
    double fast_us = (double)fast_ns / (1000.0 * iters);
    printf("bench: %-24s n=%5zu ref=%7.2f us  fast=%7.2f us  speedup=%5.2fx\n",
           name, n, ref_us, fast_us, fast_us > 0 ? ref_us / fast_us : 0.0);
    free(recs);
}

static void *mt_worker(void *arg) {
    uint64_t tid = (uint64_t)(uintptr_t)arg;
    uint64_t st = 0x9e3779b97f4a7c15ull ^ (tid * 0xbf58476d1ce4e5b9ull + 1);
    uint8_t buf[8 + sizeof(p_bind_buf)];
    op_hdr h = {OP_BIND_UBO, (uint32_t)sizeof buf};
    for (int iter = 0; iter < 200; iter++) {
        uint32_t n = (iter % 4 == 0) ? 5 : (iter % 4 == 1) ? 32 : 256;
        flat_lists fl = {0};
        uint64_t *ref = malloc((size_t)n * 3 * sizeof(uint64_t));
        for (uint32_t i = 0; i < n; i++) {
            uint64_t a = 0x100000000ull + (tid << 28) + ((rng_next(&st) % 64) << 8);
            uint64_t sz = 16 + (rng_next(&st) % 8) * 16;
            size_t off = (size_t)i * 32 + 8;
            p_bind_buf b = {0, 0, a, sz};
            memcpy(buf, &h, 8); memcpy(buf + 8, &b, sizeof b);
            flat_note(&fl, &h, buf, off);
            ref[3 * i] = a; ref[3 * i + 1] = a + sz; ref[3 * i + 2] = off;
        }
        if (iter % 17 == 0) {
            flat_lists_abort(&fl);
            free(ref);
            continue;
        }
        copy_prefix c = {0};
        flat_store(&c, &fl, (size_t)n * 32 + 16);
        uint32_t *ref_last = NULL;
        uint32_t ref_m = flat_store_ref(ref, n, &ref_last);
        if (c.nubo != ref_m ||
            memcmp(c.ubo, ref, (size_t)ref_m * 2 * sizeof(uint64_t)) != 0 ||
            memcmp(c.ubo_last, ref_last, (size_t)ref_m * sizeof(uint32_t)) != 0) {
            fprintf(stderr, "FAIL [mt_worker tid=%llu iter=%d]\n", (unsigned long long)tid, iter);
            exit(1);
        }
        free_prefix(&c);
        free(ref);
        free(ref_last);
    }
    return NULL;
}

int main(int argc, char **argv) {
    int bench = argc > 1 && !strcmp(argv[1], "--bench");

    /* 1. Empty */
    run_case("empty", NULL, 0);

    /* 2. Filtered-only (addr=0, size=0, size>65536) */
    rec_item filt[] = {
        {0, 256, 8},
        {0x100000, 0, 16},
        {0x100000, 65537, 24},
    };
    run_case("filtered_only", filt, 3);

    /* 3. Single element */
    rec_item one[] = {{0x700010000ull, 256, 32}};
    run_case("single", one, 1);

    /* 4. Small (<=8 unique) with duplicates, same lo different hi, non-monotonic offsets */
    rec_item small[] = {
        {0x2000, 512, 100},
        {0x1000, 256, 200},
        {0x1000, 512, 300},
        {0x2000, 512, 50},   /* smaller off: must keep 100 */
        {0x2000, 512, 400},  /* larger off: must keep 400 */
        {0x1000, 256, 150},  /* smaller off: must keep 200 */
        {0x1000, 128, 500},
    };
    run_case("small_dup_ties", small, sizeof small / sizeof small[0]);

    /* 5. Boundary at 8->9 hash table activation */
    rec_item boundary[24];
    for (int i = 0; i < 24; i++) {
        boundary[i] = (rec_item){0x500000ull + (uint64_t)(i % 12) * 256, 256, (size_t)(i * 32 + 8)};
    }
    run_case("ht_activation_8_to_12", boundary, 24);

    /* 6. Pre-sorted unique (500 items) */
    rec_item *presorted = malloc(500 * sizeof *presorted);
    for (size_t i = 0; i < 500; i++) presorted[i] = (rec_item){0x100000000ull + i * 256, 256, i * 32 + 8};
    run_case("presorted_500", presorted, 500);

    /* 7. Reverse-sorted unique (500 items) */
    rec_item *rev = malloc(500 * sizeof *rev);
    for (size_t i = 0; i < 500; i++) rev[i] = (rec_item){0x100000000ull + (499 - i) * 256, 256, i * 32 + 8};
    run_case("reverse_500", rev, 500);

    /* 8. Heavily duplicated realistic command buffer (2000 binds, 40 unique) */
    uint64_t st = 0x123456789abcdef0ull;
    rec_item *heavy = malloc(2000 * sizeof *heavy);
    for (size_t i = 0; i < 2000; i++) {
        uint64_t k = rng_next(&st) % 40;
        heavy[i] = (rec_item){0x200000000ull + (k / 2) * 256, (k & 1) ? 512 : 256, i * 24 + 8};
    }
    run_case("heavy_dup_2000_40", heavy, 2000);

    /* 9. Realistic TOTK ring + globals (1500 binds: 8 global UBOs rebound often + 300 ring UBOs) */
    rec_item *totk = malloc(1500 * sizeof *totk);
    for (size_t i = 0; i < 1500; i++) {
        if ((i % 5) < 3) {
            uint64_t g = i % 8;
            totk[i] = (rec_item){0x180000000ull + g * 4096, 1024, i * 24 + 8};
        } else {
            uint64_t r = (i / 5) % 300;
            totk[i] = (rec_item){0x300000000ull + r * 256, 256, i * 24 + 8};
        }
    }
    run_case("totk_ring_globals_1500", totk, 1500);

    /* 10. Large random with ties on lo, varied sizes, hash growth, non-monotonic offsets (4096 items) */
    rec_item *rnd = malloc(4096 * sizeof *rnd);
    for (size_t i = 0; i < 4096; i++) {
        uint64_t a = 0x400000000ull + ((rng_next(&st) % 1024) << 8);
        uint64_t sz = 16 + (rng_next(&st) % 64) * 16;
        size_t off = (size_t)(rng_next(&st) & 0xffffffffu);
        rnd[i] = (rec_item){a, sz, off};
    }
    run_case("large_random_4096", rnd, 4096);

    /* 11. Adversarial organ-pipe / sawtooth (tests introsort / heapsort fallback) */
    rec_item *adv = malloc(2048 * sizeof *adv);
    for (size_t i = 0; i < 1024; i++) {
        adv[2 * i] = (rec_item){0x600000000ull + i * 256, 256, i * 64 + 8};
        adv[2 * i + 1] = (rec_item){0x600000000ull + (2047 - i) * 256, 256, i * 64 + 32};
    }
    run_case("adversarial_2048", adv, 2048);

    /* 12. Abort path (OP_JUMP releasing scratch cleanly before next recording) */
    {
        flat_lists fl = {0};
        for (int i = 0; i < 20; i++) {
            uint8_t buf[8 + sizeof(p_bind_buf)];
            op_hdr h = {OP_BIND_UBO, (uint32_t)sizeof buf};
            p_bind_buf b = {0, 0, 0x900000ull + (uint64_t)i * 256, 256};
            memcpy(buf, &h, 8); memcpy(buf + 8, &b, sizeof b);
            flat_note(&fl, &h, buf, (size_t)i * 32 + 8);
        }
        flat_lists_abort(&fl);
        run_case("post_abort_reuse", small, sizeof small / sizeof small[0]);
    }

    /* 13. Nested/re-entrant scratch acquisition safety */
    {
        flat_lists outer = {0}, inner = {0};
        uint8_t buf[8 + sizeof(p_bind_buf)];
        op_hdr h = {OP_BIND_UBO, (uint32_t)sizeof buf};
        for (int i = 0; i < 12; i++) {
            p_bind_buf b1 = {0, 0, 0xa00000ull + (uint64_t)(11 - i) * 256, 256};
            memcpy(buf, &h, 8); memcpy(buf + 8, &b1, sizeof b1);
            flat_note(&outer, &h, buf, (size_t)i * 32 + 8);
            p_bind_buf b2 = {0, 0, 0xb00000ull + (uint64_t)(11 - i) * 256, 128};
            memcpy(buf, &h, 8); memcpy(buf + 8, &b2, sizeof b2);
            flat_note(&inner, &h, buf, (size_t)i * 32 + 16);
        }
        copy_prefix co = {0}, ci = {0};
        flat_store(&ci, &inner, 1024);
        flat_store(&co, &outer, 1024);
        if (co.nubo != 12 || ci.nubo != 12 || co.ubo[0] != 0xa00000ull || ci.ubo[0] != 0xb00000ull) {
            fprintf(stderr, "FAIL [reentrant]: outer=%u inner=%u\n", co.nubo, ci.nubo);
            exit(1);
        }
        free_prefix(&ci);
        free_prefix(&co);
        printf("ok: reentrant_scratch\n");
    }

    /* 14. Direct heapsort fallback (depth=0) bit-exact vs reference qsort */
    {
        const uint32_t hn = 512;
        flat_rng *arr = malloc((size_t)hn * sizeof *arr);
        uint64_t *ref = malloc((size_t)hn * 3 * sizeof(uint64_t));
        uint64_t hst = 0xfeedfacecafebeefull;
        for (uint32_t i = 0; i < hn; i++) {
            uint64_t lo = (i < 4) ? (UINT64_MAX - 31) : (0x500000000ull + ((rng_next(&hst) % 128) << 8));
            uint32_t sz = (i < 4) ? (16u * (i + 1)) : (uint32_t)(16 + (rng_next(&hst) % 32) * 16);
            arr[i] = (flat_rng){lo, sz, i * 16 + 8};
            ref[3 * i] = lo; ref[3 * i + 1] = lo + sz; ref[3 * i + 2] = arr[i].off;
        }
        flat_rng_introsort(arr, hn, 0);   /* forces immediate flat_rng_heapsort */
        qsort(ref, hn, 3 * sizeof *ref, flat_rng_cmp);
        for (uint32_t i = 0; i < hn; i++) {
            if (arr[i].lo != ref[3 * i] || (uint64_t)(arr[i].lo + arr[i].size) != ref[3 * i + 1]) {
                fprintf(stderr, "FAIL [heapsort_depth0] mismatch at %u\n", i);
                exit(1);
            }
        }
        free(arr); free(ref);
        printf("ok: heapsort_depth0_fallback\n");
    }

    /* 15. uint64_t boundary and wraparound addresses */
    {
        rec_item wrap[] = {
            {UINT64_MAX - 15, 32, 100},  /* hi wraps to 16 */
            {UINT64_MAX - 15, 16, 200},  /* hi wraps to 0  (< 16!) */
            {UINT64_MAX - 15, 16, 50},   /* duplicate: keep 200 */
            {UINT64_MAX - 15, 16, 300},  /* duplicate: keep 300 */
            {UINT64_MAX - 31, 16, 400},  /* hi = UINT64_MAX - 15 */
            {UINT64_MAX, 1, 500},        /* hi wraps to 0 */
            {UINT64_MAX, 64, 600},       /* hi wraps to 63 */
            {1, 65536, 700},
            {1, 1, 800},
            {UINT64_MAX - 65535, 65536, 900},
        };
        run_case("uint64_wraparound_boundaries", wrap, sizeof wrap / sizeof wrap[0]);
    }

    /* 16. Capacity overflow guards (no 32-bit wrap to 0) + TLS failure fallback */
    {
        if (flat_ht_next_cap(0, (size_t)1u << 30) != 0 ||
            flat_ht_next_cap(0, (size_t)1u << 31) != 0 ||
            flat_ht_next_cap((size_t)1u << 31, (size_t)1u << 30) != 0 ||
            flat_rng_next_cap((size_t)1u << 31) != 0) {
            fprintf(stderr, "FAIL [capacity_overflow]: failed to reject overflowing capacity\n");
            exit(1);
        }
        if (flat_ht_next_cap(0, 100) != 256 || flat_rng_next_cap(0) != 32 || flat_rng_next_cap(32) != 64) {
            fprintf(stderr, "FAIL [capacity_normal]: unexpected normal growth\n");
            exit(1);
        }
        pthread_once(&g_flat_once, flat_key_init);
        int saved_tls = g_flat_tls_ok;
        g_flat_tls_ok = 0;
        int owned = 0;
        flat_scratch *s = flat_scratch_acquire(&owned);
        if (!s || !owned) {
            fprintf(stderr, "FAIL [tls_disabled_fallback]: expected owned local scratch\n");
            exit(1);
        }
        flat_scratch_free(s);
        run_case("tls_disabled_recording", small, sizeof small / sizeof small[0]);
        g_flat_tls_ok = saved_tls;
        printf("ok: capacity_overflow_and_tls_fallback\n");
    }

    /* 17. Multi-threaded concurrency + pthread TLS destructor cleanup */
    {
        pthread_t th[4];
        for (int t = 0; t < 4; t++) {
            if (pthread_create(&th[t], NULL, mt_worker, (void *)(uintptr_t)(t + 1)) != 0) {
                fprintf(stderr, "FAIL [mt]: pthread_create failed\n");
                exit(1);
            }
        }
        for (int t = 0; t < 4; t++) pthread_join(th[t], NULL);
        printf("ok: multithreaded_tls_and_cleanup\n");
    }

    if (bench) {
        run_bench("small_dup_7", small, sizeof small / sizeof small[0], 50000);
        run_bench("presorted_500", presorted, 500, 5000);
        run_bench("reverse_500", rev, 500, 5000);
        run_bench("heavy_dup_2000_40", heavy, 2000, 2000);
        run_bench("totk_ring_globals_1500", totk, 1500, 2000);
        run_bench("large_random_4096", rnd, 4096, 1000);
    }

    free(presorted);
    free(rev);
    free(heavy);
    free(totk);
    free(rnd);
    free(adv);
    return 0;
}
