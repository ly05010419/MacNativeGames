/* Native ARM64 module loader. Guest images and generated metadata stay local. */
#include "runtime.h"
#include "symbol_bind.h"   /* rtld's rule for which definition a symbol reference binds to (relocate) */
#include "crash_log.h"   /* a crash's whole story for the site's crash log */
#include "fefw_ui_lang.h"
#include <TargetConditionals.h>
#include <dlfcn.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <pthread.h>
static void probe_install(uint8_t *main_base, unsigned site_off, size_t patch_end);   /* self-contained guest probe (defined far below) */
#include <sys/stat.h>
#include <unistd.h>
#include <libkern/OSCacheControl.h>
#include <CommonCrypto/CommonDigest.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <mach/mach.h>
#include <mach/thread_act.h>
#include "mach_vm_compat.h"
#include <sys/ucontext.h>
#include "game_data.h"
#include "game_patches.h"
#include "game_version.h"
#include <errno.h>
pthread_key_t runtime_keys[8];
static uint64_t timer_calls, svc_calls;
_Noreturn void runtime_fail(const char *message) { fprintf(stderr,"[totk] FAIL: %s\n",message); mng_fail(1, "exit-fail", "%s", message); }
static void need(bool c,const char *m) { if(!c) runtime_fail(m); }
/* The modules' tables (layout, symbols, relocations, gates) that scripts/prepare_runtime.py derives from the player's
   verified rewrites: runtime-tables.bin in the game data folder (game_data.h), mapped at start. Nothing of them is compiled
   in, so this program can be replaced in an app on its own. Every count and offset is checked before use; each module's
   SHA-256 in the file binds it to its image as before (map_module). */
/* main first, then the subsdk modules the title ships, sdk last: three for TotK and BotW (main, subsdk0, sdk), two for a
   Switch 2 game such as Donkey Kong Bananza (main, sdk). The tables give the count (scripts/prepare_runtime.py). */
#define MAX_MODULES 12
static Module modules[MAX_MODULES];
static unsigned module_count;
#define NM module_count
static uint64_t probe_plt,probe_slot;   /* main's original PLT stub of nn::os::GetSystemTick and its GOT slot (probe) */
#define PROBE_PLT probe_plt
#define PROBE_SLOT probe_slot
typedef struct {char magic[8],version[8];uint32_t nmodule,format;uint64_t probe_plt,probe_slot,strings,strings_size,size;} TablesHeader;
typedef struct {char name[16],digest[72];uint64_t file_size,text_end,ro_off,data_off,patch_off,key_off,init,ctor_flag,init_array,init_size,symbols,relocs,gates;uint32_t nsym,nreloc,ngate,reserved;} TablesModule;
typedef struct {uint64_t value,size;uint32_t name;uint8_t defined,binding,type,reserved;} TablesSymbol;
_Static_assert(sizeof(TablesHeader)==64&&sizeof(TablesModule)==208&&sizeof(TablesSymbol)==24&&sizeof(Reloc)==24&&sizeof(Gate)==24,"runtime-tables.bin layout");
static int gate_order(const void *a,const void *b){uint64_t x=((const Gate *)a)->ret,y=((const Gate *)b)->ret;return (x>y)-(x<y);}
static int tables_range(uint64_t size,uint64_t off,uint64_t count,uint64_t each){return off%8==0&&off<=size&&count<=(size-off)/each;}
static void load_tables(void) {
 char path[4096];runtime_game_data_path("runtime-tables.bin",path,sizeof path);
 int fd=open(path,O_RDONLY);
 if(fd<0){fprintf(stderr,"[totk] %s: %s\n",path,strerror(errno));runtime_fail("game tables missing (build_app.py writes them into the app; update_runtime.py --work adds them to an older app)");}
 struct stat st;need(fstat(fd,&st)==0&&st.st_size>=(off_t)sizeof(TablesHeader)&&st.st_size<(1LL<<30),"game tables size");
 const uint8_t *b=mmap(NULL,(size_t)st.st_size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);need(b!=MAP_FAILED,"map game tables");
 const TablesHeader *h=(const void *)b;uint64_t size=(uint64_t)st.st_size;
 need(!memcmp(h->magic,"TOTKTAB1",8)&&h->format==1&&h->size==size,"game tables format");
 if(strncmp(h->version,TOTK_GAME_DIR,sizeof h->version)){fprintf(stderr,"[totk] game tables are for %.8s, this program for " TOTK_GAME_DIR "\n",h->version);runtime_fail("game tables of another game version");}
 need(h->nmodule>=2&&h->nmodule<=MAX_MODULES&&tables_range(size,sizeof *h,h->nmodule,sizeof(TablesModule))&&h->strings_size>0&&tables_range(size,h->strings,h->strings_size,1)&&!b[h->strings+h->strings_size-1],"game tables layout");
 const char *strings=(const char *)b+h->strings;module_count=h->nmodule;
 for(unsigned i=0;i<NM;i++){
  char want[16];if(i==0)strcpy(want,"main");else if(i==NM-1)strcpy(want,"sdk");else snprintf(want,sizeof want,"subsdk%u",i-1);
  const TablesModule *t=(const TablesModule *)(b+sizeof *h)+i;Module *m=&modules[i];
  need(!t->name[sizeof t->name-1]&&!strcmp(t->name,want)&&strnlen(t->digest,sizeof t->digest)==64,"game tables module");
  need(tables_range(size,t->symbols,t->nsym,sizeof(TablesSymbol))&&tables_range(size,t->relocs,t->nreloc,sizeof(Reloc))&&tables_range(size,t->gates,t->ngate,sizeof(Gate)),"game tables bounds");
  *m=(Module){.name=t->name,.digest=t->digest,.file_size=t->file_size,.text_end=t->text_end,.ro_off=t->ro_off,.data_off=t->data_off,.patch_off=t->patch_off,.key_off=t->key_off,
   .init=t->init,.ctor_flag=t->ctor_flag,.init_array=t->init_array,.init_size=t->init_size,.nsym=t->nsym,.relocs=(const Reloc *)(b+t->relocs),.nreloc=t->nreloc,
   .gates=(const Gate *)(b+t->gates),.ngate=t->ngate};
  Symbol *symbols=calloc(t->nsym?t->nsym:1,sizeof *symbols);need(symbols!=NULL,"game tables memory");
  const TablesSymbol *ts=(const TablesSymbol *)(b+t->symbols);
  for(unsigned k=0;k<t->nsym;k++){need(ts[k].name<h->strings_size,"game tables symbol name");
   symbols[k]=(Symbol){.name=strings+ts[k].name,.value=ts[k].value,.size=ts[k].size,.defined=ts[k].defined,.binding=ts[k].binding,.type=ts[k].type};}
  m->symbols=symbols;
  /* runtime_dispatch finds a gate by binary search: sorted here too, so tables written before prepare_runtime.py sorted them work. */
  Gate *gates=malloc((t->ngate?t->ngate:1)*sizeof *gates);need(gates!=NULL,"game tables memory");
  memcpy(gates,b+t->gates,t->ngate*sizeof *gates);qsort(gates,t->ngate,sizeof *gates,gate_order);
  for(unsigned k=1;k<t->ngate;k++)need(gates[k].ret>gates[k-1].ret,"game tables: two gates with one return address");
  m->gates=gates;
 }
 probe_plt=h->probe_plt;probe_slot=h->probe_slot;
 fprintf(stderr,"[totk] game tables %s: %u modules,",path,NM);
 for(unsigned i=0;i<NM;i++)fprintf(stderr," %s %u",modules[i].name,modules[i].nreloc);
 fprintf(stderr," relocations\n");
}
static size_t page_up(size_t x) { return (x+0x3fff)&~(size_t)0x3fff; }
static unsigned hash_name(const char *s) { unsigned h=2166136261u; for(;*s;s++)h=(h^(uint8_t)*s)*16777619u;return h; }
static void make_hash(Module *m) {
 unsigned cap=16;while(cap<m->nsym*2)cap<<=1;
 m->hash=calloc(cap,sizeof(unsigned));need(m->hash!=NULL,"symbol hash allocation");m->hash_mask=cap-1;
 /* the lookup by name (runtime_symbol, rtld's lookup_global_auto) finds definitions that are not LOCAL */
 for(unsigned i=1;i<m->nsym;i++)if(m->symbols[i].defined&&m->symbols[i].binding) {
  const char *s=m->symbols[i].name;unsigned p=hash_name(s)&m->hash_mask;
  while(m->hash[p]&&strcmp(s,m->symbols[m->hash[p]].name))p=(p+1)&m->hash_mask;
  if(!m->hash[p])m->hash[p]=i;
 }
}
static void *module_symbol(Module *m,const char *name) {
 unsigned p=hash_name(name)&m->hash_mask;
 while(m->hash[p]) {
  const Symbol *s=&m->symbols[m->hash[p]];
  if(!strcmp(name,s->name))return s->value<m->key_off?m->base+s->value:NULL;
  p=(p+1)&m->hash_mask;
 }
 return NULL;
}
void *runtime_symbol(const char *name) {
 for(unsigned i=0;i<NM;i++){void *p=module_symbol(&modules[i],name);if(p)return p;}
 return NULL;
}
uint8_t *runtime_module_base(const char *name){for(unsigned i=0;i<NM;i++)if(!strcmp(modules[i].name,name))return modules[i].base;return NULL;}
/* Is pc in a module's original code (not in the patch area, where rewritten windows and gates are)? Called from a signal
   handler (threads.c, asynchronous preemption, both games): only reads the module table. */
int runtime_guest_code_pc(uint64_t pc){for(unsigned i=0;i<NM;i++){uint64_t b=(uintptr_t)modules[i].base;if(b&&pc>=b&&pc-b<modules[i].text_end)return 1;}return 0;}
/* RELRO in newer SDKs protects relocated data after linking. Keep permissions at
 * the guest's 4 KiB granularity. A Darwin 16 KiB page receives the union of its
 * four guest permissions, so protecting an edge never removes access from an
 * adjacent writable object. Whole interior pages are actually made read-only. */
