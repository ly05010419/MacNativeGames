/* One game's svcMapMemory, as nn::os uses it for the stack of a new thread (tests/test_stack_moves.py).
 *
 * That game's real services.c is linked with this file, which stands in for the loader: one module with code, read-only
 * data that is locked (RELRO) and writable data, and one more of the kind a game loads while it runs. A stack is taken
 * from every memory the console's kernel allows, used, and given back; every other memory has to be refused. */
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { PAGE = 0x1000, CODE = 0x8000, LOCKED = 0x5000, DATA = 0x43000, READ_ONLY = 0x5000, KEPT = 0x5000 };   /* the writable data begins inside a 16 KiB page */
enum { FREE = 0, CODE_DATA = 4, NORMAL = 5, LOADED_DATA = 9, STACK = 0xb };   /* svcQueryMemory's states */
typedef struct { uint64_t base, size; uint32_t state, attr, perm, ipc, device, pad; } Seen;
typedef struct { const char *name; uint8_t *at; unsigned state; int stays, known; } Source;
static uint8_t *module, *loaded, *host_heap;
static int checks, wrong;

_Noreturn void runtime_fail(const char *why) { printf("wrong: the runtime stopped: %s\n", why); fflush(stdout); _exit(3); }

/* What the loader answers about its modules, piece by piece as their pages share a permission. */
static int piece(uint8_t *start, unsigned code_state, uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm, unsigned *attr) {
    const struct { uint64_t size; unsigned state, perm, attr; } pieces[] = {{CODE, code_state, 5, 0}, {LOCKED, code_state + 1, 1, 16}, {DATA, code_state + 1, 3, 0},
                                                                              {READ_ONLY, code_state + 1, 1, 0}, {KEPT, code_state + 1, 3, 16}};
    uint64_t at = (uintptr_t)start;
    for (int i = 0; start && i < 5; at += pieces[i++].size) if (a >= at && a - at < pieces[i].size) {
        *base = at; *size = pieces[i].size; *state = pieces[i].state; *perm = pieces[i].perm; if (attr) *attr = pieces[i].attr;
        return 1;
    }
    return 0;
}
int runtime_module_query(uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm, unsigned *attr) {
    return piece(module, 3, a, base, size, state, perm, attr);
}
#ifdef LOADED_MODULES   /* how many arguments this game's runtime_ro_query takes */
#if LOADED_MODULES == 6
int runtime_ro_query(uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm, unsigned *attr) {
    return piece(loaded, 8, a, base, size, state, perm, attr);
}
#else
int runtime_ro_query(uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm) {
    return piece(loaded, 8, a, base, size, state, perm, NULL);
}
#endif
#endif
void runtime_describe_address(uint64_t a, char *out, size_t n) { snprintf(out, n, "main+0x%llx", a - (uintptr_t)module); }
int runtime_ue_covers(uint64_t a, uint64_t n) { return a >= (uintptr_t)host_heap && a + n <= (uintptr_t)host_heap + 0x40000; }

#ifdef SVC_MEMORY
int svc_memory(unsigned number, uint64_t *r);
static void svc(unsigned number, uint64_t *r) { svc_memory(number, r); }
#else
uint64_t runtime_svc(unsigned number, uint64_t *r, const char *from, uint64_t offset);
static void svc(unsigned number, uint64_t *r) { runtime_svc(number, r, "test", 0); }
#endif
static uint64_t call(unsigned number, uint64_t a, uint64_t b, uint64_t c) { uint64_t r[31] = {a, b, c}; svc(number, r); return r[0]; }
static uint64_t take(uint64_t to, uint64_t from, uint64_t size) { return call(4, to, from, size); }
static uint64_t give_back(uint64_t to, uint64_t from, uint64_t size) { return call(5, to, from, size); }
static uint64_t region(unsigned id) { uint64_t r[31] = {0, id, 0xffff8001}; svc(0x29, r); return r[1]; }
static Seen query(uint64_t a) { Seen s; memset(&s, 0x55, sizeof s); call(6, (uintptr_t)&s, 0, a); return s; }
static unsigned protection(uint64_t a) {
    mach_vm_address_t at = a; mach_vm_size_t size = 0; vm_region_basic_info_data_64_t info; mach_port_t object = 0;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    if (mach_vm_region(mach_task_self(), &at, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object) || at > a) return 0;
    return (unsigned)info.protection;
}
static void check(int ok, const char *what, const char *where, uint64_t size) {
    checks++;
    if (!ok) { wrong++; printf("wrong: %s (%s, %#llx bytes)\n", what, where, size); }
}
static int all(const uint8_t *p, uint64_t n, uint8_t v) { for (uint64_t i = 0; i < n; i++) if (p[i] != v) return 0; return 1; }

