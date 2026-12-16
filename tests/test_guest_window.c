/* shared/runtime/guest_window.h: the guest's stack + heap block and alias region, apart and in either order. The maps
   are free gaps of the 0x70_0000_0000..2^39 window from real macOS 27.2.1 processes (2026-12-13): the first four are the
   ones of 300 where keeping the alias region above an 11.74 GiB block failed. */
#include <TargetConditionals.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "../shared/runtime/guest_window.h"

#define GiB (1ULL << 30)
#define LIMIT (1ULL << 39)
#define BLOCK 0x2ef800000ULL   /* stack + heap: 0x30000000 + Pokopia's pool 0x2bf800000 (601bb230) */
#define WANT (64 * GiB)
#define LEAST (8 * GiB)
#define STEP (4 * GiB)

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const GuestGap FAILED[4][3] = {
    {{0x7000000000, 0x72ac000000}, {0x72ac400000, 0x7560000000}, {0x7b60000000, 0x8000000000}},
    {{0x7000000000, 0x72a8000000}, {0x72a8400000, 0x7544000000}, {0x7b44000000, 0x8000000000}},
    {{0x7000000000, 0x72d4000000}, {0x72d4400000, 0x757e000000}, {0x7b7e000000, 0x8000000000}},
    {{0x7000000000, 0x72c2000000}, {0x72c2400000, 0x75a8000000}, {0x7ba8000000, 0x8000000000}},
};
static const GuestGap START[3] = {   /* pkp-place-a-1: the map at the moment a Pokopia start placed its regions */
    {0x7000000000, 0x72d4000000}, {0x72d4800000, 0x74c2000000}, {0x7ac2000000, 0x8000000000},
};

static int inside(const GuestGap *gap, unsigned n, uint64_t at, uint64_t size) {
    for (unsigned i = 0; i < n; i++) if (gap[i].start <= at && at + size <= gap[i].end) return 1;
    return 0;
}

/* guest_plan_sizes' layout: inside the gaps, apart, aligned, in the expected order and size. */
static void check_sizes(const char *name, const GuestGap *gap, unsigned n, int order, int want_below, uint64_t want_size) {
    uint64_t l = 0, a = 0, g = 0;
    int ok = guest_plan_sizes(gap, n, BLOCK, WANT, LEAST, STEP, order, &l, &a, &g);
    CHECK(ok, "%s: no place", name);
    if (!ok) return;
    CHECK(inside(gap, n, l, BLOCK) && inside(gap, n, a, g), "%s: outside the gaps (%#llx, %#llx)", name, (unsigned long long)l, (unsigned long long)a);
    CHECK(l + BLOCK <= a || a + g <= l, "%s: overlap", name);
    CHECK(!(l % GUEST_GAP_ALIGN) && !(a % GUEST_GAP_ALIGN), "%s: not 2 MiB aligned", name);
    CHECK((a < l) == want_below, "%s: alias region %s the block", name, a < l ? "below" : "above");
    CHECK(g == want_size, "%s: alias region %llu GiB, expected %llu", name, (unsigned long long)(g / GiB), (unsigned long long)(want_size / GiB));
}

static void plans(void) {
    uint64_t l = 0, a = 0, g = 0;
    for (int k = 0; k < 4; k++) {   /* only below fits: the block in the top gap, 8 GiB in a lower one */
        char name[32]; snprintf(name, sizeof name, "failed map %d", k);
        check_sizes(name, FAILED[k], 3, GUEST_ALIAS_EITHER, 1, 8 * GiB);
        CHECK(!guest_plan_sizes(FAILED[k], 3, BLOCK, WANT, LEAST, STEP, GUEST_ALIAS_ABOVE, &l, &a, &g), "%s: fits above", name);
    }
    /* room above in one gap: the block and the alias region side by side, as the runtimes placed them before */
    check_sizes("start map", START, 3, GUEST_ALIAS_EITHER, 0, 8 * GiB);
    CHECK(guest_plan_sizes(START, 3, BLOCK, WANT, LEAST, STEP, GUEST_ALIAS_EITHER, &l, &a, &g) && l == 0x7ac2000000 && a == l + BLOCK,
          "start map: %#llx %#llx", (unsigned long long)l, (unsigned long long)a);
    check_sizes("start map, below", START, 3, GUEST_ALIAS_BELOW, 1, 8 * GiB);
    /* above wins over a bigger region below: 30 and 13 GiB gaps give 16 GiB above, 28 below */
    const GuestGap two[2] = {{0x7000000000, 0x7000000000 + 30 * GiB}, {0x7800000000, 0x7800000000 + 13 * GiB}};
    check_sizes("above first", two, 2, GUEST_ALIAS_EITHER, 0, 16 * GiB);
    check_sizes("above first, below", two, 2, GUEST_ALIAS_BELOW, 1, 28 * GiB);
    const GuestGap tight[3] = {{0x7000000000, 0x7140000000}, {0x7200000000, 0x7340000000}, {0x7400000000, 0x7540000000}};
    CHECK(!guest_plan_sizes(tight, 3, BLOCK, WANT, LEAST, STEP, GUEST_ALIAS_EITHER, &l, &a, &g), "5 GiB gaps should hold nothing");
    const GuestGap odd[2] = {{0x7000123000, 0x7300000000}, {0x7400000001, 0x7700000000}};   /* unaligned edges */
    check_sizes("unaligned", odd, 2, GUEST_ALIAS_EITHER, 0, 8 * GiB);
    check_sizes("unaligned, below", odd, 2, GUEST_ALIAS_BELOW, 1, 8 * GiB);
    /* one size only (TOTK_ALIAS_GIB): no smaller region instead */
    CHECK(!guest_plan_sizes(FAILED[0], 3, BLOCK, 12 * GiB, 12 * GiB, STEP, GUEST_ALIAS_EITHER, &l, &a, &g), "pinned 12 GiB should not fit");
    CHECK(guest_plan_sizes(FAILED[0], 3, BLOCK, 10 * GiB, 10 * GiB, STEP, GUEST_ALIAS_EITHER, &l, &a, &g) && g == 10 * GiB && a < l,
          "pinned 10 GiB should fit below");
}