static pthread_mutex_t module_permission_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned char *module_permissions[MAX_MODULES];
static unsigned module_page_permission(unsigned i,uint64_t off){
 Module *m=&modules[i];
 if(off<m->data_off)return off<page_up(m->text_end)?5:1;
 if(off>=m->key_off)return off>=m->patch_off?5:1;
 return module_permissions[i]?module_permissions[i][(off-m->data_off)/4096]:3;
}
uint64_t runtime_module_permission(uint64_t address,uint64_t size,unsigned permission){
 if(address&4095)return 0xcc01;
 if(!size||(size&4095))return 0xca01;
 if(permission!=0&&permission!=1&&permission!=3)return 0xd801;
 for(unsigned i=0;i<NM;i++){
  Module *m=&modules[i];uint64_t base=(uintptr_t)m->base;
  if(address<base||address-base<m->data_off||address-base>=m->key_off||size>m->key_off-(address-base))continue;
  uint64_t off=address-base;
  pthread_mutex_lock(&module_permission_lock);
  if(!module_permissions[i]){size_t count=(m->key_off-m->data_off+4095)/4096;module_permissions[i]=malloc(count);need(module_permissions[i]!=NULL,"module permission table");memset(module_permissions[i],3,count);}
  for(uint64_t p=0;p<size/4096;p++)if(module_permissions[i][(off-m->data_off)/4096+p]&16){pthread_mutex_unlock(&module_permission_lock);return 0xd401;}
  memset(module_permissions[i]+(off-m->data_off)/4096,permission,size/4096);
  uint64_t lo=off&~0x3fffULL,hi=page_up(off+size);
  for(uint64_t page=lo;page<hi;page+=0x4000){
   unsigned combined=0;for(unsigned p=0;p<4;p++)combined|=module_page_permission(i,page+p*4096);
   int prot=(combined&1?PROT_READ:0)|(combined&2?PROT_WRITE:0);
   need(!(combined&4),"module permission overlaps executable page");
   need(mprotect(m->base+page,0x4000,prot)==0,"module data permission");
  }
  pthread_mutex_unlock(&module_permission_lock);
  fprintf(stderr,"[totk] %s data permission +%#llx size=%#llx perm=%u\n",m->name,(unsigned long long)off,(unsigned long long)size,permission);
  return 0;
 }
 return 0xd401;
}
uint64_t runtime_module_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute){
 if(address&4095)return 0xcc01;
 if(!size||(size&4095))return 0xca01;
 /* The only module attribute used by the SDK is the irreversible RELRO lock. */
 if(mask!=16||attribute!=16)return 0xd801;
 for(unsigned i=0;i<NM;i++){
  Module *m=&modules[i];uint64_t start=(uintptr_t)m->base;
  if(address<start||address-start<m->data_off||address-start>=m->key_off||size>m->key_off-(address-start))continue;
  pthread_mutex_lock(&module_permission_lock);
  if(!module_permissions[i]){size_t count=(m->key_off-m->data_off+4095)/4096;module_permissions[i]=malloc(count);need(module_permissions[i]!=NULL,"module attribute table");memset(module_permissions[i],3,count);}
  size_t first=(address-start-m->data_off)/4096;
  for(uint64_t p=0;p<size/4096;p++)module_permissions[i][first+p]|=16;
  pthread_mutex_unlock(&module_permission_lock);return 0;
 }
 return 0xd401;
}
int runtime_module_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute){
 for(unsigned i=0;i<NM;i++){
  Module *m=&modules[i];uint64_t start=(uintptr_t)m->base;
  if(address<start||address-start>=m->key_off)continue;
  uint64_t off=(address-start)&~4095ULL,lo=off,hi=off+4096;
  pthread_mutex_lock(&module_permission_lock);
  unsigned perm=module_page_permission(i,off);int data=off>=m->data_off;
  uint64_t limit=data?m->data_off:0,end=data?m->key_off:m->data_off;
  while(lo>limit&&module_page_permission(i,lo-4096)==perm)lo-=4096;
  while(hi<end&&module_page_permission(i,hi)==perm)hi+=4096;
  pthread_mutex_unlock(&module_permission_lock);
  *base=start+lo;*size=hi-lo;*state=data?4:3;*permission=perm&7;*attribute=perm&16;return 1;
 }
 return 0;
}
void runtime_describe_address(uint64_t a,char *out,size_t n){for(unsigned i=0;i<NM;i++)if(a>=(uintptr_t)modules[i].base&&a<(uintptr_t)modules[i].base+modules[i].size){snprintf(out,n,"%s+0x%llx",modules[i].name,(unsigned long long)(a-(uintptr_t)modules[i].base));return;}Dl_info di;if(dladdr((void *)(uintptr_t)a,&di)&&di.dli_sname){snprintf(out,n,"%s+0x%llx",di.dli_sname,(unsigned long long)(a-(uintptr_t)di.dli_saddr));return;}snprintf(out,n,"0x%llx",(unsigned long long)a);}
/* Guest frame-pointer chain. Guest threads run on guest stacks (not the host pthread stack), so frames are read with
   mach_vm_read_overwrite (a bad pointer ends the walk instead of faulting); the chain must grow upwards. */
/* The guest caller of the current host (HLE) function: _runtime_hle_switch records the guest x29/x30 at the call
   site in its frame, so walking the host frame chain until a saved x30 lands inside a guest module recovers both. */
int runtime_guest_caller(uint64_t *fp_out,uint64_t *lr_out) {
 uint64_t *fp=(uint64_t *)__builtin_frame_address(0);
 for(unsigned n=0;n<8&&fp;n++) {
  uint64_t *next=(uint64_t *)fp[0],lr=fp[1];
  for(unsigned i=0;i<NM;i++)
   if(lr>=(uintptr_t)modules[i].base&&lr<(uintptr_t)modules[i].base+modules[i].size) {
    *fp_out=fp[0];*lr_out=fp[1];return 1;
   }
  if(!next||next<=fp||(uintptr_t)next-(uintptr_t)fp>(1u<<20))break;
  fp=next;
 }
 return 0;
}

/* ---- one-shot guest probe (stub in runtime/hle_stack.S) ------------------- */
uint64_t runtime_probe_target;
void runtime_trace_guest(uint64_t fp,uint64_t lr) {
 for(unsigned n=0;n<16;n++) {
  for(unsigned i=0;i<NM;i++)if(lr>=(uintptr_t)modules[i].base&&lr<(uintptr_t)modules[i].base+modules[i].size)fprintf(stderr,"[totk] caller %s+0x%llx\n",modules[i].name,(unsigned long long)(lr-(uintptr_t)modules[i].base));
  if(!fp||fp%8)break;uint64_t f[2];mach_vm_size_t got=0;
  if(mach_vm_read_overwrite(mach_task_self(),fp,16,(uintptr_t)f,&got)!=KERN_SUCCESS||got!=16)break;
  lr=f[1];if(f[0]<=fp||f[0]-fp>(64u<<20))break;fp=f[0];
 }
}


