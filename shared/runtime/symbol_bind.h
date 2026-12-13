#pragma once
/* symbol_bind.h: which definition a symbolic relocation (ABS64, GLOB_DAT, JUMP_SLOT) of a game module binds to. Every
   loader (games/totk, games/oot, games/fefw and each game of shared/runtime/loader.c) binds by this one rule, the rule of
   the Switch's rtld (oss-rtld, a reimplementation under the ISC license: librtld/source/ModuleObject.cpp TryResolveSymbol
   and GetSymbolByName, ld.cpp lookup_global_auto; relocation.cpp puts the modules in its list in load order):
   - default visibility: the first module in load order (main, subsdk0..9, sdk, then the NRO modules nn::ro loaded) whose
     dynamic symbols define the name with a binding other than LOCAL, even when the module itself defines it too. Weak and
     global definitions alike: a module's own copy is used only when no module before it defines the name;
   - hidden, internal or protected visibility: the module's own definition (every module's _init and _fini are
     protected, so each keeps its own);
   - a LOCAL definition: the module's own, as ro_host.c binds an NRO's (rtld's lookup never returns one to another
     module; no game's tables have one: 0 in Tears of the Kingdom 1.4.3 and its Switch 2 Edition, Ocarina of Time,
     Pokopia, Bananza).
   Binding a module's reference to its own copy split one object in two. In Tears of the Kingdom, Nintendo Switch 2
   Edition, the SDK's movie library and its adapter in subsdk0 both define HeapMemoryManager::GetInstance()::instance (a
   function's static local, emitted weak in each): nn::movie::Initialize put the TLS slot of the movie allocator (29) in
   the SDK's copy, the adapter stored its allocator through its own copy (slot 0, never assigned), MediaExtractor::
   Initialize read slot 29, found nothing and returned 0x3ed00, and the first pre-rendered movie (the blood moon) ended
   the game (#2546, 2026-12-13). Six ports had met the same before and each bound part of the rule in its own copy of
   relocate: Luigi's Mansion 3 and Ori (main's nninitStartup / nnMain over the SDK's weak ones, both nnSdk copies on
   subsdk0's definitions), Unicorn Overlord (from Bayonetta 3: the SDK's weak operator new and delete must be main's), Age
   of Calamity, Persona 5 Royal and The Witcher 3 (from the Red Dead Redemption port: main's operator new / delete and
   malloc / free over the SDK's libc++ ones); this rule covers them all, with the visibility none of them read.
   The visibility comes from where rtld reads it, the module's own dynamic symbol table (the game tables carry no
   visibility): symbol_table_of finds it, symbol_visibility reads one entry. */
#include <stdint.h>
#include <string.h>

/* The module's dynamic symbol table, found as rtld and prepare_runtime.py find it: the MOD0 header (its offset at image
   + 4), its dynamic section, DT_SYMTAB (entries of DT_SYMENT 24 bytes). image_end bounds every read: the loaders pass
   key_off, where the module's data and .bss end, mapped in every layout (the key page is written there). NULL when the
   image has no such table of nsym entries ending before ro_end (the data segment's start: the NSO header places .dynsym
   in the read-only segment). */
static inline const uint8_t *symbol_table_of(const uint8_t *image, uint64_t image_end, uint64_t ro_end, uint64_t nsym) {
    uint32_t mod0;
    int32_t rel;
    if (image_end < 8 || ro_end > image_end) return NULL;
    memcpy(&mod0, image + 4, 4);
    if ((uint64_t)mod0 + 8 > image_end || memcmp(image + mod0, "MOD0", 4)) return NULL;
    memcpy(&rel, image + mod0 + 4, 4);
    int64_t dyn = (int64_t)mod0 + rel;
    uint64_t symtab = 0, syment = 0;
    for (unsigned i = 0; i < 4096; i++) {   /* prepare_runtime.py's bound on the dynamic section */
        int64_t at = dyn + 16 * (int64_t)i, tag;
        uint64_t value;
        if (at < 0 || (uint64_t)at + 16 > image_end) return NULL;
        memcpy(&tag, image + at, 8);
        memcpy(&value, image + at + 8, 8);
        if (tag == 0) break;               /* DT_NULL */
        if (tag == 6) symtab = value;      /* DT_SYMTAB */
        if (tag == 11) syment = value;     /* DT_SYMENT */
    }
    if (!symtab || syment != 24 || symtab >= ro_end || nsym > (ro_end - symtab) / 24) return NULL;
    return image + symtab;
}

/* Symbol i's visibility (STV_DEFAULT 0, STV_INTERNAL 1, STV_HIDDEN 2, STV_PROTECTED 3) and its value, from the table
   symbol_table_of found: the value lets the caller check that the table is the one the game tables were made from. */
static inline unsigned symbol_visibility(const uint8_t *dynsym, unsigned i, uint64_t *value) {
    memcpy(value, dynsym + 24 * (uint64_t)i + 8, 8);
    return dynsym[24 * (uint64_t)i + 5] & 3;
}

/* defined, binding (ELF: 0 LOCAL, 1 GLOBAL, 2 WEAK) and visibility of the referenced symbol in the referring module;
   own: its definition there (NULL when it has none or it lies outside the module); global: the lookup in load order (the
   loader's runtime_symbol, which skips LOCAL definitions). Returns the address to bind; NULL leaves the decision to the
   caller (a weak reference binds 0, a strong one stops the game). */
static inline void *symbol_bind(unsigned defined, unsigned binding, unsigned visibility, void *own,
                                void *(*global)(const char *), const char *name) {
    if (defined && (visibility || !binding)) return own;
    return global(name);
}
