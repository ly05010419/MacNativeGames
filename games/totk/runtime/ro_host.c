/* nn::ro for a game whose main loads NRO modules (GAME_LOADS_NRO, game_version.h). Tears of the Kingdom, Nintendo Switch 2
   Edition loads .nro/libPorterDll.Nin_Ounce_NVN2.nro.zs (porter::global, its online services library) at boot, and main
   imports 29 of its functions. The game imports six nn::ro functions; the host answers them in-process instead of the
   ldr:ro service, as for Super Smash Bros. Ultimate and Teenage Mutant Ninja Turtles (games/ssbu and games/tmnt
   runtime/ro_host.c, the design this file follows). An NRO cannot run as the game hands it over, so the build finds it by
   the SHA-256 its NRR lists and rewrites it ahead of time like main (scripts/prepare_nro.py); the verified rewrite is named
   in build/game-data/<folder>/nro.txt (prepare_runtime.py).

   LoadModule maps the rewritten copy of the image the game passes, checks it against those values and against the game's
   own bytes, and relocates it as the Switch 2 SDK's nn::ro does (sdk 20.5 LoadModule: DT_RELR, RELATIVE, ABS64, GLOB_DAT
   and JUMP_SLOT; the TLS relocations, TLSDESC here, it skips: the module's DT_INIT hands its tables to the SDK's
   __nnmusl_init_dso, which resolves them). Symbols bind as the SDK binds them (a module's hidden or protected symbol to
   itself, others to the first module that exports the name), a JUMP_SLOT no module defines yet at its first call
   (loader.c). The module is sealed like the others (text r-x, rodata r--, data and bss rw-), the SDK's RoModule is filled
   with its tables and DT_INIT runs. That DT_INIT calls nn::ro::ProtectRelro, whose SetMemoryPermission and
   SetMemoryAttribute on the module's data come here through loader.c (runtime_ro_permission, runtime_ro_lock_permission:
   the semantics loader.c gives main, 4 KiB guest pages, a 16 KiB Darwin page gets the union of its four); QueryMemory
   reports the module as Horizon does (runtime_ro_query: ModuleCode, ModuleCodeData), which the SDK's exception
   unwinder walks to find a throwing module's .eh_frame_hdr. On iOS, rewritten NRO images are embedded into signed
   executable Mach-O sections at build time (ios/tools/gen_embed.py --nro-dir) and remapped via mach_vm_remap. */
#include "runtime.h"
#include "game_data.h"
#include "game_version.h"
#include <TargetConditionals.h>
#ifndef GAME_LOADS_NRO
#error "ro_host.c is built only for a game whose main loads NRO modules (GAME_LOADS_NRO, game_version.h)"
#endif
#include <CommonCrypto/CommonDigest.h>
#if TARGET_OS_IPHONE
#include <mach/mach.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include "mach_vm_compat.h"
#include "ios_embed.h"
#else
#include <libkern/OSCacheControl.h>
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>

typedef struct { uint32_t unused, mod0; uint64_t pad; char magic[4]; uint32_t version, size, flags;
                 uint32_t text_off, text_size, ro_off, ro_size, data_off, data_size, bss_size, reserved; uint8_t build_id[32]; } NroHeader;
typedef struct { uint32_t name; uint8_t info, other; uint16_t shndx; uint64_t value, size; } Sym;
typedef struct { uint64_t offset, info; int64_t addend; } Rela;

enum { MAX_MODS = 16 };
typedef struct {
    _Atomic uintptr_t base;            /* 0 = free slot; with text_end read by the preemption signal handler */
    _Atomic uint64_t text_end;
    size_t map_size; uint64_t file_size, data_off, key_off, patch_off;
    char digest[65];
    const Sym *sym; const char *str; uint32_t nsym;
    uint32_t *hash; uint32_t hash_mask;
    uint8_t *perm;                     /* [data_off, key_off) in 4 KiB pages: permission bits, 16 = locked (SetMemoryAttribute) */
    uint64_t fini;
    void *guest;                       /* the game's nn::ro::Module */
    _Alignas(16) uint8_t ro_object[0x100];   /* the SDK's RoModule, filled with this module's tables */
} RoMod;
static RoMod g_mods[MAX_MODS];
static pthread_rwlock_t g_lock = PTHREAD_RWLOCK_INITIALIZER;
static size_t page_up(size_t x) { return (x + 0x3fff) & ~(size_t)0x3fff; }
static unsigned hash_name(const char *s) { unsigned h = 2166136261u; for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u; return h; }
static void digest_hex(const void *p, size_t n, char hex[65]) {
    unsigned char d[32]; CC_SHA256(p, (CC_LONG)n, d);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
}