/* TOTK_PATCH_AT=<off>:<hex>[,...] — write 32-bit words into main's text (COW), for experiments. off is relative to main. */
static void runtime_patch_words(uint8_t *base,const char *spec)
{
 char cur[128]; const char *q=spec;
 while(*q){
  const char *e=strchr(q,','); size_t n=e?(size_t)(e-q):strlen(q); if(n>=sizeof cur)n=sizeof cur-1;
  memcpy(cur,q,n); cur[n]=0; q=e?e+1:q+n;
  char *c=strchr(cur,':'); if(!c)continue; *c=0;
  uint64_t off=strtoull(cur,NULL,0); uint32_t w=(uint32_t)strtoul(c+1,NULL,0);
  uintptr_t site=(uintptr_t)(base+off), page=site&~(uintptr_t)0x3fff;
  kern_return_t kr=vm_protect(mach_task_self(),(vm_address_t)page,0x4000,false,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY);
  if(kr!=KERN_SUCCESS){fprintf(stderr,"[patch] vm_protect %d at %#llx\n",kr,(unsigned long long)site);continue;}
  *(uint32_t*)site=w; sys_icache_invalidate((void*)site,4);
  mprotect((void*)page,0x4000,PROT_READ|PROT_EXEC);
  fprintf(stderr,"[patch] %#llx = %#x\n",(unsigned long long)site,w);
 }
}
__attribute__((used,visibility("default"))) void runtime_probe_report(uint64_t *slots)
{
 static _Atomic int done;
 if (atomic_exchange(&done,1)) return;
 fprintf(stderr,"[probe] x0=%#llx x1=%#llx x2=%#llx x3=%#llx x4=%#llx\n",
  (unsigned long long)slots[6],(unsigned long long)slots[7],(unsigned long long)slots[4],
  (unsigned long long)slots[5],(unsigned long long)slots[2]);
 uint64_t a=slots[6],b=slots[4];
 if(a>0x1000&&!(a&7)){const uint64_t*w=(const uint64_t*)a;
  fprintf(stderr,"[probe]  [x0]=%#llx [x0+8]=%#llx [x0+0x10]=%#llx\n",(unsigned long long)w[0],(unsigned long long)w[1],(unsigned long long)w[2]);}
 if(b>0x1000&&!(b&7)){const uint32_t*d=(const uint32_t*)b;
  fprintf(stderr,"[probe]  [x2+0]=%#x [x2+8]=%#llx [x2+0x16a18]=%#x\n",d[0],
   (unsigned long long)((const uint64_t*)b)[1],d[0x16a18/4]);}
}
extern void runtime_probe_stub(void);
static void runtime_probe_install(uint64_t site,uint64_t target)
{
 runtime_probe_target=target;
 uintptr_t page=(uintptr_t)site&~(uintptr_t)0x3fff;
 kern_return_t kr=vm_protect(mach_task_self(),(vm_address_t)page,0x4000,false,
  VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY);
 if(kr!=KERN_SUCCESS){fprintf(stderr,"[probe] vm_protect copy %d\n",kr);return;}
 int64_t delta=((int64_t)(uintptr_t)runtime_probe_stub-(int64_t)site)>>2;
 if(delta<-(1<<25)||delta>=(1<<25)){fprintf(stderr,"[probe] site too far\n");return;}
 *(uint32_t*)(uintptr_t)site=0x94000000u|((uint32_t)delta&0x03ffffffu);
 sys_icache_invalidate((void*)site,4);
 mprotect((void *)page,0x4000,PROT_READ|PROT_EXEC);
 fprintf(stderr,"[probe] installed site=%#llx target=%#llx\n",(unsigned long long)site,(unsigned long long)target);
}
static void *required(const char *name) { void *p=runtime_symbol(name);if(!p){fprintf(stderr,"missing %s\n",name);runtime_fail("required symbol");}return p; }
#if TARGET_OS_IPHONE
/* iOS: code written into memory at run time cannot execute, so ios/tools/gen_embed.py compiles each rewritten image into
   this executable: the text (with the game patches already applied on the Mac, TOTK_EXPORT_IOS) and the patch area go
   into the r-x segment __TOTKX, everything between them (rodata, data, bss, key page) into the rw segment __TOTK<name>W.
   Here one contiguous range is reserved and the three parts are vm_remap'ed back to their original relative offsets:
   code pages shared with the signed executable (copy=FALSE, r-x), the data part copy-on-write. Main's extra private
   page after the image (real-time frame step) stays plain zero-filled memory from the reservation. */
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include "ios_embed.h"
static void remap_at(Module *m,uintptr_t to,const void *from,size_t size,boolean_t copy,vm_prot_t need_prot) {
 mach_vm_address_t a=to;vm_prot_t cur=0,max=0;
 kern_return_t kr=mach_vm_remap(mach_task_self(),&a,size,0,VM_FLAGS_FIXED|VM_FLAGS_OVERWRITE,mach_task_self(),(uintptr_t)from,copy,&cur,&max,VM_INHERIT_NONE);
 if(kr!=KERN_SUCCESS||a!=to){fprintf(stderr,"[totk] %s vm_remap %p -> %#lx (%#zx bytes) failed: %d\n",m->name,from,(unsigned long)to,size,kr);runtime_fail("remap embedded module");}
 need((cur&need_prot)==need_prot,"embedded module permissions after remap");
}
static void digest_hex(const void *p,size_t n,char hex[65]){unsigned char d[32];CC_SHA256(p,(CC_LONG)n,d);for(unsigned i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",d[i]);}
static void map_module(Module *m,const char *dir) {
 (void)dir;
 const IosEmbed *e=NULL;for(unsigned i=0;i<sizeof(ios_embed)/sizeof(*ios_embed);i++)if(!strcmp(ios_embed[i].name,m->name))e=&ios_embed[i];
 need(e!=NULL,"module missing from ios_embed.h");
 char sx0[17],sx1[17],sw[17];snprintf(sx0,sizeof sx0,"__%sx0",m->name);snprintf(sx1,sizeof sx1,"__%sx1",m->name);snprintf(sw,sizeof sw,"__TOTK%sW",m->name);
 unsigned long z0=0,zw=0,z1=0;
 const uint8_t *x0=getsectiondata(&_mh_execute_header,"__TOTKX",sx0,&z0),*w=getsectiondata(&_mh_execute_header,sw,"__img",&zw),*x1=getsectiondata(&_mh_execute_header,"__TOTKX",sx1,&z1);
 need(x0&&w&&x1,"embedded module sections missing");
 need(z0==page_up(m->text_end)&&z0+zw==m->patch_off&&m->patch_off+z1==page_up(m->file_size),"embedded module layout");
 need(!((uintptr_t)x0&0x3fff)&&!((uintptr_t)w&0x3fff)&&!((uintptr_t)x1&0x3fff),"embedded sections not 16 KiB aligned");
 char hex[65];
 digest_hex(x0,z0,hex);need(!strcmp(hex,e->x0),"embedded text SHA256 differs from the exported patched text");
 digest_hex(w,zw,hex);need(!strcmp(hex,e->w),"embedded data SHA256 differs from verified rewrite");
 digest_hex(x1,z1,hex);need(!strcmp(hex,e->x1),"embedded patch area SHA256 differs from verified rewrite");
 m->size=page_up(m->file_size)+(!strcmp(m->name,"main")?0x4000:0);
 mach_vm_address_t base=0;need(mach_vm_allocate(mach_task_self(),&base,m->size,VM_FLAGS_ANYWHERE)==KERN_SUCCESS,"reserve module range");
 remap_at(m,base,x0,z0,FALSE,VM_PROT_READ|VM_PROT_EXECUTE);
 remap_at(m,base+z0,w,zw,TRUE,VM_PROT_READ|VM_PROT_WRITE);
 remap_at(m,base+m->patch_off,x1,z1,FALSE,VM_PROT_READ|VM_PROT_EXECUTE);
 m->base=(uint8_t *)(uintptr_t)base;
 need(m->key_off%0x4000==0&&m->key_off+0x4000<=m->patch_off&&m->patch_off<m->size,"key and patch layout");
 uint64_t *key=(void *)(m->base+m->key_off);
 for(unsigned i=0;i<8;i++)key[i]=runtime_keys[i]*8;
 make_hash(m);
 fprintf(stderr,"[totk] mapped embedded %s at %p size=%zu symbols=%u\n",m->name,m->base,m->size,m->nsym);
}
#else
static void map_module(Module *m,const char *dir) {
 char path[4096];need(snprintf(path,sizeof(path),"%s/%s.patched.bin",dir,m->name)<(int)sizeof(path),"image path");
 FILE *f=fopen(path,"rb");need(f!=NULL,"open patched module");
 struct stat st;need(fstat(fileno(f),&st)==0&&(size_t)st.st_size==m->file_size,"patched module size");
 /* The main module gets one private, writable page after its rewritten image. The
    real-time frame-step patch reads its two floats from this page via ADRP. */
 m->size=page_up(m->file_size)+(!strcmp(m->name,"main")?0x4000:0);
 m->base=mmap(NULL,m->size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 need(m->base!=MAP_FAILED,"map module");need(fread(m->base,1,m->file_size,f)==m->file_size,"read image");fclose(f);
 unsigned char digest[32];CC_SHA256(m->base,(CC_LONG)m->file_size,digest);char hex[65];
 for(unsigned i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",digest[i]);
 need(!strcmp(hex,m->digest),"image SHA256 differs from verified rewrite");
 need(m->key_off%0x4000==0&&m->key_off+0x4000<=m->patch_off&&m->patch_off<m->size,"key and patch layout");
 uint64_t *key=(void *)(m->base+m->key_off);
 for(unsigned i=0;i<8;i++)key[i]=runtime_keys[i]*8;
 make_hash(m);
 fprintf(stderr,"[totk] mapped %s at %p size=%zu symbols=%u\n",m->name,(void *)m->base,m->size,m->nsym);
}
/* TOTK_EXPORT_IOS=<dir>: after the game patches, write each module's text [0, page_up(TEXT_END)) and patch area
   [PATCH_OFF, page_up(file size)) for ios/tools/gen_embed.py (Breath of the Wild's exclusive-acquire patch also changes the
   rewriter's patch area; Tears of the Kingdom's leave it as it is). Relocations never reach either (they start at
   DATA_OFF, below PATCH_OFF), so the exported bytes differ from the verified image only at the patch sites; the counts
   are printed. */
static void export_ios_text(const char *rewritten,const char *out) {
 for(unsigned i=0;i<NM;i++){Module *m=&modules[i];char path[4096];size_t n=page_up(m->text_end);
  need(snprintf(path,sizeof path,"%s/%s.patched.bin",rewritten,m->name)<(int)sizeof path,"image path");
  FILE *f=fopen(path,"rb");need(f!=NULL,"open patched module");uint8_t *orig=malloc(n);need(orig&&fread(orig,1,n,f)==n,"read original text");fclose(f);
  unsigned diff=0;for(size_t k=0;k<n;k+=4)if(memcmp(orig+k,m->base+k,4))diff++;free(orig);
  need(snprintf(path,sizeof path,"%s/%s.x0.bin",out,m->name)<(int)sizeof path,"export path");
  f=fopen(path,"wb");need(f&&fwrite(m->base,1,n,f)==n&&fclose(f)==0,"write exported text");
  size_t p0=m->patch_off,p1=page_up(m->file_size);need(p0<=p1&&p1<=m->size,"patch area layout");
  need(snprintf(path,sizeof path,"%s/%s.patched.bin",rewritten,m->name)<(int)sizeof path,"image path");
  f=fopen(path,"rb");need(f!=NULL,"open patched module");uint8_t *img=calloc(1,p1-p0);need(img!=NULL,"patch area buffer");
  need(fseek(f,(long)p0,SEEK_SET)==0,"seek patch area");size_t got=fread(img,1,m->file_size-p0,f);fclose(f);need(got==m->file_size-p0,"read patch area");
  unsigned pdiff=0;for(size_t k=0;k<p1-p0;k+=4)if(memcmp(img+k,m->base+p0+k,4))pdiff++;free(img);
  need(snprintf(path,sizeof path,"%s/%s.x1.bin",out,m->name)<(int)sizeof path,"export path");
  f=fopen(path,"wb");need(f&&fwrite(m->base+p0,1,p1-p0,f)==p1-p0&&fclose(f)==0,"write exported patch area");
  printf("%s text_bytes=%zu patched_words=%u patch_area_bytes=%zu patched_words=%u\n",m->name,n,diff,p1-p0,pdiff);}
}
#endif
static void relocate(Module *m) {
 const uint8_t *dynsym=symbol_table_of(m->base,m->key_off,m->data_off,m->nsym);
 need(dynsym!=NULL,"module dynamic symbol table (MOD0, DT_SYMTAB)");
 for(unsigned i=0;i<m->nreloc;i++) {
  const Reloc *r=&m->relocs[i];
  need(r->where>=m->data_off&&r->where+8<=m->key_off&&r->symbol<m->nsym,"relocation bounds");
  uintptr_t v;
  if(r->kind==1027) { need(r->addend>=0&&(uint64_t)r->addend<m->key_off,"relative addend");v=(uintptr_t)m->base+r->addend;m->relative++; }
  else {
   need(r->kind==257||r->kind==1025||r->kind==1026,"relocation kind");
   const Symbol *s=&m->symbols[r->symbol];void *p=r->kind==1026?runtime_observer(s->name):NULL;
   int obs=!!p;if(!p)p=runtime_override(s->name);
   int ovr=!!p;if(p)p=runtime_hle_wrap_named(p,s->name);   /* host replacements run on the thread's host stack */
   if(!p) {   /* symbol_bind.h: default visibility binds the first definition in load order, as rtld does */
    uint64_t value;unsigned visibility=symbol_visibility(dynsym,r->symbol,&value);
    need(value==s->value,"module dynamic symbol table differs from the game tables");
    void *own=s->defined&&s->value<m->key_off?m->base+s->value:NULL;
    p=symbol_bind(s->defined,s->binding,visibility,own,runtime_symbol,s->name);
    if(p&&s->defined&&p!=own){if(!m->interposed)m->first_interposed=s->name;m->interposed++;}
   }
   int sym=!!p;if(getenv("TOTK_SYM_DEBUG")&&(strstr(s->name,"VideoDecoder")||strstr(s->name,"BuiltInFont")||strstr(s->name,"ScalableFontEngine")))
    fprintf(stderr,"[symdebug] %s %s -> %p obs=%d ovr=%d sym=%d\n",m->name,s->name,p,obs,ovr,sym);
   if(!p&&s->binding!=2){fprintf(stderr,"%s unresolved %s\n",m->name,s->name);runtime_fail("strong import unresolved");}
   if(!p)m->weak++;
   if(p&&!s->defined)m->cross++;
   v=(uintptr_t)p+(r->kind==1026?0:r->addend);m->symbolic++;
  }
  memcpy(m->base+r->where,&v,8);
 }
}
static void verify_identity(int negative) {
 unsigned checked=0;void *original=required("nnMain");
 for(unsigned i=0;i<NM;i++)for(unsigned j=0;j<modules[i].nreloc;j++) {
  Module *m=&modules[i];const Reloc *r=&m->relocs[j];
  if(r->kind==1027||r->kind==1026||strcmp(m->symbols[r->symbol].name,"nnMain"))continue;
  uintptr_t actual;memcpy(&actual,m->base+r->where,8);
  if(negative){actual=(uintptr_t)runtime_observer("nnMain");memcpy(m->base+r->where,&actual,8);}
  need(actual==(uintptr_t)original,"guest nnMain address identity changed");checked++;
 }
 need(checked>0,"nnMain identity reference missing");
}
static void seal(Module *m) {
 size_t rx=page_up(m->text_end),ro_end=m->data_off&~(size_t)0x3fff;
 need(rx<=ro_end,"text/data overlap");
#if TARGET_OS_IPHONE
 if(ro_end>rx)need(mprotect(m->base+rx,ro_end-rx,PROT_READ)==0,"rodata R");   /* code parts are already r-x shared pages */
 need(mprotect(m->base+m->key_off,0x4000,PROT_READ)==0,"key page R");
 return;
#endif
 need(mprotect(m->base,rx,PROT_READ|PROT_EXEC)==0,"text RX");
 if(ro_end>rx)need(mprotect(m->base+rx,ro_end-rx,PROT_READ)==0,"rodata R");
 need(mprotect(m->base+m->key_off,0x4000,PROT_READ)==0,"key page R");
 size_t patch_end=page_up(m->file_size);
 need(mprotect(m->base+m->patch_off,patch_end-m->patch_off,PROT_READ|PROT_EXEC)==0,"patch RX");
 sys_icache_invalidate(m->base,rx);sys_icache_invalidate(m->base+m->patch_off,patch_end-m->patch_off);
}
static void check_permissions(Module *m) {
 mach_vm_address_t a=(uintptr_t)m->base,end=a+m->size;
 while(a<end) {
  mach_vm_size_t size=0;vm_region_basic_info_data_64_t info;mach_msg_type_number_t count=VM_REGION_BASIC_INFO_COUNT_64;mach_port_t obj=0;
  mach_vm_address_t requested=a;
  need(mach_vm_region(mach_task_self(),&a,&size,VM_REGION_BASIC_INFO_64,(vm_region_info_t)&info,&count,&obj)==KERN_SUCCESS&&a==requested&&size>0,"mapped region query");
  if(obj)mach_port_deallocate(mach_task_self(),obj);
  uint64_t off=a-(uintptr_t)m->base;
  vm_prot_t expected=off>=page_up(m->file_size)?(VM_PROT_READ|VM_PROT_WRITE):
   (off<page_up(m->text_end)||off>=m->patch_off)?(VM_PROT_READ|VM_PROT_EXECUTE):
   ((off>=page_up(m->text_end)&&off<(m->data_off&~0x3fffULL))||off==m->key_off)?VM_PROT_READ:(VM_PROT_READ|VM_PROT_WRITE);
  need(info.protection==expected,"module permission mismatch");a+=size;
 }
}
typedef struct {void *tls,*tlr,*dummy,*signal_stack;} ThreadEnvironment;
static pthread_key_t environment_key;
#define SIGNAL_STACK_SIZE (256u<<10)
static void environment_destroy(void *p) {
 ThreadEnvironment *e=p;if(!e)return;
 if(e->signal_stack){stack_t off={.ss_flags=SS_DISABLE};sigaltstack(&off,NULL);free(e->signal_stack);}
 free(e->dummy);free(e->tlr);free(e->tls);free(e);
}
void runtime_thread_init(void) {
 need(!pthread_getspecific(environment_key),"duplicate guest thread environment");
 ThreadEnvironment *e=calloc(1,sizeof(*e));need(e!=NULL,"thread environment");
 e->tls=calloc(1,8192);e->tlr=calloc(1,0x200);e->dummy=calloc(1,0x400);
 need(e->tls&&e->tlr&&e->dummy,"thread environment allocation");
 /* Faults and emulated instructions are handled off the guest stack, which can be as small as 4 KiB. */
 e->signal_stack=malloc(SIGNAL_STACK_SIZE);need(e->signal_stack!=NULL,"signal stack allocation");
 stack_t ss={.ss_sp=e->signal_stack,.ss_size=SIGNAL_STACK_SIZE,.ss_flags=0};need(sigaltstack(&ss,NULL)==0,"install signal stack");memcpy((uint8_t *)e->tlr+0x1f8,&e->dummy,8);
 need(pthread_setspecific(environment_key,e)==0&&pthread_setspecific(runtime_keys[0],NULL)==0,"thread ownership");
 need(pthread_setspecific(runtime_keys[1],e->tls)==0&&pthread_setspecific(runtime_keys[2],e->tlr)==0&&pthread_setspecific(runtime_keys[3],(void *)runtime_gate)==0,"thread slots");
 /* Horizon's kernel maintains TLR+0x110 as CurrentThreadHandle (thr_t.handle, never 0: 0 is an unlocked mutex).
    Prime it with a unique non-zero fallback until threads.c assigns the real kernel handle via guest_thread_set_handle. */
 static _Atomic uint32_t guest_tid=1;
 *(volatile uint32_t *)((char *)e->tlr+0x110)=atomic_fetch_add(&guest_tid,1);
 uintptr_t tp;__asm__ volatile("mrs %0,tpidrro_el0":"=r"(tp));
 need((tp&7)==0,"unaligned raw Darwin TSD incompatible with patches");
 for(unsigned i=0;i<4;i++){void *raw;memcpy(&raw,(void *)(tp+runtime_keys[i]*8),8);need(raw==pthread_getspecific(runtime_keys[i]),"Darwin TSD layout");}
}
void guest_thread_set_handle(uint32_t handle) {
 void *tlr = pthread_getspecific(runtime_keys[2]);
 if (tlr && handle) *(volatile uint32_t *)((char *)tlr + 0x110) = handle;
}
static void thread_cleanup(void) {
 ThreadEnvironment *e=pthread_getspecific(environment_key);pthread_setspecific(environment_key,NULL);
 for(unsigned i=0;i<4;i++)pthread_setspecific(runtime_keys[i],NULL);environment_destroy(e);
}
uint64_t runtime_now_ns(void) {mach_timebase_info_data_t tb;mach_timebase_info(&tb);return (uint64_t)((__uint128_t)mach_absolute_time()*tb.numer/tb.denom);}
/* The system counter (cntpct / cntvct) at the rate the game's SDK converts it with: the Switch's 19.2 MHz, or the Switch 2's
   31.25 MHz (32 ns a tick; its nn::os::GetSystemTickFrequency answers 0x1dcd650). At 19.2 MHz a Switch 2 game measured every
   span 1.63 times too short and its frame-rate controller held 20 fps: seedds/nxnative c4b0618c (MIT). */
#ifdef GAME_NS2
#define GUEST_TICKS(ns) ((ns)/32)
#else
#define GUEST_TICKS(ns) ((ns)*12/625)
#endif
void runtime_dispatch(uint64_t ret,uint64_t *regs) {
 for(unsigned i=0;i<NM;i++) {
  uintptr_t b=(uintptr_t)modules[i].base;if(!b||ret<b)continue;
  unsigned lo=0,hi=modules[i].ngate;   // gates sorted by return address (prepare_runtime.py)
  while(lo<hi){unsigned m=(lo+hi)/2;if(b+modules[i].gates[m].ret<ret)lo=m+1;else hi=m;}
  if(lo==modules[i].ngate||b+modules[i].gates[lo].ret!=ret)continue;
  const Gate *g=&modules[i].gates[lo];
  if(g->timer==2){runtime_spin_wait(i,g->original);return;}   // spin wait (patch_nso.py "Spin waits"): no register changes
  if(g->timer){mach_timebase_info_data_t tb;mach_timebase_info(&tb);__uint128_t ns=(__uint128_t)mach_absolute_time()*tb.numer/tb.denom;
   need(g->arg<31&&g->arg!=18,"timer target register");regs[g->arg]=(uint64_t)GUEST_TICKS(ns);__atomic_fetch_add(&timer_calls,1,__ATOMIC_RELAXED);return;}
  __atomic_fetch_add(&svc_calls,1,__ATOMIC_RELAXED);runtime_svc(g->arg,regs,modules[i].name,g->original);return;
 }
 runtime_fail("unknown gate return address");
}
/* Signal diagnostics use only stack buffers + write; no guest continuation. */
__thread sigjmp_buf *runtime_fault_guard;
static void signal_hex(const char *label,uint64_t value) {
 char b[128];size_t n=0;while(*label)b[n++]=*label++;b[n++]='0';b[n++]='x';
 for(int i=15;i>=0;i--)b[n++]="0123456789abcdef"[(value>>(i*4))&15];b[n++]='\n';write(2,b,n);
}
/* CTR_EL0 for 128-byte host cache lines: DminLine=IminLine=5 (32 words), ERG=CWG=5, PIPT I-cache, IDC/DIC clear. */
#define HOST_CTR_EL0 0x8555c005ULL
#ifdef GAME_TOTK   /* TOTK addresses (GAME_ADDR) */
/* #57: the same optional reference as below (object+0x6b0, a holder whose first word is the target) can outlive its
   holder: after long play the freed holder's memory held other data (the low region's base, two floats 1.0), the caller
   at GAME_ADDR(0x15ecb0c) passed that word as the target, and the callee faulted reading the target's id (+0x10). The
   callee takes a null target, but its caller then uses the word again, so the target is treated as absent where it is
   read: the callee's frame is popped (its prologue decoded: frame size and the callee-saved registers it stored), the
   caller resumes at its "no target" branch, and the stale reference is cleared as in the load-time case. Only this exact
   signature is handled: fault at the callee's ldr w8,[x22,#0x10] with x1 == x22 and the address x22+0x10, return address
   right after the caller's bl, and the caller's instructions as expected. */
static int stale_target_reference(int num,siginfo_t *info,ucontext_t *u){
 if((num!=SIGSEGV&&num!=SIGBUS)||!modules[0].base)return 0;
 const uint32_t *site=(const uint32_t *)(uintptr_t)(modules[0].base+GAME_ADDR(0x15ecb0c));   /* ldr x21,[x8] */
 uint64_t pc=u->uc_mcontext->__ss.__pc,*x=u->uc_mcontext->__ss.__x;
 if(site[-2]!=0xf9435a68u||site[0]!=0xf9400115u||(site[1]&0xff00001fu)!=0xb4000015u||(site[6]&0xfc000000u)!=0x94000000u)return 0;   /* ldr x8,[x19,#0x6b0]; ldr x21,[x8]; cbz x21; bl */
 if(u->uc_mcontext->__ss.__lr!=(uintptr_t)(site+7)||*(const uint32_t *)(uintptr_t)pc!=0xb94012c8u||x[1]!=x[22]||(uintptr_t)info->si_addr!=x[22]+0x10)return 0;
 int32_t bl=(int32_t)(site[6]<<6)>>6,skip=(int32_t)((site[1]>>5)<<13)>>13;
 const uint32_t *callee=site+6+bl,*resume=site+1+skip;
 int64_t frame=0;unsigned saved[32]={0};int nsaved=0;uint64_t at[32];
 for(const uint32_t *i=callee;i<callee+12&&(uintptr_t)i<pc;i++){uint32_t w=*i;unsigned rt=w&31,rt2=(w>>10)&31,rn=(w>>5)&31;int64_t imm7=((int64_t)(int32_t)(((w>>15)&0x7f)<<25)>>25)*8;
  if((w&0xffc00000u)==0xa9800000u&&rn==31&&rt==29&&rt2==30&&imm7<0&&!frame){frame=-imm7;saved[nsaved]=29;at[nsaved++]=0;saved[nsaved]=30;at[nsaved++]=8;}   /* stp x29,x30,[sp,#-N]! */
  else if((w&0xffc00000u)==0xa9000000u&&rn==31&&frame&&nsaved<30){saved[nsaved]=rt;at[nsaved++]=(uint64_t)imm7;saved[nsaved]=rt2;at[nsaved++]=(uint64_t)imm7+8;}   /* stp xa,xb,[sp,#o] */
  else if((w&0xffc00000u)==0xf9000000u&&rn==31&&frame&&nsaved<31){saved[nsaved]=rt;at[nsaved++]=((w>>10)&0xfff)*8;}}   /* str xa,[sp,#o] */
 if(!frame||frame>0x100)return 0;
 uint64_t sp=u->uc_mcontext->__ss.__sp,stack[32];mach_vm_size_t got=0;
 if(mach_vm_read_overwrite(mach_task_self(),sp,(mach_vm_size_t)frame,(uintptr_t)stack,&got)!=KERN_SUCCESS||got!=(mach_vm_size_t)frame)return 0;
 for(int i=0;i<nsaved;i++){if(at[i]+8>(uint64_t)frame)return 0;uint64_t v=stack[at[i]/8];
  if(saved[i]==29)u->uc_mcontext->__ss.__fp=v;else if(saved[i]==30)u->uc_mcontext->__ss.__lr=v;else if(saved[i]<29)x[saved[i]]=v;}
 u->uc_mcontext->__ss.__sp=sp+(uint64_t)frame;u->uc_mcontext->__ss.__pc=(uintptr_t)resume;
 uint64_t stale=x[21];uintptr_t field=x[19]+0x6b0;uint64_t holder=0,word=0;   /* the caller's x19 = the object, x21 = the stale word */
 if(mach_vm_read_overwrite(mach_task_self(),field,8,(uintptr_t)&holder,&got)==KERN_SUCCESS&&got==8&&holder&&
    mach_vm_read_overwrite(mach_task_self(),holder,8,(uintptr_t)&word,&got)==KERN_SUCCESS&&got==8&&word==stale)
  __atomic_compare_exchange_n((uint64_t *)field,&holder,0,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
 static const char note[]="[totk] ignored a stale optional target reference (#57)\n";write(2,note,sizeof(note)-1);
 return 1;
}
#endif
static void crash(int num,siginfo_t *info,void *context) {
 ucontext_t *u=context;
#if !TARGET_OS_IPHONE
 if(num==SIGTRAP){extern int runtime_store_trap(void *);if(runtime_store_trap(context))return;}   /* TOTK_STORE_KEEP: capture a register without patching the site */
 if(num==SIGTRAP){extern int runtime_mem_scan_trap(void *);if(runtime_mem_scan_trap(context))return;}   /* mscan watch (diagnostic, runtime/mem_scan.h) */
#endif
#ifdef GAME_BOTW
 if(num==SIGTRAP){extern int botw_jq_hook(void *);if(botw_jq_hook(context))return;}   /* TOTK_JQ_CHECK diagnostics (game_patches_botw.c) */
#endif
#ifdef GAME_TOTK
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE
 if(num==SIGTRAP){extern int runtime_diag_watch_trap(void *);if(runtime_diag_watch_trap(context))return;}   /* #61 frmwatch (diagnostic) */
#endif
 if(stale_target_reference(num,info,u))return;
 /* During save load, this optional game object can contain a tagged invalid
    reference. Treat it as absent, as the following cbz path expects (TOTK). */
 if(num==SIGSEGV&&modules[0].base&&
    u->uc_mcontext->__ss.__pc==(uintptr_t)modules[0].base+GAME_ADDR(0x15ecb0c)&&
    (uintptr_t)info->si_addr==0xffff0000ffffffffULL&&
    u->uc_mcontext->__ss.__x[8]==0xffff0000ffffffffULL){
  uintptr_t field=u->uc_mcontext->__ss.__x[19]+0x6b0;
  uint64_t current=0;mach_vm_size_t got=0;
  if(mach_vm_read_overwrite(mach_task_self(),field,sizeof(current),(uintptr_t)&current,&got)==KERN_SUCCESS&&
     got==sizeof(current)&&current==0xffff0000ffffffffULL){
   uint64_t expected=current;
   if(__atomic_compare_exchange_n((uint64_t *)field,&expected,0,false,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST)){
    static const char note[]="[totk] ignored invalid optional menu reference\n";
    write(2,note,sizeof(note)-1);
    u->uc_mcontext->__ss.__x[8]=0;
    u->uc_mcontext->__ss.__pc-=4;
    return;
   }
  }
 }
#endif
 /* EL0 cache maintenance that Darwin traps but Horizon allows: emulate exactly two encodings (SDK only). */
 if(num==SIGILL){uint32_t insn=*(const uint32_t *)(uintptr_t)u->uc_mcontext->__ss.__pc;unsigned rt=insn&31;
  if((insn&~31u)==0xd53b0020u){if(rt!=31)u->uc_mcontext->__ss.__x[rt]=HOST_CTR_EL0;u->uc_mcontext->__ss.__pc+=4;return;}   /* mrs Xt, CTR_EL0 */
  if((insn&~31u)==0xd50b7e20u){uintptr_t a=rt==31?0:(uintptr_t)u->uc_mcontext->__ss.__x[rt];sys_dcache_flush((void *)(a&~(uintptr_t)127),128);u->uc_mcontext->__ss.__pc+=4;return;}   /* dc civac, Xt */
 }
 /* The graphics layer's write tracking first: a guarded write (WriteTexels) to a page it keeps read-only is its fault to
    resolve, not a lost page (2026-10-29: the guard took it first and dropped a 17 MiB texture's update). */
 if(runtime_gfx_fault(info->si_addr,(u->uc_mcontext->__es.__esr>>6)&1,context))return;
 if((num==SIGBUS||num==SIGSEGV)&&runtime_fault_guard){sigjmp_buf *g=runtime_fault_guard;runtime_fault_guard=NULL;siglongjmp(*g,1);}   /* guarded host access to guest memory (uniform snapshot copies, texture reads, ReadTexels / WriteTexels) */
 uint64_t pc=u->uc_mcontext->__ss.__pc,fp=u->uc_mcontext->__ss.__fp;
 crash_log_begin("signal");signal_hex("[totk] signal=",num);signal_hex("fault=",(uintptr_t)info->si_addr);signal_hex("esr=",u->uc_mcontext->__es.__esr);
 {mach_vm_address_t ra=(uintptr_t)info->si_addr;mach_vm_size_t rs=0;vm_region_basic_info_data_64_t ri;mach_msg_type_number_t rc=VM_REGION_BASIC_INFO_COUNT_64;mach_port_t ro=0;
  if(mach_vm_region(mach_task_self(),&ra,&rs,VM_REGION_BASIC_INFO_64,(vm_region_info_t)&ri,&rc,&ro)==KERN_SUCCESS){signal_hex("region=",ra);signal_hex("region size=",rs);signal_hex("region prot=",(uint64_t)ri.protection|((uint64_t)ri.max_protection<<8));}}signal_hex("pc=",pc);signal_hex("lr=",u->uc_mcontext->__ss.__lr);signal_hex("fp=",fp);
#ifdef GAME_BOTW
 {Dl_info di;for(int k=0;k<2;k++){uint64_t a=k?u->uc_mcontext->__ss.__lr:pc;if(dladdr((void *)(uintptr_t)a,&di)&&di.dli_sname){write(2,k?"lr host ":"pc host ",8);write(2,di.dli_sname,strlen(di.dli_sname));signal_hex(" +",a-(uintptr_t)di.dli_saddr);}}}   /* a fault in a host function: name it */
 /* Diagnostics (TOTK_CRASH_THREADS=1): what every other guest thread was doing at the fault (wait states, last SVC chains,
    and the live pc of the ones running), to see a job running into data another thread is rebuilding. Once per process. */
 {static int dumped;if(getenv("TOTK_CRASH_THREADS")&&!__atomic_fetch_add(&dumped,1,__ATOMIC_SEQ_CST)){extern void runtime_dump_threads(void);runtime_dump_threads();}}
#endif
 for(unsigned i=0;i<NM;i++)if(pc>=(uintptr_t)modules[i].base&&pc<(uintptr_t)modules[i].base+modules[i].size){write(2,modules[i].name,strlen(modules[i].name));signal_hex(" offset=",pc-(uintptr_t)modules[i].base);}
 for(unsigned i=0;i<29;i++)signal_hex("x=",u->uc_mcontext->__ss.__x[i]);signal_hex("sp=",u->uc_mcontext->__ss.__sp);
 for(unsigned depth=0;depth<24&&fp&&!(fp&15);depth++){uint64_t frame[2];mach_vm_size_t got=0;if(mach_vm_read_overwrite(mach_task_self(),fp,16,(uintptr_t)frame,&got)!=KERN_SUCCESS||got!=16)break;signal_hex("frame lr=",frame[1]);for(unsigned i=0;i<NM;i++)if(frame[1]>=(uintptr_t)modules[i].base&&frame[1]<(uintptr_t)modules[i].base+modules[i].size){write(2,modules[i].name,strlen(modules[i].name));signal_hex(" offset=",frame[1]-(uintptr_t)modules[i].base);}if(frame[0]==fp)break;fp=frame[0];   /* host-stack switch: frames may move between stacks */}
 /* TOTK_CRASH_MEM=<reg>[:<signed offset>[:<bytes>]]: dump words at register+offset; TOTK_CRASH_MEM_FOLLOW=k1,k2,...: for each
    listed word index, dump 0x100 bytes at that pointer and the ASCII of every readable pointer inside it (data-structure faults). */
 {const char *e=getenv("TOTK_CRASH_MEM");if(e){unsigned r=(unsigned)strtoul(e,NULL,0);const char *c=strchr(e,':');int64_t off=c?strtoll(c+1,NULL,0):0;const char *c2=c?strchr(c+1,':'):NULL;
  uint64_t len=c2?strtoull(c2+1,NULL,0):0x100;if(len>0x1000)len=0x1000;if(r<29){uint64_t a=u->uc_mcontext->__ss.__x[r]+(uint64_t)off,w[512];mach_vm_size_t got=0;signal_hex("mem at=",a);
  if(mach_vm_read_overwrite(mach_task_self(),a,len,(uintptr_t)w,&got)==KERN_SUCCESS&&got==len){unsigned nw=(unsigned)(len/8);for(unsigned i=0;i<nw;i++){signal_hex("m=",w[i]);}
   const char *f=getenv("TOTK_CRASH_MEM_FOLLOW");while(f&&*f){unsigned k=(unsigned)strtoul(f,NULL,0);uint64_t v[32];if(k<nw&&mach_vm_read_overwrite(mach_task_self(),w[k],sizeof(v),(uintptr_t)v,&got)==KERN_SUCCESS&&got==sizeof(v)){
     signal_hex("follow word=",k);signal_hex("follow at=",w[k]);for(unsigned i=0;i<32;i++){signal_hex("f=",v[i]);
      if(v[i]>=0x100000000ULL&&v[i]<0x800000000000ULL){char t[128];mach_vm_size_t g2=0;if(mach_vm_read_overwrite(mach_task_self(),v[i],120,(uintptr_t)t,&g2)==KERN_SUCCESS&&g2==120){
       unsigned printable=0;for(unsigned j=0;j<120&&t[j];j++)if(t[j]>=0x20&&t[j]<0x7f)printable++;else break;
       if(printable>=3){char b[160];size_t n=0;const char *lab="  str=";while(*lab)b[n++]=*lab++;for(unsigned j=0;j<printable&&j<120;j++)b[n++]=t[j];b[n++]='\n';write(2,b,n);}}}}}
    const char *nx=strchr(f,',');f=nx?nx+1:NULL;}}}}}
 {const char *hw=getenv("TOTK_CRASH_HEAPWALK");if(hw){unsigned r=(unsigned)strtoul(hw,NULL,0);const char *c=strchr(hw,':');int64_t off=c?strtoll(c+1,NULL,0):0;mach_vm_size_t got=0;uint64_t hp=0,hh[32];
  if(r<29&&mach_vm_read_overwrite(mach_task_self(),u->uc_mcontext->__ss.__x[r]+(uint64_t)off,8,(uintptr_t)&hp,&got)==KERN_SUCCESS&&got==8&&mach_vm_read_overwrite(mach_task_self(),hp,sizeof(hh),(uintptr_t)hh,&got)==KERN_SUCCESS&&got==sizeof(hh)){
   uint64_t start=hh[5],size=hh[6];signal_hex("heapwalk heap=",hp);signal_hex("heapwalk start=",start);signal_hex("heapwalk size=",size);
   if(start==hp&&size<0x40000000ULL){uint64_t sentinel=hp+0xc8,p=0;unsigned count=0;   /* sead::ExpHeap use list: OffsetList node at +0xc8, blocks linked by their 16-byte ListNode */
    if(mach_vm_read_overwrite(mach_task_self(),sentinel+8,8,(uintptr_t)&p,&got)!=KERN_SUCCESS)p=0;
    while(p&&p!=sentinel&&count<20000){uint64_t h[4],d0=0;if(mach_vm_read_overwrite(mach_task_self(),p,32,(uintptr_t)h,&got)!=KERN_SUCCESS||got!=32)break;
     mach_vm_read_overwrite(mach_task_self(),p+0x20,8,(uintptr_t)&d0,&got);
     char b[200];size_t n=0;const char *lab="blk off=";while(*lab)b[n++]=*lab++;
     uint64_t vals[4]={p-start,h[3],h[2],d0};const char *labs[4]={""," size="," attr="," data0="};
     for(unsigned k=0;k<4;k++){const char *l=labs[k];while(*l)b[n++]=*l++;b[n++]='0';b[n++]='x';for(int i=15;i>=0;i--)b[n++]="0123456789abcdef"[(vals[k]>>(i*4))&15];}
     b[n++]='\n';write(2,b,n);p=h[1];count++;}}}}}
 /* TOTK_CRASH_HEAPFIND=<reg>: locate the sead::Heap (self pointer at +0x28, size at +0x30) whose range contains the register's
    address by scanning backwards page by page (resource heaps are page-aligned in the alias region), then walk and dump it. */
 {const char *hf=getenv("TOTK_CRASH_HEAPFIND");if(hf){unsigned r=(unsigned)strtoul(hf,NULL,0);mach_vm_size_t got=0;uint64_t a=r<29?u->uc_mcontext->__ss.__x[r]:0,found=0;
  for(uint64_t pg=a&~0xfffULL;pg&&a-pg<(256ULL<<20);pg-=0x1000){uint64_t hh[8];if(mach_vm_read_overwrite(mach_task_self(),pg,sizeof hh,(uintptr_t)hh,&got)!=KERN_SUCCESS||got!=sizeof hh)continue;
   if(hh[5]==pg&&hh[6]>=0x1000&&hh[6]<0x40000000ULL&&a<pg+hh[6]){found=pg;break;}}
  signal_hex("heapfind reg value=",a);signal_hex("heapfind heap=",found);
  if(found){uint64_t hh[32];if(mach_vm_read_overwrite(mach_task_self(),found,sizeof hh,(uintptr_t)hh,&got)==KERN_SUCCESS&&got==sizeof hh){
   char t[128];mach_vm_size_t g2=0;if(hh[4]>=0x100000000ULL&&mach_vm_read_overwrite(mach_task_self(),hh[4],120,(uintptr_t)t,&g2)==KERN_SUCCESS){unsigned pr=0;for(unsigned j=0;j<120&&t[j];j++)if(t[j]>=0x20&&t[j]<0x7f)pr++;else break;char b[160];size_t n=0;const char *lab="heapfind name=";while(*lab)b[n++]=*lab++;for(unsigned j=0;j<pr;j++)b[n++]=t[j];b[n++]='\n';write(2,b,n);}
   signal_hex("heapfind size=",hh[6]);signal_hex("heapfind freelist head=",hh[22]);signal_hex("heapfind free count=",hh[24]&0xffffffff);
   uint64_t sentinel=found+0xc8,p=0;unsigned count=0;if(mach_vm_read_overwrite(mach_task_self(),sentinel+8,8,(uintptr_t)&p,&got)!=KERN_SUCCESS)p=0;
   while(p&&p!=sentinel&&count<20000){uint64_t h[4],d0=0;if(mach_vm_read_overwrite(mach_task_self(),p,32,(uintptr_t)h,&got)!=KERN_SUCCESS||got!=32)break;mach_vm_read_overwrite(mach_task_self(),p+0x20,8,(uintptr_t)&d0,&got);
    char b[200];size_t n=0;const char *lab="blk off=";while(*lab)b[n++]=*lab++;uint64_t vals[4]={p-found,h[3],h[2],d0};const char *labs[4]={""," size="," attr="," data0="};
    for(unsigned k=0;k<4;k++){const char *l=labs[k];while(*l)b[n++]=*l++;b[n++]='0';b[n++]='x';for(int i=15;i>=0;i--)b[n++]="0123456789abcdef"[(vals[k]>>(i*4))&15];}b[n++]='\n';write(2,b,n);p=h[1];count++;}
   const char *dp=getenv("TOTK_CRASH_HEAPDUMP");if(dp){int fd=open(dp,O_WRONLY|O_CREAT|O_TRUNC,0644);if(fd>=0){uint64_t done=0;static char buf2[65536];while(done<hh[6]){uint64_t n=hh[6]-done;if(n>sizeof buf2)n=sizeof buf2;
    if(mach_vm_read_overwrite(mach_task_self(),found+done,n,(uintptr_t)buf2,&got)!=KERN_SUCCESS||got!=n)break;if(write(fd,buf2,(size_t)n)!=(ssize_t)n)break;done+=n;}close(fd);signal_hex("heapdump bytes=",done);}}}}}}
 /* TOTK_CRASH_HEAPDUMP=<path>: also write the walked heap's bytes (same heap as TOTK_CRASH_HEAPWALK) to a file for offline comparison. */
 {const char *hw=getenv("TOTK_CRASH_HEAPWALK"),*dp=getenv("TOTK_CRASH_HEAPDUMP");if(hw&&dp){unsigned r=(unsigned)strtoul(hw,NULL,0);const char *c=strchr(hw,':');int64_t off=c?strtoll(c+1,NULL,0):0;mach_vm_size_t got=0;uint64_t hp=0,hh[8];
  if(r<29&&mach_vm_read_overwrite(mach_task_self(),u->uc_mcontext->__ss.__x[r]+(uint64_t)off,8,(uintptr_t)&hp,&got)==KERN_SUCCESS&&got==8&&mach_vm_read_overwrite(mach_task_self(),hp,sizeof(hh),(uintptr_t)hh,&got)==KERN_SUCCESS&&got==sizeof(hh)&&hh[5]==hp&&hh[6]<0x40000000ULL){
   int fd=open(dp,O_WRONLY|O_CREAT|O_TRUNC,0644);if(fd>=0){uint64_t done=0;static char buf[65536];while(done<hh[6]){uint64_t n=hh[6]-done;if(n>sizeof buf)n=sizeof buf;
    if(mach_vm_read_overwrite(mach_task_self(),hp+done,n,(uintptr_t)buf,&got)!=KERN_SUCCESS||got!=n)break;if(write(fd,buf,(size_t)n)!=(ssize_t)n)break;done+=n;}close(fd);signal_hex("heapdump bytes=",done);}}}}
 crash_put_memory(context); mng_exit_signal(128 + num, "exit-crash", "a crash: the report above");
}
static void *probe_thread(void *unused) {
 (void)unused;runtime_thread_init();
 typedef uint64_t (*Fn)(void);Fn fn=(Fn)(void *)(modules[0].base+PROBE_PLT);uint64_t previous=0;
 for(unsigned i=0;i<1000;i++){uint64_t current=fn();need(current>=previous&&current>0,"cross-module clock result");previous=current;}
 thread_cleanup();return NULL;
}
static void probe(void) {
 uintptr_t slot;memcpy(&slot,modules[0].base+PROBE_SLOT,8);
 need(slot==(uintptr_t)required("_ZN2nn2os13GetSystemTickEv"),"main PLT GOT resolution");
 pthread_t threads[4];for(unsigned i=0;i<4;i++)need(pthread_create(&threads[i],NULL,probe_thread,NULL)==0,"probe thread");
 for(unsigned i=0;i<4;i++)need(pthread_join(threads[i],NULL)==0,"join probe");need(timer_calls==4000,"timer gate count");
 printf("{\"status\":\"pass\",\"execution\":\"native arm64 main PLT -> sdk -> host timer -> return\",\"calls\":4000,\"threads\":4,\"modules\":[");
 for(unsigned i=0;i<NM;i++){Module *m=&modules[i];printf("%s{\"name\":\"%s\",\"relative\":%u,\"symbolic\":%u,\"cross\":%u,\"weak_zero\":%u}",i?",":"",m->name,m->relative,m->symbolic,m->cross,m->weak);}
 puts("],\"scope\":\"cross-module calls; constructors and game entry not run\"}");
}
int runtime_module_offset(uint64_t pc,const char **name,uint64_t *off) {
 for(unsigned i=0;i<NM;i++)if(pc>=(uintptr_t)modules[i].base&&pc<(uintptr_t)modules[i].base+modules[i].size){*name=modules[i].name;*off=pc-(uintptr_t)modules[i].base;return 1;}
 return 0;
}
uintptr_t runtime_frame_controller_return_pc(void) {
#if defined(GAME_BOTW) || defined(GAME_NS2)
 return 0; /* no survey on Breath of the Wild or a Switch 2 game */
#elif defined(TOTK_GAME_V143)
 /* The older graphics diagnostic reads the pre-1.4 controller layout. The survey only needs the system object (caller's x19
    at x29 + 0x38, same frame as 1.2.1) for its frame-end fence, so 1.4.3 finds it only while TOTK_SURVEY is on. */
 const char *survey=getenv("TOTK_SURVEY");
 return survey&&!strcmp(survey,"1")?(uintptr_t)modules[0].base+GAME_ADDR(0x8f6cbc):0;
#else
 return (uintptr_t)modules[0].base + GAME_ADDR(0x8f6cbc);
#endif
}
uint64_t runtime_image_bytes(void) { uint64_t total=0;for(unsigned i=0;i<NM;i++)total+=modules[i].key_off;return page_up(total); }
static void loader_ready(void) { fprintf(stderr,"[totk] rtld callback: modules linked\n"); }
static void module_inits(void) {
 fprintf(stderr,"[totk] SDK startup returned; running module constructors\n");
 for(unsigned i=0;i<NM;i++){char detail[128];snprintf(detail,sizeof detail,TOTK_UI("运行 %s 游戏模块初始化代码（%u/%u）","Running the %s game module initializers (%u/%u)"),modules[i].name,i+1,(unsigned)NM);runtime_boot_status(TOTK_UI("初始化游戏模块","Initializing game modules"),detail);fprintf(stderr,"[totk] ENTER %s DT_INIT\n",modules[i].name);((void(*)(void))(modules[i].base+modules[i].init))();uint32_t state;memcpy(&state,modules[i].base+modules[i].ctor_flag,4);need(state==2,"DT_INIT deferred or skipped constructors");
 fprintf(stderr,"[totk] RETURN %s DT_INIT state=%u init_array_count=%llu\n",modules[i].name,state,(unsigned long long)(modules[i].init_size/8));}
}
void runtime_startup_checkpoint(uintptr_t caller) {
 if(!getenv("TOTK_VERIFY_STARTUP"))return;
 need(caller==(uintptr_t)modules[0].base+GAME_ADDR(0xe995c4),"checkpoint not reached from original nnMain");
 for(unsigned i=0;i<NM;i++){uint32_t state;memcpy(&state,modules[i].base+modules[i].ctor_flag,4);need(state==2,"constructor checkpoint state");}
 printf("{\"status\":\"pass\",\"phase\":4,\"original_nnMain_return_pc\":\"0x%x\",\"scope\":\"all DT_INIT constructor loops completed; original nnMain prefix executed; stops at focus setup\"}\n", GAME_ADDR(0xe995c4));mng__exit(0, "exit-verify", "TOTK_VERIFY_STARTUP: the start check passed");
}
#ifndef GAME_BOTW160
static void module_finis(void) { runtime_fail("guest exited: module finalizers not yet implemented"); }
#endif
static void boot(void) {
 fprintf(stderr,"[totk] game version %s\n", TOTK_GAME_VERSION);
 runtime_boot_status(TOTK_UI("启动游戏运行环境","Starting the game runtime"),TOTK_UI("连接游戏代码与 macOS 系统服务","Connecting the game code to macOS system services"));
 runtime_thread_init();uint32_t main_handle=svc_thread_main_init();
#ifdef GAME_BOTW
 /* SDK 7.3.2 (Breath of the Wild 1.6.0): Start(handle, arg, rtld callback, module initializers). The order inside is the one of
    TOTK's SDK 15 (libc0, nnosInitialize, callback, libc1, InitializeSdkModule, nninitStartup, libc2, callback, nnMain), but
    after nnMain it calls nninitFinalizeSdkModule and quick-exits itself instead of a third callback. */
 /* Host functions called from the main thread run on a stack of their own (8 MiB, guard page), as on every other guest
    thread: the host-stack slot is then set while it runs guest code and cleared inside host code, which is how an
    asynchronous preemption signal tells the two apart (threads.c preempt_signal). Without it a better thread that only
    runs on core 0 waited for the main thread's next SVC (botw.md). */
 if(!getenv("TOTK_MAIN_PREEMPT")||strcmp(getenv("TOTK_MAIN_PREEMPT"),"0")){extern void runtime_hle_stack_set(uintptr_t top);size_t n=8u<<20;void *hs=mmap(NULL,n,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
  need(hs!=MAP_FAILED&&mprotect(hs,0x4000,PROT_NONE)==0,"main thread host-service stack");runtime_hle_stack_set((uintptr_t)hs+n-64);}
#endif
#ifdef GAME_BOTW160
 fprintf(stderr,"[totk] ENTER original nn::init::Start (SDK 7)\n");
 ((void(*)(uint64_t,uint64_t,void(*)(void),void(*)(void)))required("_ZN2nn4init5StartEmmPFvvES2_"))(main_handle,0,loader_ready,module_inits);
#elif defined(GAME_BOTW)   /* 1.9.0 (SDK 20.5) takes the five-argument Start of TOTK's SDK */
 fprintf(stderr,"[totk] ENTER original nn::init::Start (SDK 20.5)\n");
 ((void(*)(uint64_t,uint64_t,void(*)(void),void(*)(void),void(*)(void)))required("_ZN2nn4init5StartEmmPFvvES2_S2_"))(main_handle,0,loader_ready,module_inits,module_finis);
#else
 fprintf(stderr,"[totk] ENTER original nn::init::Start sdk+0xfa060\n");
 ((void(*)(uint64_t,uint64_t,void(*)(void),void(*)(void),void(*)(void)))required("_ZN2nn4init5StartEmmPFvvES2_S2_"))(main_handle,0,loader_ready,module_inits,module_finis);
#endif
 runtime_fail("SDK Start unexpectedly returned");
}
/* Host aborts (e.g. Metal validation assertions) print the host call stack before the process ends. */
#include <execinfo.h>
void (*runtime_abort_hook)(void);   /* graphics layer diagnostics printed before the stack (nvn_queue_order.inc's event ring) */
static void abort_report(int num) {
 (void)num;crash_log_begin("abort");void *frames[64];int n=backtrace(frames,64);if(runtime_abort_hook)runtime_abort_hook();write(2,"[totk] host abort, call stack:\n",31);backtrace_symbols_fd(frames,n,2);
 crash_log_end();signal(SIGABRT,SIG_DFL);raise(SIGABRT);
}
#if !TARGET_OS_IPHONE
#include <limits.h>
#include <mach-o/dyld.h>
/* The packaged Mac app runs this binary as its own executable (build_app.py: Contents/MacOS/<name>). Started that way it
   is the launcher first (app/launcher.m), in this process: an app that execs another binary after it started is left out
   of the Cmd+Tab switcher. Tools and tests run the binary from build/ with its arguments, as before. */
int runtime_app_mode(void){
 static int v=-1;if(v>=0)return v;
 char p[PATH_MAX];uint32_t n=sizeof p;v=0;
 if(!_NSGetExecutablePath(p,&n)){char *s=strrchr(p,'/');if(s){*s=0;size_t l=strlen(p);v=l>=15&&!strcmp(p+l-15,"/Contents/MacOS");}}
 return v;
}
#else
int runtime_app_mode(void){return 0;}
#endif
/* One-shot scan of readable pages for a 4-byte magic (TOTK_MAGIC_SCAN=FFNT, TOTK_MAGIC_SCAN_AT=seconds): tells whether
   a decompressed font/asset ever materialised in guest memory. Diagnostic only: bounded by region count/bytes and it
   never touches PROT_NONE reservations, so a 36 GiB allocator arena does not stall it. */
static size_t magic_scan_one(uint32_t want, const char *m, const uint8_t *p, uint64_t n, mach_vm_address_t base) {
    size_t hits = 0;
    for (uint64_t k = 0; k + 4 <= n; k += 4)
        if (*(const uint32_t *)(p + k) == want) {
            if (hits < 4) {
                const uint8_t *q = p + k;
                fprintf(stderr, "[magic] %s 在 0x%llx（映射基址 0x%llx 大小 0x%llx）头 32 字节:", m,
                        (unsigned long long)(base + k), (unsigned long long)base, (unsigned long long)n);
                for (int b = 0; b < 32 && (uint64_t)(k + b) + 4 <= n; b++) fprintf(stderr, " %02x", q[b]);
                fprintf(stderr, "\n");
            }
            hits++;
        }
    return hits;
}
static void *magic_scan_thread(void *unused) {
    (void)unused;
    const char *m = getenv("TOTK_MAGIC_SCAN");
    if (!m || strlen(m) != 4) return NULL;
    unsigned delay = 20; const char *d = getenv("TOTK_MAGIC_SCAN_AT"); if (d && *d) delay = (unsigned)atoi(d);
    sleep(delay);
    uint32_t want; memcpy(&want, m, 4);
    mach_vm_address_t a = 0x100000000ull;
    size_t total = 0, hits = 0;
    const size_t BUDGET = 2600u << 20;            /* 1.2 GiB of scanned bytes is plenty for a 13 MiB font */
    for (int guard = 0; guard < 20000 && total < BUDGET; guard++) {
        mach_vm_size_t sz = 0; vm_region_basic_info_data_64_t bi; mach_port_t obj = 0;
        mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
        if (mach_vm_region(mach_task_self(), &a, &sz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&bi, &cnt, &obj) != KERN_SUCCESS) break;
        if (!sz) break;
        /* Only ordinary, committed, readable mappings: skip the multi-GiB reservations (heap arenas, alias windows). */
        if ((bi.protection & VM_PROT_READ) && (bi.protection & VM_PROT_WRITE) && sz >= 4096 && sz <= (512ull << 20)) {
            uint64_t n = sz;

            hits += magic_scan_one(want, m, (const uint8_t *)(uintptr_t)a, n, a);
            total += n;
        }
        a += sz;
    }
    fprintf(stderr, "[magic] %s 扫描结束：扫了 %zu MiB，命中 %zu 处\n", m, total >> 20, hits);
    return NULL;
}
static void magic_scan_start(void) {
    if (!getenv("TOTK_MAGIC_SCAN")) return;
    pthread_t t; pthread_create(&t, NULL, magic_scan_thread, NULL); pthread_detach(t);
}


/* ---------------------------------------------------------------- self-contained guest probe
   A probe stub has to be reachable with a 26-bit `bl` from the game module, and the main executable (where the C code
   lives) is ~145 MB away — out of range. So the stub is written into a page mapped next to the module, is fully
   position independent (movz/movk build the buffer and return addresses) and only copies registers into a host buffer
   that a poller thread prints. TOTK_PROBE_AT=<module offset> turns it on. */
static uint32_t *g_probe_buf;
static _Atomic int g_probe_stub_at;

static void emit_mov(uint32_t *p, int rd, uint64_t v) {
    p[0] = 0xD2800000u | (uint32_t)((v & 0xffff) << 5) | (uint32_t)rd;                     /* movz */
    p[1] = 0xF2A00000u | (uint32_t)(((v >> 16) & 0xffff) << 5) | (uint32_t)rd;            /* movk 16 */
    p[2] = 0xF2C00000u | (uint32_t)(((v >> 32) & 0xffff) << 5) | (uint32_t)rd;            /* movk 32 */
    p[3] = 0xF2E00000u | (uint32_t)(((v >> 48) & 0xffff) << 5) | (uint32_t)rd;            /* movk 48 */
}
static void emit_stp(uint32_t *p, int n, int m, int off) {
    *p = 0xA9000000u | (uint32_t)((off / 8) << 15) | (uint32_t)(m << 10) | (16u << 5) | (uint32_t)n;
}
/* ---- TOTK_STORE_AT=<site_off>:<reg>[:<jump_off>] --------------------------------------------
   The guest runs in this process, so a patched site can store a guest register straight into a host
   buffer we can read back.  Six words: movz/movk x16,<buf>; str x<reg>,[x16]; b <jump>.  Destructive:
   use it on a site whose instruction stream we do not need to preserve.
   TOTK_STORE_KEEP=1 does not patch. A hardware breakpoint on the site copies x<reg> out and lets the
   original instruction run (debug regs 3 and 4, clear of mscan's 1 and 2). dumpmem store/first read it. */
static void *g_store_buf;
static uint64_t g_store_site;
static int g_store_reg;
static _Atomic uint64_t g_store_first;
static _Atomic unsigned g_store_hits;
int runtime_guest_thread_ports(unsigned *out, int max);   /* runtime/threads.c */
uint64_t runtime_store_last(void) { return g_store_buf ? *(volatile uint64_t *)g_store_buf : 0; }
uint64_t runtime_store_first(void) { return atomic_load(&g_store_first); }
static void store_note(uint64_t v) {
    if (!v) return;
    uint64_t zero = 0;
    atomic_compare_exchange_strong(&g_store_first, &zero, v);
}
static uint32_t emit_str_imm(int rt, int rn, unsigned byte_off) {
    return 0xF9000000u | ((byte_off / 8) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static uint32_t emit_b(uint64_t pc, uint64_t target) {
    int64_t d = (int64_t)(target - pc) >> 2;
    return 0x14000000u | ((uint32_t)d & 0x03FFFFFFu);
}
static void *store_poll_thread(void *unused) {
    (void)unused; static unsigned long long last; static unsigned last_hits;
    for (;;) {
        sleep(1);
        if (g_store_buf) {
            unsigned long long v = *(volatile unsigned long long *)g_store_buf;
            unsigned hits = atomic_load(&g_store_hits);
            if (v && (v != last || hits != last_hits)) {
                last = v; last_hits = hits; store_note(v);
                fprintf(stderr, "[store] 值=%#llx 首次=%#llx 命中=%u\n", v,
                        (unsigned long long)runtime_store_first(), hits);
            }
        }
    }
    return NULL;
}
/* Hardware breakpoint: BCR enable + EL0 + every byte lane. Slot 3 is the site, slot 4 steps over it. */
static const uint32_t store_bcr = (0xfu << 5) | (2u << 1) | 1u;
static void store_arm_one(thread_act_t t, uint64_t site) {
    arm_debug_state64_t d; mach_msg_type_number_t c = ARM_DEBUG_STATE64_COUNT;
    if (thread_get_state(t, ARM_DEBUG_STATE64, (thread_state_t)&d, &c) != KERN_SUCCESS) return;
    int stepping = (d.__bcr[4] & 1) && d.__bvr[4] == ((site + 4) & ~3ULL);
    int armed = (d.__bcr[3] & 1) && d.__bvr[3] == (site & ~3ULL);
    if (stepping || armed) return;
    d.__bvr[3] = site & ~3ULL; d.__bcr[3] = store_bcr;
    d.__bvr[4] = 0; d.__bcr[4] = 0;
    thread_set_state(t, ARM_DEBUG_STATE64, (thread_state_t)&d, ARM_DEBUG_STATE64_COUNT);
}
static void *store_arm_thread(void *unused) {
    (void)unused;
    for (;;) {
        unsigned ports[512]; int n = runtime_guest_thread_ports(ports, 512); thread_act_t self = mach_thread_self();
        for (int i = 0; i < n; i++)
            if (ports[i] != self && thread_suspend(ports[i]) == KERN_SUCCESS) {
                store_arm_one(ports[i], g_store_site); thread_resume(ports[i]);
            }
        mach_port_deallocate(mach_task_self(), self);
        usleep(10000);
    }
    return NULL;
}
int runtime_store_trap(void *context) {   /* crash(): 1 when this SIGTRAP is the keep-mode breakpoint */
    if (!g_store_site || !g_store_buf) return 0;
    ucontext_t *u = context;
    unsigned ec = (unsigned)(u->uc_mcontext->__es.__esr >> 26);
    if (ec != 0x30 && ec != 0x31) return 0;
    uint64_t pc = u->uc_mcontext->__ss.__pc;
    thread_act_t self = mach_thread_self();
    arm_debug_state64_t d; mach_msg_type_number_t c = ARM_DEBUG_STATE64_COUNT;
    int ours = 0;
    if (thread_get_state(self, ARM_DEBUG_STATE64, (thread_state_t)&d, &c) != KERN_SUCCESS) {
        mach_port_deallocate(mach_task_self(), self); return 0;
    }
    if (pc == g_store_site && (d.__bcr[3] & 1)) {
        uint64_t v = g_store_reg < 29 ? u->uc_mcontext->__ss.__x[g_store_reg] : 0;
        *(volatile uint64_t *)g_store_buf = v; store_note(v);
        atomic_fetch_add(&g_store_hits, 1);
        d.__bcr[3] = 0; d.__bvr[4] = (pc + 4) & ~3ULL; d.__bcr[4] = store_bcr;
        thread_set_state(self, ARM_DEBUG_STATE64, (thread_state_t)&d, ARM_DEBUG_STATE64_COUNT);
        ours = 1;
    } else if (pc == g_store_site + 4 && (d.__bcr[4] & 1) && d.__bvr[4] == (pc & ~3ULL)) {
        d.__bcr[4] = 0; d.__bvr[4] = 0; d.__bvr[3] = g_store_site & ~3ULL; d.__bcr[3] = store_bcr;
        thread_set_state(self, ARM_DEBUG_STATE64, (thread_state_t)&d, ARM_DEBUG_STATE64_COUNT);
        ours = 1;
    }
    mach_port_deallocate(mach_task_self(), self);
    return ours;
}
static void store_probe_install(uint8_t *base, const char *spec) {
    unsigned long site = strtoul(spec, NULL, 0);
    const char *c = strchr(spec, ':'); if (!c) return;
    int reg = (int)strtoul(c + 1, NULL, 0);
    const char *c2 = strchr(c + 1, ':'); unsigned long jump = c2 ? strtoul(c2 + 1, NULL, 0) : site + 24;
    if (reg < 0 || reg > 30) { fprintf(stderr, "[store] 寄存器 %d 不合法\n", reg); return; }
    g_store_buf = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (g_store_buf == MAP_FAILED) { g_store_buf = NULL; return; }
    g_store_reg = reg;
    pthread_t t;
    if (getenv("TOTK_STORE_KEEP")) {
        g_store_site = (uint64_t)(uintptr_t)(base + site);
        fprintf(stderr, "[store] 站点 %#lx 硬件断点存 x%d（不改指令）\n", site, reg);
        pthread_create(&t, NULL, store_arm_thread, NULL); pthread_detach(t);
        pthread_create(&t, NULL, store_poll_thread, NULL); pthread_detach(t);
        return;
    }
    uint32_t w[6]; emit_mov(w, 16, (uint64_t)(uintptr_t)g_store_buf);
    w[4] = emit_str_imm(reg, 16, 0);
    w[5] = emit_b((uint64_t)(uintptr_t)(base + site + 20), (uint64_t)(uintptr_t)(base + jump));
    uint8_t *p = base + site;
    vm_protect(mach_task_self(), (mach_vm_address_t)(uintptr_t)p, 24, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
    memcpy(p, w, 24);
    vm_protect(mach_task_self(), (mach_vm_address_t)(uintptr_t)p, 24, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    sys_icache_invalidate(p, 24);
    fprintf(stderr, "[store] 站点 %#lx 存 x%d → %p, 跳到 %#lx\n", site, reg, g_store_buf, jump);
    pthread_create(&t, NULL, store_poll_thread, NULL); pthread_detach(t);
}
static void *probe_poll_thread(void *unused) {
    (void)unused; static unsigned last;
    for (;;) {
        sleep(1);
        unsigned now = g_probe_buf ? g_probe_buf[32] : 0;                 /* counter at +128 */
        if (g_probe_buf && now != last) {
            last = now;
            fprintf(stderr, "[probe] 命中 %u 次: x0=%llx x1=%llx x2=%llx x3=%llx x24=%llx x8=%llx x9=%llx\n", now,
                    (unsigned long long)g_probe_buf[0], (unsigned long long)g_probe_buf[1],
                    (unsigned long long)g_probe_buf[2], (unsigned long long)g_probe_buf[3],
                    (unsigned long long)g_probe_buf[8], (unsigned long long)g_probe_buf[10],
                    (unsigned long long)g_probe_buf[11]);
        }
    }
    return NULL;
}
/* main_base: the module the site lives in; site_off: offset inside it. */
static void probe_install(uint8_t *main_base, unsigned site_off, size_t patch_end) {
    (void)0;
    if (!getenv("TOTK_PROBE_AT")) return;
    g_probe_buf = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (g_probe_buf == MAP_FAILED) { g_probe_buf = NULL; return; }
    (void)patch_end;
    /* W^X: plain anonymous memory cannot be executed (SIGILL), so the stub page is MAP_JIT and the dev binary carries
       com.apple.security.cs.allow-jit; it still has to sit within +-128 MB for the bl to reach it. */
    uint8_t *page = NULL;
    {   /* walk the region map for a free 16 KB hole within +-128 MB of the module */
        mach_vm_address_t lo = (mach_vm_address_t)(uintptr_t)main_base, hi = lo + (mach_vm_size_t)0x7800000;
        mach_vm_address_t q = (mach_vm_address_t)(uintptr_t)(main_base + patch_end);
        for (int guard = 0; guard < 4096 && !page; guard++) {
            mach_vm_address_t rs = q; mach_vm_size_t rsz = 0;
            vm_region_basic_info_data_64_t bi; mach_port_t obj = 0; mach_msg_type_number_t bc = VM_REGION_BASIC_INFO_COUNT_64;
            kern_return_t kr = mach_vm_region(mach_task_self(), &rs, &rsz, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&bi, &bc, &obj);
            if (kr != KERN_SUCCESS) break;
            if (getenv("TOTK_PROBE_DEBUG")) fprintf(stderr, "[probe] region q=%p rs=%p size=%#llx prot=%d\n", (void*)(uintptr_t)q, (void*)(uintptr_t)rs, (unsigned long long)rsz, (int)bi.protection);
            if (rs > q && rs - q >= 0x4000) {                     /* hole between q and the next region */
                uint8_t *want = (uint8_t *)(uintptr_t)((q + 0x3fff) & ~(mach_vm_address_t)0x3fff);
                void *got = mmap(want, 4096, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
                if (got == want) { page = got; break; }
            }
            if (rs + rsz <= q) break;                              /* no progress */
            q = rs + rsz;
            if (q >= hi) break;
        }
    }
    if (!page) { fprintf(stderr, "[probe] 找不到模块附近的空闲页\n"); return; }
    uint32_t *code = (uint32_t *)page;
    int k = 0;
    if (getenv("TOTK_PROBE_RET")) { code[k++] = 0xD503201Fu; code[k++] = 0xD65F03C0u; }   /* nop; ret */
    else if (getenv("TOTK_PROBE_BRK")) { code[k++] = 0xD503201Fu; code[k++] = 0xD4200000u; } /* nop; brk */
    else {
        emit_mov(&code[k], 16, (uint64_t)(uintptr_t)g_probe_buf); k += 4;      /* x16 = buffer */
        emit_stp(&code[k], 0, 1, 0); k++;
        emit_stp(&code[k], 2, 3, 16); k++;
        emit_stp(&code[k], 24, 25, 64); k++;
        emit_stp(&code[k], 8, 9, 80); k++;
        code[k++] = 0xB9408000u | (16u << 5) | 17u;                            /* ldr w17,[x16,#128] */
        code[k++] = 0x11000631u;                                               /* add w17,w17,#1 */
        code[k++] = 0xB9008000u | (16u << 5) | 17u;                            /* str w17,[x16,#128] */
        emit_mov(&code[k], 17, (uint64_t)(uintptr_t)(main_base + site_off + 4)); k += 4;
        code[k++] = 0xD61F0220u;                                               /* br x17 */
    }
    __builtin___clear_cache((char *)page, (char *)page + k * 4);
    kern_return_t kr = vm_protect(mach_task_self(), (mach_vm_address_t)(uintptr_t)page, 4096, 0,
                                  VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) { fprintf(stderr, "[probe] vm_protect 失败 %d\n", (int)kr); return; }
    int64_t delta = (int64_t)(uintptr_t)page - (int64_t)(uintptr_t)(main_base + site_off);
    if (delta < -(1 << 27) || delta > (1 << 27)) { fprintf(stderr, "[probe] 桩太远\n"); return; }
    uint32_t ins = 0x94000000u | (uint32_t)((delta >> 2) & 0x03ffffffu);
    uint32_t *site = (uint32_t *)(void *)(main_base + site_off); uint32_t old_ins = *site;
    char spec[64]; snprintf(spec, sizeof spec, "0x%x:0x%x", site_off, ins);
    fprintf(stderr, "[probe] 写入前 site=%08x spec=%s\n", old_ins, spec);
    runtime_patch_words(main_base, spec);            /* the same COW + icache path TOTK_PATCH_AT uses */
    g_probe_stub_at = 1;
    pthread_t t; pthread_create(&t, NULL, probe_poll_thread, NULL); pthread_detach(t);
    fprintf(stderr, "[probe] 回读 site=%08x（应为 %08x）\n", *(uint32_t *)(void *)(main_base + site_off), ins);
    fprintf(stderr, "[probe] 已挂到模块偏移 %#x（桩在 %p，site=%p 原指令=%08x 新指令=%08x 桩首=%08x %08x）\n",
            site_off, page, (void *)site, old_ins, ins, code[0], code[1]); 
}

int main(int argc,char **argv) {
 magic_scan_start();
#if !TARGET_OS_IPHONE
 if(runtime_app_mode()){char **boot=NULL;int r=runtime_app_launch(argc,argv,&boot);if(r>=0)return r;argc=3;argv=boot;runtime_input_file_start();}
#endif
 need(argc==3||(argc>3&&!strcmp(argv[2],"pipeline-archive"))||((argc==4||argc==5)&&!strcmp(argv[2],"seed-shaders")),"usage: totk-native rewritten-dir probe|boot (pipeline-archive <list>... | seed-shaders <corpus> [<shader list>])");
 /* One game or GPU probe at a time (memory, GPU time): wait for the slot before anything is loaded. */
 if(!strcmp(argv[2],"boot")||!strncmp(argv[2],"probe-gpu",9))runtime_game_slot_acquire(argv[2]);
 if(strcmp(argv[2],"boot"))setenv("TOTK_PROBE_GPU","1",1);   /* standalone probes submit GPU work; the game does not unless TOTK_GPU_ALLOW_SUBMIT=1 */
 else unsetenv("TOTK_PROBE_GPU");need(sysconf(_SC_PAGESIZE)==0x4000,"expected 16KB Apple pages");
 struct sigaction a={0};a.sa_sigaction=crash;a.sa_flags=SA_SIGINFO|SA_ONSTACK;sigemptyset(&a.sa_mask);
 crash_log_start();sigaction(SIGSEGV,&a,NULL);sigaction(SIGBUS,&a,NULL);sigaction(SIGILL,&a,NULL);sigaction(SIGTRAP,&a,NULL);
 {struct sigaction ab={0};ab.sa_handler=abort_report;ab.sa_flags=SA_ONSTACK;sigemptyset(&ab.sa_mask);sigaction(SIGABRT,&ab,NULL);}
 for(unsigned i=0;i<8;i++)need(pthread_key_create(&runtime_keys[i],NULL)==0&&runtime_keys[i]!=0,"allocate Darwin key");
 runtime_hle_stack_init((uint64_t)runtime_keys[4]*8);
 need(pthread_key_create(&environment_key,environment_destroy)==0,"thread environment key");
 load_tables();
 for(unsigned i=0;i<NM;i++)map_module(&modules[i],argv[1]);
 {const char*p=getenv("TOTK_PATCH_AT");uint8_t*b=runtime_module_base("main");
  if(p&&b)runtime_patch_words(b,p);}
 {const char*p=getenv("TOTK_STORE_AT");uint8_t*b=runtime_module_base("main");
  if(p&&b)store_probe_install(b,p);}
 {const char*p=getenv("TOTK_PROBE_SITE");
  if(p){unsigned long long o=strtoull(p,NULL,0),t=o;const char*c=strchr(p,':');
   if(c)t=strtoull(c+1,NULL,0);
   uint8_t*base=runtime_module_base("main");
   fprintf(stderr,"[probe] site=%#llx base=%p\n",o,(void*)base);
   if(base)runtime_probe_install((uint64_t)base+o,(uint64_t)base+t);}}
 for(unsigned i=0;i<NM;i++)relocate(&modules[i]);
 for(unsigned i=0;i<NM;i++)if(modules[i].interposed)fprintf(stderr,"[loader] %s: %u references bound to an earlier module's definition, as rtld binds them (first: %s)\n",
  modules[i].name,modules[i].interposed,modules[i].first_interposed);
 for(unsigned i=0;i<NM;i++)if(!strcmp(modules[i].name,"main"))runtime_game_patches(&modules[i]);
#if !TARGET_OS_IPHONE
 if(!strcmp(argv[2],"export-ios")){const char *out=getenv("TOTK_EXPORT_IOS");need(out!=NULL,"export-ios needs TOTK_EXPORT_IOS=<dir>");export_ios_text(argv[1],out);return 0;}
 if(!strcmp(argv[2],"pipeline-archive"))return mtl_pipeline_archive_tool(argc-3,argv+3);   // packaging: the device's pipelines made on the Mac (ios/tools/build_ipa.py)
#endif
 verify_identity(!strcmp(argv[2],"probe-identity-negative"));
 for(unsigned i=0;i<NM;i++){seal(&modules[i]);check_permissions(&modules[i]);}
 {const char*p=getenv("TOTK_PROBE_AT");uint8_t*b=runtime_module_base("main");if(p&&b){size_t pe=0;for(unsigned i=0;i<NM;i++)if(!strcmp(modules[i].name,"main"))pe=(size_t)page_up(modules[i].file_size);probe_install(b,(unsigned)strtoul(p,NULL,0),pe);}}
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE
 if(!strcmp(argv[2],"probe-quest-fov")){extern void runtime_totk_projection_probe(void);runtime_totk_projection_probe();return 0;}
#endif
#ifdef GAME_BOTW
 if(!strcmp(argv[2],"probe-quest-fov")){extern void runtime_botw_projection_probe(void);runtime_botw_projection_probe();return 0;}
#if !TARGET_OS_IPHONE
 if(!strcmp(argv[2],"probe-vr-resolution")){extern void runtime_vr_resolution_probe(void);runtime_vr_resolution_probe();return 0;}
#endif
#endif
 if(!strcmp(argv[2],"probe-gpu-vr-ui-layout")||!strcmp(argv[2],"probe-gpu-visibility")||!strcmp(argv[2],"probe-gpu-writeback")||!strcmp(argv[2],"probe-gpu-sampler-border")||!strcmp(argv[2],"probe-gpu-pool-retire")||!strcmp(argv[2],"probe-gpu-tex-slots")||!strcmp(argv[2],"probe-gpu-arg-epoch")||!strcmp(argv[2],"probe-gpu-anomaly")||!strcmp(argv[2],"probe-gpu-vertex-streams")||!strcmp(argv[2],"probe-gpu-vin")||!strcmp(argv[2],"probe-gpu-fout")||!strcmp(argv[2],"probe-gpu-pipeline-archive")||!strcmp(argv[2],"probe-gpu-layer-merge")||!strcmp(argv[2],"probe-gpu-cube-merge")||!strcmp(argv[2],"probe-gpu-texture-retire")||!strcmp(argv[2],"probe-gpu-texels-region")||!strcmp(argv[2],"probe-gpu-linear-rt")||!strcmp(argv[2],"probe-gpu-storage-view")||!strcmp(argv[2],"probe-gpu-compressed-alias")||!strcmp(argv[2],"probe-gpu-upload-batch")||!strcmp(argv[2],"probe-gpu-ds-clear")||!strcmp(argv[2],"probe-gpu-ub-rename")||!strcmp(argv[2],"probe-gpu-ubo-snapshot")||!strcmp(argv[2],"probe-gpu-drv-c0")||!strcmp(argv[2],"probe-gpu-dispatch-chain")||!strcmp(argv[2],"probe-gpu-copy-alias")||!strcmp(argv[2],"probe-gpu-srgb-view")||!strcmp(argv[2],"probe-gpu-depth-output"))runtime_gpu_path_probe(argv[2]);else if(!strcmp(argv[2],"probe-memory"))runtime_memory_probe();else if(!strcmp(argv[2],"probe-gfx"))runtime_gfx_probe(0);else if(!strcmp(argv[2],"probe-vpool"))runtime_vpool_probe();else if(!strcmp(argv[2],"probe-gpu-widen")||!strcmp(argv[2],"probe-gpu-blockrt")||!strcmp(argv[2],"probe-gpu-midclear")||!strcmp(argv[2],"probe-gpu-winding")||!strcmp(argv[2],"probe-gpu-tile"))runtime_gpu_path_probe(argv[2]);else if(!strcmp(argv[2],"probe-audio"))runtime_audio_probe();else if(!strcmp(argv[2],"probe-gfx-negative"))runtime_gfx_probe(1);else if(!strcmp(argv[2],"probe"))probe();else if(!strcmp(argv[2],"probe-fs"))runtime_fs_probe();else if(!strcmp(argv[2],"seed-shaders")){if(argc<4)runtime_fail("seed-shaders needs the corpus: <modules> seed-shaders <corpus.bin> (scripts/ns2_shader_corpus.py)");runtime_shader_seed(argv[3],argc>4?argv[4]:NULL);}else if(!strcmp(argv[2],"probe-swkbd"))runtime_swkbd_probe();else if(!strcmp(argv[2],"probe-save"))runtime_save_probe();else if(!strcmp(argv[2],"boot")){if(getenv("TOTK_VERIFY_STARTUP")||getenv("TOTK_HEADLESS"))boot();else runtime_front_run(boot);}else runtime_fail("unknown mode");return 0;
}
