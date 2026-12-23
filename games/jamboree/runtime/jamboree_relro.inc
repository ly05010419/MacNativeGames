/* Adapted from games/totk/runtime/ro_host.c. Jamboree's NRO constructors
   protect their relocated data in 4 KiB guest pages. */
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
