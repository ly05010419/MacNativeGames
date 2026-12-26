/* Internal protocol shared by the build probe and the macOS v143 executable.
 * No guest loader runs in the parent. Only for trusted, ABI-compatible NSOs. */
#include "exit_reason.h"
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <sandbox.h>
#include <strings.h>
#include <sys/resource.h>

#define EXL_MAIN UINT64_C(0x7100000000)
typedef struct { uint32_t site, callback, fp, call; } ExlRecord;
typedef struct { uint32_t count; ExlRecord hooks[16]; } ExlResult; // legacy minimum
static ExlRecord *exl_records;
static size_t exl_capacity;
static uint32_t exl_used_records;
#include "subsdk_layout.h"
#define EXL_MODULE UINT64_C(0x7200000000)
#define EXL_IMPORT UINT64_C(0x7300000000)
#define EXL_HEAP 65536
static uint8_t *exl_image;
static unsigned exl_text, exl_used, exl_size;
static void *exl_legacy_malloc(size_t n) {
    if(n>EXL_HEAP-exl_used) return NULL;
    void *p=exl_image+exl_size+exl_used;
    exl_used+=(n+15)&~15u;
    return p;
}
static void exl_check(int ok) { if (!ok) mng__exit(65,"exit-plugin","invalid plugin initialization"); }

#include "subsdk_imports.h"

static void exl_append(unsigned site,unsigned cb,unsigned tag,unsigned before) {
    if(exl_used_records==exl_capacity) {
        size_t cap=exl_capacity?exl_capacity*2:16;
        // No more distinct word offsets exist in the main image.
        exl_check(exl_used_records<EXL_SIZE/4);
        exl_records=realloc(exl_records,cap*sizeof(*exl_records));
        exl_check(exl_records!=NULL);
        exl_capacity=cap;
    }
    exl_records[exl_used_records++]=(ExlRecord){site,cb,tag,before};
}

#define EXL_LITERAL 0x100
#define EXL_FUNCTION 0x200
#define EXL_DEPEND 0x400
#define EXL_WRITE 7
static int (*exl_live_write)(unsigned,unsigned,const void *,size_t);
static int exl_write_module(unsigned owner,unsigned offset,const void *data,size_t n) {
    if(!data || !n || owner>12 || n>EXL_SIZE || offset>EXL_SIZE-n) return -1;
    if(!exl_image) return exl_live_write?exl_live_write(owner,offset,data,n):-1;
    const uint8_t *src=data;
    while(n) {
        unsigned start=offset&3,take=n<4-start?(unsigned)n:4-start;
        uint32_t value=0;
        memcpy((uint8_t *)&value+start,src,take);
        unsigned mask=((1u<<take)-1)<<start;
        exl_append(offset-start,value,EXL_WRITE,owner|(mask<<8));
        offset+=take; src+=take; n-=take;
    }
    return 0;
}


