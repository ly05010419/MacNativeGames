/* Horizon services reached by the current TOTK startup. Unknown operations fail. */
#include "runtime.h"
#include <TargetConditionals.h>
#include "ipc.h"
#include <mach/mach.h>
#include "mach_vm_compat.h"
#include <stdio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <ctype.h>
#include "game_language.h"
#include "game_data.h"
#include "game_version.h"
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include "output_memory.h"   /* HEAP_CAP / LOW_SIZE from the application pool */

#include <time.h>
#include <unistd.h>
#include <mach/mach_time.h>
/* Guest address layout. The SDK encodes IPC buffer addresses with 39 bits (HIPC descriptor bits 36..38),
   so all guest memory must lie below 2^39. Darwin arm64 keeps 0x10_0000_0000..0x70_0000_0000 reserved,
   leaving exactly 64 GiB at 0x70_0000_0000 for the alias region (the real 39-bit Horizon size, which the
   game's allocators depend on); the stack and heap regions are reserved separately below it.
   GUEST_ALIAS_HIGH (Smash / FEFW): put the alias above 2^39 so a 62 GiB AllocateAddressRegion fits; the
   low 39 bits land in Darwin's reserved window and IPC restores bit 39 via runtime_ipc_address. */
#define GUEST_ADDRESS_LIMIT (1ULL<<39)
#ifndef GUEST_ALIAS_HIGH
#define GUEST_ALIAS_HIGH 0
#endif
#define ALIAS_MIRROR_LO 0x1000000000ULL   /* GUEST_ALIAS_HIGH: the alias region starts at 2^39 + this */
#define ALIAS_SPACE_AT 0x7000000000ULL
#define ALIAS_SIZE_MAX (64ULL<<30)
/* TOTK_ALIAS_GIB: alias region size reported to the game (default 64, the real 39-bit Horizon size). An iOS app signed
   without extended virtual addressing (unavailable to personal teams) gets a much smaller map: the old 6 + 16 GiB
   reservation failed on an iPhone, while 4.75 + 16 GiB fit on an iPad (A16, iPadOS 26.7). So the largest size from 16
   down to 4 GiB that fits is chosen at startup; the game maps about 3.3 GiB of it. */
#if TARGET_OS_IPHONE
#define ALIAS_DEFAULT_GIB 16
#define ALIAS_MIN_GIB 4ULL
#else
#define ALIAS_DEFAULT_GIB 64
#endif
static uint64_t alias_len;
static uint64_t alias_requested(void){const char *e=getenv("TOTK_ALIAS_GIB");uint64_t g=e?strtoull(e,NULL,0):ALIAS_DEFAULT_GIB;if(g<1||g>64)runtime_fail("TOTK_ALIAS_GIB must be 1..64");return g<<30;}
static uint64_t alias_size(void){if(!alias_len)alias_len=alias_requested();return alias_len;}
#define ALIAS_SIZE alias_size()
#define LOW_SEARCH_FROM 0x300000000ULL
/* TOTK_DRAM_8GB (Mac, docs/mods.md): the 8 GB mode for big texture packs. Unset or "0" leaves the retail layout. */
static int dram_8gb(void){
#if TARGET_OS_IPHONE
 return 0;
#else
 static int v=-1;if(v<0){const char *e=getenv("TOTK_DRAM_8GB");v=e?(*e&&strcmp(e,"0")):runtime_texture_pack_active();
  if(!v&&runtime_texture_pack_active())runtime_fail("texture pack requires the 8 GB layout; remove TOTK_DRAM_8GB=0");}return v;
#endif
}
#if TARGET_OS_IPHONE
#define LOW_SIZE (HEAP_OFF+HEAP_CAP)   /* iOS: no slack after the heap cap; address space is scarce */
#else
#define LOW_SIZE output_low_size(dram_8gb()?8ULL<<30:6ULL<<30, HEAP_OFF, HEAP_CAP)   /* Preserve the old reservation unless the expanded heap needs more address space. */
#endif
#define STACK_OFF 0x10000000ULL
#define STACK_SIZE 0x10000000ULL
#define HEAP_OFF (STACK_OFF+STACK_SIZE+0x10000000ULL)
static uint8_t *alias_space,*low_space,*heap;
static size_t heap_size;
static unsigned char alias_pages[ALIAS_SIZE_MAX/4096];
/* 4 KiB guest pages that are unmapped but whose host 16 KiB page is still committed with old contents: only these are
   zeroed when mapped again. Every other free page is untouched anonymous memory (zero on first touch), so mapping does
   not make it resident; a fully free 16 KiB host page is handed back to the system (fresh anonymous mapping). On the
   iPhone, where the app may use about 4 GB in total, memory the game maps but never touches must stay unbacked. */
static unsigned char alias_stale[ALIAS_SIZE_MAX/4096];
static uint64_t alias_bytes;
static uint8_t user_exception_context[0x1000] __attribute__((aligned(0x1000)));
#ifdef GAME_NS2
/* GetInfo 16: the system resource size the NPDM declares (process.txt, scripts/prepare_runtime.py), as Horizon answers it.
   Donkey Kong Bananza declares 0: virtual address memory is off and the game sets a heap. A non-zero answer sends the
   Switch 2 SDK's VammManager into mapping its memory up front (GetInfo 33) - found by seedds/nxnative (8dd0c98a, MIT).
   TOTK and BotW keep the 32 MiB they were brought up with (open: whether their NPDMs declare the same). */
#define SYSTEM_RESOURCE_BUDGET runtime_game_number("process.txt","SYSTEM_RESOURCE_SIZE")
#else
#define SYSTEM_RESOURCE_BUDGET (32ULL<<20)
#endif
#ifdef GAME_BOTW
#define GAME_PROGRAM_ID 0x01007ef00011e000ULL   /* GetInfo 18 (ProgramId): Breath of the Wild */
#elif defined(GAME_NS2)
#define GAME_PROGRAM_ID GAME_TITLE_ID   /* a Switch 2 game (game_version.h) */
#else
#define GAME_PROGRAM_ID 0x0100f2c0115b6000ULL
#endif
/* The heap region (GetInfo 5) holds at least the application pool (GetInfo 6): no heap can be bigger than all the
   memory, and a pool the output / scene overlays grew (runtime_output_res_extra_bytes) needs its heap to grow with it -
   the 8 GB mode with the scene at a 4K canvas broke nninitStartup at the fixed 7 GiB (PR #1470, after PR #1515). The
   region is address space only (PROT_NONE until the game maps it), so no host memory size decides it; LOW_SIZE grows
   with it. iOS grows no pool: its cap stays the retail one. */
#define HEAP_CAP output_heap_capacity(dram_8gb()?7ULL<<30:4ULL<<30, APP_POOL)
#define APP_POOL app_pool()
#ifdef GAME_NS2
#define APP_CORE_MASK 0x3f   /* GetInfo 0: the Switch 2's six application cores (threads.c NCORE) */
#else
#define APP_CORE_MASK 7
#endif
#ifdef GAME_NS2
/* The Switch 2 leaves a game 9-10 GiB of its 12 GiB (seedds/nxnative's Bananza profile: 9; xFractals/pokopia-native's Pokopia
   profile: 10, which is taken; neither measured on the console): with a
   Switch 1 pool (3.2 GiB) Bananza's heaps did not fit (AudioSystemHeap creation returned null). Address space only until
   the game maps it. */
#define APP_POOL_DEFAULT 0x280000000ULL
#else
#define APP_POOL_DEFAULT (dram_8gb()?0x1b3400000ULL:0xcd500000ULL)
#endif
static uint64_t app_pool(void){static uint64_t v;if(!v){const char *e=getenv("TOTK_APP_POOL");uint64_t extra=(runtime_output_res_extra_bytes()+0x1fffff)&~0x1fffffULL;
 v=e?strtoull(e,NULL,0):APP_POOL_DEFAULT+extra;if(!e&&extra)fprintf(stderr,"[totk] application pool %#llx: +%llu MiB for the bigger texture heaps (TOTK_OUTPUT_RES, TOTK_RENDER_RES)\n",(unsigned long long)v,(unsigned long long)(extra>>20));}return v;}
