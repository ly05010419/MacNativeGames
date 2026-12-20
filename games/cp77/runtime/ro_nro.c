/* nn::ro::LoadModule for REDGalaxy64.nro. The launcher reads the NRO out of RomFS and
   hands the bytes here. They cannot execute as stored: the rewriter has already turned
   the same bytes into rewritten/cp77/nro/<sha256>.patched.bin. This maps that image,
   applies its relocations against main and the SDK, and fills the eight redgalaxy::api
   slots main left empty at startup. */
#include "runtime.h"
#include <CommonCrypto/CommonDigest.h>
#include <libkern/OSCacheControl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>

typedef struct { uint32_t name; uint8_t info, other; uint16_t shndx; uint64_t value, size; } NroSym;
typedef struct { uint64_t offset, info; int64_t addend; } NroRela;

enum { NRO_TLS = 0x1880 };   /* last TLS symbol ends at 0x1848 */
static pthread_key_t nro_tls_key;
static int nro_tls_ready;

static void nro_tls_free(void *p) { free(p); }
static uint8_t *nro_tls_block(void) {
 void *p=pthread_getspecific(nro_tls_key);
 if(!p){p=calloc(1,NRO_TLS);if(!p)runtime_fail("NRO TLS block");pthread_setspecific(nro_tls_key,p);}
 return p;
}
/* Guest TLSDESC: x0 is the descriptor, the offset from the thread pointer comes back in x0,
   and every other register (and NZCV) has to survive. A normal C call does not promise that. */
int64_t cp77_nro_tlsdesc_c(uint64_t *desc) {
 uint8_t *obj=nro_tls_block()+desc[1];
 void *tp=pthread_getspecific(runtime_keys[1]);
 return (int64_t)(obj-(uint8_t *)tp);
}
__attribute__((naked)) static void nro_tlsdesc(void) {
 __asm__ volatile(
  "stp x29, x30, [sp, #-16]!\n"
  "stp x1, x2, [sp, #-16]!\n"
  "stp x3, x4, [sp, #-16]!\n"
  "stp x5, x6, [sp, #-16]!\n"
  "stp x7, x8, [sp, #-16]!\n"
  "stp x9, x10, [sp, #-16]!\n"
  "stp x11, x12, [sp, #-16]!\n"
  "stp x13, x14, [sp, #-16]!\n"
  "stp x15, x16, [sp, #-16]!\n"
  "stp x17, x18, [sp, #-16]!\n"
  "mrs x1, nzcv\n"
  "str x1, [sp, #-16]!\n"
  "bl _cp77_nro_tlsdesc_c\n"
  "ldr x1, [sp], #16\n"
  "msr nzcv, x1\n"
  "ldp x17, x18, [sp], #16\n"
  "ldp x15, x16, [sp], #16\n"
  "ldp x13, x14, [sp], #16\n"
  "ldp x11, x12, [sp], #16\n"
  "ldp x9, x10, [sp], #16\n"
  "ldp x7, x8, [sp], #16\n"
  "ldp x5, x6, [sp], #16\n"
  "ldp x3, x4, [sp], #16\n"
  "ldp x1, x2, [sp], #16\n"
  "ldp x29, x30, [sp], #16\n"
  "ret\n");
}

static size_t page_up(size_t x) { return (x+0x3fff)&~(size_t)0x3fff; }
static uint64_t fixup_field(const char *text, const char *key) {
 char want[64]; snprintf(want,sizeof want,"# %s\t",key);
 const char *p=strstr(text,want); if(!p){fprintf(stderr,"[cp77] NRO fixups: missing %s\n",key);runtime_fail("rewritten NRO fixups");}
 return strtoull(p+strlen(want),NULL,0);
}
static const char *nro_name(const uint8_t *base, uint64_t strtab, uint32_t name) {
 return name?(const char *)base+strtab+name:"";
}
static int gate_order(const void *a, const void *b) {
 uint64_t x=((const Gate *)a)->ret,y=((const Gate *)b)->ret; return (x>y)-(x<y);
}