/* A thread's stack for as long as the thread lives. */
static void a_stack(const Source *s, uint64_t offset, uint64_t size, uint64_t to, uint64_t another) {
    uint8_t *from = s->at + offset; const uint64_t at = (uintptr_t)from, inner = (at + 0x3fff) & ~0x3fffull;
    const Seen before = query(at);
    for (uint64_t i = 0; i < size; i++) from[i] = (uint8_t)(i * 13 + 7);
    from[-1] = 0xa1; from[size] = 0xa2;   /* the variables next to it */
    const uint64_t result = take(to, at, size);
    check(!result, "a stack is mapped from here", s->name, size);
    if (result) return;
    int same = 1; for (uint64_t i = 0; i < size; i++) same &= ((uint8_t *)to)[i] == (uint8_t)(i * 13 + 7);
    check(same, "it has its contents at the new place", s->name, size);
    Seen q = query(to + PAGE);
    check(q.base == to && q.size == size && q.state == STACK && q.perm == 3, "the new place is stack memory", s->name, size);
    if (s->known >= 0) {
        q = query(at + PAGE);
        check(q.base == at && q.size == size && q.state == s->state && q.perm == 0 && q.attr == 4, "its own memory is lent", s->name, size);
    }
    if (s->known > 0) {
        q = query(at - 1); check(q.base == before.base && q.base + q.size == at && q.state == s->state && q.perm == 3, "the memory before it ends there", s->name, size);
        q = query(at + size); check(q.base == at + size && q.base + q.size == before.base + before.size && q.state == s->state && q.perm == 3, "the memory after it begins there", s->name, size);
    }
    if (inner + 0x4000 <= at + size) check(s->stays ? protection(inner) == 3 : !protection(inner), "a stray access to its own memory is caught", s->name, size);
    check(from[-1] == 0xa1 && from[size] == 0xa2, "the variables next to it are readable", s->name, size);
    from[-1] = 0xb1; from[size] = 0xb2;
    check(take(to, at, size) != 0, "not mapped twice to one place", s->name, size);
    check(take(to + 0x100000, at, size) != 0, "not mapped twice from one place", s->name, size);
    check(take(to + size - PAGE, another, 2 * PAGE) != 0, "no other stack in its place", s->name, size);
    memset((void *)to, 0x5c, size);
    check(!give_back(to, at, size), "it is given back", s->name, size);
    check(all(from, size, 0x5c), "what the thread wrote is there", s->name, size);
    check(from[-1] == 0xb1 && from[size] == 0xb2, "and nothing beside it changed", s->name, size);
    q = query(to); check(q.state == FREE && q.perm == 0, "the new place is free again", s->name, size);
    if (s->known >= 0) { q = query(at); check(!memcmp(&q, &before, sizeof q), "its own memory is as before", s->name, size); }
    check(give_back(to, at, size) != 0, "not given back twice", s->name, size);
    memset(from, 0x11, size);   /* writable to the last byte */
}
static void refused(const char *what, uint64_t to, uint64_t from, uint64_t size) {
    int taken = 0;
    for (int i = 0; i < 64; i++) taken |= !take(to + (uint64_t)i * 0x20000, from, size);   /* nn::os tries 64 places */
    check(!taken, what, "refused", size);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    module = mmap(NULL, 0x80000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    loaded = mmap(NULL, 0x80000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    host_heap = mmap(NULL, 0x40000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    uint64_t r[31] = {0, 0x400000}; svc(1, r);   /* svcSetHeapSize */
    if (r[0]) { printf("wrong: no heap (%#llx)\n", r[0]); return 1; }
    uint8_t *heap = (uint8_t *)r[1], *alias = NULL;
    const uint64_t to = region(14) + 0x41000;
#ifndef SVC_MEMORY
    alias = (uint8_t *)region(2);
    if (call(0x2c, (uintptr_t)alias, 0x80000, 0)) { printf("wrong: no alias pages\n"); return 1; }   /* svcMapPhysicalMemory */
#endif
    const Source sources[] = {
        /* known: whether svcQueryMemory tells the whole region (1), only the lent stack (0) or neither (-1) */
#ifdef SVC_MEMORY
        {"the heap", heap, NORMAL, 0, -1}, {"a module's data", module + CODE + LOCKED, CODE_DATA, 0, -1},
#else
        {"the heap", heap, NORMAL, 0, 1}, {"a module's data", module + CODE + LOCKED, CODE_DATA, 0, 1},
#ifdef GAME_PLA
        {"nn::os's own address range", alias, NORMAL, 1, 0},   /* its allocator goes on using those pages */
#else
        {"the alias region", alias, NORMAL, 0, 1},
#endif
#endif
#ifdef LOADED_MODULES
        {"a loaded module's data", loaded + CODE + LOCKED, LOADED_DATA, 0, 1},
#endif
#ifdef GAME_ARK
        {"Unreal's heap", host_heap, NORMAL, 0, 0},
#endif
    };
    static const uint64_t sizes[] = {0x4000, 0x2000, 0x10000, 0x20000};
    for (unsigned s = 0; s < sizeof sources / sizeof *sources; s++) for (unsigned n = 0; n < 4; n++) for (uint64_t offset = PAGE; offset <= 4 * PAGE; offset += PAGE)
        a_stack(&sources[s], offset, sizes[n], to, (uintptr_t)heap + 0x300000);
    /* Two stacks side by side: each goes back on its own. */
    const uint64_t data = (uintptr_t)module + CODE + LOCKED, near_by = data + 0x7000;
    if (!take(to, data + 0x1000, 0x6000) && !take(to + 0x40000, near_by, 0x6000)) {
        check(!give_back(to, data + 0x1000, 0x6000), "the first of two goes back", "a module's data", 0x6000);
        memset((void *)(to + 0x40000), 0x66, 0x6000);
        check(!give_back(to + 0x40000, near_by, 0x6000) && all((uint8_t *)near_by, 0x6000, 0x66), "the second still has its contents", "a module's data", 0x6000);
    } else check(0, "two stacks side by side", "a module's data", 0x6000);

    /* Two places in one 16 KiB page of the host: the first stack to go leaves the other's place open. */
    const uint64_t one = (uintptr_t)heap + 0x200000, two = (uintptr_t)heap + 0x210000;
    if (!take(to, one, 2 * PAGE) && !take(to + 2 * PAGE, two, PAGE)) {
        check(!give_back(to, one, 2 * PAGE) && protection(to + 2 * PAGE) == 3, "the first goes, the second's place stays", "the heap", PAGE);
        if (protection(to + 2 * PAGE) == 3) memset((void *)(to + 2 * PAGE), 0x77, PAGE);
        check(!give_back(to + 2 * PAGE, two, PAGE) && all((uint8_t *)two, PAGE, 0x77) && !protection(to), "the second goes too", "the heap", PAGE);
    } else check(0, "two places in one page of the host", "the heap", PAGE);

    refused("a module's code", to, (uintptr_t)module, 0x4000);
    refused("locked data", to, (uintptr_t)module + CODE, 0x4000);
    refused("locked data and what follows", to, (uintptr_t)module + CODE + 0x3000, 0x4000);
    refused("data that ends too early", to, data + DATA - 0x3000, 0x4000);
    refused("read-only data", to, data + DATA, 0x4000);
    refused("writable data that is locked", to, data + DATA + READ_ONLY, 0x4000);
    refused("heap that does not exist", to, (uintptr_t)heap + 0x400000 - 0x2000, 0x4000);
    if (alias) refused("alias pages that are not mapped", to, (uintptr_t)alias + 0x7e000, 0x4000);
    refused("memory of the host", to, (uintptr_t)host_heap + 0x3f000, 0x4000);
    refused("nothing", to, data, 0);
    refused("an address inside a page", to, data + 8, 0x4000);
    check(take(region(14) - 0x4000, data, 0x4000) != 0, "a place before the stack region", "refused", 0x4000);
    check(take(region(14) + region(15) - 0x2000, data, 0x4000) != 0, "a place across its end", "refused", 0x4000);
    check(give_back(to, data, 0x4000) != 0, "a stack that was never mapped", "refused", 0x4000);
    printf("ok: %d checks, %d wrong\n", checks, wrong);
    return wrong != 0;
}
