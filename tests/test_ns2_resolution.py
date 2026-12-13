"""Bananza's real copied-argument layout, boundaries and user resolution input."""
import pathlib, shutil, subprocess, tempfile, unittest, sys, platform
ROOT=pathlib.Path(__file__).resolve().parents[1]
class Resolution(unittest.TestCase):
 @unittest.skipUnless(sys.platform=='darwin' and platform.machine()=='arm64','native Apple ARM64 required')
 def test_pokopia_frame_snapshot_preserves_controller(self):
  source=r'''
#include "pokopia_display.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
__asm__(".text\n.globl _invoke_display\n_invoke_display:\nstp x19,x30,[sp,#-16]!\nmov x16,x0\nmov x0,x1\nblr x16\nldp x19,x30,[sp],#16\nret\n");
extern void invoke_display(void *,void *);
__asm__(".text\n.globl _invoke_camera\n_invoke_camera:\nstp x19,x20,[sp,#-32]!\nstr x30,[sp,#16]\nmov x16,x0\nmov x0,x1\nmov x20,x2\nblr x16\nldr x30,[sp,#16]\nldp x19,x20,[sp],#32\nret\n");
extern void invoke_camera(void *,void *,void *);
int main(void) {
 size_t ps=(size_t)sysconf(_SC_PAGESIZE);
 unsigned char *m=mmap(0,ps*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 1;
 uint64_t *p=(void *)(m+ps);uint32_t code[POKOPIA_DISPLAY_WORDS];
 pokopia_display_code(code,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof code);
 memcpy(m,code,sizeof code);uint32_t ret=0xd65f03c0;memcpy(m+sizeof code,&ret,4);
 sys_icache_invalidate(m,sizeof code+4);if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 2;
 unsigned char config[0xe8],before[sizeof config];memset(config,0xa5,sizeof config);
 p[1]=2520ull|(1080ull<<32);invoke_display(m,config);
 if(p[2]!=p[1]||p[3]!=(uintptr_t)config)return 3;
 for(unsigned i=0;i<sizeof config;i++)if(config[i]!=0xa5)return 4;
 config[0x80]=7;memcpy(before,config,sizeof config);invoke_display(m,config);
 if(memcmp(before,config,sizeof config))return 5;
 p[1]=960ull|(540ull<<32);invoke_display(m,config);
 if(p[2]!=p[1]||config[0x80]!=7)return 6;
 if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 7;
 uint32_t resize[POKOPIA_RESIZE_WORDS];pokopia_resize_code(resize,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof resize);
 memcpy(m,resize,sizeof resize);memcpy(m+sizeof resize,&ret,4);sys_icache_invalidate(m,sizeof resize+4);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 8;
 uint64_t old=1920ull|(1080ull<<32);memcpy(config+0x48,&old,8);p[4]=old;
 invoke_display(m,config);if(config[0x80]!=7)return 9; /* pending is not committed yet */
 memcpy(config+0x48,&p[2],8);invoke_display(m,config);
 if(config[0x80]!=255||p[4]!=p[2])return 10;
 config[0x80]=7;invoke_display(m,config);if(config[0x80]!=7)return 11;
 unsigned char arg[0xa0],saved[0xa0];memset(arg,0xa5,sizeof arg);arg[2]=0;memcpy(saved,arg,sizeof arg);
 if(pokopia_window_capacity(arg,sizeof arg-1,3840,2160)||memcmp(arg,saved,sizeof arg))return 12;
 if(pokopia_window_capacity(arg,sizeof arg,3841,2160)||memcmp(arg,saved,sizeof arg))return 13;
 if(!pokopia_window_capacity(arg,sizeof arg,3840,2160)||arg[2]!=1)return 14;
 for(unsigned i=0;i<sizeof arg;i++)if(i!=2&&(i<0x94||i>=0x9c)&&arg[i]!=saved[i])return 15;
 unsigned w,h;memcpy(&w,arg+0x94,4);memcpy(&h,arg+0x98,4);if(w!=3840||h!=2160)return 16;
 if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 17;
 uint32_t camcode[POKOPIA_CAMERA_WORDS];
 pokopia_camera_code(camcode,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof camcode,(uintptr_t)m+sizeof camcode+4);
 memcpy(m,camcode,sizeof camcode);memcpy(m+sizeof camcode,&ret,4);
 const uint32_t update[]={0xb9016401,0xb9016802,0xd65f03c0}; /* native update's view/projection flags, retained by the fixture */
 memcpy(m+sizeof camcode+4,update,sizeof update);sys_icache_invalidate(m,sizeof camcode+4+sizeof update);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 18;
 unsigned char view[0x2000],camera[0x180];memset(view,0xa5,sizeof view);memset(camera,0xa5,sizeof camera);
 float ratio=16.0f/9;memcpy(camera+0x14c,&ratio,4);p[2]=2520ull|(1080ull<<32);
 invoke_camera(m,view,camera);float vr,cr;memcpy(&vr,view+0x1f20,4);memcpy(&cr,camera+0x14c,4);
 if(vr!=2520.0f/1080||cr!=vr)return 19;
 for(unsigned i=0;i<sizeof view;i++)if((i<0x1f20||i>=0x1f24)&&view[i]!=0xa5)return 20;
 for(unsigned i=0;i<sizeof camera;i++)if((i<0x14c||i>=0x150)&&(i<0x164||i>=0x16c)&&camera[i]!=0xa5)return 21;
 unsigned flags[2];memcpy(flags,camera+0x164,8);if(flags[0]!=1||flags[1]!=1)return 22;
 memset(camera+0x164,0,8);invoke_camera(m,view,camera);memcpy(flags,camera+0x164,8);
 if(flags[0]||flags[1])return 23; /* an unchanged camera does not recompute its matrices */
 if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 24;
 uint32_t ui[POKOPIA_UI_WORDS];pokopia_ui_code(ui,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof ui,(uintptr_t)m+sizeof ui+4);
 memcpy(m,ui,sizeof ui);memcpy(m+sizeof ui,&ret,4);
 const uint32_t ui_resize[]={0xf9400030,0xf9018010,0x52800028,0xb9030808,0xd65f03c0};
 memcpy(m+sizeof ui+4,ui_resize,sizeof ui_resize);sys_icache_invalidate(m,sizeof ui+4+sizeof ui_resize);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 25;
 unsigned char slot[0x310];memset(slot,0xa5,sizeof slot);uint64_t logical=1920ull|(1080ull<<32);memcpy(slot+0x300,&logical,8);
 p[2]=2520ull|(1080ull<<32);invoke_display(m,slot);memcpy(&logical,slot+0x300,8);
 unsigned called;memcpy(&called,slot+0x308,4);if(logical!=p[2]||called!=1)return 26;
 for(unsigned i=0;i<sizeof slot;i++)if((i<0x300||i>=0x30c)&&slot[i]!=0xa5)return 27;
 memset(slot+0x308,0,4);invoke_display(m,slot);memcpy(&called,slot+0x308,4);if(called)return 28;
 p[2]=960ull|(540ull<<32);invoke_display(m,slot);memcpy(&logical,slot+0x300,8);
 if(logical!=(1920ull|(1080ull<<32)))return 29;

 return munmap(m,ps*2)!=0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'live.c';exe=pathlib.Path(d)/'live';c.write_text(source)
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],check=True,capture_output=True)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
 @unittest.skipUnless(sys.platform=='darwin' and platform.machine()=='arm64','native Apple ARM64 required')
 def test_pokopia_scene_extent_follows_the_committed_size(self):
  """The scene passes' viewport is scale x the canvas; 2.0.1 compiles the canvas in as 1920.0 x 1080.0.
  At 2520x1080 the targets are 2520 wide and those passes drew 1920 of them (12-12, pkp-bpif-1)."""
  source=r'''
