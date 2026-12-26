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
static void fixture_event(int *v) { *v=123; }
static void *fixture_resolve(const char *name) {
    return strcmp(name,"_ZN2nn2os10ClearEventEPNS0_9EventTypeE")?NULL:fixture_event;
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--plugin-init")) return exl_service();
    need(argc==3 || argc==4,"image and mask");
    int fd=open(argv[1],O_RDONLY);
    need(fd>=0,"open");
    size_t size=lseek(fd,0,SEEK_END);
    uint8_t *base=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
    need(base!=MAP_FAILED,"map");
    Module m={base,size,0x4000};
    unsigned mask=atoi(argv[2]);
    if(mask&1) setenv("TOTK_DISABLE_SUBSDK6","1",1);
    if(mask&2) setenv("TOTK_DISABLE_SUBSDK9","1",1);
    exl_game_resolve=fixture_resolve;
    exl_prepare(&m);
    exl_apply_data(&m);
    if(argc==3 && !(mask&1)) {
        int value=0;
        (*(void (**)(int *))exl_jobs[0].state)(&value);
        need(value==123,"named SDK binding");
    }
    if(argc==3 && !(mask&2))
        need(*(uint64_t *)(exl_jobs[1].state+0x1100)==73,"fresh scalar state");
    need(!mprotect(base,size,PROT_READ|PROT_EXEC),"seal fixture");
    sys_icache_invalidate(base,size);
    exl_start(&m);
    need(exl_tracked==2 && exl_count==2,"hook count");
    int expected=((mask&1)?5:9)*((mask&2)?1:2)+3;
    if(argc==4 && mask!=3) expected-=3;
    int result=((int (*)(int))(base+(argc==4?60:64)))(5);
    need(result==expected,"wrong call order or duplicate replay");
    need(exl_counters[0]==!(mask&1) && exl_counters[1]==!(mask&2),"trace");
    printf("PASS chain mask=%u result=%d\n",mask,result);
}