static void relocate_nro(Module *m, uint8_t *base, const uint64_t *tags) {
 const NroSym *sym=(const NroSym *)(base+tags[6]);
 uint32_t nsym; memcpy(&nsym,base+tags[4]+4,4);
 unsigned relative=0,symbolic=0,weak=0,tls=0;
 if(tags[36]){
  uint64_t next=0;
  for(uint64_t at=tags[36];at<tags[36]+tags[35];at+=8){
   uint64_t e; memcpy(&e,base+at,8);
   if(!(e&1)){
    if(e<m->data_off||e+8>m->key_off)runtime_fail("NRO RELR outside its data");
    uint64_t *w=(uint64_t *)(base+e); *w+=(uintptr_t)base; next=e+8; relative++; continue;
   }
   for(int bit=1;bit<64;bit++) if(e>>bit&1){
    uint64_t w=next+(uint64_t)(bit-1)*8;
    if(w<m->data_off||w+8>m->key_off)runtime_fail("NRO RELR outside its data");
    *(uint64_t *)(base+w)+=(uintptr_t)base; relative++;
   }
   next+=63*8;
  }
 }
 const struct { uint64_t table, size; } lists[2]={{tags[7],tags[8]},{tags[23],tags[2]}};
 for(int list=0;list<2;list++) for(uint64_t at=lists[list].table;lists[list].table&&at<lists[list].table+lists[list].size;at+=sizeof(NroRela)){
  const NroRela *r=(const NroRela *)(base+at);
  unsigned kind=(unsigned)r->info; uint32_t si=(uint32_t)(r->info>>32);
  if(r->offset<m->data_off||si>=nsym)runtime_fail("NRO relocation outside its data");
  if(kind==1031?r->offset+16>m->key_off:r->offset+8>m->key_off)runtime_fail("NRO relocation outside its data");
  const NroSym *s=&sym[si]; const char *name=nro_name(base,tags[5],s->name);
  if(kind==1031){
   if((s->info&0xf)!=6||s->value+s->size>NRO_TLS)runtime_fail("NRO TLS descriptor");
   uint64_t pair[2]={(uintptr_t)nro_tlsdesc,s->value};
   memcpy(base+r->offset,pair,16); tls++; continue;
  }
  if(kind!=257&&kind!=1025&&kind!=1026){fprintf(stderr,"[cp77] NRO relocation kind %u\n",kind);runtime_fail("NRO relocation kind");}
  void *p=NULL;
  if(s->shndx){
   void *self=s->shndx==0xfff1?(void *)(uintptr_t)s->value:base+s->value;
   if((s->info>>4)!=0&&(s->other&3)==0&&name[0])p=runtime_symbol(name);
   if(!p)p=self;
  }else{
   p=runtime_override(name);
   if(p)p=runtime_hle_wrap_named(p,name);
   else p=runtime_symbol(name);
   if(!p&&(s->info>>4)==2){weak++;*(uint64_t *)(base+r->offset)=0;continue;}
   if(!p){fprintf(stderr,"[cp77] NRO import %s is not defined\n",name);runtime_fail("NRO import unresolved");}
  }
  uint64_t v=(uintptr_t)p+(kind==1026?0:(uint64_t)r->addend);
  memcpy(base+r->offset,&v,8); symbolic++;
 }
 fprintf(stderr,"[cp77] NRO relocated: %u relative, %u symbolic, %u weak, %u tls\n",relative,symbolic,weak,tls);
}

