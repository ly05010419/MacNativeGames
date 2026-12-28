/* Included by both the isolated initializer and the game. Startup allocations
 * live in the serialized image. Never pass those addresses to Darwin free. */
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <errno.h>

#define EXL_EXT (1u<<30)
#define EXL_BIG_HEAP (1024u*1024u)
typedef struct { uint32_t owner,offset,shadow,size; } ExlBinding;
typedef struct { uint32_t slot,count; uintptr_t tls; } ExlFooter;
static ExlFooter *exl_footer,*exl_peer_tls[10];
static unsigned exl_heap_size;
static uintptr_t exl_lo[10],exl_hi[10];
typedef struct { size_t size,capacity; } ExlBlock;
static ExlBlock *exl_block(void *p) {
    uintptr_t v=(uintptr_t)p;
    for(unsigned i=0;i<10;i++)
        if(v>=exl_lo[i]+sizeof(ExlBlock) && v<exl_hi[i])
            return (ExlBlock *)p-1;
    return NULL;
}
static void *exl_aligned(size_t alignment,size_t n) {
    if(!alignment || (alignment&(alignment-1))) return NULL;
    if(!n) n=1;
    if(!exl_image) {
        void *p=NULL;
        return posix_memalign(&p,alignment<16?16:alignment,n)?NULL:p;
    }
    if(alignment>16384 || n>exl_heap_size) return NULL;
    if(alignment<16) alignment=16;
    uint8_t *base=exl_image+exl_size;
    for(size_t off=0;off<exl_used;) {
        ExlBlock *b=(ExlBlock *)(base+off);
        if(!b->size && b->capacity>=n && !((uintptr_t)(b+1)&(alignment-1))) {
            b->size=n;
            return b+1;
        }
        off+=sizeof(*b)+b->capacity;
        exl_check(off<=exl_used && b->capacity);
    }
    size_t skip=(-(uintptr_t)(base+exl_used+sizeof(ExlBlock)))&(alignment-1);
    if(skip && skip<32) skip+=alignment;
    size_t capacity=(n+15)&~15ul;
    if(exl_used+skip+sizeof(ExlBlock)+capacity>exl_heap_size) return NULL;
    if(skip) {
        *(ExlBlock *)(base+exl_used)=(ExlBlock){0,skip-sizeof(ExlBlock)};
        exl_used+=skip;
    }
    ExlBlock *b=(ExlBlock *)(base+exl_used);
    *b=(ExlBlock){n,capacity};
    exl_used+=sizeof(*b)+capacity;
    return b+1;
}
static void *exl_allocate(size_t n) {
    if(!exl_image) return malloc(n);
    return exl_footer?exl_aligned(16,n):exl_legacy_malloc(n);
}
static void exl_free(void *p) {
    if(!p) return;
    ExlBlock *b=exl_block(p);
    if(!b) { if(!exl_image) free(p); return; }
    if(exl_image) { memset(p,0,b->capacity); b->size=0; }
}
static void *exl_calloc(size_t n,size_t size) {
    if(size && n>SIZE_MAX/size) return NULL;
    void *p=exl_allocate(n*size);
    return p?memset(p,0,n*size):NULL;
}
static void *exl_realloc(void *p,size_t n) {
    if(!p) return exl_allocate(n);
    if(!n) { exl_free(p); return NULL; }
    ExlBlock *b=exl_block(p);
    if(!b) return exl_image?NULL:realloc(p,n);
    if(exl_image && n<=b->capacity) { b->size=n; return p; }
    void *next=exl_allocate(n);
    if(next) { memcpy(next,p,n<b->size?n:b->size); exl_free(p); }
    return next;
}
static int exl_posix_memalign(void **out,size_t align,size_t n) {
    if(align<sizeof(void*) || (align&(align-1))) return EINVAL;
    void *p=exl_aligned(align,n);
    if(!p) return ENOMEM;
    *out=p;
    return 0;
}