#include "pokopia_display.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
__asm__(".text\n.globl _run_extent\n_run_extent:\nstp x19,x30,[sp,#-16]!\nmov x19,x1\nfmov s0,wzr\nfmov s1,wzr\nblr x0\nstp s0,s1,[x19]\nldp x19,x30,[sp],#16\nret\n");
extern void run_extent(void *,float *);
static uint32_t movz_float(unsigned reg,float value){uint32_t bits;memcpy(&bits,&value,4);return 0x52a00000u|(bits>>16)<<5|reg;}
int main(void) {
 if(POKOPIA_EXTENT_SITES!=8)return 1;
 for(unsigned k=0;k<POKOPIA_EXTENT_SITES;k++){
  const pokopia_extent_site *s=&pokopia_extent_sites[k];
  if(s->field!=0x10&&s->field!=0x14)return 2;
  if(s->fmov!=(0x1e270000u|(uint32_t)s->scratch<<5|s->sreg))return 3; /* the site converts the constant's register */
  if(s->mov!=movz_float(s->scratch,s->field==0x10?1920.0f:1080.0f))return 4; /* ... which holds the canvas constant */
  if(s->mov_site>=s->site||s->site-s->mov_site>64)return 5;
 }
 size_t ps=(size_t)sysconf(_SC_PAGESIZE);
 unsigned char *m=mmap(0,ps*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 6;
 uint64_t *p=(void *)(m+ps);const uint32_t ret=0xd65f03c0;
 const uint64_t sizes[]={2520ull|(1080ull<<32),960ull|(540ull<<32),3840ull|(2160ull<<32)};
 for(unsigned k=0;k<POKOPIA_EXTENT_SITES;k++){
  const pokopia_extent_site *s=&pokopia_extent_sites[k];
  if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 7;
  uint32_t code[POKOPIA_EXTENT_WORDS];pokopia_extent_code(code,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof code,s);
  memcpy(m,code,sizeof code);memcpy(m+sizeof code,&ret,4);sys_icache_invalidate(m,sizeof code+4);
  if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 8;
  for(unsigned i=0;i<3;i++){
   p[0]=3840ull|(2160ull<<32);p[1]=1ull;p[2]=sizes[i];   /* only this frame's committed size counts */
   float out[2]={-1,-1};run_extent(m,out);
   float want=(float)(unsigned)(s->field==0x10?sizes[i]:sizes[i]>>32);
   if(out[s->sreg]!=want)return 10+k;
   if(out[!s->sreg]!=0)return 20+k; /* the other operand register is not touched */
  }
 }
 return munmap(m,ps*2)!=0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'extent.c';exe=pathlib.Path(d)/'extent';c.write_text(source)
   built=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],capture_output=True,text=True)
   self.assertEqual(built.returncode,0,built.stderr)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
 def test_pokopia_patches_every_scene_extent_site(self):
  """Every site in the table is patched, with the original words checked first (game_patches_ns2.c).
  TOTK_SCENE_EXTENT=0 leaves them as shipped on the Mac only: an iOS export and the iOS runtime take every site."""
  text=(ROOT/'games/totk/runtime/game_patches_ns2.c').read_text()
  body=text[text.index('static void patch_pokopia_display'):]
  body=body[:body.index('\n}\n')]
  for needle in ('for(unsigned k=0;k<extent_sites;k++)','pokopia_extent_code(','s->fmov','s->mov',
                 'Pokopia scene extent veneer not exported',
                 '#if TARGET_OS_IPHONE\n    const unsigned extent_sites=POKOPIA_EXTENT_SITES;\n#else',
                 'getenv("TOTK_EXPORT_IOS")||!extent_env||strcmp(extent_env,"0")?POKOPIA_EXTENT_SITES:0;'):
   self.assertIn(needle,body)
 @unittest.skipUnless(sys.platform=='darwin' and platform.machine()=='arm64','native Apple ARM64 required')
 def test_live_display_runs_on_game_thread(self):
  source=r'''
#include "bananza_display.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
#include <stdlib.h>
__asm__(".text\n.globl _invoke_registered\n_invoke_registered:\nstp x29,x30,[sp,#-16]!\nmov x16,x0\nmov x8,x1\nmov x0,x2\nblr x16\nldp x29,x30,[sp],#16\nret\n");
extern void invoke_registered(void *,void *,void *);
int main(void) {
 size_t ps=(size_t)sysconf(_SC_PAGESIZE);
 unsigned char *m=mmap(0,ps*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 1;
 uint64_t *p=(void *)(m+ps);uint32_t code[BANANZA_DISPLAY_WORDS];
 bananza_display_code(code,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof code);
 memcpy(m,code,sizeof code);uint32_t ret=0xd65f03c0;memcpy(m+sizeof code,&ret,4);
 sys_icache_invalidate(m,sizeof code+4);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 2;
 unsigned char config[0x230],before[sizeof config];memset(config,0xa5,sizeof config);
 uint64_t wanted=1920ull|(1080ull<<32);p[0]=3840ull|(2160ull<<32);p[1]=wanted;
 ((void(*)(void *))m)(config);
 if(p[2]!=wanted||p[3]!=(uintptr_t)config)return 3;
 for(unsigned i=0;i<sizeof config;i++){
  if((i>=0x10&&i<0x18)||(i>=0xd4&&i<0xdc)||(i>=0x138&&i<0x140)||(i>=0x1a0&&i<0x1a8))continue;
  if(i==8){if(config[i]!=(0xa5|0x50))return 4;}
  else if(i==0x1c5){if(config[i]!=255)return 5;}
  else if(config[i]!=0xa5)return 6;
 }
 const unsigned off[]={0x10,0xd4,0x138,0x1a0};
 for(unsigned i=0;i<4;i++){uint64_t v;memcpy(&v,config+off[i],8);if(v!=wanted)return 7;}
 memcpy(before,config,sizeof config);((void(*)(void *))m)(config);
 if(memcmp(config,before,sizeof config))return 8; /* repeated frames do not reflag */
 p[1]=3840ull|(2160ull<<32);p[1]=960ull|(540ull<<32); /* latest pending selection wins */
 ((void(*)(void *))m)(config);
 for(unsigned i=0;i<4;i++){uint64_t v;memcpy(&v,config+off[i],8);if(v!=p[1])return 9;}
 if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 10;
 uint32_t camcode[BANANZA_CAMERA_WORDS];
 bananza_camera_code(camcode,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof camcode,(uintptr_t)m+sizeof camcode+4);
 memcpy(m,camcode,sizeof camcode);memcpy(m+sizeof camcode,&ret,4);
 const uint32_t update[]={0x52800030,0xb900c010,0xd65f03c0}; /* fake native update records that it ran */
 memcpy(m+sizeof camcode+4,update,sizeof update);sys_icache_invalidate(m,sizeof camcode+4+sizeof update);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 11;
 unsigned char camera[0x200],target[32],saved[32];memset(camera,0xa5,sizeof camera);memset(target,0x5a,sizeof target);memcpy(saved,target,sizeof saved);
 camera[8]=0x40;float ratio=16.0f/9;memcpy(camera+0xb0,&ratio,4);
 uint64_t holder[3]={0,0,(uintptr_t)camera};p[2]=2520ull|(1080ull<<32);
 invoke_registered(m,holder,target);memcpy(&ratio,camera+0xb0,4);
 unsigned called;memcpy(&called,camera+0xc0,4);
 if(ratio!=2520.0f/1080||called!=1||camera[8]!=0x41||memcmp(target,saved,sizeof target))return 12;
 for(unsigned i=0;i<sizeof camera;i++)if(i!=8&&(i<0xb0||i>=0xb4)&&(i<0xc0||i>=0xc4)&&camera[i]!=0xa5)return 13;
 memset(camera+0xc0,0,4);invoke_registered(m,holder,target);memcpy(&called,camera+0xc0,4);if(called)return 14;
 return munmap(m,ps*2)!=0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'live.c';exe=pathlib.Path(d)/'live';c.write_text(source)
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],check=True,capture_output=True)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
 def test_native_argument_and_input(self):
  compiler=shutil.which('cc')
  if not compiler:self.skipTest('C compiler required')
  source=r'''