static int nro_header(const void *image, NroHeader *h) {
    if (!image) return 0;
    memcpy(h, image, sizeof *h);
    return !memcmp(h->magic, "NRO0", 4) && h->size >= sizeof *h && h->size < (512u << 20);
}
#if TARGET_OS_IPHONE
static void ro_remap_at(const char *tag, uintptr_t to, const void *from, size_t size, boolean_t copy, vm_prot_t need_prot) {
    mach_vm_address_t a = to; vm_prot_t cur = 0, max = 0;
    kern_return_t kr = mach_vm_remap(mach_task_self(), &a, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                                     mach_task_self(), (uintptr_t)from, copy, &cur, &max, VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS || a != to) {
        fprintf(stderr, "[totk] NRO %s vm_remap %p -> %#lx (%#zx bytes) failed: %d\n", tag, from, (unsigned long)to, size, kr);
        runtime_fail("remap embedded NRO");
    }
    if ((cur & need_prot) != need_prot) runtime_fail("embedded NRO permissions after remap");
}
#else
static uint64_t layout_value(const char *text, const char *key) {
    char want[64]; snprintf(want, sizeof want, "# %s\t", key);
    const char *p = strstr(text, want);
    if (!p) { fprintf(stderr, "[totk] NRO layout: %s missing\n", key); runtime_fail("rewritten NRO without its layout table"); }
    return strtoull(p + strlen(want), NULL, 0);
}
/* rewritten/<folder>/nro/<digest>.<suffix>: its bytes, checked against the build's verified rewrite (nro.txt). */
static char *read_artifact(const char *digest, const char *suffix, size_t *n) {
    char path[4096], key[160];
    if (snprintf(path, sizeof path, "%s/nro/%s.%s", runtime_rewritten_dir, digest, suffix) >= (int)sizeof path) runtime_fail("NRO path too long");
    snprintf(key, sizeof key, "nro/%s.%s", digest, suffix);
    const char *want = runtime_game_sha256("nro.txt", key);   /* stops the start for an NRO the build did not verify */
    FILE *f = fopen(path, "rb"); struct stat st;
    if (!f || fstat(fileno(f), &st) || st.st_size < 0 || st.st_size > (512l << 20)) {
        fprintf(stderr, "[totk] nn::ro: %s missing or unreadable\n", path); runtime_fail("rewritten NRO missing (build_app.py writes it into the app)");
    }
    char *b = malloc((size_t)st.st_size + 1);
    if (!b || fread(b, 1, (size_t)st.st_size, f) != (size_t)st.st_size) runtime_fail("read rewritten NRO");
    fclose(f); b[st.st_size] = 0; *n = (size_t)st.st_size;
    char hex[65]; digest_hex(b, *n, hex);
    if (strcmp(hex, want)) { fprintf(stderr, "[totk] nn::ro: %s is %s, the verified rewrite is %s\n", path, hex, want); runtime_fail("rewritten NRO differs from the verified rewrite"); }
    return b;
}
#endif