static void load_gates(Module *m, const char *path) {
 FILE *f=fopen(path,"r"); if(!f)runtime_fail("open rewritten NRO gates");
 char line[256]; unsigned n=0,cap=8; Gate *g=calloc(cap,sizeof *g); if(!g)runtime_fail("NRO gates");
 while(fgets(line,sizeof line,f)){
  char kind[32]; unsigned long long ret=0,arg=0,orig=0;
  if(sscanf(line,"%llx %31s %llu %llx",&ret,kind,&arg,&orig)!=4)runtime_fail("NRO gate line");
  if(n==cap){cap*=2;g=realloc(g,cap*sizeof *g);if(!g)runtime_fail("NRO gates");}
  unsigned timer=0; if(!strcmp(kind,"cntpct")||!strcmp(kind,"cntvct"))timer=1; else if(!strcmp(kind,"spin"))timer=2; else if(strcmp(kind,"svc"))runtime_fail("NRO gate kind");
  g[n++]=(Gate){.ret=ret,.original=orig,.timer=timer,.arg=(unsigned)arg};
 }
 fclose(f);
 qsort(g,n,sizeof *g,gate_order);
 for(unsigned i=1;i<n;i++)if(g[i].ret<=g[i-1].ret)runtime_fail("NRO gates share a return address");
 m->gates=g; m->ngate=n;
}

static void index_exports(Module *m, uint8_t *base, const uint64_t *tags) {
 const NroSym *sym=(const NroSym *)(base+tags[6]);
 uint32_t nsym; memcpy(&nsym,base+tags[4]+4,4);
 unsigned n=1;
 for(uint32_t i=1;i<nsym;i++){const NroSym *s=&sym[i]; if(s->shndx&&s->shndx!=0xfff1&&s->name&&(s->info&0xf)!=6)n++;}
 Symbol *out=calloc(n,sizeof *out); if(!out)runtime_fail("NRO export table");
 unsigned k=1;
 for(uint32_t i=1;i<nsym;i++){const NroSym *s=&sym[i]; if(!s->shndx||s->shndx==0xfff1||!s->name||(s->info&0xf)==6)continue;
  out[k++]=(Symbol){.name=nro_name(base,tags[5],s->name),.value=s->value,.size=s->size,.defined=1,.binding=s->info>>4,.type=s->info&0xf};}
 m->symbols=out; m->nsym=n; runtime_index_module(m);
}

