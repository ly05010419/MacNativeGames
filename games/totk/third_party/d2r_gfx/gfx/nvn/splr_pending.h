#pragma once

/* Draws repeatedly replace a handful of fields in the same uniform block.
   Keep the pending log intact for snapshots, dirty checks and GPU copies.
   For replay, an earlier inline write is redundant if a later inline write
   covers exactly the same bytes at the same fence. Retain the later write
   at its original position, including relative to partial updates. */
_Static_assert(PEND_MAX <= UINT16_MAX, "pending index width");
static uint16_t splr_pending_indices[PEND_MAX];
static int splr_pending_count, splr_pending_seen;

static void splr_pending_reset(void) {
    splr_pending_count = splr_pending_seen = 0;
}

static const uint16_t *splr_pending_order(int end, int *first) {
    for (int i = splr_pending_seen; i < end; i++) {
        if (!g_pend_kind[i]) {
            // Bound the search. Missing an older replacement just replays it.
            for (int j = splr_pending_count - 1; j >= 0 && j >= splr_pending_count - 12; j--) {
                int k = splr_pending_indices[j];
                if (g_pend_fence[k] != g_pend_fence[i]) break;
                if (g_pend_kind[k] || g_pend_lo[k] != g_pend_lo[i] || g_pend_hi[k] != g_pend_hi[i]) continue;
                memmove(splr_pending_indices + j, splr_pending_indices + j + 1,
                        (splr_pending_count - j - 1) * sizeof(*splr_pending_indices));
                splr_pending_count--;
                break;
            }
        }
        splr_pending_indices[splr_pending_count++] = i;
    }
    splr_pending_seen = end;
    // Translate the completed prefix from log positions to retained indices.
    int lo = 0, hi = splr_pending_count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (splr_pending_indices[mid] < *first) lo = mid + 1;
        else hi = mid;
    }
    *first = lo;
    return splr_pending_indices;
}
