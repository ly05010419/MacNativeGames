/* Pokémon Pokopia 2.0.1: the graph system's named-resource registry, read around the rebuild of the render graph that
 * follows the committed size (game_patches_ns2.c, TOTK_LIVE_GRAPH=1).
 *
 * The registry lookup (main+0x1fdf8a0) read-locks sys+0x2f0 (main+0x1fe5460, released by main+0x1fe557c) and walks a
 * B-tree from [[sys+0x2e8]] (main+0x1fdf8e8-0x1fdf960): a node holds up to 18 entries, the 32-bit key of entry i at
 * +16i and its value at +8+16i, its children at +0x120 (child i holds the keys below entry i's, child n the keys above
 * the last; a leaf has none) and its entry count at +0x1b8; keys compare unsigned. An entry's value +0x8 is the
 * resource's reference (main+0x1fdf98c). The reference's +0x8 caches the handle made for the resource: 0 while no one
 * holds it (main+0x1ffa9a0 makes a handle only then, main+0x1ffaaa8), cleared when the handle's last holder lets go
 * (main+0x1feb8e0 -> main+0x1ff9178). A rebuilt graph that resolves a name whose handle is still cached therefore takes
 * that handle, at whatever size it was made (12-13, pkp-registry-1). 2.0.1 at the title: 184,385 names in 15,100
 * nodes (12-13, pkp-registry-2).
 *
 * A render target's handle records the render size it was made for. Its +0x28 is a texture descriptor that
 * main+0x24d2d58 sets up (vtable [main+0x34b6cb8]+0x10, the slot's only reader), with its own size at +0xc / +0xe and
 * the render context's size (rc+0x658 / +0x65c) as 16-bit width and height at +0x10 / +0x12. Its only callers are the
 * four render-target makers main+0xd3d620, 0xd3e040, 0xd3ee60 and 0xd3f780, each with the render context of the graph
 * system it is given ([x2+0xf0]). A graph built for another render size needs those made anew.
 *
 * pokopia_registry_read lists, in key order, the entries whose reference caches a handle; the caller holds the read
 * lock. pokopia_registry_kind says what a rebuild did to one name. */
#pragma once
#include <stdint.h>
#include <string.h>

enum { POKOPIA_REGISTRY_ENTRIES=18, POKOPIA_REGISTRY_DEPTH=16 };
typedef struct { uint32_t key; uintptr_t ref,handle; } pokopia_registry_item;
typedef struct { unsigned entries,cached,listed,nodes,bad; } pokopia_registry_count;   /* cached: with a handle */

static inline uint64_t pokopia_registry_word(uintptr_t at) {uint64_t v;memcpy(&v,(const void *)at,8);return v;}
static inline uint32_t pokopia_registry_u32(uintptr_t at) {uint32_t v;memcpy(&v,(const void *)at,4);return v;}

/* in order: child 0, entry 0, child 1, ..., entry n-1, child n; an entry is listed when its reference caches a handle.
   A node that claims more than 18 entries, or one deeper than POKOPIA_REGISTRY_DEPTH, is counted as bad and not read. */
static inline void pokopia_registry_visit(uintptr_t node,unsigned depth,pokopia_registry_item *out,unsigned cap,pokopia_registry_count *c) {
    if(!node)return;
    const uint32_t n=depth<POKOPIA_REGISTRY_DEPTH?pokopia_registry_u32(node+0x1b8):POKOPIA_REGISTRY_ENTRIES+1;
    if(n>POKOPIA_REGISTRY_ENTRIES){c->bad++;return;}
    c->nodes++;
    for(uint32_t i=0;;i++){
        pokopia_registry_visit((uintptr_t)pokopia_registry_word(node+0x120+8*i),depth+1,out,cap,c);
        if(i==n)return;
        c->entries++;
        const uintptr_t value=(uintptr_t)pokopia_registry_word(node+8+16*i);
        const uintptr_t ref=value?(uintptr_t)pokopia_registry_word(value+8):0,handle=ref?(uintptr_t)pokopia_registry_word(ref+8):0;
        if(!handle)continue;
        c->cached++;
        if(c->listed<cap)out[c->listed++]=(pokopia_registry_item){pokopia_registry_u32(node+16*i),ref,handle};
    }
}
/* root: [[sys+0x2e8]] (0: no registry yet). Returns the counts; out holds the first cap entries with a handle. */
static inline pokopia_registry_count pokopia_registry_read(uintptr_t root,pokopia_registry_item *out,unsigned cap) {
    pokopia_registry_count c={0,0,0,0,0};
    pokopia_registry_visit(root,0,out,cap,&c);
    return c;
}
/* the entry with key, or 0: v is in key order */
static inline const pokopia_registry_item *pokopia_registry_find(const pokopia_registry_item *v,unsigned n,uint32_t key) {
    unsigned lo=0,hi=n;
    while(lo<hi){const unsigned mid=lo+(hi-lo)/2;if(v[mid].key<key)lo=mid+1;else hi=mid;}
    return lo<n&&v[lo].key==key?v+lo:0;
}
/* what a rebuild did to one name: was = the entry before (0: the name was not registered), now = after (0: gone) */
enum { POKOPIA_REG_EMPTY, POKOPIA_REG_REUSED, POKOPIA_REG_MADE, POKOPIA_REG_REPLACED, POKOPIA_REG_DROPPED, POKOPIA_REG_KINDS };
static inline unsigned pokopia_registry_kind(const pokopia_registry_item *was,const pokopia_registry_item *now) {
    const uintptr_t a=was?was->handle:0,b=now?now->handle:0;
    if(!a)return b?POKOPIA_REG_MADE:POKOPIA_REG_EMPTY;
    if(!b)return POKOPIA_REG_DROPPED;
    return a==b?POKOPIA_REG_REUSED:POKOPIA_REG_REPLACED;
}
static inline const char *pokopia_registry_kind_name(unsigned kind) {
    static const char *names[POKOPIA_REG_KINDS]={"empty","reused","made","replaced","dropped"};
    return kind<POKOPIA_REG_KINDS?names[kind]:"?";
}
/* recorded: the descriptor's 32-bit word at +0x10 (width, then height); extent: the size the graph is built at */
static inline int pokopia_texture_stale(uint32_t recorded,uint64_t extent) {
    return (recorded&0xffff)!=((uint32_t)extent&0xffff)||(recorded>>16)!=((uint32_t)(extent>>32)&0xffff);
}
/* offset: main+offset is a handle type's maker (the type's vtable +0xa0, main+0x1fe058c) */
static inline int pokopia_texture_maker(uint64_t offset) {
    static const uint32_t makers[]={0xd3d620,0xd3e040,0xd3ee60,0xd3f780};
    for(unsigned i=0;i<sizeof makers/sizeof *makers;i++)if(offset==makers[i])return 1;
    return 0;
}
