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

int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--plugin-init")) return exl_service();
    need(argc==3,"expected image and mode");
    int fd=open(argv[1],O_RDONLY);
    need(fd>=0,"open");
    size_t size=lseek(fd,0,SEEK_END);
    uint8_t *base=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
    need(base!=MAP_FAILED,"map");
    Module m={base,size,0x3af0000};
    int crash=!strcmp(argv[2],"crash"), hang=!strcmp(argv[2],"hang");
    int fail=crash || hang || !strcmp(argv[2],"fail"), disable=!strcmp(argv[2],"disable");
    if(fail) {
        ExlDirectory first;
        memcpy(&first,base+size-0xc010+0x9000,sizeof first);
        if(crash || hang) {
            // Only the first private test job changes after discovery.
            uint32_t ins=hang?0x14000000:0xd4200000;
            memcpy(base+size-first.distance+32+32,&ins,4);
        } else base[size-first.distance+first.length+4+62*sizeof(ExlRecord)+40]^=1;
    }
    if(!strcmp(argv[2],"dynamic")) {
        ExlDirectory first;
        memcpy(&first,base+size-0xc010+0x9000,sizeof first);
        uint8_t *ref=base+size-first.distance+first.length;
        unsigned edited=0;
        for(unsigned k=0;k<62;k++) {
            ExlRecord r;
            memcpy(&r,ref+4+16*k,16);
            if(r.fp==4 && r.site==EXL_INPUT) {
                ref[4+16*k+4]^=1;
                edited++;
            }
        }
        need(edited==1,"dynamic fixture");
    }
    if(disable) setenv("TOTK_DISABLE_SUBSDK9","1",1);
    exl_prepare(&m);
    exl_apply_data(&m);
    exl_start(&m);
    need(exl_count==2 && exl_tracked==48,"job or hook count");
    for(unsigned i=0;i<2;i++) {
        int active=i?!disable:!fail;
        need(exl_owns_instruction(4096*(i+1))==active,"optional engine patch ownership");
        need(!exl_owns_instruction(EXL_INPUT+i*256),"data is not an instruction");
        uint32_t words[2];
        memcpy(words,base+64*(i+1),8);
        need(exl_jobs[i].active==active,"incorrect fallback");
        for(unsigned k=0;k<24;k++) {
            uint32_t branch;
            memcpy(&branch,base+4096*(i+1)+k*4,4);
            need(active?(branch>>26)==0x25:branch==0,"redirect mismatch");
            need(exl_disabled[24*i+k]==!active,"disabled trace mismatch");
        }
        for(unsigned k=0;k<32;k++) {
            uint32_t value;
            memcpy(&value,base+EXL_INPUT+i*256+k*4,4);
            need(value==(active?0xd65f03c0:0),"incorrect data replay");
        }
        uint32_t ro,bss;
        memcpy(&ro,base+0x3568000+i*256,4);
        memcpy(&bss,base+0x3a69000+i*256,4);
        need(ro==(active?0xc0345678:0x12345678),"rodata byte");
        need(bss==(active?0xc0000000:0),"BSS byte");
        uintptr_t ptr;
        memcpy(&ptr,base+EXL_INPUT+i*256+128,8);
        need(ptr==(active?(uintptr_t)(base+EXL_INPUT):0),"main pointer");
        need(words[0]==(active?0x52800020:0xd503201f) &&
             words[1]==(active?0xd65f03c0:0xd503201f),"incorrect replay");
    }
}