#include "ns2_resolution.h"
#include <string.h>
int main(void) {
 const char *valid[]={"1280x720","960x540","1000x600","16384x16384","1x1"};
 const char *bad[]={"","720p","0x720","1280x0","-1x720","1x-2","1x2junk","1x2x3"," 1280x720","16385x720","999999999999999999999999999999x720"};
 for(unsigned i=0;i<sizeof valid/sizeof *valid;i++){unsigned w=0,h=0;if(!ns2_parse_resolution(valid[i],&w,&h)||!w||!h)return 1;}
 for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){unsigned w=13,h=17;if(ns2_parse_resolution(bad[i],&w,&h)||w!=13||h!=17)return 2;}
 unsigned aw,ah;
 if(!ns2_aspect_size(32.0f/9,1080,3840,2160,&aw,&ah)||aw!=3840||ah!=1080)return 21;
 if(!ns2_aspect_size(32.0f/9,2160,3840,2160,&aw,&ah)||aw!=3840||ah!=1080)return 22;
 if(!ns2_aspect_size(16.0f/9,2160,3840,2160,&aw,&ah)||aw!=3840||ah!=2160)return 23;
 if(!ns2_aspect_size(21.0f/9,1080,3840,2160,&aw,&ah)||aw!=2520||ah!=1080)return 24;
 bananza_gsys_sizes p;memset(&p,0xa5,sizeof p);p.extent[0].w=960;p.extent[0].h=540;
 bananza_gsys_sizes before=p;
 if(bananza_set_gsys_sizes(&p,sizeof p-8,960,540)||memcmp(&p,&before,sizeof p))return 3;
 if(bananza_set_gsys_sizes(&p,sizeof p,1280,720)||memcmp(&p,&before,sizeof p))return 4;
 if(!bananza_set_gsys_sizes(&p,sizeof p,960,540))return 5;
 if(p.flags!=before.flags||memcmp(p.tail,before.tail,sizeof p.tail))return 6;
 for(unsigned i=0;i<24;i++)if(p.extent[i].w!=960||p.extent[i].h!=540)return 7;
 for(unsigned i=0;i<6;i++)if(p.scale[i].x!=1||p.scale[i].y!=1)return 8;
 unsigned char memory[0x11d],saved[0x11d];memset(memory,0xa5,sizeof memory);
 uint64_t pool=200ULL<<20;memcpy(memory+0x20,&pool,8);memcpy(saved,memory,sizeof memory);
 if(bananza_render_pool_bytes(1920,1080)!=pool||bananza_render_pool_bytes(960,540)!=pool)return 9;
 if(bananza_render_pool_bytes(3840,2160)!=(800ULL<<20))return 10;
 if(bananza_render_pool_bytes(2560,1440)!=(364096ULL<<10))return 20;
 if(bananza_render_pool_bytes(16384,16384)<(200ULL<<20))return 11;
 if(bananza_set_render_pool(memory,sizeof memory-1,3840,2160)||memcmp(memory,saved,sizeof memory))return 12;
 if(!bananza_set_render_pool(memory,sizeof memory,1920,1080)||memcmp(memory,saved,sizeof memory))return 13;
 if(!bananza_set_render_pool(memory,sizeof memory,3840,2160))return 14;
 memcpy(&pool,memory+0x20,8);if(pool!=(800ULL<<20))return 15;
 memcpy(memory+0x20,saved+0x20,8);if(memcmp(memory,saved,sizeof memory))return 16;
 pool=1;memcpy(memory+0x20,&pool,8);memcpy(saved,memory,sizeof memory);
 if(bananza_set_render_pool(memory,sizeof memory,3840,2160)||memcmp(memory,saved,sizeof memory))return 17;
 /* Pokopia's GPU buffer heap (manager+0x4398, creation argument +0x38): 26 bytes a pixel over 1920x1080, whole MiB */
 if(pokopia_buffer_heap_bytes(1920,1080)!=0x14c00000ULL||pokopia_buffer_heap_bytes(1280,720)!=0x14c00000ULL)return 30;
 if(pokopia_buffer_heap_bytes(3840,2160)!=0x1e700000ULL)return 31;
 if(pokopia_buffer_heap_bytes(2560,1440)!=0x17400000ULL)return 32;
 /* the title's use measured at three sizes (12-13 pkp-heapa-*): each keeps at least 1920x1080's room */
 const struct { unsigned w,h; uint64_t used; } seen[]={{1920,1080,254705168},{2560,1440,295745552},{3360,1440,325674256}};
 for(unsigned i=0;i<3;i++)if(pokopia_buffer_heap_bytes(seen[i].w,seen[i].h)-seen[i].used<0x14c00000ULL-seen[0].used)return 33;
 /* 3840x2160's boot: 347,246,588 bytes in use when a 4,261,120-byte graph buffer did not fit (pkp-4k-default-11) */
 if(pokopia_buffer_heap_bytes(3840,2160)<347246588ULL+4261120ULL)return 34;
 /* its render-target heap (creation argument +0x98): 145 bytes a pixel over 1920x1080, whole MiB */
 if(pokopia_target_heap_bytes(1920,1080)!=0xdac00000ULL||pokopia_target_heap_bytes(1280,720)!=0xdac00000ULL)return 50;
 if(pokopia_target_heap_bytes(3840,2160)!=0x110900000ULL||pokopia_target_heap_bytes(2560,1440)!=0xe8c00000ULL)return 51;
 /* its peak from the boot into the world at three sizes (12-13 pkp-rt2-*, pkp-rtw-*): each keeps 1920x1080's room */
 const struct { unsigned w,h; uint64_t peak; } targets[]={{1920,1080,2916972416ULL},{2560,1440,3142975360ULL},{3360,1440,3309132672ULL}};
 for(unsigned i=0;i<3;i++)if(pokopia_target_heap_bytes(targets[i].w,targets[i].h)-targets[i].peak<0xdac00000ULL-targets[0].peak)return 52;
 /* 3840x2160: its peak was 0xdab86d40 when a 16 MiB target did not fit (pkp-4k-mem-4) */
 if(pokopia_target_heap_bytes(3840,2160)<0xdab86d40ULL+0x1000000ULL)return 53;
 if(pokopia_graphics_heaps_growth(1920,1080)||pokopia_graphics_heaps_growth(3840,2160)!=0x9b00000ULL+0x35d00000ULL)return 54;
 unsigned char arg[0x1c8],kept[0x1c8];memset(arg,0x5a,sizeof arg);
 uint64_t heap=0x14c00000ULL,target=0xdac00000ULL;memcpy(arg+0x38,&heap,8);memcpy(arg+0x98,&target,8);memcpy(kept,arg,sizeof arg);
 if(pokopia_set_graphics_heaps(arg,sizeof arg-8,3840,2160)||memcmp(arg,kept,sizeof arg))return 35;
 if(!pokopia_set_graphics_heaps(arg,sizeof arg,1920,1080)||memcmp(arg,kept,sizeof arg))return 36;
 if(!pokopia_set_graphics_heaps(arg,sizeof arg,3840,2160))return 37;
 memcpy(&heap,arg+0x38,8);memcpy(&target,arg+0x98,8);if(heap!=0x1e700000ULL||target!=0x110900000ULL)return 38;
 memcpy(arg+0x38,kept+0x38,8);memcpy(arg+0x98,kept+0x98,8);if(memcmp(arg,kept,sizeof arg))return 39;
 heap=0x10000000ULL;memcpy(arg+0x38,&heap,8);memcpy(kept,arg,sizeof arg);
 if(pokopia_set_graphics_heaps(arg,sizeof arg,3840,2160)||memcmp(arg,kept,sizeof arg))return 40;
 heap=0x14c00000ULL;target=0x100000000ULL;memcpy(arg+0x38,&heap,8);memcpy(arg+0x98,&target,8);memcpy(kept,arg,sizeof arg);
 if(pokopia_set_graphics_heaps(arg,sizeof arg,3840,2160)||memcmp(arg,kept,sizeof arg))return 55;
 /* the memory heap those heaps come from: 2.0.1's three instructions at main+0x112fae4 / +0x112faf0 / +0x112faf8 */
 uint32_t mem[3];const uint32_t shipped[3]={0xd28e0108,0xf2a6f808,0xf2c00028};
 if(!pokopia_memory_heap_code(mem,POKOPIA_MEMORY_HEAP)||memcmp(mem,shipped,sizeof mem))return 41;
 const uint64_t grown=POKOPIA_MEMORY_HEAP+pokopia_graphics_heaps_growth(3840,2160);
 const uint32_t at4k[3]={0xd28e0108,0xf2aee808,0xf2c00028};
 if(grown!=0x177407008ULL||!pokopia_memory_heap_code(mem,grown)||memcmp(mem,at4k,sizeof mem))return 42;
 if(pokopia_memory_heap_code(mem,POKOPIA_MEMORY_HEAP+1)||pokopia_memory_heap_code(mem,1ULL<<48|0x7008))return 43;
 /* 12-13 pkp-4k-fail-2: with the buffer heap grown for 3840x2160 and the memory heap as shipped, 0xf506000 was free
    when the last pool, 0x19000000 bytes, was asked for; the memory heap grown by both heaps' growth (the render-target
    heap's comes out of it before that pool) leaves what 1920x1080 leaves, 0x6000 */
 if(0xf506000ULL+(grown-POKOPIA_MEMORY_HEAP)-(pokopia_target_heap_bytes(3840,2160)-POKOPIA_TARGET_HEAP)-0x19000000ULL!=0x6000ULL)return 44;
 unsigned sw=0,sh=0;
 if(!ns2_parse_saved_resolution("3840x2160\n",&sw,&sh)||sw!=3840||sh!=2160)return 18;
 if(ns2_parse_saved_resolution("3840x2160x\n",&sw,&sh))return 19;
 return 0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'probe.c';exe=pathlib.Path(d)/'probe';c.write_text(source)
   subprocess.run([compiler,'-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],check=True,capture_output=True)
   p=subprocess.run([str(exe)],capture_output=True,text=True);self.assertEqual(p.returncode,0,p.stdout+p.stderr)
 def test_pokopia_buffer_heap_follows_the_capacity(self):
  """Pokopia's GPU buffer heap (332 MiB, main+0x112ef2c) was full when 3840x2160 booted: the render graph was not built
  and the game ended 2-4 s in (12-13, pkp-4k-default-8..11). The graphics manager's creation argument, copied at
  main+0x1793ffc (the hook sees it returning to +0x1794000, 0x1c8 bytes), is checked and its +0x38 sized for the
  capacity; the application pool grows by the same, so no other heap shrinks (as Bananza's render pool)."""
  text=(ROOT/'games/totk/runtime/game_patches_ns2.c').read_text()
  hook=text[text.index('void *runtime_pokopia_memcpy('):]
  hook=hook[:hook.index('\n}\n')]
  for needle in ('n==0x1c8&&(uintptr_t)__builtin_return_address(0)==pokopia_main+0x1794000',
                 'if(!pokopia_set_graphics_heaps(dst,n,w,h))runtime_fail('):
   self.assertIn(needle,hook)
  extra=text[text.index('uint64_t runtime_output_res_extra_bytes(void) {'):]
  extra=extra[:extra.index('\n}\n')]
  self.assertIn('#elif defined(GAME_POKOPIA)',extra)
  self.assertIn('return pokopia_heap_growth();',extra)
  growth=text[text.index('static uint64_t pokopia_heap_growth(void) {'):]
  growth=growth[:growth.index('\n}\n')]
  self.assertIn('#if TARGET_OS_IPHONE\n    return 0;',growth)
  self.assertIn('pokopia_graphics_heaps_growth(w,h)',growth)
  # the memory heap they come from grows by the same, checked against 2.0.1 first, and never in an iOS export
  body=text[text.index('static void patch_pokopia_display'):]
  body=body[:body.index('\n}\n')]
  for needle in ('const uint64_t heap_sites[3]={0x112fae4,0x112faf0,0x112faf8},grow=pokopia_heap_growth();',
                 'runtime_fail("Pokopia memory heap differs from verified 2.0.1")',
                 'runtime_fail("Pokopia memory heap was patched in the iOS export")',
                 'if(!getenv("TOTK_EXPORT_IOS")&&grow){'):
   self.assertIn(needle,body)
  # that growth is in the code, not in a HeapDef overlay: romfs.c must not ask for one (pkp-4k-fix-1 stopped 1.2 s in)
  romfs=(ROOT/'games/totk/runtime/romfs.c').read_text()
  self.assertIn('#if defined(GAME_BOTW) || defined(GAME_POKOPIA)\n unsigned w=1920,h=1080,sw,sh;if(0){',romfs)
 def test_phone_pane_uses_engine_parameter(self):
  import plistlib
  path=ROOT/'games/totk/ios/tools';sys.path.insert(0,str(path))
  import build_ipa
  root=build_ipa.bananza_pane(plistlib.loads((ROOT/'games/totk/ios/Settings.bundle/Root.plist').read_bytes()))
  rows={r['Key']:r for r in root['PreferenceSpecifiers'] if 'Key' in r}
  self.assertEqual(rows['TOTK_OUTPUT_RES']['DefaultValue'],'960x540')
  self.assertEqual(rows['TOTK_OUTPUT_RES']['Type'],'PSTextFieldSpecifier')
  self.assertNotIn('TOTK_DOCKED',rows)
  self.assertNotIn('TOTK_RENDER_RES',rows)