// Startup slot identifiers survive rebasing. Runtime-only keys are disjoint.
typedef struct ExlTls {
    struct ExlTls *next;
    uintptr_t value,destructor;
    uint32_t id,live;
} ExlTls;
static pthread_mutex_t exl_lock=PTHREAD_MUTEX_INITIALIZER;
typedef struct ExlKey {
    struct ExlKey *next;
    pthread_key_t key;
    uint32_t id;
} ExlKey;
static ExlKey *exl_keys;
static uint32_t exl_sequence;
static int exl_new_key(uint32_t id,uintptr_t destructor,uintptr_t value) {
    ExlKey *k=malloc(sizeof *k);
    if(!k) return 1;
    if(pthread_key_create(&k->key,(void (*)(void *))destructor)) { free(k); return 1; }
    if(pthread_setspecific(k->key,(void *)value)) {
        pthread_key_delete(k->key); free(k); return 1;
    }
    k->id=id; k->next=exl_keys; exl_keys=k;
    return 0;
}
static unsigned exl_tls_alloc(uint32_t *out,uintptr_t destructor) {
    if(exl_footer) {
        ExlTls *t=exl_calloc(1,sizeof *t);
        if(!t) return 1;
        t->next=(ExlTls *)exl_footer->tls;
        t->id=(exl_footer->slot<<24)|(++exl_sequence);
        t->live=0x80000000u; t->destructor=destructor;
        exl_footer->tls=(uintptr_t)t;
        *out=t->id;
        return 0;
    }
    pthread_mutex_lock(&exl_lock);
    uint32_t id=0x40000000u|(++exl_sequence);
    unsigned err=exl_new_key(id,destructor,0);
    if(!err) *out=id;
    pthread_mutex_unlock(&exl_lock);
    return err;
}
static uintptr_t exl_tls_op(uint32_t id,uintptr_t value,unsigned op) {
    if(exl_footer) {
        unsigned owner=id>>24;
        ExlFooter *source=owner==exl_footer->slot?exl_footer:owner<10?exl_peer_tls[owner]:NULL;
        if(!source) return 0;
        for(ExlTls *t=(ExlTls *)source->tls;t;t=t->next) if(t->live && t->id==id) {
            if(op==1) t->value=value;
            if(op==2) t->live=0;
            return t->value;
        }
        return 0;
    }
    pthread_mutex_lock(&exl_lock);
    uintptr_t result=0;
    for(ExlKey **prev=&exl_keys;*prev;prev=&(*prev)->next) {
        ExlKey *k=*prev;
        if(k->id!=id) continue;
        if(op==2) { *prev=k->next; pthread_key_delete(k->key); free(k); }
        else if(op==1) pthread_setspecific(k->key,(void *)value);
        else result=(uintptr_t)pthread_getspecific(k->key);
        break;
    }
    pthread_mutex_unlock(&exl_lock);
    return result;
}
static uintptr_t exl_tls_get(uint32_t id) { return exl_tls_op(id,0,0); }
static void exl_tls_set(uint32_t id,uintptr_t v) { exl_tls_op(id,v,1); }
static void exl_tls_free(uint32_t id) { exl_tls_op(id,0,2); }
static uint64_t exl_frequency(void) { return 19200000; }
static uint64_t exl_tick(void) {
    if(exl_image) return 0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*exl_frequency()+ts.tv_nsec*exl_frequency()/1000000000;
}
static void exl_sleep(int64_t ns) {
    if(exl_image || ns<=0) return;
    struct timespec ts={ns/1000000000,ns%1000000000};
    while(nanosleep(&ts,&ts) && errno==EINTR) {}
}
static void exl_yield(void) { if(!exl_image) sched_yield(); }

// Mirror the main rewriter's Darwin thread slots in private plugin code.
// The TSD offsets are fixed before sealing the image, never at callback time.
#define EXL_TP (1u<<29)
static int exl_tp_kind(uint32_t op) {
    switch(op&~31u) {
        case 0xd53bd040: return 1; // MRS TPIDR_EL0
        case 0xd53bd060: return 2; // MRS TPIDRRO_EL0
        case 0xd51bd040: return 3; // MSR TPIDR_EL0
        default: return 0;
    }
}
static size_t exl_tp_size(const uint8_t *image,unsigned text) {
    size_t n=0;
    for(unsigned pc=0;pc+4<=text;pc+=4) {
        uint32_t op;
        memcpy(&op,image+pc,4);
        if(exl_tp_kind(op)) n+=20;
    }
    return (n+16383)&~16383ul;
}
static int exl_tp_patch(uint8_t *image,unsigned text,uint32_t *out,
                        pthread_key_t tls,pthread_key_t tlr) {
    if(tls>=4096 || tlr>=4096) return 0;
    for(unsigned pc=0;pc+4<=text;pc+=4) {
        uint32_t *site=(uint32_t *)(image+pc);
        int kind=exl_tp_kind(*site);
        if(!kind) continue;
        unsigned reg=*site&31, key=kind==2?tlr:tls;
        if(reg==18) return 0;
        if(reg==31 && kind!=3) { *site=0xd503201f; continue; }
        intptr_t delta=(intptr_t)out-(intptr_t)site;
        if(delta<0 || delta>=(1<<27)) return 0;
        *site=0x14000000|(delta>>2);
        if(kind==3) {
            unsigned temp=reg==16?17:16;
            *out++=0xf81f0fe0|temp; // str xT,[sp,#-16]!
            *out++=0xd53bd060|temp;
            *out++=0xf9000000|(key<<10)|(temp<<5)|reg;
            *out++=0xf84107e0|temp; // ldr xT,[sp],#16
        } else {
            *out++=0xd53bd060|reg;
            *out++=0xf9400000|(key<<10)|(reg<<5)|reg;
        }
        *out=0x14000000|((((intptr_t)(site+1)-(intptr_t)out)>>2)&0x3ffffff);
        out++;
    }
    return 1;
}