/* The module's exports, for runtime_symbol (loader.c) and the lazy binder. */
static void make_hash(RoMod *m) {
    unsigned cap = 16; while (cap < m->nsym * 2) cap <<= 1;
    m->hash = calloc(cap, sizeof *m->hash); if (!m->hash) runtime_fail("NRO symbol hash"); m->hash_mask = cap - 1;
    for (uint32_t i = 1; i < m->nsym; i++) {
        const Sym *s = &m->sym[i]; unsigned bind = s->info >> 4;
        if (!s->shndx || (bind != 1 && bind != 2) || !m->str[s->name]) continue;
        unsigned p = hash_name(m->str + s->name) & m->hash_mask;
        while (m->hash[p] && strcmp(m->str + s->name, m->str + m->sym[m->hash[p]].name)) p = (p + 1) & m->hash_mask;
        if (!m->hash[p]) m->hash[p] = i;
    }
}
static void *mod_symbol(const RoMod *m, const char *name) {
    unsigned p = hash_name(name) & m->hash_mask;
    while (m->hash[p]) {
        const Sym *s = &m->sym[m->hash[p]];
        if (!strcmp(name, m->str + s->name)) return s->shndx == 0xfff1 ? (void *)(uintptr_t)s->value : (void *)(atomic_load(&m->base) + s->value);
        p = (p + 1) & m->hash_mask;
    }
    return NULL;
}
void *runtime_ro_symbol(const char *name) {
    void *p = NULL;
    pthread_rwlock_rdlock(&g_lock);
    for (int i = 0; i < MAX_MODS && !p; i++) if (atomic_load(&g_mods[i].base) && g_mods[i].hash) p = mod_symbol(&g_mods[i], name);
    pthread_rwlock_unlock(&g_lock);
    return p;
}
/* threads.c (asynchronous preemption, from a signal handler): is pc in an NRO's original code? Reads two atomics per slot. */
int runtime_ro_code_pc(uint64_t pc) {
    for (int i = 0; i < MAX_MODS; i++) { uintptr_t b = atomic_load_explicit(&g_mods[i].base, memory_order_relaxed);
        if (b && pc >= b && pc - b < atomic_load_explicit(&g_mods[i].text_end, memory_order_relaxed)) return 1; }
    return 0;
}
int runtime_ro_module_offset(uint64_t pc, const char **name, uint64_t *off) {
    for (int i = 0; i < MAX_MODS; i++) { uintptr_t b = atomic_load(&g_mods[i].base);
        if (b && pc >= b && pc - b < g_mods[i].map_size) { *name = g_mods[i].digest; *off = pc - b; return 1; } }
    return 0;
}

/* Memory permissions of a loaded NRO, as loader.c keeps them for main: code r-x and rodata r-- below DATA_OFF, the key
   page r-- and the patch area r-x from KEY_PAGE_OFF, the data and bss in between per 4 KiB guest page (3 at load). */
static unsigned page_permission(const RoMod *m, uint64_t off) {
    if (off < m->data_off) return off < page_up(atomic_load(&m->text_end)) ? 5 : 1;
    if (off >= m->key_off) return off >= m->patch_off ? 5 : 1;
    return m->perm[(off - m->data_off) / 4096];
}
static RoMod *data_owner(uint64_t address, uint64_t size) {   /* the module whose data and bss hold [address, address + size) */
    for (int i = 0; i < MAX_MODS; i++) {
        RoMod *m = &g_mods[i]; uintptr_t b = atomic_load(&m->base);
        if (b && m->perm && address >= b + m->data_off && address < b + m->key_off && size <= b + m->key_off - address) return m;
    }
    return NULL;
}
uint64_t runtime_ro_permission(uint64_t address, uint64_t size, unsigned permission) {
    if (address & 4095) return 0xcc01;
    if (!size || (size & 4095)) return 0xca01;
    if (permission != 0 && permission != 1 && permission != 3) return 0xd801;
    pthread_rwlock_wrlock(&g_lock);
    RoMod *m = data_owner(address, size);
    if (!m) { pthread_rwlock_unlock(&g_lock); return 0xd401; }
    uint8_t *base = (uint8_t *)atomic_load(&m->base); uint64_t off = address - (uintptr_t)base, first = (off - m->data_off) / 4096;
    for (uint64_t p = 0; p < size / 4096; p++) if (m->perm[first + p] & 16) { pthread_rwlock_unlock(&g_lock); return 0xd401; }
    memset(m->perm + first, (int)permission, size / 4096);
    for (uint64_t page = off & ~0x3fffULL; page < page_up(off + size); page += 0x4000) {
        unsigned combined = 0; for (unsigned p = 0; p < 4; p++) combined |= page_permission(m, page + p * 4096);
        if (combined & 4) runtime_fail("NRO permission overlaps executable page");
        if (mprotect(base + page, 0x4000, (combined & 1 ? PROT_READ : 0) | (combined & 2 ? PROT_WRITE : 0))) runtime_fail("NRO data permission");
    }
    pthread_rwlock_unlock(&g_lock);
    fprintf(stderr, "[totk] NRO %.16s data permission +%#llx size=%#llx perm=%u\n", m->digest, (unsigned long long)off, (unsigned long long)size, permission);
    return 0;
}
uint64_t runtime_ro_lock_permission(uint64_t address, uint64_t size, unsigned mask, unsigned attribute) {
    if (address & 4095) return 0xcc01;
    if (!size || (size & 4095)) return 0xca01;
    if (mask != 16 || attribute != 16) return 0xd801;   /* the SDK's only module attribute: the irreversible RELRO lock */
    pthread_rwlock_wrlock(&g_lock);
    RoMod *m = data_owner(address, size);
    if (m) { uint64_t first = (address - atomic_load(&m->base) - m->data_off) / 4096; for (uint64_t p = 0; p < size / 4096; p++) m->perm[first + p] |= 16; }
    pthread_rwlock_unlock(&g_lock);
    return m ? 0 : 0xd401;
}
/* QueryMemory (services.c): what Horizon reports for a module ro loaded, ModuleCode (8) for its code and rodata,
   ModuleCodeData (9) for its data and bss, then the key page and the patch area; each region as far as its pages share
   a permission. The SDK's nn::ro::detail::GetExceptionInfo finds the module of a throwing pc this way (ModuleCode back to
   its start, then ModuleCodeData right after it, then MOD0 for .eh_frame_hdr; games/ssbu, 2026-10-23). */
