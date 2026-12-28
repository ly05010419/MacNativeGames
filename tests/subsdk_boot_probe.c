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
// Run the real boot verifier on a private copy without acquiring a game slot.
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--plugin-init")) return exl_service();
    need(argc==3,"expected patched main and hook count");
    int fd=open(argv[1],O_RDONLY);
    need(fd>=0,"open");
    off_t n=lseek(fd,0,SEEK_END);
    need(n>=EXL_SIZE,"short main");
    uint8_t *base=mmap(NULL,n,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
    need(base!=MAP_FAILED,"map");
    Module m={base,(size_t)n,(EXL_SIZE+65535)&~65535UL};
    exl_regions[12]=(ExlRegion){base,EXL_INPUT,EXL_SIZE};
    need(!pthread_key_create(&exl_tls_key,NULL) && !pthread_key_create(&exl_tlr_key,NULL),"tls");
    exl_prepare(&m);
    need(exl_count && exl_tracked==(unsigned)atoi(argv[2]),"hook count");
    for(unsigned i=0;i<exl_count;i++) need(exl_jobs[i].active,"disabled plugin");
    exl_apply_data(&m);
    exl_start(&m);
    printf("PASS %u jobs / %u hooks\n",exl_count,exl_tracked);
}
