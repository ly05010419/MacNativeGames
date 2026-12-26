/* Private snapshots of earlier plugins. Never run their constructors twice. */
#define EXL_ENV (1u<<28)
#define EXL_PEER UINT64_C(0x7400000000)
#define EXL_DELTA 8
#define EXL_SCALARS (1u<<27)
#define EXL_PORT_FLAG (1u<<26)
#define EXL_TEXT_MASK (EXL_PORT_FLAG-1)
typedef struct {
    uint8_t *base,*before;
    unsigned text,rw,size;
} ExlPeer;
static ExlPeer exl_peers[10];
static void exl_read_peers(unsigned self) {
    unsigned count;
    exl_read(&count,4);
    exl_check(count && count<10);
    while(count--) {
        uint32_t h[4];
        exl_read(h,sizeof h);
        unsigned slot=h[0],text=h[1]&EXL_TEXT_MASK,rw=h[2],size=h[3];
        unsigned heap=h[1]&EXL_EXT?EXL_BIG_HEAP:EXL_HEAP;
        exl_check(slot<10 && slot!=self && !exl_peers[slot].base && text>=16 && text<=rw &&
                  !(rw&4095) && size<=0x300000 && size>=rw+heap+16 && !(size&7));
        size_t pad=(-rw)&16383;
        uint8_t *mem=mmap(NULL,((pad+size+16383)&~16383ul)+5ul*text,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
        exl_check(mem!=MAP_FAILED);
        ExlPeer *p=exl_peers+slot;
        *p=(ExlPeer){mem+pad,malloc(size-rw),h[1],rw,size};
        exl_check(p->before!=NULL);
        exl_read(p->base,size);

        if(h[1]&EXL_EXT) {
            exl_lo[slot]=(uintptr_t)p->base+size-heap;
            exl_hi[slot]=(uintptr_t)p->base+size;
            exl_peer_tls[slot]=(ExlFooter *)(p->base+size-heap-16);
        }
    }
}
static uintptr_t exl_peer_ptr(uintptr_t value) {
    uintptr_t relative=value-EXL_PEER;
    if(relative>=10ul<<24) return value;
    if(exl_footer && relative>>24==exl_footer->slot) {
        exl_check((relative&0xffffff)<exl_size+exl_heap_size);
        return (uintptr_t)exl_image+(relative&0xffffff);
    }
    ExlPeer *peer=exl_peers+(relative>>24);
    exl_check(peer->base && (relative&0xffffff)<peer->size);
    return (uintptr_t)peer->base+(relative&0xffffff);
}
static uintptr_t exl_normalize(uintptr_t value,unsigned local) {
    for(unsigned i=0;i<10;i++) {
        ExlPeer *p=exl_peers+i;
        uintptr_t off=value-(uintptr_t)p->base;
        if(off<p->size) return (i==local?EXL_MODULE:EXL_PEER+((uintptr_t)i<<24))+off;
    }
    return value;
}
static void exl_prepare_peers(uint8_t *main_image,pthread_key_t tls,pthread_key_t tlr) {
    for(unsigned i=0;i<10;i++) {
        ExlPeer *p=exl_peers+i;
        if(!p->base) continue;
        for(size_t off=p->rw;off<p->size;off+=8) {
            uintptr_t *slot=(uintptr_t *)(p->base+off),v=*slot;
            if(v-EXL_MODULE<p->size) v=(uintptr_t)p->base+(v-EXL_MODULE);
            else if(v-EXL_MAIN<EXL_SIZE) v=(uintptr_t)main_image+(v-EXL_MAIN);
            else if(v-EXL_IMPORT<EXL_NIMPORT) v=exl_imports[v-EXL_IMPORT];
            else v=exl_peer_ptr(v);
            *slot=v;
        }
        // Compare live words before normalization. Scalar pairs such as a
        // TLS slot ID and its flag can resemble a randomized host address.
        memcpy(p->before,p->base+p->rw,p->size-p->rw);
        if(p->text&EXL_TP) {
            unsigned text=p->text&EXL_TEXT_MASK;
            size_t bytes=exl_tp_size(p->base,text);
            if(bytes) {
                // Allocate close to the code by reserving room in the same mapping.
                uint8_t *stub=p->base+(((p->size-p->rw+16383)&~16383u)+p->rw);
                exl_check(exl_tp_patch(p->base,text,(uint32_t *)stub,tls,tlr));
                exl_check(!mprotect(stub,bytes,PROT_READ|PROT_EXEC));
                sys_icache_invalidate(stub,bytes);
            }
        }
        size_t pad=(-p->rw)&16383;
        exl_check(!mprotect(p->base-pad,pad+p->rw,PROT_READ|PROT_EXEC));
        sys_icache_invalidate(p->base,p->rw);
    }
}
static void exl_commit_peers(uint8_t *main_image) {
    for(unsigned i=0;i<10;i++) {
        ExlPeer *p=exl_peers+i;
        if(!p->base) continue;
        for(size_t off=p->rw;off<p->size;off+=8) {
            uintptr_t v=*(uintptr_t *)(p->base+off);
            if(!memcmp(p->before+off-p->rw,&v,8)) continue;
            if(v-(uintptr_t)main_image<EXL_SIZE) v=EXL_MAIN+v-(uintptr_t)main_image;
            else if(v-(uintptr_t)exl_image<exl_size+exl_heap_size)
                v=EXL_PEER+((uintptr_t)exl_footer->slot<<24)+v-(uintptr_t)exl_image;
            else {
                v=exl_normalize(v,i);
                for(unsigned k=0;k<EXL_NIMPORT;k++)
                    if(v==exl_imports[k]) {v=EXL_IMPORT+k;break;}
            }
            exl_append((i<<24)|off,(uint32_t)v,EXL_DELTA,v>>32);
        }
    }
}
