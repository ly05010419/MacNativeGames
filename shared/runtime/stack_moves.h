/* The stacks of the game's threads (svcMapMemory, svcUnmapMemory and what svcQueryMemory says about them): one file for
 * every game, included by its services.c after the heap, the alias region, the stack region and memory_lock.
 *
 * nn::os::CreateThread maps the stack a game hands it into the stack region, with unmapped pages around it, and the game's
 * own memory is out of reach until the thread is gone. Here the contents move: they are copied to the stack region and the
 * source is protected; giving the stack back undoes both. The game counts in 4 KiB pages and this host protects 16 KiB
 * ones, so the partly used page at each end of the source stays accessible.
 *
 * Where such a stack may lie is the kernel's rule and the same for every game (the library asks for the same three states
 * when a mapping fails): the heap and the mapped pages of the alias region (Normal, 5), and the writable data of the
 * program or of a module it loaded (CodeData, 4 and ModuleCodeData, 9), where a stack declared as a static array lies.
 * Until 2026-12-22 each services.c had its own answer. Sixteen games had learnt about their data one at a time; in the
 * others CreateThread failed at all 64 places nn::os tries and the game stopped with "original SDK Break": Echoes of
 * Wisdom, when it started its amiibo reader (main+0x34ad000, 0x4000 bytes; a player's report, 708).
 *
 * A services.c may define, before this include:
 *   STACK_SOURCE_LOADED(address, base, size, state, perm, attr)   svcQueryMemory for the modules the game loads itself
 *   STACK_SOURCE_GAME(address, size)     other memory this game's own allocator takes stacks from
 *   STACK_SOURCE_GAME_STAYS              that memory stays accessible while the stack is mapped */
#ifndef STACK_MOVES_H
#define STACK_MOVES_H
#include <stdatomic.h>
#define STACK_MAPS 4096
typedef struct { uint64_t dst, src, size; unsigned state; } StackMap;   /* state: what the source is, 4, 5 or 9 */
static StackMap stack_maps[STACK_MAPS];
static unsigned nstack_maps;
void runtime_describe_address(uint64_t address, char *out, size_t size);

static int overlaps(uint64_t a, uint64_t n, uint64_t b, uint64_t m) { return a < b + m && b < a + n; }
static int stack_within(uint64_t a, uint64_t n, uint64_t start, uint64_t size) { return a >= start && n <= size && a - start <= size - n; }

