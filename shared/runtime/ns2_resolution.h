#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Shared by the engine parameter and its settings UI. Metal's 2D texture
   extent is at most 16384 on the Apple GPU families this backend supports. */
static inline int ns2_parse_resolution(const char *s,unsigned *w,unsigned *h) {
    if(!s)return 0;
    unsigned v[2]={0,0};
    for(unsigned k=0;k<2;k++) {
        if(*s<'0'||*s>'9')return 0;
        while(*s>='0'&&*s<='9') {
            v[k]=v[k]*10+(unsigned)(*s++-'0');
            if(v[k]>16384)return 0;
        }
        if(!v[k])return 0;
        if(k==0) { if(*s++!='x')return 0; }
        else if(*s)return 0;
    }
    *w=v[0];*h=v[1];return 1;
}

/* One-word settings files end in a newline; environment/UI input stays strict. */
static inline int ns2_parse_saved_resolution(const char *s,unsigned *w,unsigned *h) {
    if(!s)return 0;
    size_t n=strlen(s);while(n && (s[n-1]=='\n'||s[n-1]=='\r'))n--;
    if(n>=32)return 0;
    char word[32];memcpy(word,s,n);word[n]=0;
    return ns2_parse_resolution(word,w,h);
}

/* Compare rounded pixels before fitting: float 32/9 is slightly above its
   exact value, but a 3840x1080 canvas still fits the 3840-pixel capacity. */
static inline int ns2_aspect_size(float ratio,unsigned height,unsigned max_w,unsigned max_h,unsigned *w,unsigned *h) {
    if(!(ratio>=0.5f&&ratio<=8)||!height||!max_w||!max_h||max_w>16384||max_h>16384)return 0;
    if(height>max_h)height=max_h;
    unsigned width=(unsigned)(height*(double)ratio+0.5);
    if(width>max_w){
        height=(unsigned)((max_w+0.5)/(double)ratio);
        width=(unsigned)(height*(double)ratio+0.5);
        if(width>max_w&&height){height--;width=(unsigned)(height*(double)ratio+0.5);}
    }
    if(!width||!height)return 0;
    *w=width;*h=height;return 1;
}

/* main+0x5399ec copies 0x108 bytes starting AFTER the 8-byte vtable
   of gsys's 0x110-byte creation argument. Keep its flags and tail intact. */
typedef struct {
    uint32_t flags;
    struct { uint32_t w,h; } extent[24];
    struct { float x,y; } scale[6];
    uint8_t tail[20];
} bananza_gsys_sizes;
_Static_assert(sizeof(bananza_gsys_sizes)==0x108,"Bananza gsys copy size");
_Static_assert(offsetof(bananza_gsys_sizes,extent)==4,"Bananza extents after copied flags");
_Static_assert(offsetof(bananza_gsys_sizes,scale)==0xc4,"Bananza copied scale offset");
static inline int bananza_set_gsys_sizes(void *buffer,size_t n,unsigned w,unsigned h) {
    if(n!=sizeof(bananza_gsys_sizes))return 0;
    bananza_gsys_sizes *p=buffer;
    if(p->extent[0].w!=w||p->extent[0].h!=h)return 0;
    for(unsigned k=0;k<24;k++){p->extent[k].w=w;p->extent[k].h=h;}
    for(unsigned k=0;k<6;k++){p->scale[k].x=1;p->scale[k].y=1;}
    return 1;
}

/* The 0x11d-byte graphics creation payload omits its vtable. At +0x20
   is the DynamicTextureAllocator's primary pool (full argument +0x28),
   initialized to 200 MiB by main+0x53995c/64. The native constructor
   main+0x71566c -> +0x717b3c forwards it to the allocator; crash-state
   verification found manager+0x2a70 = 0xc800000 and a null fallback heap.
   The adjacent 32 MiB field is the fallback block size, not the primary pool.
   Keep the native 1080p primary budget per pixel, rounded to 64 KiB.
   No texture descriptors, fallback parameters or effect switches change. */
static inline uint64_t bananza_render_pool_bytes(unsigned w,unsigned h) {
    const uint64_t native=200ULL<<20, pixels=(uint64_t)w*h, base=1920ULL*1080;
    if(pixels<=base)return native;
    return ((native*pixels+base-1)/base+65535)&~65535ULL;
}
static inline int bananza_set_render_pool(void *buffer,size_t n,unsigned w,unsigned h) {
    if(n!=0x11d)return 0;
    uint64_t pool;
    memcpy(&pool,(uint8_t *)buffer+0x20,sizeof pool);
    if(pool!=(200ULL<<20))return 0;
    pool=bananza_render_pool_bytes(w,h);
    memcpy((uint8_t *)buffer+0x20,&pool,sizeof pool);
    return 1;
}