/* TOTK: application memory pool reported to the game (default: retail 3.2 GiB, or 6.8 GiB as in an emulator's 8 GB DRAM mode with TOTK_DRAM_8GB; TOTK_OUTPUT_RES adds what its HeapDef overlay gives the texture heaps) */
#define ALIAS_START ((uintptr_t)alias_space)
#define STACK_START ((uintptr_t)low_space+STACK_OFF)
#define ASLR_START ((uintptr_t)low_space)
#if TARGET_OS_IPHONE || GUEST_ALIAS_HIGH
#define ASLR_SIZE (ALIAS_START+ALIAS_SIZE-(uintptr_t)low_space)   /* iOS / high alias: everything the process can map ends at the alias top */
#else
#define ASLR_SIZE (GUEST_ADDRESS_LIMIT-(uintptr_t)low_space)
#endif
/* GUEST_ALIAS_HIGH: IPC buffer descriptors only keep 39 bits; restore bit 39 for the mirror window. */
uint64_t runtime_ipc_address(uint64_t a){
 if(GUEST_ALIAS_HIGH&&alias_space&&a>=ALIAS_MIRROR_LO&&a<ALIAS_MIRROR_LO+ALIAS_SIZE)return a+GUEST_ADDRESS_LIMIT;
 return a;
}
static uint8_t *reserve_fixed(uint64_t at,uint64_t size){
 mach_vm_address_t a=at;   /* FIXED without OVERWRITE: fails instead of replacing an existing mapping */
 return mach_vm_map(mach_task_self(),&a,size,0,VM_FLAGS_FIXED,MEMORY_OBJECT_NULL,0,FALSE,VM_PROT_NONE,VM_PROT_ALL,VM_INHERIT_DEFAULT)==KERN_SUCCESS?(uint8_t *)(uintptr_t)a:NULL;
}
#define GUEST_ALIGN (2ULL<<20)
/* Reserve size bytes in a free gap (2 MiB aligned). The end of the map is
   not reported, so the last gap is only tried; FIXED fails there with KERN_NO_SPACE when it reaches past the end. */
static uint8_t *reserve_in_gap_from(uint64_t size,int log,uint64_t prev){
 for(;;){
  mach_vm_address_t r=prev;mach_vm_size_t rsize=0;vm_region_basic_info_data_64_t info;mach_msg_type_number_t n=VM_REGION_BASIC_INFO_COUNT_64;mach_port_t obj=MACH_PORT_NULL;
  int more=mach_vm_region(mach_task_self(),&r,&rsize,VM_REGION_BASIC_INFO_64,(vm_region_info_t)&info,&n,&obj)==KERN_SUCCESS;
  if(obj!=MACH_PORT_NULL)mach_port_deallocate(mach_task_self(),obj);
  uint64_t start=(prev+GUEST_ALIGN-1)&~(GUEST_ALIGN-1),end=more&&r<GUEST_ADDRESS_LIMIT?r:GUEST_ADDRESS_LIMIT;
  if(end>start&&end-start>=(256ULL<<20)&&log)fprintf(stderr,"[totk-mem] free %#llx..%s%#llx\n",(unsigned long long)start,more?"":"(end of map, at most) ",(unsigned long long)end);
  if(end>start&&end-start>=size){uint8_t *p=reserve_fixed(start,size);if(p)return p;}
  if(!more||r>=GUEST_ADDRESS_LIMIT||!rsize||r+rsize<=prev)return NULL;
  prev=r+rsize;
 }
}
static uint8_t *reserve_in_gap(uint64_t size,int log){
#if TARGET_OS_IPHONE
 return reserve_in_gap_from(size,log,1ULL<<32);
#else
 return reserve_in_gap_from(size,log,LOW_SEARCH_FROM);
#endif
}
/* An iOS process cannot swap anonymous guest pages to disk. NS2's retail heap
   grows beyond a 6 GB phone's RAM even before its first world draw. A shared
   file mapping preserves the guest's addresses and bytes while letting Darwin
   write back and reclaim idle pages. It is scratch memory, never save data.
   Enabled for Bananza on iOS after CPU/Metal alias/page-in and real-world
   device checks; other games and the Mac retain anonymous backing. */
static void heap_file_backing(void) {
 const char *e=getenv("TOTK_FILE_HEAP");
#if TARGET_OS_IPHONE && defined(GAME_DKB)
 if(e&&!atoi(e))return;
#else
 if(!e||!atoi(e))return;
#endif
 const char *tmp=getenv("TMPDIR");if(!tmp||!*tmp)tmp="/tmp";
 char path[PATH_MAX];int len=snprintf(path,sizeof path,"%s/totk-heap-XXXXXX",tmp);
 if(len<0||(size_t)len>=sizeof path)runtime_fail("guest heap backing path");
 int fd=mkstemp(path);if(fd<0)runtime_fail("create guest heap backing");
 /* The mapping holds the vnode after close. Unlink now so a crash cannot
    leave a multi-GB cache behind, and a later launch always starts at zero. */
 if(unlink(path)||ftruncate(fd,(off_t)HEAP_CAP)){
  int saved=errno;close(fd);errno=saved;runtime_fail("size guest heap backing");
 }
 void *p=mmap(heap,HEAP_CAP,PROT_NONE,MAP_SHARED|MAP_FIXED,fd,0);
 int saved=errno;close(fd);errno=saved;
 if(p!=heap)runtime_fail("map guest heap backing");
 fprintf(stderr,"[totk-mem] guest heap: shared scratch-file backing, %llu MiB address space; bytes retained on page-out, file removed on exit\n",(unsigned long long)(HEAP_CAP>>20));
}
static void memory_init(void) {
 if(alias_space)return;
#if TARGET_OS_IPHONE
 /* iOS: stack+heap and the alias region go side by side in one reservation (ASLR_SIZE spans both), placed in the lowest
    free gap that holds them. The free space depends on the device, so the alias region shrinks from the requested size
    to ALIAS_MIN_GIB before giving up (logging the free gaps); TOTK_ALIAS_GIB pins one size. */
 uint64_t want=alias_requested(),least=getenv("TOTK_ALIAS_GIB")?want:(ALIAS_MIN_GIB<<30);
 for(uint64_t a=want;a>=least&&!low_space;a-=1ULL<<30)if((low_space=reserve_in_gap(LOW_SIZE+a,0)))alias_len=a;
 if(!low_space){reserve_in_gap(UINT64_MAX,1);runtime_fail("reserve guest stack, heap and alias regions");}
 alias_space=low_space+LOW_SIZE;
#elif GUEST_ALIAS_HIGH
 /* Smash / FEFW: alias above 2^39 so AllocateAddressRegion(0xf80000000) fits; low 39 bits mirror into Darwin's reserved window. */
 alias_space=reserve_fixed(GUEST_ADDRESS_LIMIT+ALIAS_MIRROR_LO,ALIAS_SIZE);
 if(!alias_space)runtime_fail("reserve the alias region above 2^39");
 for(uint64_t from=LOW_SEARCH_FROM;!low_space;){
  uint8_t *p=reserve_in_gap_from(LOW_SIZE,0,from);if(!p)break;
  if((uintptr_t)p+LOW_SIZE<=ALIAS_MIRROR_LO||(uintptr_t)p>=ALIAS_MIRROR_LO+ALIAS_SIZE){low_space=p;break;}
  mach_vm_deallocate(mach_task_self(),(mach_vm_address_t)(uintptr_t)p,LOW_SIZE);from=ALIAS_MIRROR_LO+ALIAS_SIZE;
 }
 if(!low_space){reserve_in_gap(UINT64_MAX,1);runtime_fail("reserve guest stack and heap below 2^39 outside the alias mirror");}
#else
 alias_space=reserve_fixed(ALIAS_SPACE_AT,ALIAS_SIZE);
 if(alias_space)for(uint64_t at=LOW_SEARCH_FROM;at+LOW_SIZE<=ALIAS_SPACE_AT&&!low_space;at+=1ULL<<30)low_space=reserve_fixed(at,LOW_SIZE);
 if(!low_space){
  /* macOS 27: the shared cache fills 0x1_8000_0000..0xF_C000_0000 and the system reserves ~24 GiB at a random place in
     0x70_0000_0000..2^39, so neither fixed region fits. As on iOS, put stack+heap and the alias region side by side in one
     free hole, shrinking the alias region (the game uses < 3 GiB of it) until it fits. TOTK_ALIAS_GIB pins one size. */
  if(alias_space)mach_vm_deallocate(mach_task_self(),(mach_vm_address_t)(uintptr_t)alias_space,ALIAS_SIZE);
  alias_space=NULL;
  uint64_t want=alias_requested(),least=getenv("TOTK_ALIAS_GIB")?want:(8ULL<<30);
  for(uint64_t g=want;!low_space;g-=4ULL<<30){
   for(uint64_t at=LOW_SEARCH_FROM;at+LOW_SIZE+g<=GUEST_ADDRESS_LIMIT&&!low_space;at+=1ULL<<30)
    if((low_space=reserve_fixed(at,LOW_SIZE+g)))alias_len=g;
   if(g<least+(4ULL<<30))break;
  }
  if(!low_space){
   /* ASLR can leave only ~13 GiB holes, or a 14 GiB hole missed by the old
      1 GiB stride. Preserve successful layouts; only a previously failing
      startup queries exact gaps, then tries separate stack/heap and alias
      reservations (already supported by the original fixed layout). */
   for(uint64_t g=want;!low_space;g-=4ULL<<30){
    if((low_space=reserve_in_gap(LOW_SIZE+g,0))){alias_space=low_space+LOW_SIZE;alias_len=g;break;}
    /* Keep low below alias: GetInfo's ASLR span and QueryMemory use that order,
       including an explicit TOTK_ALIAS_GIB smaller than LOW_SIZE. */
    uint8_t *separate_low=reserve_in_gap(LOW_SIZE,0);
    if(separate_low){
     if((alias_space=reserve_in_gap_from(g,0,(uintptr_t)separate_low+LOW_SIZE))){low_space=separate_low;alias_len=g;break;}
     mach_vm_deallocate(mach_task_self(),(mach_vm_address_t)(uintptr_t)separate_low,LOW_SIZE);
    }
    if(g<least+(4ULL<<30))break;
   }
  }
  if(!low_space)runtime_fail(getenv("TOTK_ALIAS_GIB")?"reserve guest stack, heap and the TOTK_ALIAS_GIB alias region below 2^39":"reserve guest stack, heap and alias regions below 2^39");
  if(!alias_space)alias_space=low_space+LOW_SIZE;
 }
#endif
 heap=low_space+HEAP_OFF;heap_file_backing();
 fprintf(stderr,"[totk] guest layout: alias %#llx+%#llx stack %#llx+%#llx heap %#llx (cap %#llx)\n",(unsigned long long)ALIAS_START,ALIAS_SIZE,(unsigned long long)STACK_START,STACK_SIZE,(unsigned long long)(uintptr_t)heap,HEAP_CAP);
}
/* Scoped stack moves: independent host backing, copy back on unmap.
 * Logical accounting is 4 KiB; Darwin protections are rounded to 16 KiB.
 * The leading/trailing partial source pages cannot be isolated on this host.
 */