static void exl_record(uintptr_t site, uintptr_t callback, uint32_t fp) {
    uintptr_t pc=(uintptr_t)__builtin_return_address(0)-(uintptr_t)exl_image-4;
    callback-=(uintptr_t)exl_image;
    site-=EXL_MAIN;
    exl_check(site<EXL_TEXT_END && callback<exl_text &&
              pc<exl_text && fp<=1 && !((site|callback|pc)&3));
    exl_append(site,callback,fp,pc);
}
static void exl_version(char *out) { memcpy(out,"1.4.3",6); }
static int exl_log(char *out, size_t size) { if(size) *out=0; return 0; }
// These symbols exist only in a mapped title. Distinct trap stubs preserve
// relocation identity and reject attempts to invoke them during discovery.
#define EXL_SDK(sym) static void exl_stub_##sym(void) { __asm__ volatile("brk %0" :: "i"(__LINE__)); }
#include "subsdk_sdk.def"
#undef EXL_SDK
static uintptr_t exl_imports[]={(uintptr_t)exl_version,(uintptr_t)exl_log,
    (uintptr_t)memset,(uintptr_t)memcpy,(uintptr_t)exl_allocate,(uintptr_t)memcmp,(uintptr_t)strlen,
    (uintptr_t)memmove,(uintptr_t)memchr,(uintptr_t)strcmp,(uintptr_t)strncmp,
    (uintptr_t)strchr,(uintptr_t)strrchr,
    (uintptr_t)exl_free,(uintptr_t)exl_calloc,(uintptr_t)exl_realloc,
    (uintptr_t)exl_aligned,(uintptr_t)exl_posix_memalign,
    (uintptr_t)exl_tls_alloc,(uintptr_t)exl_tls_free,(uintptr_t)exl_tls_get,(uintptr_t)exl_tls_set,
    (uintptr_t)exl_tick,(uintptr_t)exl_frequency,(uintptr_t)exl_sleep,(uintptr_t)exl_yield,
    (uintptr_t)strnlen,(uintptr_t)strcpy,(uintptr_t)strncpy,(uintptr_t)strcat,(uintptr_t)strncat,
    (uintptr_t)strstr,(uintptr_t)exl_write_module,
    (uintptr_t)strpbrk,(uintptr_t)strspn,(uintptr_t)strcspn,(uintptr_t)memccpy,
    (uintptr_t)strcasecmp,(uintptr_t)strncasecmp,
#define EXL_SDK(sym) (uintptr_t)exl_stub_##sym,
#include "subsdk_sdk.def"
#undef EXL_SDK
};
#define EXL_NIMPORT (sizeof exl_imports/sizeof *exl_imports)
static void exl_write(const void *buf,size_t n) {
    while(n) {
        ssize_t r=write(1,buf,n);
        exl_check(r>0);
        buf=(const char *)buf+r;
        n-=r;
    }
}
static void exl_read(void *dst, size_t n) {
    while(n) {
        ssize_t r=read(0,dst,n);
        exl_check(r>0);
        dst=(char *)dst+r;
        n-=r;
    }
}
#include "subsdk_peers.h"
static int exl_service(void) {
    struct rlimit zero={0,0};
    setrlimit(RLIMIT_CORE,&zero);
    alarm(4);
    uint32_t header[8];
    exl_read(header,sizeof header);
    unsigned size=header[0], entry=header[1], installer=header[2], fixes=header[3];
    unsigned rw=header[5], info=header[6], alias=header[7];
    unsigned input=(header[4]>>31)?EXL_SIZE:EXL_INPUT;
    exl_heap_size=(header[4]&EXL_EXT)?EXL_BIG_HEAP:EXL_HEAP;
    int environment=!!(header[4]&EXL_ENV);
    exl_text=header[4]&EXL_TEXT_MASK;
    exl_size=size;
    exl_check(size<=0x200000 && rw<size && !(rw&4095) && !(size&7) &&
              exl_text>=16 && exl_text<=rw && entry<exl_text && installer<=exl_text-16 &&
              !((entry|installer)&3) && fixes<=8192);
    unsigned pad=(-rw)&16383, prefix=installer && !environment?0:((EXL_SIZE+16383)&~16383);
    size_t tp_start=(prefix+pad+size+exl_heap_size+16383)&~16383ul;
    size_t max_tp=(header[4]&EXL_TP)?((5*exl_text+16383)&~16383ul):0;
    uint8_t *mapping=mmap(NULL,tp_start+max_tp,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
    exl_check(mapping!=MAP_FAILED);
    exl_image=mapping+prefix+pad;
    exl_read(exl_image,size);
    if(header[4]&EXL_EXT) {
        exl_check(size-rw>=16 && !(size&15));
        exl_footer=(ExlFooter *)(exl_image+size-16);
        exl_check(!exl_footer->tls && exl_footer->slot<10);
        exl_lo[0]=(uintptr_t)exl_image+size;
        exl_hi[0]=exl_lo[0]+exl_heap_size;
    }
    // Imported functions get an isolated executable copy for initialization.
    // Never mark the consumer's writable state executable.
    uint8_t *functions=NULL;
    unsigned nb=exl_footer?exl_footer->count:0;
    exl_check(!nb || nb<=(size-rw-16)/16);
    ExlBinding *links=nb?(ExlBinding *)exl_footer-nb:NULL;
    for(unsigned i=0;i<nb;i++) {
        ExlBinding b=links[i];
        exl_check(b.shadow>=rw && b.shadow<size && b.size<=size-b.shadow);
        if(b.owner&EXL_LITERAL)
            exl_check(!exl_write_module(b.owner&255,b.offset,exl_image+b.shadow,b.size));
        if(environment || !(b.owner&EXL_FUNCTION)) continue;
        if(!functions) {
            functions=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
            exl_check(functions!=MAP_FAILED);
        }
        memcpy(functions+b.shadow,exl_image+b.shadow,b.size);
    }
    if(functions) {
        exl_check(!mprotect(functions,size,PROT_READ|PROT_EXEC));
        sys_icache_invalidate(functions,size);
    }
    for(unsigned i=0;i<fixes;i++) {
        uint32_t fix[2];
        exl_read(fix,sizeof fix);
        exl_check(fix[0]>=rw && fix[0]<=size-8 && !(fix[0]&7));
        uintptr_t value;
        if(UINT32_MAX-fix[1]<EXL_NIMPORT) value=exl_imports[UINT32_MAX-fix[1]];
        else {exl_check(fix[1]<=size);value=(uintptr_t)exl_image+fix[1];}
        if(functions) for(unsigned k=0;k<nb;k++)
            if((links[k].owner&EXL_FUNCTION) && fix[1]==links[k].shadow)
                value=(uintptr_t)functions+fix[1];
        memcpy(exl_image+fix[0],&value,8);
    }
    if(header[4]&EXL_SCALARS) {
        uint32_t bounds[2];
        exl_read(bounds,sizeof bounds);
        exl_check(!environment && !nb && bounds[0]>=rw && bounds[0]<bounds[1] &&
                  bounds[1]<=size && !((bounds[0]|bounds[1])&7));
    }
    if(environment) {
        exl_check(exl_footer!=NULL);
        exl_read_peers(exl_footer->slot);
        // Rebind consumer GOT entries to actual provider data and code.
        for(size_t off=rw;off<size;off+=8) {
            uintptr_t *v=(uintptr_t *)(exl_image+off);
            uintptr_t relative=*v-(uintptr_t)exl_image;
            if(relative>=size) continue;
            for(unsigned k=0;k<nb;k++) {
                ExlBinding b=links[k];
                unsigned owner=b.owner&255;
                if(owner>=10 || !exl_peers[owner].base || relative<b.shadow ||
                   relative-b.shadow>=b.size || (b.owner&(EXL_LITERAL|EXL_DEPEND))) continue;
                ExlPeer *p=exl_peers+owner;
                exl_check(b.offset<p->size && b.size<=p->size-b.offset);
                *v=(uintptr_t)p->base+b.offset+(relative-b.shadow);
                break;
            }
        }
        if(installer) exl_read(mapping,input);
    }
    uint8_t *original=NULL;
    if(installer) {
        uint32_t thunk[]={0x58000050,0xd61f0200};
        uintptr_t target=(uintptr_t)exl_record;
        memcpy(exl_image+installer,thunk,8);
        memcpy(exl_image+installer+8,&target,8);
    } else {
        exl_check(info>=rw && info<=size-16 && alias>=rw && alias<=size-16 && !((info|alias)&7));
        original=calloc(1,EXL_SIZE);
        exl_check(original!=NULL);
        exl_read(original,input);
        memcpy(mapping,original,input);
        uintptr_t pair[]={(uintptr_t)mapping,EXL_SIZE};
        memcpy(exl_image+info,pair,16);
        pair[1]=pair[0];
        memcpy(exl_image+alias,pair,16);
    }
    if(max_tp || environment) {
        pthread_key_t tls=0,tlr=0;
        uint8_t *scratch=calloc(1,8192+512);
        exl_check(scratch && !pthread_key_create(&tls,NULL) && !pthread_key_create(&tlr,NULL));
        exl_check(!pthread_setspecific(tls,scratch) && !pthread_setspecific(tlr,scratch+8192));
        if(environment) exl_prepare_peers(mapping,tls,tlr);
        uint8_t *stubs=mapping+tp_start;
        size_t bytes=max_tp?exl_tp_size(exl_image,exl_text):0;
        exl_check(bytes<=max_tp && (!bytes || exl_tp_patch(exl_image,exl_text,(uint32_t *)stubs,tls,tlr)));
        if(bytes) {
            exl_check(!mprotect(stubs,bytes,PROT_READ|PROT_EXEC));
            sys_icache_invalidate(stubs,bytes);
        }
    }
    exl_check(!mprotect(mapping+prefix,pad+rw,PROT_READ|PROT_EXEC));
    sys_icache_invalidate(exl_image,rw);
    char *error=NULL;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    int denied=sandbox_init("(version 1)(deny default)(allow file-write-data (literal \"/dev/null\"))",0,&error);
#pragma clang diagnostic pop
    if(denied) {fprintf(stderr,"plugin sandbox failed: %s\n",error?error:"unknown");return 66;}
    ((void (*)(void))(exl_image+entry))();
    if(original) {
        for(unsigned off=0;off<EXL_SIZE;off+=4) {
            uint32_t before,after;
            memcpy(&before,original+off,4);
            memcpy(&after,mapping+off,4);
            // A relocated pointer can change only its high half. Keep both
            // halves together and normalize before comparing service runs.
            if(input==EXL_SIZE && off>=EXL_RO && !(off&7)) {
                uintptr_t ptr;
                memcpy(&ptr,mapping+off,8);
                if(ptr-(uintptr_t)mapping<EXL_SIZE)
                    ptr=EXL_MAIN+ptr-(uintptr_t)mapping;
                else if(ptr-(uintptr_t)exl_image<size+exl_heap_size)
                    ptr=EXL_MODULE+ptr-(uintptr_t)exl_image;
                else ptr=0;
                if(ptr && memcmp(mapping+off,original+off,8)) {
                    exl_append(off,(uint32_t)ptr,5,before);
                    memcpy(&before,original+off+4,4);
                    exl_append(off+4,ptr>>32,6,before);
                    off+=4;
                    continue;
                }
            }
            if(before==after) continue;
            int64_t delta=(int32_t)(after<<6)>>4;
            int64_t cb=(int64_t)off+delta-prefix-pad;
            // Keep the actual replacement word for non-redirect writes.
            // In the direct CRT the fp field tags BL (0), plain words (2) and B (3).
            int redirect=(after & 0x7c000000)==0x14000000 && cb>=0 && cb<exl_text;
            if(off>=EXL_RO) {
                exl_check(input==EXL_SIZE);
                exl_append(off,after,4,before);
            } else {
                exl_check(off<EXL_TEXT_END);
                exl_append(off,redirect?(uint32_t)cb:after,redirect?((after>>31)?0:3):2,before);
            }
        }
    }
    if(environment) exl_commit_peers(mapping);
    exl_check(exl_used_records>0 || exl_footer);
    for(size_t j=rw;j<size+exl_heap_size;j+=8) {
        uintptr_t p;
        memcpy(&p,exl_image+j,8);
        if(p-(uintptr_t)exl_image<size+exl_heap_size)
            p=p-(uintptr_t)exl_image+EXL_MODULE;
        else if(functions && p-(uintptr_t)functions<size)
            p=p-(uintptr_t)functions+EXL_MODULE;
        else if((original || environment) && p-(uintptr_t)mapping<EXL_SIZE)
            p=p-(uintptr_t)mapping+EXL_MAIN;
        else for(unsigned k=0;k<EXL_NIMPORT;k++)
            if(p==exl_imports[k]) {p=EXL_IMPORT+k;break;}
        if(environment) p=exl_normalize(p,10);
        memcpy(exl_image+j,&p,8);
    }
    exl_write(&exl_used_records,4);
    exl_write(exl_records,exl_used_records*sizeof(ExlRecord));
    if(exl_used_records<16) {
        ExlRecord zeroes[16]={0};
        exl_write(zeroes,(16-exl_used_records)*sizeof(ExlRecord));
    }
    exl_write(exl_image+rw,size+exl_heap_size-rw);
    return 0;
}
#ifdef EXL_STANDALONE
int main(void) {return exl_service();}
#endif
