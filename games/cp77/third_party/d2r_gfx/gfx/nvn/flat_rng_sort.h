/* The uniform-range list of one recording, sorted by (start, end) before it is deduplicated (hle_nvn.c flat_store).
   The game binds its blocks in a stable order, so most lists arrive sorted; the first linear check returns without a sort.
   A list that is only slightly out of order (a few adjacent inversions) is fixed by insertion sort: qsort's setup and
   comparisons cost more than moving those few entries. Anything else keeps qsort. Self-contained for the function test
   games/oot/tests/flat_rng_sort.c. */
#pragma once
#include <stdint.h>
#include <stdlib.h>

static inline int flat_rng_cmp(const void *a, const void *b) {
    const uint64_t *x = a, *y = b;
    return x[0] < y[0] ? -1 : x[0] > y[0] ? 1 : x[1] < y[1] ? -1 : x[1] > y[1];
}
static inline int flat_rng_sorted(const uint64_t *u, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        const uint64_t *a = u + 3 * (i - 1), *b = u + 3 * i;
        if (a[0] > b[0] || (a[0] == b[0] && a[1] > b[1])) return 0;
    }
    return 1;
}
static inline void flat_rng_insert(uint64_t *u, uint32_t n) {
    for (uint32_t i = 1; i < n; i++) {
        uint64_t key[3] = {u[3 * i], u[3 * i + 1], u[3 * i + 2]};
        uint32_t j = i;
        while (j) {
            uint64_t *p = u + 3 * (j - 1);
            if (p[0] < key[0] || (p[0] == key[0] && p[1] <= key[1])) break;
            u[3 * j] = p[0]; u[3 * j + 1] = p[1]; u[3 * j + 2] = p[2]; j--;
        }
        u[3 * j] = key[0]; u[3 * j + 1] = key[1]; u[3 * j + 2] = key[2];
    }
}
static inline void flat_rng_sort(uint64_t *u, uint32_t n) {
    if (n < 2 || flat_rng_sorted(u, n)) return;
    uint32_t inv = 0;
    for (uint32_t i = 1; i < n && inv <= 8; i++) {
        const uint64_t *a = u + 3 * (i - 1), *b = u + 3 * i;
        if (a[0] > b[0] || (a[0] == b[0] && a[1] > b[1])) inv++;
    }
    if (inv <= 8) { flat_rng_insert(u, n); return; }
    qsort(u, n, 3 * sizeof *u, flat_rng_cmp);
}
