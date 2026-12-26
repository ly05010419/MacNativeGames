#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <errno.h>
typedef struct { uint8_t *base; size_t file_size,patch_off; } Module;
static size_t page_up(size_t n) { return (n+16383)&~16383UL; }
static void need(int ok,const char *msg) {
    if(!ok) { fprintf(stderr,"%s\n",msg); exit(1); }
}
#include "subsdk_start.h"

static uint32_t slot;
static void *worker(void *unused) {
    (void)unused;
    need(!exl_tls_get(slot),"TLS must be empty on new thread");
    exl_tls_set(slot,77);
    need(exl_tls_get(slot)==77,"worker value");
    return NULL;
}

int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--plugin-init")) return exl_service();
    need(argc==3,"image and mode");
    int fd=open(argv[1],O_RDONLY);
    need(fd>=0,"open");
    size_t size=lseek(fd,0,SEEK_END);
    uint8_t *base=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
    need(base!=MAP_FAILED,"map");
    Module m={base,size,0x4000};
    uint8_t sdk[64]={0};
    sdk[32]=10;
    exl_regions[11]=(ExlRegion){sdk,16,64};
    int disable=!strcmp(argv[2],"disable");
    if(!strcmp(argv[2],"disable9")) {
        setenv("TOTK_DISABLE_SUBSDK9","1",1);
        disable=1;
    } else if(disable) setenv("TOTK_DISABLE_SUBSDK6","1",1);
    need(!pthread_key_create(&exl_tls_key,NULL) && !pthread_key_create(&exl_tlr_key,NULL),"guest keys");
    need(!pthread_setspecific(exl_tlr_key,(void *)0x12340),"guest TLR");
    exl_prepare(&m);
    exl_apply_data(&m);
    need(exl_count==2 && !exl_tracked,"data-only modules");
    if(disable) {
        need(!exl_jobs[0].active && !exl_jobs[1].active && sdk[32]==10,"missing dependency");
        return 0;
    }
    need(exl_jobs[0].active && exl_jobs[1].active,"linked jobs");
    uint8_t *a=exl_jobs[0].state,*b=exl_jobs[1].state;
    need(!memcmp(sdk+45,"abcde",5) && sdk[44]==0 && sdk[50]==0 && sdk[53]==42,
         "unaligned module offsets and native writer");
    need(!memcmp(a+193,"xyz",3),"plugin offset write");
    need(a[168]==1,"persistent provider state");
    need(*(uint32_t *)(b+160)==42,"initializer cross-call");
    need(sdk[32]==12,"ordered SDK updates");
    need(*(uint64_t *)(a+128)==43,"provider writeback");
    need(*(uint8_t **)(b+8)==a+128 && *(uint8_t **)b==sdk+32,"shared address");
    **(uint8_t **)(b+8)=88;
    need(a[128]==88,"live alias");
    typedef struct { uintptr_t tls,tlr; } Pair;
    uint8_t *module=a-exl_jobs[0].rw;
    need(!mprotect(base,size,PROT_READ|PROT_EXEC),"seal fixture");
    sys_icache_invalidate(base,size);
    exl_start(&m);
    need(*(uint8_t **)(b+16)==module+0x500,"live export binding");
    need((*(int (**)(int))(b+16))(93)==100,"runtime cross-call");
    need((*(int (**)(int))(a+48))(12)==13,"forward cyclic function");
    need(*(uint8_t **)(a+56)==b+160 && **(uint32_t **)(a+56)==42,"forward cyclic data");
    need(a[168]==2,"live provider state");
    need(!exl_write_module(11,60,"test",4) && !memcmp(sdk+60,"test",4),"live data write");
    need(exl_write_module(11,61,"test",4) && exl_write_module(11,0,"test",4),"live bounds");
    Pair got=((Pair (*)(uintptr_t))(module+0x400))(0x45670);
    need(got.tls==0x45670 && got.tlr==0x12340,"guest TPIDR / TPIDRRO");
    slot=*(uint32_t *)(a+144);
    need(exl_tls_get(slot)==42,"restored startup TLS");
    pthread_t thread;
    need(!pthread_create(&thread,NULL,worker,NULL) && !pthread_join(thread,NULL),"thread");
    need(exl_tls_get(slot)==42,"main TLS");
    exl_tls_free(slot);
    need(!exl_tls_get(slot),"deleted TLS");
    uint8_t *p=*(uint8_t **)(a+152);
    need(p && p[0]==99 && p[7]==0,"startup allocation");
    p=exl_realloc(p,2000000);
    need(p && p[0]==99,"startup to host realloc");
    exl_free(p);
    need(!exl_calloc(SIZE_MAX,2),"overflow");
    void *q=NULL;
    need(!exl_posix_memalign(&q,4096,64) && !((uintptr_t)q&4095),"alignment");
    exl_free(q);
    need(exl_tick()>0 && exl_frequency()==19200000,"clock");
    puts("PASS linked SDK data, shared plugin state, TLS isolation, heap and clock");
}