unsigned cp77_nro_load(void *module, const void *image, void *buffer, uint64_t buffer_size, int flags) {
 if(!module||!image)runtime_fail("nn::ro::LoadModule arguments");
 uint32_t image_size=0; char magic[4];
 memcpy(magic,(const uint8_t *)image+0x10,4); memcpy(&image_size,(const uint8_t *)image+0x18,4);
 if(memcmp(magic,"NRO0",4)||image_size<0x80)runtime_fail("nn::ro::LoadModule: not an NRO");
 unsigned char digest[32]; char hex[65];
 CC_SHA256(image,image_size,digest); for(unsigned i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",digest[i]);
 static char loaded[65]; static int once;
 if(once==1){if(strcmp(loaded,hex))runtime_fail("a second, different NRO");return 0;}
 if(once)runtime_fail("NRO load re-entered");
 once=2;
 if(!runtime_module_dir)runtime_fail("NRO load before the module directory is known");
 char path[4096], *fixups=NULL;
 if(snprintf(path,sizeof path,"%s/nro/%s.fixups.tsv",runtime_module_dir,hex)>=(int)sizeof path)runtime_fail("NRO path");
 FILE *f=fopen(path,"rb"); if(!f){fprintf(stderr,"[cp77] no rewrite for NRO %s\n",hex);runtime_fail("NRO not rewritten");}
 fseek(f,0,SEEK_END); long fn=ftell(f); fseek(f,0,SEEK_SET);
 if(fn<0||fn>1<<20)runtime_fail("NRO fixups size");
 fixups=malloc((size_t)fn+1); if(!fixups||fread(fixups,1,(size_t)fn,f)!=(size_t)fn)runtime_fail("read NRO fixups");
 fclose(f); fixups[fn]=0;
 uint64_t text_end=fixup_field(fixups,"TEXT_END"),data_off=fixup_field(fixups,"DATA_OFF");
 uint64_t key_off=fixup_field(fixups,"KEY_PAGE_OFF"),patch_off=fixup_field(fixups,"PATCH_OFF");
 free(fixups);
 if(text_end>image_size||data_off<text_end)runtime_fail("rewritten NRO layout");
 snprintf(path,sizeof path,"%s/nro/%s.patched.bin",runtime_module_dir,hex);
 f=fopen(path,"rb"); struct stat st;
 if(!f||fstat(fileno(f),&st))runtime_fail("open rewritten NRO");
 static Module late; memset(&late,0,sizeof late);
 late.name="nro"; late.digest=loaded; late.file_size=(size_t)st.st_size; late.size=page_up(late.file_size);
 late.text_end=text_end; late.data_off=data_off; late.key_off=key_off; late.patch_off=patch_off;
 if(key_off%0x4000||key_off+0x4000>patch_off||patch_off>late.file_size||image_size>key_off)runtime_fail("rewritten NRO layout");
 uint8_t *base=mmap(NULL,late.size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(base==MAP_FAILED||fread(base,1,late.file_size,f)!=late.file_size)runtime_fail("map rewritten NRO");
 fclose(f);
 if(memcmp(base+text_end,(const uint8_t *)image+text_end,image_size-text_end))runtime_fail("rewritten NRO data differs from the game's NRO");
 uint64_t *key=(uint64_t *)(base+key_off); for(int i=0;i<8;i++)key[i]=runtime_keys[i]*8;
 uint32_t mod0; memcpy(&mod0,base+4,4);
 if(memcmp(base+mod0,"MOD0",4))runtime_fail("NRO without MOD0");
 int32_t dyn_rel; memcpy(&dyn_rel,base+mod0+4,4);
 uint64_t tags[40]={0}, dyn=(uint64_t)mod0+(int64_t)dyn_rel;
 for(int i=0;i<512;i++){int64_t tag; uint64_t v; memcpy(&tag,base+dyn+16*i,8); memcpy(&v,base+dyn+16*i+8,8); if(!tag)break; if(tag>0&&tag<40)tags[tag]=v;}
 if(!tags[4]||!tags[5]||!tags[6]||tags[9]!=24)runtime_fail("NRO dynamic section");
 if(!nro_tls_ready){if(pthread_key_create(&nro_tls_key,nro_tls_free))runtime_fail("NRO TLS key");nro_tls_ready=1;}
 late.base=base;
 relocate_nro(&late,base,tags);
 snprintf(path,sizeof path,"%s/nro/%s.gates.tsv",runtime_module_dir,hex);
 load_gates(&late,path);
 size_t rx=page_up(text_end), ro_end=data_off&~(size_t)0x3fff, patch_end=page_up(late.file_size);
 if(mprotect(base,rx,PROT_READ|PROT_EXEC)||(ro_end>rx&&mprotect(base+rx,ro_end-rx,PROT_READ))||
    mprotect(base+key_off,0x4000,PROT_READ)||mprotect(base+patch_off,patch_end-patch_off,PROT_READ|PROT_EXEC))
  runtime_fail("seal NRO");
 sys_icache_invalidate(base,rx); sys_icache_invalidate(base+patch_off,patch_end-patch_off);
 index_exports(&late,base,tags);
 runtime_attach_late(&late);
 unsigned rebound=runtime_rebind_empty();
 uint64_t *guest=module; static uint64_t ro_object[24];
 ro_object[0]=ro_object[1]=(uintptr_t)ro_object;
 ro_object[4]=(uintptr_t)base; ro_object[5]=(uintptr_t)base+dyn;
 guest[0]=(uintptr_t)ro_object; ((uint32_t *)module)[2]=1; guest[2]=(uintptr_t)base; guest[3]=(uintptr_t)buffer;
 memcpy(loaded,hex,65); once=1;
 fprintf(stderr,"[cp77] nn::ro::LoadModule %s at %p (%u bytes, bss buffer %#llx, flag %d), rebound %u\n",
  hex,base,image_size,(unsigned long long)buffer_size,flags,rebound); fflush(stderr);
 if(tags[12]){fprintf(stderr,"[cp77] NRO DT_INIT %#llx\n",(unsigned long long)tags[12]);fflush(stderr);((void(*)(void))(base+tags[12]))();}
 return 0;
}