/* The writable data of a module: neither its code nor pages the library has locked (RELRO). */
static unsigned stack_in_module(uint64_t src, uint64_t size) {
 uint64_t base = 0, bytes = 0; unsigned state = 0, perm = 0, attr = 0;
 int known = runtime_module_query(src, &base, &bytes, &state, &perm, &attr);
#ifdef STACK_SOURCE_LOADED
 if (!known) known = STACK_SOURCE_LOADED(src, &base, &bytes, &state, &perm, &attr);
#endif
 return known && (state == 4 || state == 9) && perm == 3 && !attr && stack_within(src, size, base, bytes) ? state : 0;
}
/* The state of the memory a stack is taken from, 0 where the kernel allows none. With memory_lock held. */
static unsigned stack_source(uint64_t src, uint64_t size, unsigned module, int *stays) {
 *stays = 0;
 if (stack_within(src, size, (uintptr_t)heap, heap_size)) return 5;
 if (stack_within(src, size, ALIAS_START, ALIAS_SIZE)) {
  const uint64_t first = (src - ALIAS_START) / 4096;
  for (uint64_t i = 0; i < size / 4096; i++) if (!alias_pages[first + i]) return 0;
  return 5;
 }
#ifdef STACK_SOURCE_GAME
 if (STACK_SOURCE_GAME(src, size)) {
#ifdef STACK_SOURCE_GAME_STAYS
  *stays = 1;
#endif
  return 5;
 }
#endif
 return module;
}
/* nn::os tries 64 places and then stops the game without a word about the memory: say which it was, once for them all. */
static void stack_refused(uint64_t src, uint64_t size) {
 static _Atomic uint64_t last;
 if (atomic_exchange(&last, src) == src) return;
 char where[256]; runtime_describe_address(src, where, sizeof where);
 fprintf(stderr, "[totk] a thread's stack cannot be mapped from %s (%#llx, %#llx bytes): not mapped heap or alias pages, nor a module's writable data\n",
         where, (unsigned long long)src, (unsigned long long)size);
}
static uint64_t stack_take(uint64_t dst, uint64_t src, uint64_t size, unsigned state, int stays) {
 if (nstack_maps == STACK_MAPS) return 0xd401;
 for (unsigned i = 0; i < nstack_maps; i++)
  if (overlaps(dst, size, stack_maps[i].dst, stack_maps[i].size) || overlaps(src, size, stack_maps[i].src, stack_maps[i].size)) return 0xdc01;
 const uint64_t lo = dst & ~0x3fffULL, hi = (dst + size + 0x3fff) & ~0x3fffULL, inner = (src + 0x3fff) & ~0x3fffULL, end = (src + size) & ~0x3fffULL;
 if (mprotect((void *)lo, hi - lo, PROT_READ | PROT_WRITE)) runtime_fail("commit moved stack");
 memcpy((void *)dst, (const void *)src, size);
 if (end > inner && !stays && mprotect((void *)inner, end - inner, PROT_NONE)) runtime_fail("protect moved stack source");
 stack_maps[nstack_maps++] = (StackMap){dst, src, size, state};
 return 0;
}
static uint64_t stack_give_back(uint64_t dst, uint64_t src, uint64_t size) {
 unsigned found = 0;
 while (found < nstack_maps && (stack_maps[found].dst != dst || stack_maps[found].src != src || stack_maps[found].size != size)) found++;
 if (found == nstack_maps) return 0xd401;
 const uint64_t lo = dst & ~0x3fffULL, hi = (dst + size + 0x3fff) & ~0x3fffULL, inner = (src + 0x3fff) & ~0x3fffULL, end = (src + size) & ~0x3fffULL;
 if (end > inner && mprotect((void *)inner, end - inner, PROT_READ | PROT_WRITE)) runtime_fail("restore moved stack source");
 memcpy((void *)src, (const void *)dst, size);
 stack_maps[found] = stack_maps[--nstack_maps];
 for (uint64_t page = lo; page < hi; page += 0x4000) {   /* a host page another stack still uses stays */
  int used = 0; for (unsigned i = 0; i < nstack_maps; i++) used |= overlaps(page, 0x4000, stack_maps[i].dst, stack_maps[i].size);
  if (!used && mprotect((void *)page, 0x4000, PROT_NONE)) runtime_fail("decommit moved stack");
 }
 return 0;
}
/* svcMapMemory and svcUnmapMemory. */
static uint64_t stack_move(int unmap, uint64_t dst, uint64_t src, uint64_t size) {
 if (!size || ((dst | src | size) & 4095)) return 0xcc01;
 if (!stack_within(dst, size, STACK_START, STACK_SIZE)) return 0xdc01;
 const unsigned module = unmap ? 0 : stack_in_module(src, size);   /* before memory_lock: the loader has a lock of its own */
 int stays = 0;
 pthread_mutex_lock(&memory_lock);
 const unsigned state = unmap ? 0 : stack_source(src, size, module, &stays);
 const uint64_t result = unmap ? stack_give_back(dst, src, size) : state ? stack_take(dst, src, size, state, stays) : 0xdc01;
 pthread_mutex_unlock(&memory_lock);
 if (getenv("TOTK_MEM_LOG")) fprintf(stderr, "[totk-mem] %sMapMemory %#llx <- %#llx +%#llx -> %#llx\n", unmap ? "Un" : "",
                                     (unsigned long long)dst, (unsigned long long)src, (unsigned long long)size, (unsigned long long)result);
 if (!unmap && !state) stack_refused(src, size);
 return result;
}
/* svcQueryMemory where stacks are mapped, given what the region would be without them: the place in the stack region is
   Stack memory (0xb); the game's own memory keeps its state, without permission and lent (attribute 4); and a region next to
   either ends where it begins. With memory_lock held. */
static void stack_query(uint64_t address, uint64_t *base, uint64_t *size, unsigned *state, unsigned *perm, unsigned *attr) {
 for (unsigned i = 0; i < nstack_maps; i++) {
  const StackMap *m = &stack_maps[i];
  if (address >= m->dst && address - m->dst < m->size) { *base = m->dst; *size = m->size; *state = 0xb; *perm = 3; return; }
  if (address >= m->src && address - m->src < m->size) { *base = m->src; *size = m->size; *state = m->state; *perm = 0; *attr = 4; return; }
  const uint64_t taken = *state ? m->src : m->dst;
  if (*state && *state != m->state) continue;
  uint64_t end = *base + *size;
  if (taken + m->size <= address && taken + m->size > *base) *base = taken + m->size;
  if (taken > address && taken < end) end = taken;
  *size = end - *base;
 }
}
#endif