int runtime_ro_query(uint64_t a, uint64_t *base, uint64_t *size, unsigned *state, unsigned *permission, unsigned *attribute) {
    int found = 0;
    pthread_rwlock_rdlock(&g_lock);
    for (int i = 0; i < MAX_MODS && !found; i++) {
        RoMod *m = &g_mods[i]; uintptr_t b = atomic_load(&m->base);
        if (!b || !m->perm || a < b || a - b >= m->map_size) continue;
        uint64_t off = (a - b) & ~4095ULL, lo = off, hi = off + 4096;
        uint64_t limit = off < m->data_off ? 0 : off < m->key_off ? m->data_off : off < m->key_off + 0x4000 ? m->key_off : m->key_off + 0x4000;
        uint64_t end = off < m->data_off ? m->data_off : off < m->key_off ? m->key_off : off < m->key_off + 0x4000 ? m->key_off + 0x4000 : m->map_size;
        unsigned perm = page_permission(m, off);
        while (lo > limit && page_permission(m, lo - 4096) == perm) lo -= 4096;
        while (hi < end && page_permission(m, hi) == perm) hi += 4096;
        *base = b + lo; *size = hi - lo; *state = off < m->data_off ? 8 : 9; *permission = perm & 7; *attribute = perm & 16; found = 1;
    }
    pthread_rwlock_unlock(&g_lock);
    return found;
}

static void relocate(RoMod *m, uint8_t *base, const uint64_t *tags) {
    void **resolved = calloc(m->nsym, sizeof *resolved); uint8_t *done = calloc(m->nsym, 1);
    if (!resolved || !done) runtime_fail("NRO relocation table");
    unsigned relative = 0, symbolic = 0, lazy = 0, weak = 0, tracked = 0, tls = 0;
    const struct { uint64_t table, size; } lists[2] = {{tags[7], tags[8]}, {tags[23], tags[2]}};
    for (int l = 0; l < 2; l++) for (uint64_t at = lists[l].table; lists[l].table && at < lists[l].table + lists[l].size; at += sizeof(Rela)) {
        const Rela *r = (const Rela *)(base + at); unsigned kind = (unsigned)r->info; uint32_t si = (uint32_t)(r->info >> 32);
        if (r->offset < m->data_off || r->offset + 8 > m->key_off || si >= m->nsym) runtime_fail("NRO relocation outside its data");
        if (kind >= 1028 && kind <= 1031) { tls++; continue; }   /* TLS: the module's DT_INIT (__nnmusl_init_dso) resolves them */
        uint64_t *where = (uint64_t *)(base + r->offset);
        if (kind == 1027) { if (r->addend < 0 || (uint64_t)r->addend >= m->key_off) runtime_fail("NRO relative addend"); *where = (uintptr_t)base + (uint64_t)r->addend; relative++; continue; }
        if (kind != 257 && kind != 1025 && kind != 1026) { fprintf(stderr, "[totk] NRO %s relocation kind %u\n", m->digest, kind); runtime_fail("NRO relocation kind"); }
        const Sym *s = &m->sym[si]; const char *name = m->str + s->name;
        if (!done[si]) {
            done[si] = 1; void *p = NULL;
            if (s->shndx) { void *self = s->shndx == 0xfff1 ? (void *)(uintptr_t)s->value : base + s->value;
                p = (s->info >> 4) != 0 && (s->other & 3) == 0 && *name ? runtime_symbol(name) : self;
                if (!p) p = self; }
            else {   /* as loader.c binds main's imports: an observer, a host replacement (on the host stack), a module's export */
                p = kind == 1026 ? runtime_observer(name) : NULL;
                if (!p) p = runtime_override(name);
                if (p) p = runtime_hle_wrap_named(p, name); else p = runtime_symbol(name);
            }
            resolved[si] = p;
        }
        void *p = resolved[si];
        if (!p && (s->info >> 4) == 2) { weak++; *where = 0; continue; }
        if (!p && kind == 1026) { *where = (uintptr_t)runtime_lazy_defer((uintptr_t)where, name); lazy++; continue; }
        if (!p) { fprintf(stderr, "[totk] NRO %s: %s is not defined by any loaded module\n", m->digest, name); runtime_fail("NRO import unresolved"); }
        *where = (uintptr_t)p + (kind == 1026 ? 0 : (uint64_t)r->addend); symbolic++;
        const char *owner; uint64_t off;   /* bound to another NRO: bound again when that one is unloaded (runtime_lazy_unbind) */
        if (kind == 1026 && !s->shndx && runtime_ro_module_offset((uintptr_t)p, &owner, &off)) { runtime_lazy_track((uintptr_t)where, name); tracked++; }
    }
    /* DT_RELR (36/35): runs of relative relocations as address + bitmap entries. */
    for (uint64_t at = tags[36], next = 0; tags[36] && at < tags[36] + tags[35]; at += 8) {
        uint64_t e = *(const uint64_t *)(base + at);
        if (!(e & 1)) { if (e < m->data_off || e + 8 > m->key_off) runtime_fail("NRO RELR outside its data"); *(uint64_t *)(base + e) += (uintptr_t)base; next = e + 8; relative++; continue; }
        for (int bit = 1; bit < 64; bit++) if (e >> bit & 1) { uint64_t w = next + (uint64_t)(bit - 1) * 8; if (w < m->data_off || w + 8 > m->key_off) runtime_fail("NRO RELR outside its data"); *(uint64_t *)(base + w) += (uintptr_t)base; relative++; }
        next += 63 * 8;
    }
    free(resolved); free(done);
    fprintf(stderr, "[totk] NRO %.16s relocated: %u relative, %u symbolic (%u of them calls into another NRO), %u bound at first call, "
            "%u weak unresolved, %u TLS left to its DT_INIT\n", m->digest, relative, symbolic, tracked, lazy, weak, tls);
}

