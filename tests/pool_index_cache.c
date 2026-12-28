#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "nvn_pool_index.h"

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
#define MLOG(...) ((void)0)
#define MDIE(...) do { fprintf(stderr, __VA_ARGS__); abort(); } while (0)
static void pool_res(pidx_ent *p, int mode) { assert(mode == 1); p->res = 1; }
#include "lookup.inc"

static pidx_query_cache direct;
static uintptr_t serial;
static unsigned checks;

static void changed(void) {
    pidx_query_invalidate(&direct);
    pidx_query_invalidate(&g_pool_queries);
    atomic_fetch_add(&g_pool_gen, 1);
}

static const void *add(uintptr_t lo, uintptr_t size) {
    ++serial;
    pidx_ent p = {.lo = lo, .hi = lo + size, .base = lo & ~(uintptr_t)4095,
                  .buf = (void *)serial, .gpu = serial << 24, .key = (void *)serial};
    assert(pidx_insert(&g_pools, &p));
    changed();
    return p.key;
}

static void drop(const void *key) {
    assert(pidx_remove(&g_pools, key, NULL));
    changed();
}

static void check(uintptr_t a, uint64_t len) {
    pidx_ent *p = pidx_find_mut(&g_pools, a, len);
    assert(pidx_find_cached(&g_pools, &direct, a, len) == p);
    void *buf;
    uint64_t base, gpu;
    assert(pool_lookup(a, len, &buf, &base, &gpu) == (p != NULL));
    if (p) assert(buf == p->buf && base == p->base && gpu == p->gpu);
    checks++;
}

static void boundaries(void) {
    check(102, 1);
    check(102, 1);
    assert(direct.hits == 1);
    add(101, 100);
    check(102, 1);
    check(103, 10);
    assert(direct.hits == 2);
    check(103, UINT64_MAX);
    check(201, 0);
    add(201, 31);
    check(101, 100);
    check(201, 0);
    check(201, 32);
    const void *inner = add(121, 12);
    check(123, 20);  // backwards walk to outer
    check(123, 1);
    uint64_t hits = direct.hits;
    check(123, 1);
    assert(direct.hits == hits + 1);
    check(124, 1);
    assert(direct.hits == hits + 1);  // nested answer is exact-only
    if (pool_tls_on()) assert(!pool_tls_find(123, 1));
    const void *same = add(121, 15);
    check(123, 1);
    drop(same);
    check(123, 1);
    drop(inner);
    check(123, 1);
    direct.epoch = UINT64_MAX;
    drop(g_pools.e[0].key);
    assert(direct.epoch == 1);
    check(123, 1);
    add(UINTPTR_MAX - 100, 100);
    check(UINTPTR_MAX - 1, 1);
    check(UINTPTR_MAX - 1, 2);
    check(UINTPTR_MAX, 0);
}

static uint32_t rnd(void) {
    static uint32_t state = 193;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static void differential(void) {
    uintptr_t start = 1ull << 32;
    for (int i = 0; i < 3200; i++) {
        uintptr_t size = 65536ull << (i % 11);
        add(start, size);
        start += size;
    }
    for (int i = 0; i < 100000; i++) {
        pidx_ent p = g_pools.e[1 + rnd() % 3200];
        uintptr_t a = p.lo + rnd() % (p.hi - p.lo);
        check(a, rnd() % 8192);
        check(a, 0);
        check(p.hi, i % 2);
        check(p.hi - 1, 2);
        if (i % 100 == 0) {
            check(a, 1);
            const void *key = add(a, 1 + rnd() % 65536);
            check(a, 1);
            check(a, 65537);
            drop(key);
            check(a, 1);
        }
    }
    assert(!pool_tls_on() || (g_pool_tls_verified && g_pool_tls_verified == g_pool_tls_hits));
    assert(pool_tls_on() || (!g_pool_tls_hits && !g_pool_tls_misses));
    assert(pool_query_on() ? g_pool_query_checked > 0 : g_pool_query_checked == 0);
    assert(pool_hash_on() || !g_pool_hash_hits);
    printf("%u differential lookups passed (tls=%d hash=%d query=%d)\n",
           checks, pool_tls_on(), pool_hash_on(), pool_query_on());
}

// Replay the same stream independently through each layer. For these equal-sized,
// disjoint pools, an old TLS entry can be represented by the pool number alone.
static void benchmark(void) {
    enum { N = 32, SIZE = 2 << 20, STRIDE = 256, COUNT = N * SIZE / STRIDE };
    uintptr_t start = 1ull << 40;
    for (int i = 0; i < N; i++) add(start + i * SIZE, SIZE);
    int recent[8] = {0}, pages[256] = {0};
    unsigned old_misses = 0, misses = 0;
    direct.misses = 0;
    for (int offset = 0; offset < SIZE; offset += STRIDE) {
        for (int i = 0; i < N; i++) {
            uintptr_t a = start + i * SIZE + offset;
            uintptr_t pg = a >> 12;
            int *slot = &pages[(pg ^ (pg >> 8) ^ (pg >> 16)) & 255];
            if (*slot != i + 1) {
                int j = 0;
                while (j < 8 && recent[j] != i + 1) j++;
                if (j == 8) recent[old_misses++ % 8] = i + 1;
                *slot = i + 1;
            }
            pidx_ent *p = pidx_find_cached(&g_pools, &direct, a, STRIDE);
            assert(p && p->lo == start + i * SIZE);
            const pool_tls_ent *e = pool_tls_find(a, STRIDE);
            if (e) assert(e->buf == p->buf);
            else {
                misses++;
                pool_tls_keep(p, a);
                assert(g_ptls[g_ptls_last].buf == p->buf);
            }
        }
    }
    // Each (address, length) occurs once, so the old exact cache always misses.
    printf("%d requests: TLS misses %u -> %u, query misses %d -> %llu\n",
           COUNT, old_misses, misses, COUNT, (unsigned long long)direct.misses);
    assert(misses < old_misses && misses <= COUNT / 256);
    assert(direct.misses <= COUNT / 256);
}

int main(void) {
    boundaries();
    differential();
    if (pool_tls_on() && pool_hash_on() && pool_query_on()) benchmark();
    free(g_pools.e);
    free(g_pools.maxhi);
}