static pthread_mutex_t memory_lock=PTHREAD_MUTEX_INITIALIZER;
typedef struct{uint64_t dst,src,size;} StackMap;static StackMap stack_maps[4096];static unsigned nstack_maps;
static int overlaps(uint64_t a,uint64_t n,uint64_t b,uint64_t m){return a<b+m&&b<a+n;}
static uint64_t stack_move(int unmap,uint64_t dst,uint64_t src,uint64_t size){
 if(!size||((dst|src|size)&4095))return 0xcc01;
 if(dst<STACK_START||size>STACK_SIZE||dst-STACK_START>STACK_SIZE-size)return 0xdc01;
 int inHeap=src>=(uintptr_t)heap&&size<=heap_size&&src-(uintptr_t)heap<=heap_size-size;
 uint64_t aliasStart=ALIAS_START;
 int inAlias=src>=aliasStart&&size<=ALIAS_SIZE&&src-aliasStart<=ALIAS_SIZE-size;
 int inModule=0;
 if(!inHeap&&!inAlias){
  uint64_t b=0,s=0;unsigned st=0,pe=0,at=0;
  /* FEFW's nn::os worker threads use a 16 KiB stack carved from main's BSS
     (main+0x22a7xxx): MapMemory(dst, src, size) may source from module image
     memory, not only the heap or alias pools. */
  if(runtime_module_query(src,&b,&s,&st,&pe,&at)&&st&&st!=0x10)inModule=1;
 }
 if(!inHeap&&!inAlias&&!inModule)return 0xdc01;
 pthread_mutex_lock(&memory_lock);
 if(inAlias){unsigned first=(unsigned)((src-aliasStart)/4096);for(uint64_t i=0;i<size/4096;i++)if(!alias_pages[first+i]){pthread_mutex_unlock(&memory_lock);return 0xdc01;}}

 unsigned found=nstack_maps;for(unsigned i=0;i<nstack_maps;i++)if(stack_maps[i].dst==dst&&stack_maps[i].src==src&&stack_maps[i].size==size)found=i;
 uint64_t lo=dst&~0x3fffULL,hi=(dst+size+0x3fff)&~0x3fffULL;
 uint64_t slo=(src+0x3fff)&~0x3fffULL,shi=(src+size)&~0x3fffULL;
 if(unmap){
  if(found==nstack_maps){pthread_mutex_unlock(&memory_lock);return 0xd401;}
  if(shi>slo&&mprotect((void *)slo,shi-slo,PROT_READ|PROT_WRITE))runtime_fail("restore moved stack source");
  memcpy((void *)src,(const void *)dst,size);stack_maps[found]=stack_maps[--nstack_maps];
  for(uint64_t page=lo;page<hi;page+=0x4000){int used=0;for(unsigned i=0;i<nstack_maps;i++)if(overlaps(page,0x4000,stack_maps[i].dst,stack_maps[i].size))used=1;
   if(!used&&mprotect((void *)page,0x4000,PROT_NONE))runtime_fail("decommit moved stack");}
 }else{
  if(nstack_maps==4096){pthread_mutex_unlock(&memory_lock);return 0xd401;}
  for(unsigned i=0;i<nstack_maps;i++)if(overlaps(dst,size,stack_maps[i].dst,stack_maps[i].size)||overlaps(src,size,stack_maps[i].src,stack_maps[i].size)){pthread_mutex_unlock(&memory_lock);return 0xdc01;}
  if(mprotect((void *)lo,hi-lo,PROT_READ|PROT_WRITE))runtime_fail("commit moved stack");memcpy((void *)dst,(const void *)src,size);
  if(shi>slo&&mprotect((void *)slo,shi-slo,PROT_NONE))runtime_fail("protect moved stack source");
  stack_maps[nstack_maps++]=(StackMap){dst,src,size};
 }
 pthread_mutex_unlock(&memory_lock);return 0;
}
static uint64_t alias_map(int unmap,uint64_t addr,uint64_t size){
 uint64_t start=ALIAS_START;
 if(!size||((addr|size)&4095))return 0xcc01;
 if(addr<start||size>ALIAS_SIZE||addr-start>ALIAS_SIZE-size)return 0xdc01;
 pthread_mutex_lock(&memory_lock);unsigned first=(unsigned)((addr-start)/4096),count=(unsigned)(size/4096);
 /* Horizon MapPhysicalMemory maps only the pages of the range that are still unmapped and leaves mapped pages (and their
    contents) untouched; TOTK's physical-memory heaps grow by re-mapping ranges that overlap what they already own. */
 uint64_t fresh=0;if(!unmap)for(unsigned i=0;i<count;i++)if(!alias_pages[first+i])fresh+=4096;
 /* Physical-memory resource reservation failure is LimitReached (132), not
    InvalidCurrentMemory (106). The original SDK maps LimitReached to its
    recoverable out-of-memory result; 0xd401 makes AllocateMemoryPages abort. */
 if(!unmap&&fresh+alias_bytes+heap_size+runtime_image_bytes()>APP_POOL){
  pthread_mutex_unlock(&memory_lock);
  const char *negative=getenv("TOTK_PROBE_NEGATIVE");
  return negative&&atoi(negative)==14?0xd401:0x10801;
 }
 if(unmap){
  for(unsigned i=0;i<nstack_maps;i++)if(overlaps(addr,size,stack_maps[i].src,stack_maps[i].size)){pthread_mutex_unlock(&memory_lock);return 0xdc01;}
  uint64_t released=0;for(unsigned i=0;i<count;i++)if(alias_pages[first+i]){alias_pages[first+i]=0;alias_stale[first+i]=1;released+=4096;}alias_bytes-=released;
  uint64_t low=addr&~0x3fffULL,high=(addr+size+0x3fff)&~0x3fffULL;
  for(uint64_t page=low;page<high;page+=0x4000){unsigned p=(unsigned)((page-start)/4096);if(!alias_pages[p]&&!alias_pages[p+1]&&!alias_pages[p+2]&&!alias_pages[p+3]){
   if(mmap((void *)page,0x4000,PROT_NONE,MAP_FIXED|MAP_PRIVATE|MAP_ANON,-1,0)!=(void *)page)runtime_fail("decommit physical alias page");
   memset(alias_stale+p,0,4);}}
 }else if(fresh){
  uint64_t low=addr&~0x3fffULL,high=(addr+size+0x3fff)&~0x3fffULL;
  if(mprotect((void *)low,high-low,PROT_READ|PROT_WRITE))runtime_fail("commit physical alias pages");
  for(unsigned i=0;i<count;i++)if(!alias_pages[first+i]){   /* new pages only: zero-filled like fresh pool pages */
   if(alias_stale[first+i]){memset((void *)(addr+(uint64_t)i*4096),0,4096);alias_stale[first+i]=0;}
   alias_pages[first+i]=1;}
  alias_bytes+=fresh;
 }
 pthread_mutex_unlock(&memory_lock);return 0;
}
uint64_t runtime_heap_base(void){return (uintptr_t)heap;}
/* Guest memory the game has committed (heap size + mapped alias pages), for memory reports (iOS app monitor). */
void runtime_guest_committed(uint64_t *heap_bytes,uint64_t *alias_mapped){*heap_bytes=heap_size;*alias_mapped=alias_bytes;}
/* Physical memory behind the guest regions (stack+heap and alias): resident pages, of which dirty, and pages the system
   compressed. Committed sizes overstate what the game uses; these are what count against the iOS memory limit. */