static uint32_t ro_initialize(void) { fprintf(stderr, "[totk] nn::ro::Initialize\n"); return 0; }
static uint32_t ro_register(void *info, const void *nrr) {
    uint32_t count = 0; uint64_t program = 0;
    /* the NRR's program ID, size, digest list offset and count: at 0x4b0 in the Switch 2 SDK's layout, at 0x330 in the Switch 1 one */
    static const unsigned at[2] = {0x4b0, 0x330};
    for (unsigned i = 0; nrr && !memcmp(nrr, "NRR0", 4) && i < 2 && program != GAME_TITLE_ID; i++) {
        memcpy(&program, (const uint8_t *)nrr + at[i], 8); memcpy(&count, (const uint8_t *)nrr + at[i] + 0x14, 4);
    }
    fprintf(stderr, "[totk] nn::ro::RegisterModuleInfo(%p): NRR of %016llx with %u module digests\n", info, (unsigned long long)program, program == GAME_TITLE_ID ? count : 0);
    return 0;
}
static uint32_t ro_unregister(void *info) { fprintf(stderr, "[totk] nn::ro::UnregisterModuleInfo(%p)\n", info); return 0; }
static uint32_t ro_buffer_size(uint64_t *out, const void *image) {
    NroHeader h;
    if (!nro_header(image, &h)) runtime_fail("nn::ro::GetBufferSize: not an NRO image");
    *out = ((uint64_t)h.bss_size + 0xfff) & ~0xfffULL;
    return 0;
}
static uint32_t ro_load(void *module, const void *image, void *buffer, uint64_t buffer_size, int flag) {
    NroHeader h;
    if (!module || !nro_header(image, &h)) runtime_fail("nn::ro::LoadModule: not an NRO image");
    char hex[65]; digest_hex(image, h.size, hex);
    fprintf(stderr, "[totk] nn::ro::LoadModule: NRO %s (%u bytes)\n", hex, h.size);
#if TARGET_OS_IPHONE
    const IosNroEmbed *emb = NULL;
    for (size_t i = 0; ios_nro_embed[i].digest; i++) {
        if (!strcmp(ios_nro_embed[i].digest, hex)) { emb = &ios_nro_embed[i]; break; }
    }
    if (!emb) runtime_fail("NRO missing from ios_embed.h (gen_embed.py --nro-dir)");
    uint64_t patch_off = emb->patch_off, key_off = emb->key_off, text_end = emb->text_end, data_off = emb->data_off;
#else
    size_t n = 0;
    char *gates = read_artifact(hex, "gates.tsv", &n);
    if (n) { fprintf(stderr, "[totk] NRO %s carries host gates\n", hex); runtime_fail("an NRO with svc / timer gates is not wired"); }
    free(gates);
    char *layout = read_artifact(hex, "fixups.tsv", &n);
    uint64_t patch_off = layout_value(layout, "PATCH_OFF"), key_off = layout_value(layout, "KEY_PAGE_OFF");
    uint64_t text_end = layout_value(layout, "TEXT_END"), data_off = layout_value(layout, "DATA_OFF");
    free(layout);
#endif
    pthread_rwlock_wrlock(&g_lock);
    RoMod *m = NULL; for (int i = 0; i < MAX_MODS && !m; i++) if (!atomic_load(&g_mods[i].base)) m = &g_mods[i];
    pthread_rwlock_unlock(&g_lock);
    if (!m) runtime_fail("more than 16 NRO modules loaded");
    memset(m->ro_object, 0, sizeof m->ro_object); m->guest = module; snprintf(m->digest, sizeof m->digest, "%s", hex);
    m->data_off = data_off; m->key_off = key_off; m->patch_off = patch_off;
#if TARGET_OS_IPHONE
    m->file_size = emb->file_size; m->map_size = page_up(emb->file_size);
    if (key_off % 0x4000 || key_off + 0x4000 > patch_off || patch_off > m->file_size || data_off % 0x1000 || text_end > data_off ||
        text_end > h.size || h.size > key_off) runtime_fail("rewritten NRO layout");
    char sx0[17], sx1[17], sw[17];
    snprintf(sx0, sizeof sx0, "__%sx0", emb->tag);
    snprintf(sx1, sizeof sx1, "__%sx1", emb->tag);
    snprintf(sw, sizeof sw, "__TOTK%sW", emb->tag);
    unsigned long z0 = 0, zw = 0, z1 = 0;
    const uint8_t *x0 = getsectiondata(&_mh_execute_header, "__TOTKX", sx0, &z0);
    const uint8_t *w = getsectiondata(&_mh_execute_header, sw, "__img", &zw);
    const uint8_t *x1 = getsectiondata(&_mh_execute_header, "__TOTKX", sx1, &z1);
    if (!x0 || !w || (!x1 && m->map_size > patch_off)) runtime_fail("embedded NRO sections missing");
    if (z0 != page_up(text_end) || z0 + zw != patch_off || patch_off + z1 != m->map_size) runtime_fail("embedded NRO section layout");
    if (((uintptr_t)x0 & 0x3fff) || ((uintptr_t)w & 0x3fff) || (z1 && ((uintptr_t)x1 & 0x3fff))) runtime_fail("embedded NRO sections not 16 KiB aligned");
    char got[65];
    digest_hex(x0, z0, got); if (strcmp(got, emb->x0)) runtime_fail("embedded NRO text SHA256 mismatch");
    digest_hex(w, zw, got); if (strcmp(got, emb->w)) runtime_fail("embedded NRO data SHA256 mismatch");
    digest_hex(x1 ? x1 : (const void *)"", z1, got); if (strcmp(got, emb->x1)) runtime_fail("embedded NRO patch area SHA256 mismatch");
    mach_vm_address_t addr = 0;
    if (mach_vm_allocate(mach_task_self(), &addr, m->map_size, VM_FLAGS_ANYWHERE) != KERN_SUCCESS) runtime_fail("reserve embedded NRO range");
    ro_remap_at(emb->tag, addr, x0, z0, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    ro_remap_at(emb->tag, addr + z0, w, zw, TRUE, VM_PROT_READ | VM_PROT_WRITE);
    if (z1) ro_remap_at(emb->tag, addr + patch_off, x1, z1, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    uint8_t *base = (uint8_t *)(uintptr_t)addr;
#else
    /* The rewritten image: the NRO's memory image with its bss, the key page and the patch area (patch_nso.py). */
    uint8_t *base = (uint8_t *)read_artifact(hex, "patched.bin", &n);   /* checked against the verified rewrite */
    m->file_size = n; m->map_size = page_up(n);
    if (key_off % 0x4000 || key_off + 0x4000 > patch_off || patch_off > m->file_size || data_off % 0x1000 || text_end > data_off ||
        text_end > h.size || h.size > key_off) runtime_fail("rewritten NRO layout");
    uint8_t *mapped = mmap(NULL, m->map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mapped == MAP_FAILED) runtime_fail("map rewritten NRO");
    memcpy(mapped, base, m->file_size); free(base); base = mapped;
#endif
    /* The rewrite changes only text words and appends after the image: everything else equals what the game read. */
    if (memcmp(base + text_end, (const uint8_t *)image + text_end, h.size - text_end)) runtime_fail("rewritten NRO data differs from the game's NRO");
    uint64_t *key = (uint64_t *)(base + key_off); for (int i = 0; i < 8; i++) key[i] = runtime_keys[i] * 8;
    /* Dynamic section through MOD0 (its offset is the image's second word). */
    uint32_t mod0; memcpy(&mod0, base + 4, 4);
    if (mod0 + 8 > h.size || memcmp(base + mod0, "MOD0", 4)) runtime_fail("NRO without MOD0");
    int32_t dyn_rel; memcpy(&dyn_rel, base + mod0 + 4, 4);
    uint64_t tags[40] = {0}, dyn = mod0 + (int64_t)dyn_rel;
    if (dyn < data_off || dyn >= key_off) runtime_fail("NRO dynamic section outside its data");
    for (int i = 0; i < 512 && dyn + 16 * (i + 1) <= key_off; i++) { int64_t tag; uint64_t v; memcpy(&tag, base + dyn + 16 * i, 8); memcpy(&v, base + dyn + 16 * i + 8, 8); if (!tag) break; if (tag >= 0 && tag < 40) tags[tag] = v; }
    if (!tags[6] || !tags[5] || (tags[7] && tags[9] != 24)) runtime_fail("NRO dynamic section");
    m->sym = (const Sym *)(base + tags[6]); m->str = (const char *)(base + tags[5]);
    if (tags[4]) memcpy(&m->nsym, base + tags[4] + 4, 4);   /* DT_HASH: nchain = symbol count */
    else { uint32_t dynsym_size; memcpy(&dynsym_size, base + 0x7c, 4); m->nsym = dynsym_size / sizeof(Sym); }   /* the NRO header's dynsym size */
    if (!m->nsym || (uint64_t)m->nsym * sizeof(Sym) > key_off) runtime_fail("NRO symbol count");
    size_t pages = (key_off - data_off) / 4096; m->perm = malloc(pages); if (!m->perm) runtime_fail("NRO permission table");
    memset(m->perm, 3, pages);
    relocate(m, base, tags);
    /* Seal as loader.c seals main: text r-x, rodata r--, data and bss rw-, key page r--, patch area r-x. */
    size_t rx = page_up(text_end), ro_end = data_off & ~(size_t)0x3fff;
#if TARGET_OS_IPHONE
    /* Code and patch area are already r-x shared pages remapped from the signed executable. */
    if ((ro_end > rx && mprotect(base + rx, ro_end - rx, PROT_READ)) || mprotect(base + key_off, 0x4000, PROT_READ))
        runtime_fail("seal embedded NRO");
#else
    if (mprotect(base, rx, PROT_READ | PROT_EXEC) || (ro_end > rx && mprotect(base + rx, ro_end - rx, PROT_READ)) ||
        mprotect(base + key_off, 0x4000, PROT_READ) ||
        (m->map_size > patch_off && mprotect(base + patch_off, m->map_size - patch_off, PROT_READ | PROT_EXEC))) runtime_fail("seal NRO");
    sys_icache_invalidate(base, rx); if (m->map_size > patch_off) sys_icache_invalidate(base + patch_off, m->map_size - patch_off);
#endif
    /* The SDK's RoModule (the layout games/ssbu fills): list links, relocation tables, base, dynamic, init / fini, hash,
       string and symbol tables, GOT. The module's own object (MOD0's) stays as the image has it. */
    uint64_t *o = (uint64_t *)m->ro_object;
    o[0] = o[1] = (uintptr_t)m->ro_object; o[2] = tags[7] ? (uintptr_t)base + tags[7] : 0; o[3] = tags[23] ? (uintptr_t)base + tags[23] : 0;
    o[4] = (uintptr_t)base; o[5] = (uintptr_t)base + dyn; o[6] = 1; o[7] = tags[2];
    o[8] = tags[12] ? (uintptr_t)base + tags[12] : 0; o[9] = tags[13] ? (uintptr_t)base + tags[13] : 0;
    uint32_t nbucket = 0; if (tags[4]) memcpy(&nbucket, base + tags[4], 4);
    o[10] = tags[4] ? (uintptr_t)base + tags[4] + 8 : 0; o[11] = tags[4] ? (uintptr_t)base + tags[4] + 8 + 4ull * nbucket : 0;
    o[12] = (uintptr_t)base + tags[5]; o[13] = (uintptr_t)base + tags[6]; o[14] = tags[10]; o[15] = tags[3] ? (uintptr_t)base + tags[3] : 0;
    o[16] = tags[8]; o[19] = tags[8] / 24; o[20] = m->nsym; o[21] = nbucket;
    m->fini = tags[13];
    make_hash(m);
    atomic_store(&m->text_end, text_end);
    pthread_rwlock_wrlock(&g_lock); atomic_store(&m->base, (uintptr_t)base); pthread_rwlock_unlock(&g_lock);
    uint64_t *g = module; g[0] = (uintptr_t)m->ro_object; ((uint32_t *)module)[2] = 1; g[2] = (uintptr_t)base; g[3] = (uintptr_t)buffer;
    fprintf(stderr, "[totk] nn::ro::LoadModule: NRO %.16s (bss %u, buffer %llu, flag %d) at %p, %u symbols; running its DT_INIT\n",
            hex, h.bss_size, (unsigned long long)buffer_size, flag, (void *)base, m->nsym);
    /* Constructors: DT_INIT (__nnmusl_init_dso, nn::ro::ProtectRelro, the init array), as for main. */
    if (tags[12]) ((void (*)(void))(base + tags[12]))();
    else for (uint64_t i = 0; tags[25] && i < tags[27] / 8; i++) { void (*fn)(void); memcpy(&fn, base + tags[25] + 8 * i, 8); if (fn) fn(); }
    fprintf(stderr, "[totk] nn::ro::LoadModule: NRO %.16s initialized\n", hex);
    return 0;
}
static uint32_t ro_unload(void *module) {
    RoMod *m = NULL;
    pthread_rwlock_rdlock(&g_lock); for (int i = 0; i < MAX_MODS && !m; i++) if (atomic_load(&g_mods[i].base) && g_mods[i].guest == module) m = &g_mods[i]; pthread_rwlock_unlock(&g_lock);
    if (!m) runtime_fail("nn::ro::UnloadModule of a module that is not loaded");
    uint8_t *base = (uint8_t *)atomic_load(&m->base);
    if (m->fini) ((void (*)(void))(base + m->fini))();
    pthread_rwlock_wrlock(&g_lock);
    atomic_store(&m->base, 0); atomic_store(&m->text_end, 0); free(m->hash); m->hash = NULL; free(m->perm); m->perm = NULL;
    pthread_rwlock_unlock(&g_lock);
    runtime_lazy_forget((uintptr_t)base, (uintptr_t)base + m->map_size);
    unsigned unbound = runtime_lazy_unbind((uintptr_t)base, (uintptr_t)base + m->map_size);   /* calls into it bind again */
#if TARGET_OS_IPHONE
    mach_vm_deallocate(mach_task_self(), (uintptr_t)base, m->map_size);
#else
    munmap(base, m->map_size);
#endif
    fprintf(stderr, "[totk] nn::ro::UnloadModule: NRO %.16s, %u import slots of other modules bind again at their next call\n", m->digest, unbound);
    memset(module, 0, 0x20);
    return 0;
}

void *runtime_ro_override(const char *name) {
    static const struct { const char *name; void *fn; } entries[] = {
        {"_ZN2nn2ro10InitializeEv", ro_initialize},
        {"_ZN2nn2ro18RegisterModuleInfoEPNS0_16RegistrationInfoEPKv", ro_register},
        {"_ZN2nn2ro20UnregisterModuleInfoEPNS0_16RegistrationInfoE", ro_unregister},
        {"_ZN2nn2ro13GetBufferSizeEPmPKv", ro_buffer_size},
        {"_ZN2nn2ro10LoadModuleEPNS0_6ModuleEPKvPvmi", ro_load},
        {"_ZN2nn2ro12UnloadModuleEPNS0_6ModuleE", ro_unload},
    };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) if (!strcmp(name, entries[i].name)) return entries[i].fn;
    return NULL;
}