/* Pokopia 2.0.1's GPU buffer heap. The graphics manager's 0x1c8-byte creation
   argument (built at main+0x112ef2c, copied at +0x1793ffc) has at +0x38 the
   size of the heap at manager+0x4398: main+0x179432c takes that much from the
   allocator at +0x30 and +0x1794364 makes a memory pool of it (flags 0x22).
   The render graph's buffers come from it (main+0x2144674 through the
   allocation callback +0x113013c), and they follow the pixels: at the title
   it held 254,705,168 bytes at 1920x1080, 295,745,552 at 2560x1440 and
   325,674,256 at 3360x1440, 25.4-26.0 bytes a pixel (12-13, pkp-heapa-*).
   At 3840x2160 it was full, 347,246,588 bytes in use, when a 4,261,120-byte
   graph buffer was asked for: the graph was not built and the game ended at
   boot (pkp-4k-default-8..11). It grows by 26 bytes a pixel over 1920x1080,
   whole MiB, so every size keeps the room 1920x1080 has. */
#define POKOPIA_BUFFER_HEAP 0x14c00000ULL
static inline uint64_t pokopia_buffer_heap_bytes(unsigned w,unsigned h) {
    const uint64_t pixels=(uint64_t)w*h, base=1920ULL*1080;
    if(pixels<=base)return POKOPIA_BUFFER_HEAP;
    return (POKOPIA_BUFFER_HEAP+(pixels-base)*26+0xfffff)&~0xfffffULL;
}
/* The memory heap the graphics manager's heaps come from (its allocator is the creation argument's +0x30):
   main+0x112fae4 / +0x112faf0 / +0x112faf8 build its size, 0x137c07008, in x8 (movz, movk lsl 16, movk lsl 32), and
   +0x112fafc stores it in the memory configuration (+0x48), which main+0x22e480 copies into that heap's description.
   It is sized for the pools exactly: at 1920x1080 400 MiB + 24 KiB were free when its last pool (400 MiB,
   main+0x112e8e0) was taken, so a bigger buffer heap left that pool without room and the game ended 1.2 s in
   (12-13, pkp-4k-fail-2). It grows by what the graphics manager's heaps grow (pokopia_graphics_heaps_growth). */
#define POKOPIA_MEMORY_HEAP 0x137c07008ULL
static inline int pokopia_memory_heap_code(uint32_t code[3],uint64_t bytes) {
    if(bytes>>48||(bytes&0xffff)!=(POKOPIA_MEMORY_HEAP&0xffff))return 0;
    code[0]=0xd2800008u|(uint32_t)(bytes&0xffff)<<5;          /* movz x8,#bits 0-15 */
    code[1]=0xf2a00008u|(uint32_t)(bytes>>16&0xffff)<<5;      /* movk x8,#bits 16-31,lsl #16 */
    code[2]=0xf2c00008u|(uint32_t)(bytes>>32&0xffff)<<5;      /* movk x8,#bits 32-47,lsl #32 */
    return 1;
}
/* Its render-target heap, the creation argument's +0x98 (3500 MiB, main+0x112ef30), made the same way at
   main+0x179423c. The render graph's targets come from it and follow the pixels too: its peak from the boot into the
   world was 2,916,972,416 bytes at 1920x1080, 3,142,975,360 at 2560x1440 and 3,309,132,672 at 3360x1440, 140-144
   bytes a pixel, reached at the title and not passed in the world (12-13, pkp-rt2-*, pkp-rtw-*). At 3840x2160 it ran
   out 23 s in (peak 0xdab86d40 when a 16 MiB target did not fit): the graph was left without its renderer and the game
   crashed (pkp-4k-mem-1..4). It grows by 145 bytes a pixel over 1920x1080, whole MiB. */
#define POKOPIA_TARGET_HEAP 0xdac00000ULL
static inline uint64_t pokopia_target_heap_bytes(unsigned w,unsigned h) {
    const uint64_t pixels=(uint64_t)w*h, base=1920ULL*1080;
    if(pixels<=base)return POKOPIA_TARGET_HEAP;
    return (POKOPIA_TARGET_HEAP+(pixels-base)*145+0xfffff)&~0xfffffULL;
}
/* Both come out of the memory heap below, which grows by what they grow, and so does the application pool. */
static inline uint64_t pokopia_graphics_heaps_growth(unsigned w,unsigned h) {
    return pokopia_buffer_heap_bytes(w,h)-POKOPIA_BUFFER_HEAP+pokopia_target_heap_bytes(w,h)-POKOPIA_TARGET_HEAP;
}
static inline int pokopia_set_graphics_heaps(void *buffer,size_t n,unsigned w,unsigned h) {
    if(n!=0x1c8)return 0;
    uint64_t heap,target;
    memcpy(&heap,(uint8_t *)buffer+0x38,sizeof heap);memcpy(&target,(uint8_t *)buffer+0x98,sizeof target);
    if(heap!=POKOPIA_BUFFER_HEAP||target!=POKOPIA_TARGET_HEAP)return 0;
    heap=pokopia_buffer_heap_bytes(w,h);target=pokopia_target_heap_bytes(w,h);
    memcpy((uint8_t *)buffer+0x38,&heap,sizeof heap);memcpy((uint8_t *)buffer+0x98,&target,sizeof target);
    return 1;
}