static void between(void) {
    uint64_t base = 0, size = 0, low = 0x7000000000, alias = 0x7400000000;
    CHECK(guest_between(low + BLOCK + 5, low, BLOCK, alias, 8 * GiB, &base, &size) && base == low + BLOCK && size == alias - base,
          "above: between");
    CHECK(!guest_between(alias + 5, low, BLOCK, alias, 8 * GiB, &base, &size), "above: the alias region is not between");
    CHECK(!guest_between(low + 5, low, BLOCK, alias, 8 * GiB, &base, &size), "above: the block is not between");
    low = 0x7400000000; alias = 0x7000000000;
    CHECK(guest_between(alias + 8 * GiB + 5, low, BLOCK, alias, 8 * GiB, &base, &size) && base == alias + 8 * GiB && size == low - base,
          "below: between");
    CHECK(!guest_between(low + 5, low, BLOCK, alias, 8 * GiB, &base, &size), "below: the block is not between");
    CHECK(!guest_between(alias + BLOCK, 0x7000000000, BLOCK, 0x7000000000 + BLOCK, 8 * GiB, &base, &size), "side by side: nothing between");
    CHECK(guest_first((void *)0x7400000000, (void *)0x7000000000) == 0x7000000000, "first: alias region below");
    CHECK(guest_first((void *)0x7000000000, (void *)0x7400000000) == 0x7000000000, "first: block below");
    CHECK(guest_first((void *)0x7000000000, NULL) == 0x7000000000, "first: no alias region yet");
}

static void live(int order) {   /* this process's own map: libmalloc's 24 GiB range is in the window here too */
    uint8_t *low = NULL, *alias = NULL; uint64_t len = 0;
    int ok = guest_place_apart(0x300000000ULL, LIMIT, BLOCK, WANT, LEAST, STEP, order, &low, &alias, &len);
    CHECK(ok, "live (%d): no place", order);
    if (!ok) return;
    uint64_t l = (uintptr_t)low, a = (uintptr_t)alias;
    CHECK(l + BLOCK <= LIMIT && a + len <= LIMIT, "live (%d): above 2^39", order);
    CHECK(l + BLOCK <= a || a + len <= l, "live (%d): overlap", order);
    CHECK(len >= LEAST && len <= WANT && !(len % STEP), "live (%d): alias region %llu GiB", order, (unsigned long long)(len / GiB));
    if (order == GUEST_ALIAS_BELOW) CHECK(a < l, "live: the alias region is not below");
    mach_vm_address_t r = l; mach_vm_size_t sz = 0; vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj = MACH_PORT_NULL;
    CHECK(mach_vm_region(mach_task_self(), &r, &sz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj) == KERN_SUCCESS
          && r == l && info.protection == VM_PROT_NONE, "live (%d): block not reserved", order);
    printf("live %s: block %#llx, alias region %#llx + %llu GiB\n", order == GUEST_ALIAS_BELOW ? "below" : "either",
           (unsigned long long)l, (unsigned long long)a, (unsigned long long)(len / GiB));
    mach_vm_deallocate(mach_task_self(), l, BLOCK);
    mach_vm_deallocate(mach_task_self(), a, len);
}

int main(void) {
    plans();
    between();
    live(GUEST_ALIAS_EITHER);
    live(GUEST_ALIAS_BELOW);
    if (failures) { printf("%d failures\n", failures); return 1; }
    printf("pass: guest_window\n");
    return 0;
}