static void region_pages(uint64_t a,uint64_t end,uint64_t *resident,uint64_t *dirty,uint64_t *compressed){
 while(a<end){vm_address_t va=(vm_address_t)a;vm_size_t vs=0;natural_t depth=0;vm_region_submap_info_data_64_t info;mach_msg_type_number_t cnt=VM_REGION_SUBMAP_INFO_COUNT_64;
  if(vm_region_recurse_64(mach_task_self(),&va,&vs,&depth,(vm_region_recurse_info_t)&info,&cnt)!=KERN_SUCCESS||va>=end)break;
  *resident+=(uint64_t)info.pages_resident*vm_page_size;*dirty+=(uint64_t)info.pages_dirtied*vm_page_size;*compressed+=(uint64_t)info.pages_swapped_out*vm_page_size;
  a=(uint64_t)va+vs;}
}
void runtime_guest_resident(uint64_t *resident,uint64_t *dirty,uint64_t *compressed){
 *resident=*dirty=*compressed=0;if(!low_space)return;
 region_pages((uintptr_t)low_space,(uintptr_t)low_space+LOW_SIZE,resident,dirty,compressed);
 region_pages(ALIAS_START,ALIAS_START+ALIAS_SIZE,resident,dirty,compressed);
}
static void host_diag_init(void) { fprintf(stderr,"[totk] native diagnostics initialized\n"); }
static void host_oe_init(void) { fprintf(stderr,"[totk] application environment: local macOS process\n"); }
#if defined(GAME_BOTW) || defined(GAME_DKB)
void runtime_aoc_announce(void); int runtime_aoc_count(void); int runtime_aoc_list(int *out,int offset,int count);   /* aoc_romfs.c */
static void host_aoc_init(void) { runtime_aoc_announce(); }   /* aoc_romfs.c: the DLC volumes (botw.md) */
static int host_aoc_count(void) { return runtime_aoc_count(); }
static int host_aoc_list(int *out,int offset,int count) {
 if(offset<0||count<0)runtime_fail("invalid add-on content list range");return runtime_aoc_list(out,offset,count);
}
#else
static void host_aoc_init(void) { fprintf(stderr,"[totk] add-on content: no DLC\n"); }
static int host_aoc_count(void) { return 0; }
static int host_aoc_list(int *out,int offset,int count) {
 (void)out;if(offset<0||count<0)runtime_fail("invalid add-on content list range");return 0;
}
#endif
static void host_error_init(void) { fprintf(stderr,"[totk] error contexts: local diagnostics\n"); }
static void host_fs_init(void) { runtime_fs_init(); }
static void host_pctl_init(void) { fprintf(stderr,"[totk] local application parental controls initialized\n"); }
static void host_abort_init(void) { fprintf(stderr,"[totk] native crash observer initialized\n"); }
static void observed_os_init(uint64_t h,uint64_t args) {
 fprintf(stderr,"[totk] ENTER nnosInitialize\n");((void(*)(uint64_t,uint64_t))runtime_symbol("nnosInitialize"))(h,args);fprintf(stderr,"[totk] RETURN nnosInitialize\n");
}
static void observed_sdk_init(void) { fprintf(stderr,"[totk] ENTER nninitInitializeSdkModule\n");((void(*)(void))runtime_symbol("nninitInitializeSdkModule"))();fprintf(stderr,"[totk] RETURN nninitInitializeSdkModule\n"); }
static void observed_startup(void) { fprintf(stderr,"[totk] ENTER nninitStartup\n");((void(*)(void))runtime_symbol("nninitStartup"))();fprintf(stderr,"[totk] RETURN nninitStartup\n"); }
static void observed_main(void) { fprintf(stderr,"[totk] ENTER nnMain\n");((void(*)(void))runtime_symbol("nnMain"))();fprintf(stderr,"[totk] RETURN nnMain\n"); }
static void cpu_boost(int mode) { if(mode<0||mode>2)runtime_fail("unknown CPU boost mode");fprintf(stderr,"[totk] CPU boost request %d: macOS manages CPU frequency\n",mode); }
/* TOTK_OPERATION_MODE=handheld reports the Switch handheld mode (oe OperationMode 0, PerformanceMode Normal 0) instead of
   docked (1, Boost 1): the game then uses its own handheld settings (1280x720 output, lower internal resolution), which
   Nintendo made for half the docked GPU clock. Read once; any other value stops the start. */
static int handheld_mode(void) {static int v=-1;if(v<0){const char *e=getenv("TOTK_OPERATION_MODE");int h;if(!e||!strcmp(e,"docked"))h=0;else if(!strcmp(e,"handheld"))h=1;else runtime_fail("TOTK_OPERATION_MODE must be docked or handheld");
 fprintf(stderr,"[totk] operation mode reported to the game: %s\n",h?"handheld (performance normal)":"docked (performance boost)");v=h;}return v;}
int runtime_handheld_mode(void){return handheld_mode();}   /* runtime/input.c: the pad is the handheld controller then */
static int operation_mode(void) {return handheld_mode()?0:1;}
static int performance_mode(void) {return handheld_mode()?0:1;}
/* nn::oe::GetDisplayVersion: control.nacp's DisplayVersion (char[16]) through IApplicationFunctions, which the host does not
   serve, so the SDK read a null proxy (Donkey Kong Bananza at its start; from games/xc3's copy of this file). The build's
   version (game_version.h); a dump folder has no control data to read the real one from. */
static void display_version(char *out) {if(!out)runtime_fail("display version output pointer");memset(out,0,16);snprintf(out,16,"%s",TOTK_GAME_VERSION);}
static int focus_policy;
static void focus_mode(int mode) {if(mode<0||mode>3)runtime_fail("unknown focus handling mode");focus_policy=mode;runtime_startup_checkpoint((uintptr_t)__builtin_return_address(0));fprintf(stderr,"[totk] focus policy stored: %d (window lifecycle pending)\n",focus_policy);}
static int focus_state(void) {return runtime_front_focus();}
static unsigned resume_notification,operation_notification,performance_notification;
static void resume_enabled(unsigned value) {resume_notification=value&255;}
static void operation_enabled(unsigned value) {operation_notification=value&255;}
static void performance_enabled(unsigned value) {performance_notification=value&255;}
static uint32_t performance_configuration[2];
static void performance_config(int mode,int cfg) {if(mode<0||mode>1)runtime_fail("invalid performance mode");performance_configuration[mode]=(uint32_t)cfg;fprintf(stderr,"[totk] performance request mode=%d cfg=%x: native macOS scheduling\n",mode,(uint32_t)cfg);}
/* The game's language: TOTK_LANG as given (a Switch language code), otherwise from a locale: TOTK_LOCALE, which the
   launcher sets to the app's first preferred language (BCP 47, e.g. "pt-BR"; it follows a per-app language), or else
   the Mac's current locale, mapped by game_language.h (regional variants as on the console: en-GB, fr-CA, es-419, and pt-BR
   only in the 1.4.3 build and in Breath of the Wild 1.9.0, whose RomFS have the official USpt text). */
static uint64_t desired_language(void) {
 const char *explicit=getenv("TOTK_LANG");char code[8]={0};
 if(explicit){if(strlen(explicit)>7)runtime_fail("language code too long");memcpy(code,explicit,strlen(explicit));}
 else {
  char language[16]={0},script[8]={0},region[4]={0};const char *tag=getenv("TOTK_LOCALE");
  if(tag&&*tag){
   size_t n=strcspn(tag,"-_");if(n<sizeof(language))memcpy(language,tag,n);
   for(const char *p=tag+n;*p;){p+=strspn(p,"-_");size_t k=strcspn(p,"-_");
    if(k==2&&isalpha((unsigned char)p[0])&&isalpha((unsigned char)p[1])){region[0]=(char)toupper((unsigned char)p[0]);region[1]=(char)toupper((unsigned char)p[1]);region[2]=0;}
    if(k==3&&isdigit((unsigned char)p[0])&&isdigit((unsigned char)p[1])&&isdigit((unsigned char)p[2]))memcpy(region,p,3);   /* UN M.49, e.g. es-419 */
    if(k==4&&!script[0]&&isalpha((unsigned char)p[0])&&isalpha((unsigned char)p[3])){for(size_t i=0;i<4;i++)script[i]=(char)(i?tolower((unsigned char)p[i]):toupper((unsigned char)p[i]));}
    p+=k;}
  } else {
   CFLocaleRef locale=CFLocaleCopyCurrent();
   CFStringRef value=CFLocaleGetValue(locale,kCFLocaleLanguageCode);
   if(value)CFStringGetCString(value,language,sizeof(language),kCFStringEncodingUTF8);
   value=CFLocaleGetValue(locale,kCFLocaleScriptCode);
   if(value)CFStringGetCString(value,script,sizeof(script),kCFStringEncodingUTF8);
   value=CFLocaleGetValue(locale,kCFLocaleCountryCode);
   if(value)CFStringGetCString(value,region,sizeof(region),kCFStringEncodingUTF8);CFRelease(locale);
  }
#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190)
  const int brazil=1;
#else
  const int brazil=0;
#endif
  const char *selected=game_language(language,script,region,brazil);
  memcpy(code,selected,strlen(selected));
 }
 uint64_t result;memcpy(&result,code,8);
 fprintf(stderr,"[totk] language: %s (TOTK_LANG=%s TOTK_LOCALE=%s)\n",code,explicit?explicit:"-",getenv("TOTK_LOCALE")?getenv("TOTK_LOCALE"):"-");
 return result;
}
/* One line per game allocation came in bursts of 1000-3000 while the world streams (each a write to the log),
   so only failures are logged unless TOTK_TRACE_ALLOC=1. */
