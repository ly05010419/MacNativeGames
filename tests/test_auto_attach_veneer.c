/* Run only our veneer natively on the CPU. All game routines are replaced by C callbacks; no game bytes are loaded. */
#include "auto_attach_fixture.h"
#include <libkern/OSCacheControl.h>
static char events[16];static unsigned used;
static uintptr_t decision;static int in_stock;
static void event(char c){assert(used<sizeof events-1);events[used++]=c;events[used]=0;}
static uintptr_t fake_decide(uint64_t equipment,uint64_t bullet,uint64_t bow){
    assert(equipment==0x20 && bullet==0x19 && bow==0x1000);event('D');return decision;
}
static void fake_manual(uint64_t equipment,uint64_t name){assert(equipment==0x19 && name==0x1100);event('M');}
static uint64_t fake_poll(uint64_t bow,uint64_t result,uint64_t flags){
    assert(bow==0x1000 && result==0x1100 && flags==0x1200);event('P');return 0xabcd;
}
static uint64_t fake_request(uint64_t bow,uint64_t name){
    assert(bow==0x1000 && name==(decision>1?decision:0x1100));event('Q');return 0xabcd;
}
static int fake_stock(uint64_t manager,uint64_t name,int n,int arg3,int arg4){
    assert(manager==0x12345678 && name==decision && n==1 && arg3==0 && arg4==1);event('S');return in_stock;
}
static void fake_remove(uint64_t bullet){assert(bullet==0x19);event('R');}
extern void enter_auto_veneer(void *entry,uint64_t *out);
__asm__(".text\n.p2align 2\n_enter_auto_veneer:\n"
    "stp x29,x30,[sp,#-128]!\n stp x19,x20,[sp,#16]\n stp x21,x22,[sp,#32]\n"
    "stp x23,x24,[sp,#48]\n stp x25,x26,[sp,#64]\n stp x27,x28,[sp,#80]\n str x1,[sp,#96]\n"
    "mov x16,x0\n mov x19,#0x19\n mov x20,#0x20\n mov x21,#0x21\n mov x22,#0x22\n mov x23,#0x23\n"
    "mov x24,#0x24\n mov x25,#0x25\n mov x26,#0x26\n mov x27,#0x27\n mov x28,#0x28\n"
    "mov x0,#0x1000\n mov x1,#0x1100\n mov x2,#0x1200\n blr x16\n"
    "ldr x17,[sp,#96]\n str x0,[x17]\n stp x19,x20,[x17,#8]\n stp x21,x22,[x17,#24]\n"
    "stp x23,x24,[x17,#40]\n stp x25,x26,[x17,#56]\n stp x27,x28,[x17,#72]\n"
    "ldp x19,x20,[sp,#16]\n ldp x21,x22,[sp,#32]\n ldp x23,x24,[sp,#48]\n"
    "ldp x25,x26,[sp,#64]\n ldp x27,x28,[sp,#80]\n ldp x29,x30,[sp],#128\n ret\n");
static void thunk(Module m,uint64_t at,void *fn){
    const uint32_t words[]={0x58000050,0xd61f0200};
    memcpy(m.base+at,words,8);memcpy(m.base+at+8,&fn,8);
}
static void run(Module m,int on,int manual_path,uintptr_t action,int stock,const char *want){
    used=0;events[0]=0;enabled=on;decision=action;in_stock=stock;
    uint64_t out[11]={0};enter_auto_veneer(m.base+AA_STUB+(manual_path?224:0),out);
    assert(!strcmp(events,want) && out[0]==0xabcd);
    const uint64_t preserved[]={0x19,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28};
    for(unsigned i=0;i<10;i++)assert(out[i+1]==preserved[i]);
}
int main(void){
    unsetenv("TOTK_AUTO_ATTACH");unsetenv("TOTK_EXPORT_IOS");
    Module m=fixture();runtime_auto_attach_install(&m,AA_STUB);
    void *fn=(void *)fake_decide;memcpy(m.base+AA_STUB+208,&fn,8);
    fn=(void *)fake_manual;memcpy(m.base+AA_STUB+280,&fn,8);
    static uint64_t stock_manager=0x12345678;fn=&stock_manager;memcpy(m.base+AUTO_ATTACH_STOCK_MANAGER,&fn,8);
    thunk(m,AUTO_ATTACH_POLL_ENTRY,(void *)fake_poll);thunk(m,AUTO_ATTACH_REQUEST_ENTRY,(void *)fake_request);
    thunk(m,AUTO_ATTACH_STOCK_QUERY,(void *)fake_stock);thunk(m,AUTO_ATTACH_REMOVE_ENTRY,(void *)fake_remove);
    sys_icache_invalidate(m.base,m.size);assert(mprotect(m.base,m.size,PROT_READ|PROT_EXEC)==0);
    run(m,0,0,0,1,"P");run(m,0,1,0,1,"Q");run(m,1,0,0,1,"DP");
    run(m,1,0,0x60000100,0,"DSP");run(m,1,0,0x60000100,1,"DSQP");
    run(m,1,0,1,1,"DRP");run(m,1,1,0,1,"MQ");
    munmap(m.base,m.size);puts("PASS: native veneer off, manual, stock failure/success, remove, arguments, return and callee-saved registers");
}