static int trace_alloc(void){static int v=-1;if(v<0){const char *e=getenv("TOTK_TRACE_ALLOC");v=e&&*e&&strcmp(e,"0");}return v;}
static uint32_t observed_region(uint64_t *out,uint64_t size){
 uint8_t *fn=runtime_symbol("_ZN2nn2os21AllocateAddressRegionEPmm");uint32_t r=((uint32_t(*)(uint64_t *,uint64_t))fn)(out,size);
 if(r||trace_alloc())fprintf(stderr,"[totk] AllocateAddressRegion size=%llx result=%x address=%llx\n",(unsigned long long)size,r,(unsigned long long)(r?0:*out));
 if(r&&getenv("TOTK_TRACE_VAMM")){
  uint8_t *sdk=fn-0x12ca60;uint64_t root;memcpy(&root,sdk+0xd16bb8,8);uint64_t *v=(void *)(uintptr_t)(root+0x418);
  for(unsigned i=0;i<10;i++)fprintf(stderr,"[totk] VAMM +%x=%llx\n",i*8,(unsigned long long)v[i]);
  if(v[8]){uint64_t *a=(void *)(uintptr_t)v[8];for(unsigned i=0;i<12;i++)fprintf(stderr,"[totk] allocator +%x=%llx\n",i*8,(unsigned long long)a[i]);if(a[2]){uint64_t *node=(void *)(uintptr_t)a[2];for(unsigned i=0;i<12;i++)fprintf(stderr,"[totk] node +%x=%llx\n",i*8,(unsigned long long)node[i]);}}
 }
 return r;
}
static uint32_t observed_pages(uint64_t addr,uint64_t size){uint32_t r=((uint32_t(*)(uint64_t,uint64_t))runtime_symbol("_ZN2nn2os19AllocateMemoryPagesEmm"))(addr,size);if(r||trace_alloc())fprintf(stderr,"[totk] AllocateMemoryPages address=%llx size=%llx result=%x\n",(unsigned long long)addr,(unsigned long long)size,r);return r;}
 /* FEFW / Switch-2 games: nninitStartup calls StandardAllocator::Initialize(nullptr, 36–62 GiB).
    Cap that VAMM request to alias room (node reach after B7 + 256 MiB later), same formula as mk8d's
    OBS_STDALLOC_INIT gate. TOTK_STDALLOC_CAP overrides. Non-null addr heaps are left alone. */
 #define STDALLOC_LATER 0x10000000ull
 /* A zero-size StandardAllocator::Allocate returns this (SDK malloc semantics: valid pointer, not
    NULL — see the hook below); the host allocator is never asked. */
 static unsigned char stdalloc_zero_block[64] __attribute__((aligned(16)));
 static uint64_t stdalloc_size_cap(uint64_t size){
  const char *e=getenv("TOTK_STDALLOC_CAP");uint64_t reach=0x3e00000ull,cap;
  if(e&&*e)cap=strtoull(e,NULL,0);
  else{
   uint64_t alias=ALIAS_SIZE,pool=APP_POOL;
   uint64_t room=alias>reach+STDALLOC_LATER?(alias-reach-STDALLOC_LATER)&~0x1ffffffull:0;
   uint64_t pool_room=pool>STDALLOC_LATER?(pool-STDALLOC_LATER)&~0x1ffffffull:0;
   cap=room&&pool_room?(room<pool_room?room:pool_room):(room?room:pool_room);
  }
  if(!cap||size<=cap)return size;
  fprintf(stderr,"[totk] StandardAllocator::Initialize(nullptr, %#llx) capped to %#llx (%s)\n",
   (unsigned long long)size,(unsigned long long)cap,e&&*e?"TOTK_STDALLOC_CAP":"alias/APP_POOL room");
  return cap;
 }
 static void observed_stdalloc_init_pvmb(void *self,void *addr,uint64_t size,uint32_t flag){
  if(!addr)size=stdalloc_size_cap(size);
  ((void(*)(void*,void*,uint64_t,uint32_t))runtime_symbol("_ZN2nn3mem17StandardAllocator10InitializeEPvmb"))(self,addr,size,flag);
 }
 static void observed_stdalloc_init_pvm(void *self,void *addr,uint64_t size){
  if(!addr)size=stdalloc_size_cap(size);
  ((void(*)(void*,void*,uint64_t))runtime_symbol("_ZN2nn3mem17StandardAllocator10InitializeEPvm"))(self,addr,size);
 }
 static void *observed_stdalloc_alloc(void *self,uint64_t size,uint64_t align){
  if(trace_alloc())fprintf(stderr,"[totk] StandardAllocator::Allocate size=%llx align=%llx\n",(unsigned long long)size,(unsigned long long)align);
  /* SDK malloc semantics: a zero-size allocation returns a valid, unique pointer, not NULL —
     the game aborted in nnMain when the host allocator answered NULL for one. */
  if(!size)return (void *)stdalloc_zero_block;
  void *p=((void *(*)(void*,uint64_t,uint64_t))runtime_symbol("_ZN2nn3mem17StandardAllocator8AllocateEmm"))(self,size,align);
  if(!p)fprintf(stderr,"[totk] StandardAllocator::Allocate size=%llx align=%llx returned NULL\n",(unsigned long long)size,(unsigned long long)align);
  return p;
 }
 /* Probe: the sdk's own pthread_mutex_lock takes this path only when the caller's mutex is already
    locked by some thread and its type is not recursive (sdk+0x171cbc b.ne 0x171d24, patched to bl the
    nnmem_nlib_debug_break PLT stub, which this observer entry redirects here). Log the lock word and the
    current guest thread's view of itself, then let the shim fall through to its EDEADLK (35) return. */
 __attribute__((naked)) static void *probe_x19(void){ __asm__ volatile("mov x0,x19\n\tret"); }   /* the shim's x19 still holds the mutex (0x171c94 mov x19,x0) */
 static void runtime_lock_probe(void *locked){
  void *m=probe_x19();
  extern pthread_key_t runtime_keys[8];
  void *tls=pthread_getspecific(runtime_keys[1]),*tlr=pthread_getspecific(runtime_keys[2]);
  uint32_t w4=m?*(volatile uint32_t *)((char *)m+4):0;
  uint32_t t_tlr=tlr?*(uint32_t *)((char *)tlr+0x110):0xdead0000,t_tls=tls?*(uint32_t *)((char *)tls+0x110):0xdead0000;
  fprintf(stderr,"[totk] lock-probe mutex=%p word4=%08x tls+110=%08x tlr+110=%08x islocked=%u\n",
   m,w4,t_tls,t_tlr,(unsigned)(uintptr_t)locked);
 }
 /* Probe: which SystemEvents does the game poll, and what handle do they hold? TryWaitSystemEvent
    dispatches on [ev+0x28] (1 = kernel-event path, 2 = attached InterProcessEvent) and TryWaitInter
    ProcessEvent passes [ev+0x14] (the readable handle) to svc ResetSignal — handle 0 means the attach
    received no handle (sdk+0x166e30 stp w1,w3,[x0,#0x14]). */
 static void observed_try_wait_system_event(void *ev){
  static int logged; if(logged<8){logged++;
   unsigned char st=ev?*(volatile unsigned char *)((char *)ev+0x28):0;
   uint32_t rd=ev?*(volatile uint32_t *)((char *)ev+0x14):0, wr=ev?*(volatile uint32_t *)((char *)ev+0x18):0;
   fprintf(stderr,"[totk] TryWaitSystemEvent ev=%p state=%u readable=%#x writable=%#x\n",ev,st,rd,wr);}
  ((void(*)(void *))runtime_symbol("_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE"))(ev);
 }
 static void observed_attach_readable(void *ev,uint32_t readable,uint32_t inheritable,uint32_t clear_mode){
  static int logged; if(logged<8){logged++;
   void *lr=__builtin_return_address(0);
   fprintf(stderr,"[totk] AttachReadableHandleToSystemEvent ev=%p readable=%#x inherit=%u clear=%u lr=%p\n",ev,readable,inheritable,clear_mode,lr);}
  ((void(*)(void *,uint32_t,uint32_t,uint32_t))runtime_symbol("_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE"))(ev,readable,inheritable,clear_mode);
 }
 /* Diagnostic: the BGM wait path (main+0x1907620) calls __throw_system_error(errno,"condition_variable
    timed_wait failed") when pthread_cond_clockwait returns an errno other than 0 or ETIMEDOUT. Log the
    code so we know which musl/SdkConditionVariable branch fired, then let the real throw proceed. */
 static void observed_throw_system_error(int code,const char *msg){
  static int logged; if(logged<6){logged++;
   fprintf(stderr,"[totk] __throw_system_error code=%d (%s) msg=%s\n",code,strerror(code),msg?msg:"");}
  ((void(*)(int,const char *))runtime_symbol("_ZNSt3__120__throw_system_errorEiPKc"))(code,msg);
 }
 /* Diagnostic: nn::diag::detail::AbortImpl is reached through several wrappers whose frame chains the
    unwinder reads imperfectly (LR=main+0x1906bc4 looked stale). The direct hook reports the true guest
    return address of every abort call. */
 static void observed_abort_impl_v(int code,const char *msg){
  static int logged; if(logged<6){logged++;
   void *lr=__builtin_return_address(0);
   fprintf(stderr,"[totk] AbortImpl(code=%d msg=%s) caller=%p\n",code,msg?msg:"",lr);}
  ((void(*)(int,const char *))runtime_symbol("_ZN2nn4diag6detail9AbortImplEPKcS3_S3_iPKNS_6ResultEPKNS_2os17UserExceptionInfoES3_z"))(code,msg);
 }
 static void observed_abort_impl(void){
  static int logged; if(logged<6){logged++;
   void *lr=__builtin_return_address(0);
   fprintf(stderr,"[totk] AbortImpl() caller=%p\n",lr);}
  ((void(*)(void))runtime_symbol("_ZN2nn4diag6detail9AbortImplEv"))();
 }
#ifdef GAME_DKB
void *runtime_bananza_memcpy(void *,const void *,size_t);
#elif defined(GAME_POKOPIA)
void *runtime_pokopia_memcpy(void *,const void *,size_t);
#endif

/* TOTK_FONT_LOG: the game's text engine is sdk code (nn::font::ll::ScalableFontEngine); its Initialize/LoadFont/SetFont
   return a Result the game may swallow. Print the arguments and the result of the first calls. */
/* TOTK_FONT_LOG: the engine is sdk code reached two ways (imported calls and its own vtable inside sdk), so the ctor, the
   font decoder and the glyphmap acquisition each get a hook: whichever one the game reaches tells where text stops. */
static int font_log_on(void);
static void *observed_font_ctor(void *self) {
    ((void (*)(void *))runtime_symbol("_ZN2nn6fontll18ScalableFontEngineC1Ev"))(self);
    if (font_log_on()) fprintf(stderr, "[font] ctor(self=%p)\n", self);
    return self;
}
static uint64_t observed_font_decode(const void *data, uint64_t size, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (font_log_on()) { const unsigned char *d = (const unsigned char *)data;
        fprintf(stderr, "[font] Decode(data=%p size=%llu a2=%#llx) head=%02x%02x%02x%02x\n",
                data, (unsigned long long)size, (unsigned long long)a2,
                d ? d[0] : 0, d ? d[1] : 0, d ? d[2] : 0, d ? d[3] : 0); }
    return ((uint64_t (*)(const void *, uint64_t, uint64_t, uint64_t, uint64_t))
            runtime_symbol("_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvjPFmPvmS3_mS3_mS3_mEPKh"))(data, size, a2, a3, a4);
}
static uint64_t observed_font_glyph(void *self, uint64_t code, uint64_t a2, uint64_t a3) {
    uint64_t r = ((uint64_t (*)(void *, uint64_t, uint64_t, uint64_t))
                  runtime_symbol("_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt"))(self, code, a2, a3);
    if (font_log_on()) fprintf(stderr, "[font] AcquireGlyphmap(code=%llu) -> %#llx\n", (unsigned long long)code, (unsigned long long)r);
    return r;
}
static int font_log_on(void){static int on=-1;if(on<0)on=getenv("TOTK_FONT_LOG")!=NULL;return on;}
static int observed_font_init(void *work,unsigned size){
 int r=((int(*)(void*,unsigned))runtime_symbol("_ZN2nn6fontll18ScalableFontEngine10InitializeEPvj"))(work,size);
 if(font_log_on())fprintf(stderr,"[font] Initialize(work=%p size=%u) -> %#x\n",work,size,r);
 return r;
}
static int observed_font_load(void *self,char *name,const void *data,unsigned size,unsigned index){
 int r=((int(*)(void*,char*,const void*,unsigned,unsigned))runtime_symbol("_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj"))(self,name,data,size,index);
 if(font_log_on()){const unsigned char *d=(const unsigned char *)data;
  fprintf(stderr,"[font] LoadFont(self=%p name=%s data=%p size=%u index=%u) -> %#x head=%02x%02x%02x%02x\n",
   self,name?name:"(null)",data,size,index,r,d?d[0]:0,d?d[1]:0,d?d[2]:0,d?d[3]:0);}
 return r;
}
static int observed_font_set(void *self,char *name){
 int r=((int(*)(void*,char*))runtime_symbol("_ZN2nn6fontll18ScalableFontEngine7SetFontEPc"))(self,name);
 if(font_log_on())fprintf(stderr,"[font] SetFont(self=%p name=%s) -> %#x\n",self,name?name:"(null)",r);
 return r;
}
void *runtime_observer(const char *name) {
#ifdef GAME_DKB
 if(!strcmp(name,"memcpy"))return runtime_bananza_memcpy;
#elif defined(GAME_POKOPIA)
 if(!strcmp(name,"memcpy"))return runtime_pokopia_memcpy;
#endif
 static const struct {const char *name;void *fn;} entries[]={
 {"_ZN2nn2os21AllocateAddressRegionEPmm",observed_region},{"_ZN2nn2os19AllocateMemoryPagesEmm",observed_pages},
  {"_ZN2nn3mem17StandardAllocator10InitializeEPvmb",observed_stdalloc_init_pvmb},
  {"_ZN2nn3mem17StandardAllocator10InitializeEPvm",observed_stdalloc_init_pvm},
  {"_ZN2nn3mem17StandardAllocator8AllocateEmm",observed_stdalloc_alloc},
  {"nnmem_nlib_debug_break",runtime_lock_probe},
  {"_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE",observed_try_wait_system_event},
  {"_ZN2nn6fontll18ScalableFontEngine10InitializeEPvj",observed_font_init},
 {"_ZN2nn6fontll18ScalableFontEngineC1Ev",observed_font_ctor},
 {"_ZN2nn6fontll24ScalableFontEngineHelper6DecodeEPKvjPFmPvmS3_mS3_mS3_mEPKh",observed_font_decode},
 {"_ZN2nn6fontll18ScalableFontEngine15AcquireGlyphmapEjt",observed_font_glyph},
  {"_ZN2nn6fontll18ScalableFontEngine8LoadFontEPcPKvjj",observed_font_load},
  {"_ZN2nn6fontll18ScalableFontEngine7SetFontEPc",observed_font_set},
  {"_ZN2nn2os17WaitSystemEventEPNS0_15SystemEventTypeE",observed_try_wait_system_event},
  {"_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE",observed_attach_readable},
  {"_ZNSt3__120__throw_system_errorEiPKc",observed_throw_system_error},
  {"_ZN2nn4diag6detail9AbortImplEPKcS3_S3_iPKNS_6ResultEPKNS_2os17UserExceptionInfoES3_z",observed_abort_impl_v},
  {"_ZN2nn4diag6detail9AbortImplEv",observed_abort_impl},
  {"nnosInitialize",observed_os_init},{"nninitInitializeSdkModule",observed_sdk_init},{"nninitStartup",observed_startup},{"nnMain",observed_main}};

 for(size_t i=0;i<sizeof(entries)/sizeof(entries[0]);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
void *runtime_override(const char *name) {
 static const struct {const char *name;void *fn;} entries[]={
  {"_ZN2nn2oe18GetDesiredLanguageEv",desired_language},
  {"_ZN2nn2oe17GetDisplayVersionEPNS0_14DisplayVersionE",display_version},
  {"_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi",performance_config},
  {"_ZN2nn2oe15SetCpuBoostModeENS0_12CpuBoostModeE",cpu_boost},{"_ZN2nn2oe16GetOperationModeEv",operation_mode},{"_ZN2nn2oe18GetPerformanceModeEv",performance_mode},
  {"_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE",focus_mode},{"_ZN2nn2oe20GetCurrentFocusStateEv",focus_state},
  {"_ZN2nn2oe28SetResumeNotificationEnabledEb",resume_enabled},{"_ZN2nn2oe42SetOperationModeChangedNotificationEnabledEb",operation_enabled},{"_ZN2nn2oe44SetPerformanceModeChangedNotificationEnabledEb",performance_enabled},
  {"nndiagStartup",host_diag_init},{"_ZN2nn2oe10InitializeEv",host_oe_init},{"_ZN2nn3aoc10InitializeEv",host_aoc_init},
  {"_ZN2nn3aoc17CountAddOnContentEv",host_aoc_count},{"_ZN2nn3aoc16ListAddOnContentEPiii",host_aoc_list},
  {"_ZN2nn3err26InitializeContextWriterApiEv",host_error_init},{"_ZN2nn2fs24InitializeForApplicationEv",host_fs_init},
  {"_ZN2nn4pctl10InitializeEv",host_pctl_init},{"_ZN2nn4diag34InitializeApplicationAbortObserverEv",host_abort_init}};
 for(size_t i=0;i<sizeof(entries)/sizeof(entries[0]);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;
 #ifdef GAME_NS2
 void *ns2=runtime_ns2_override(name);if(ns2)return ns2;
 void *codec2=runtime_ns2_codec_override(name);if(codec2)return codec2;
 void *aout=runtime_ns2_audio_out_override(name);if(aout)return aout;
 void *opusms=runtime_ns2_opus_ms_override(name);if(opusms)return opusms;
 void *offline=runtime_offline_override(name);if(offline)return offline;
 #endif
 void *input=runtime_input_override(name);if(input)return input;void *font=runtime_font_override(name);if(font)return font;void *codec=runtime_codec_override(name);if(codec)return codec;void *movie=runtime_movie_override(name);if(movie)return movie;void *clock=runtime_time_override(name);if(clock)return clock;void *applet=runtime_applet_override(name);if(applet)return applet;void *swkbd=runtime_swkbd_override(name);if(swkbd)return swkbd;void *account=runtime_account_override(name);if(account)return account;void *fs=runtime_fs_override(name);if(fs)return fs;void *front=runtime_front_override(name);return front?front:runtime_gfx_override(name);
}
void runtime_core_checkpoint(void);
#ifdef GAME_BOTW
/* Breath of the Wild (botw.md): the preemption point is also after every SVC. A thread the SVC woke competes for a core at
   once (threads.c wake_queue); when it beats this one on this core, Horizon runs it before the SVC returns. */
uint64_t runtime_svc_inner(unsigned num,uint64_t *r,const char *module,uint64_t offset);
uint64_t runtime_svc(unsigned num,uint64_t *r,const char *module,uint64_t offset){uint64_t v=runtime_svc_inner(num,r,module,offset);runtime_core_checkpoint();return v;}
#define runtime_svc runtime_svc_inner
#endif
 /* FEFW diagnostic: dump the alias-stack allocator state when a guest Break happens. nn::os::detail::StackGuardManager
    (global pointer at sdk+0xe86ef0, BSS — no static reloc) hosts an AddressSpaceAllocatorBase at mgr+0xc0; MapAliasStack
    fails when its cursor pair (mgr+0xd0/+0xd8) is exhausted or never initialized (both zero). */
static void runtime_stack_guard_dump(void){
    static int done;if(done)return;done=1;
    void *fn=runtime_symbol("_ZN2nn2os21AllocateAddressRegionEPmm");
    if(!fn){fprintf(stderr,"[totk] stack-guard dump: AllocateAddressRegion missing\n");return;}
    uint8_t *mgr=*(uint8_t **)((uint8_t *)fn-0x16a1e0+0xe86ef0);
    fprintf(stderr,"[totk] StackGuardManager mgr=%p\n",(void *)mgr);
    if(mgr){
        uint64_t *a=(uint64_t *)(mgr+0xc0);
        fprintf(stderr,"[totk] allocator:");
        for(unsigned i=0;i<16;i++)fprintf(stderr," %llx",(unsigned long long)a[i]);
        fprintf(stderr," (cursor pair alloc[2]=%llx alloc[3]=%llx)\n",(unsigned long long)a[2],(unsigned long long)a[3]);
        void *tb=NULL;(void)tb;char buf[96];uint64_t fn0=0;if(a[0]){fn0=*(uint64_t *)(uintptr_t)a[0];runtime_describe_address(fn0,buf,sizeof buf);}
             fprintf(stderr,"[totk] vtable=%p fn0=%llx (%s)\n",(void *)(uintptr_t)a[0],(unsigned long long)fn0,buf);
    }
}
uint64_t runtime_svc(unsigned num,uint64_t *r,const char *module,uint64_t offset) {

 runtime_core_checkpoint();
 // Successful SVCs occur several times per frame. Keep the detailed trace available
 // for diagnostics without formatting and writing every call during normal play.
 static _Atomic int trace=-1;int enabled=atomic_load_explicit(&trace,memory_order_relaxed);
 if(enabled<0){enabled=getenv("TOTK_TRACE_SVC")!=NULL;atomic_store_explicit(&trace,enabled,memory_order_relaxed);}
 if(enabled)fprintf(stderr,"[totk] SVC 0x%x at %s+0x%llx x0=0x%llx x1=0x%llx x2=0x%llx x3=0x%llx\n",num,module,(unsigned long long)offset,(unsigned long long)r[0],(unsigned long long)r[1],(unsigned long long)r[2],(unsigned long long)r[3]);
 if(svc_thread((int)num,r))return r[0];
 if(runtime_ipc_svc(num,r))return r[0];
 memory_init();
 switch(num) {
 case 0x02:r[0]=runtime_module_permission(r[0],r[1],(unsigned)r[2]);return r[0];
 case 0x03:r[0]=runtime_module_lock_permission(r[0],r[1],(unsigned)r[2],(unsigned)r[3]);return r[0];
 case 0x29: {
  uint64_t value=0;unsigned id=(unsigned)r[1];
  switch(id) {
  case 0:value=APP_CORE_MASK;break;case 1:value=0x0ffffffff0000000ULL;break;
  case 2:value=ALIAS_START;break;case 3:value=ALIAS_SIZE;break;
  case 4:value=(uintptr_t)heap;break;case 5:value=HEAP_CAP;break;
  case 6:case 21:value=APP_POOL;break;case 7:case 22:value=runtime_image_bytes()+heap_size+alias_bytes;
   { static unsigned polls; if(getenv("TOTK_MEM_LOG")&&(polls++%600)==0) fprintf(stderr,"[totk-mem] GetInfo(%u) total=%#llx used=%#llx image=%#llx heap=%#llx alias=%#llx\n",id,(unsigned long long)APP_POOL,(unsigned long long)value,(unsigned long long)runtime_image_bytes(),(unsigned long long)heap_size,(unsigned long long)alias_bytes); }
   break;
  case 8:value=0;break;case 10:value=0;break;
  case 11:arc4random_buf(&value,8);break;
  case 12:value=ASLR_START;break;case 13:value=ASLR_SIZE;break;
  case 14:value=STACK_START;break;case 15:value=STACK_SIZE;break;
  case 16:value=SYSTEM_RESOURCE_BUDGET;break;case 17:value=sizeof(stack_maps)+sizeof(alias_pages);break;case 18:value=GAME_PROGRAM_ID;break;
  case 20:value=(uintptr_t)user_exception_context;break;   /* UserExceptionContextAddress: SDK stores e.g. the dying-message region at +0x1c0 */case 23:value=1;break;
  /* AliasRegionExtraSize (18.0.0+): our alias reservation contains no
   * kernel-owned extension outside the range reported by ids 2 and 3. */
  case 28:value=0;break;
  /* Horizon's other types (Atmosphere kern_svc_info.cpp) answer 0 here: no thread tick count (25), no SVC permission bits
     (26), no I/O region (27). Switch 2 SDKs ask two more (from seedds/nxnative 8dd0c98a and c4b0618c, MIT): 33 is the
     kernel's page size, which nn::ro::ProtectRelro takes as the alignment of the RELRO bounds (value - 1 as a mask, 0
     aborts); 29-32 are the remote region (nnosInitialize builds nn::os::detail::RemoteRegionManager over [29, 29 + 30),
     GetRemoteMemoryUsage returns 31 and 32), whose only user is the GPU driver's boot through nv::InitializeGraphics,
     which the host replaces: no remote region, no remote memory. */
  case 25:case 26:case 27:value=0;break;
  case 29:case 30:case 31:case 32:value=0;break;
  case 33:value=0x1000;break;
  default:fprintf(stderr,"unknown GetInfo id %u\n",id);runtime_fail("GetInfo id not implemented");
  }
  r[0]=0;r[1]=value;return 0;
 }
 case 0x2c:case 0x2d:{uint64_t a=r[0],n=r[1];r[0]=alias_map(num==0x2d,a,n);
  if(getenv("TOTK_MEM_LOG"))fprintf(stderr,"[totk-mem] %sMapPhysicalMemory %#llx+%#llx -> %#llx alias=%#llx remaining=%#llx\n",num==0x2d?"Un":"",(unsigned long long)a,(unsigned long long)n,(unsigned long long)r[0],(unsigned long long)alias_bytes,(unsigned long long)(APP_POOL-runtime_image_bytes()-heap_size-alias_bytes));
  if(r[0])fprintf(stderr,"[totk] %sMapPhysicalMemory %#llx+%#llx failed %#llx (alias %#llx used, heap %#llx)\n",num==0x2d?"Un":"",(unsigned long long)a,(unsigned long long)n,(unsigned long long)r[0],(unsigned long long)alias_bytes,(unsigned long long)heap_size);return r[0];}
 case 0x04:case 0x05:r[0]=stack_move(num==5,r[0],r[1],r[2]);return r[0];
 case 0x06: {
  static int qm_dbg=-1;if(qm_dbg<0)qm_dbg=getenv("TOTK_QM_DEBUG")?1:0;
  uint64_t addr=r[2],base=addr&~0xfffULL,size=0x1000;unsigned state=0,perm=0,attr=0;
  uintptr_t top=(uintptr_t)pthread_get_stackaddr_np(pthread_self());size_t stack=pthread_get_stacksize_np(pthread_self());
  if(addr>=top-stack&&addr<top){base=top-stack;size=stack;state=0xb;perm=3;}
  else if(addr>=(uintptr_t)heap&&addr<(uintptr_t)heap+heap_size){base=(uintptr_t)heap;size=heap_size;state=5;perm=3;}
  else if(addr>=(uintptr_t)low_space&&addr<(uintptr_t)low_space+LOW_SIZE){base=(uintptr_t)low_space;size=LOW_SIZE;if(addr<(uintptr_t)heap){size=(uintptr_t)heap-base;}else{base=(uintptr_t)heap+heap_size;size=(uintptr_t)low_space+LOW_SIZE-base;}}
  else if(GUEST_ALIAS_HIGH&&runtime_module_query(addr,&base,&size,&state,&perm,&attr)){}   /* HIGH: modules may sit above 2^39; ask before the free-gap default */
  else if(addr>=(uintptr_t)low_space+LOW_SIZE&&addr<ALIAS_START){base=(uintptr_t)low_space+LOW_SIZE;size=ALIAS_START-base;state=0x10;perm=0;}   /* host-owned: Inaccessible */
  else if(!addr){base=0;size=ASLR_START;state=0;perm=0;}
  else if(runtime_module_query(addr,&base,&size,&state,&perm,&attr)){}
  else {state=0;perm=0;}   /* Free: nn::ro::detail::FindModuleHeader's backward walk must stop at the module base, so
                              unknown memory cannot report a code state; a state-3 fallback made it walk into the
                              module gap and FindModuleHeader then parsed garbage (GetExceptionInfo abort). */
  pthread_mutex_lock(&memory_lock);
  if(addr>=ALIAS_START&&addr<ALIAS_START+ALIAS_SIZE){
   unsigned p=(unsigned)((addr-ALIAS_START)/4096),low=p,high=p+1;unsigned allocated=alias_pages[p];
   while(low>0&&alias_pages[low-1]==allocated)low--;while(high<sizeof(alias_pages)&&alias_pages[high]==allocated)high++;
   base=ALIAS_START+(uint64_t)low*4096;size=(uint64_t)(high-low)*4096;state=allocated?5:0;perm=allocated?3:0;
  }
  for(unsigned i=0;i<nstack_maps;i++){
   StackMap *m=&stack_maps[i];uint64_t end=m->dst+m->size,send=m->src+m->size;
   if(addr>=m->dst&&addr<end){base=m->dst;size=m->size;state=0xb;perm=3;break;}
   if(addr>=m->src&&addr<send){base=m->src;size=m->size;state=5;perm=0;attr=4;break;}
   if(state==0){uint64_t oldEnd=base+size;if(end<=addr&&end>base)base=end;if(m->dst>addr&&m->dst<oldEnd)oldEnd=m->dst;size=oldEnd-base;}
   else if(state==5){uint64_t oldEnd=base+size;if(send<=addr&&send>base)base=send;if(m->src>addr&&m->src<oldEnd)oldEnd=m->src;size=oldEnd-base;}
  }pthread_mutex_unlock(&memory_lock);
  struct {uint64_t base,size;uint32_t state,attr,perm,ipc,device,pad;} info={base,size,state,attr,perm,0,0,0};
  if(qm_dbg)fprintf(stderr,"[qm] %#llx -> base %#llx size %#llx state %u perm %u attr %u\n",(unsigned long long)addr,(unsigned long long)info.base,(unsigned long long)info.size,info.state,info.perm,info.attr);
  if(r[0])memcpy((void *)(uintptr_t)r[0],&info,sizeof(info));r[0]=0;r[1]=0;return 0;
 }
 case 0x01:{size_t size=r[1];if(getenv("TOTK_MEM_LOG"))fprintf(stderr,"[totk-mem] SetHeapSize %#zx (image=%#llx alias=%#llx pool=%#llx)\n",size,(unsigned long long)runtime_image_bytes(),(unsigned long long)alias_bytes,(unsigned long long)APP_POOL);
  if(size>HEAP_CAP||size%0x200000||size+runtime_image_bytes()>APP_POOL){r[0]=0xd401;return r[0];}
  if(size>heap_size&&mprotect(heap+heap_size,size-heap_size,PROT_READ|PROT_WRITE))runtime_fail("commit heap");
  if(size<heap_size&&mprotect(heap+size,heap_size-size,PROT_NONE))runtime_fail("decommit heap");heap_size=size;r[0]=0;r[1]=(uintptr_t)heap;return 0;}
 case 0x0c: r[0]=0;r[1]=44;return 0;
 case 0x0e: r[0]=0;r[1]=0;r[2]=15;return 0;
 case 0x25: {uint64_t id;pthread_threadid_np(NULL,&id);r[0]=0;r[1]=id;return 0;}
 case 0x10:r[0]=0;return 0;
 /* SynchronizePreemptionState: the SDK calls it after clearing ThreadLocalRegion disable_count (+0x100) when interrupt_flag
    (+0x102) was set by a preemption that had to wait (threads.c totk_preempt_signal). The switch itself happened at this
    SVC's entry (runtime_core_checkpoint); here the flag is cleared, as Horizon does. */
 case 0x36:{volatile uint16_t *tlr=pthread_getspecific(runtime_keys[2]);if(tlr)tlr[0x102/2]=0;r[0]=0;return 0;}
 case 0x26: {uint32_t result=0;if(r[1]&&r[2]>=4)memcpy(&result,(void *)(uintptr_t)r[1],4);fprintf(stderr,"[totk] guest Break reason=%llx result=%x\n",(unsigned long long)r[0],result);fprintf(stderr,"[totk] Break regs x0=%llx x1=%llx x2=%llx x3=%llx x4=%llx x5=%llx x6=%llx x7=%llx x8=%llx x19=%llx\n",(unsigned long long)r[0],(unsigned long long)r[1],(unsigned long long)r[2],(unsigned long long)r[3],(unsigned long long)r[4],(unsigned long long)r[5],(unsigned long long)r[6],(unsigned long long)r[7],(unsigned long long)r[8],(unsigned long long)r[19]);{uint32_t res=0;if(r[19]&&(r[19]&~(uintptr_t)7)<0x200000000000ull){vm_size_t n=0;if(vm_read_overwrite(mach_task_self(),(vm_address_t)r[19],4,(vm_address_t)&res,&n)==KERN_SUCCESS)fprintf(stderr,"[totk] abort Result code=%08x\n",res);}}runtime_trace_guest(r[29],r[30]);if(r[0]&0x80000000ULL)return 0;runtime_stack_guard_dump();runtime_fail("original SDK Break");}
 case 0x27: {size_t n=r[1];if(n>65536)runtime_fail("debug string too long");fwrite((void *)(uintptr_t)r[0],1,n,stderr);r[0]=0;return 0;}
 case 0x0b:{int64_t ns=(int64_t)r[0];if(ns>0){struct timespec t={ns/1000000000,ns%1000000000};nanosleep(&t,NULL);}r[0]=0;return 0;}
 default:fprintf(stderr,"[totk] unimplemented SVC 0x%x at %s+%#llx\n",num,module,(unsigned long long)offset);if(num==0x1f)fprintf(stderr,"[totk] named port %.12s\n",(const char *)(uintptr_t)r[1]);runtime_trace_guest(r[29],r[30]);runtime_fail("system service not implemented");return 0;
 }
}
#ifdef GAME_BOTW
#undef runtime_svc
#endif
#include "mem_scan.h"   /* Mac diagnostics: mscan commands (memory scan, write watch) */
