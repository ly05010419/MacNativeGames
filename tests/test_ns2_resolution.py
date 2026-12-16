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
 uint32_t resize[POKOPIA_RESIZE_WORDS];pokopia_resize_code(resize,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof resize,0);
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
 def test_pokopia_render_graph_follows_the_committed_extent(self):
  """TOTK_LIVE_GRAPH=1: the submit node's tail call (main+0x2658b58) and the game's own switch call (main+0x2030238)
  branch to the host with their x0-x2 and return address kept (pokopia_graph_tail_code); the native resize, the engine
  resize and FSR take the crop from page+0x28; a new request also becomes the controller's largest-mode size (+0x18,
  +0x34). 12-12: without a graph at the new size a live grow crashed the title UI (pkp-grow-5, pkp-live-2) and a
  shrink drew 0.75 of the scene; 12-13: the rebuild made on the render thread waited for itself (pkp-rebuild-graph-1)."""
  source=r'''
#include "pokopia_display.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
__asm__(".text\n.globl _call_stub\n_call_stub:\nstp x29,x30,[sp,#-16]!\nmov x29,sp\nmov x16,x0\nmov x0,x1\nmov x1,x2\nmov x2,x3\nmov x3,x4\nblr x16\nldp x29,x30,[sp],#16\nret\n");
extern uint64_t call_stub(void *,uint64_t,uint64_t,uint64_t,uint64_t);
uint64_t seen_x[3],host_calls;
/* the host: records x0-x2, returns 42 to whoever called the stub */
__asm__(".text\n.globl _fake_host\n_fake_host:\nadrp x9,_seen_x@PAGE\nadd x9,x9,_seen_x@PAGEOFF\nstp x0,x1,[x9]\nstr x2,[x9,#16]\nadrp x9,_host_calls@PAGE\nldr x10,[x9,_host_calls@PAGEOFF]\nadd x10,x10,#1\nstr x10,[x9,_host_calls@PAGEOFF]\nmov x0,#42\nmov x16,#7\nret\n");
extern void fake_host(void);
__asm__(".text\n.globl _invoke_x0\n_invoke_x0:\nstp x19,x30,[sp,#-16]!\nmov x16,x0\nmov x0,x1\nblr x16\nldp x19,x30,[sp],#16\nret\n");
extern void invoke_x0(void *,void *);
__asm__(".text\n.globl _run_fsr\n_run_fsr:\nstp x19,x30,[sp,#-16]!\nmov x19,x1\nmov w4,#0\nmov w5,#0\nblr x0\nstp w4,w5,[x19]\nldp x19,x30,[sp],#16\nret\n");
extern void run_fsr(void *,unsigned *);
__asm__(".text\n.globl _run_engine\n_run_engine:\nstp x19,x30,[sp,#-16]!\nmov x19,x2\nmov x16,x1\nmov w1,#0\nmov w2,#0\nblr x0\nstp w1,w2,[x19]\nldp x19,x30,[sp],#16\nret\n");
extern void run_engine(void *,void *,unsigned *);
static unsigned char *m;static size_t ps;
static int load(const uint32_t *code,size_t n){
 const uint32_t ret=0xd65f03c0;
 if(mprotect(m,ps,PROT_READ|PROT_WRITE))return 1;
 memset(m,0,ps);memcpy(m,code,n);memcpy(m+n,&ret,4);sys_icache_invalidate(m,n+4);
 return mprotect(m,ps,PROT_READ|PROT_EXEC)!=0;
}
static uint64_t ext(unsigned w,unsigned h){return (uint64_t)h<<32|w;}
int main(void) {
 ps=(size_t)sysconf(_SC_PAGESIZE);
 m=mmap(0,ps*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 1;
 uint64_t *p=(void *)(m+ps);
 const uint64_t boot=ext(2560,1440),wide=ext(3360,1440),small=ext(1920,1080);
 /* the tail stub: ldr x16,host / br x16, the host's address on an 8-byte boundary */
 uint32_t tail[POKOPIA_GRAPH_TAIL_WORDS];
 pokopia_graph_tail_code(tail,(uint64_t)(uintptr_t)fake_host);
 if(tail[0]!=0x58000050||tail[1]!=0xd61f0200)return 2;
 uint64_t literal;memcpy(&literal,tail+2,8);if(literal!=(uintptr_t)fake_host)return 3;
 if(load(tail,sizeof tail))return 4;
 const uint64_t sys_=0x1111,ctx=0x2222,holder=0x3333;
 if(call_stub(m,sys_,ctx,0,0x4444)!=42)return 5;                   /* the host returns to the node's caller */
 if(host_calls!=1||seen_x[0]!=sys_||seen_x[1]!=ctx||seen_x[2]!=0)return 6;
 if(call_stub(m,sys_,ctx,holder,0)!=42||host_calls!=2||seen_x[2]!=holder)return 7;   /* the game's own switch: x2 */
 /* the native resize compares the crop, not the controller's committed extent */
 uint32_t resize[POKOPIA_RESIZE_WORDS];
 pokopia_resize_code(resize,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof resize,1);
 if(load(resize,sizeof resize))return 20;
 unsigned char config[0xe8];memset(config,0xa5,sizeof config);config[0x80]=7;
 const uint64_t later=ext(2520,1080);memcpy(config+0x48,&later,8);p[4]=small;p[5]=small;
 invoke_x0(m,config);
 if(config[0x80]!=7||p[4]!=small)return 21;                      /* committed, but not the crop yet: unchanged */
 p[5]=later;invoke_x0(m,config);
 if(config[0x80]!=255||p[4]!=later)return 22;
 config[0x80]=7;invoke_x0(m,config);if(config[0x80]!=7)return 23;
 uint32_t fsr[POKOPIA_FSR_WORDS];pokopia_fsr_code(fsr,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof fsr);
 if(load(fsr,sizeof fsr))return 30;
 unsigned out[2]={0,0};p[5]=wide;run_fsr(m,out);if(out[0]!=3360||out[1]!=1440)return 31;
 const uint32_t engine=POKOPIA_ENGINE_EXTENT;if(load(&engine,4))return 32;
 out[0]=out[1]=0;run_engine(m,p,out);if(out[0]!=3360||out[1]!=1440)return 33;
 /* a new request is also the largest-mode size, as the controller's initialisation sets it at boot */
 uint32_t display[POKOPIA_DISPLAY_GRAPH_WORDS];
 pokopia_display_graph_code(display,(uintptr_t)m,(uintptr_t)p,(uintptr_t)m+sizeof display);
 if(load(display,sizeof display))return 40;
 unsigned char c[0xe8],c_before[sizeof c];memset(c,0xa5,sizeof c);memcpy(c_before,c,sizeof c);
 p[1]=p[2]=boot;invoke_x0(m,c);if(memcmp(c,c_before,sizeof c))return 41;
 p[1]=wide;invoke_x0(m,c);
 uint64_t a,b;memcpy(&a,c+0x18,8);memcpy(&b,c+0x34,8);
 if(p[2]!=wide||p[3]!=(uintptr_t)c||a!=wide||b!=wide)return 42;
 for(unsigned i=0;i<sizeof c;i++)if((i<0x18||i>=0x20)&&(i<0x34||i>=0x3c)&&c[i]!=c_before[i])return 43;
 return munmap(m,ps*2)!=0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'graph.c';exe=pathlib.Path(d)/'graph';c.write_text(source)
   built=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],capture_output=True,text=True)
   self.assertEqual(built.returncode,0,built.stderr)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
 @unittest.skipUnless(sys.platform=='darwin' and platform.machine()=='arm64','native Apple ARM64 required')
 def test_pokopia_render_graph_set_up_before_its_first_frame(self):
  """The frame (main+0x1fdcde4) sets up the graph it took (main+0x1fee420) only when rc->vt[0xd0] reports a requested
  set-up; the rebuilt graph's first frame rendered a sub-graph pass that was never set up and crashed (12-13,
  pkp-graph-hand-1). pokopia_graph_setup_code calls the host with x0 = rc (x22) and x1 = the renderer the frame took
  ([x29+0x18]) and returns its answer in w0 to the frame's next instruction; pokopia_graph_setup_decide marks the
  rebuilt graph's first frame and leaves the set-up to the game's own request on every frame: forcing one there hung the
  render loop (12-13, pkp-rebuild-shrink-1, pkp-interim-1)."""
  source=r"""
#include "pokopia_display.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
uint64_t seen[2];uint32_t answer;
/* the host: records x0, x1 and answers */
__asm__(".text\n.globl _fake_setup_host\n_fake_setup_host:\nadrp x9,_seen@PAGE\nadd x9,x9,_seen@PAGEOFF\nstp x0,x1,[x9]\nadrp x9,_answer@PAGE\nldr w0,[x9,_answer@PAGEOFF]\nmov x16,#7\nmov x8,#9\nret\n");
extern void fake_setup_host(void);
/* the frame as it stands at main+0x1fdce78: x22 = rc, [x29+0x18] = the renderer, x30 saved by its prologue; the patched
   words run, then `br x23` stands for main+0x1fdce88 */
__asm__(".text\n.globl _run_setup\n_run_setup:\nstp x29,x30,[sp,#-48]!\nstp x22,x23,[sp,#16]\nadd x29,sp,#0x10\nstr x2,[sp,#0x28]\nmov x22,x1\nadr x23,1f\nbr x0\n1:\nldp x22,x23,[sp,#16]\nldp x29,x30,[sp],#48\nret\n");
extern uint32_t run_setup(void *,uint64_t,uint64_t);
int main(void) {
 const size_t ps=(size_t)sysconf(_SC_PAGESIZE);
 unsigned char *m=mmap(0,ps,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 1;
 uint32_t code[POKOPIA_GRAPH_SETUP_WORDS],tail[POKOPIA_GRAPH_TAIL_WORDS];
 pokopia_graph_setup_code(code,(uintptr_t)m,(uintptr_t)m+0x40);
 if(code[0]!=0xaa1603e0||code[1]!=0xf9400fa1||code[2]!=0x9400000e||code[3]!=0xd503201f)return 2;
 pokopia_graph_setup_code(code,0x1fdce78,0x2749700);   /* a far stub: bl's 26-bit word offset */
 if(code[2]!=(0x94000000u|(uint32_t)((0x2749700-0x1fdce80)/4)))return 3;
 pokopia_graph_setup_code(code,(uintptr_t)m,(uintptr_t)m+0x40);
 pokopia_graph_tail_code(tail,(uint64_t)(uintptr_t)fake_setup_host);
 const uint32_t resume=0xd61f02e0;   /* br x23 */
 memcpy(m,code,sizeof code);memcpy(m+sizeof code,&resume,4);memcpy(m+0x40,tail,sizeof tail);
 sys_icache_invalidate(m,ps);
 if(mprotect(m,ps,PROT_READ|PROT_EXEC))return 4;
 answer=1;
 if(run_setup(m,0x1234,0x5678)!=1||seen[0]!=0x1234||seen[1]!=0x5678)return 5;
 answer=0;seen[0]=seen[1]=0;
 if(run_setup(m,0xabc,0xdef)!=0||seen[0]!=0xabc||seen[1]!=0xdef)return 6;
 /* the decision */
 const uintptr_t rebuilt=0x7000,other=0x8000;
 if(pokopia_graph_setup_decide(1,other,0)!=POKOPIA_SETUP_DUE)return 10;              /* the game's request: as shipped */
 if(pokopia_graph_setup_decide(0,other,0)!=0)return 11;                              /* none: as shipped */
 if(pokopia_graph_setup_decide(0,0,0)!=0)return 12;                                  /* no rebuild waiting matches nothing */
 if(pokopia_graph_setup_decide(0,other,rebuilt)!=0)return 13;                        /* still the old graph */
 if(pokopia_graph_setup_decide(1,other,rebuilt)!=POKOPIA_SETUP_DUE)return 14;
 if(pokopia_graph_setup_decide(0,rebuilt,rebuilt)!=POKOPIA_SETUP_FIRST)return 15;    /* the first frame: no set-up forced */
 if(pokopia_graph_setup_decide(1,rebuilt,rebuilt)!=(POKOPIA_SETUP_DUE|POKOPIA_SETUP_FIRST))return 16;   /* the game asked */
 if(pokopia_graph_setup_decide(2,rebuilt,rebuilt)!=POKOPIA_SETUP_FIRST)return 18;    /* bit 0 only */
 return munmap(m,ps)!=0;
}
"""
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'setup.c';exe=pathlib.Path(d)/'setup';c.write_text(source)
   built=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],capture_output=True,text=True)
   self.assertEqual(built.returncode,0,built.stderr)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
 def test_pokopia_render_graph_never_outgrows_the_crop(self):
  """pokopia_graph_step against a model of the game (12-13, main+0x1fdd700 / +0x1fdfd60 / +0x1fdcde4 / +0x2560e60,
  pkp-switch-data-1, pkp-release-1, pkp-freer-2). The switch sets the current graph (taking its reference, letting the
  old one's go), then hands off a generation (1..255) with a frame that holds the current graph, letting an untaken
  frame go. The render thread takes the current graph and that generation, lets the frame it took before go, and right
  after a take of a new frame closes the render context's open deferred list and releases the list closed one take
  before; a frame's release and a graph's render targets both go through those lists. Inside the render the draw
  callback applies the crop before the UI's push, which fails when the color (the window crop) is larger than the
  graph's depth (pkp-live-2). A graph's render targets take room in one pool from its build until released; two
  graphs of the largest size do not fit (pkp-3360-1). In random interleavings of hand-offs, takes, releases and draws,
  size changes (larger, smaller, wider and shorter, to and over the capacity), failed builds (the interim, the
  committed size), hand-offs every second or third switch, takes inside a switch, other switches inside the window,
  hand-offs past the host's wait and stretches without the draw callback (the boot screens), every push has the crop
  within the graph it took, no frame renders a graph whose targets went, no build finds the pool full, and with the
  size kept the graph and the crop reach it. Built with the old graph's targets counted back 3 or 2 takes after the
  interim's first generation instead of 4, the same model fills the pool."""
  source=r'''
#include "pokopia_display.h"
#include <stdio.h>
#include <stdlib.h>
static uint64_t ext(unsigned w,unsigned h){return (uint64_t)h<<32|w;}
static uint64_t area(uint64_t e){return (uint64_t)(uint32_t)e*(e>>32);}
static int within(uint64_t a,uint64_t b){return (uint32_t)a<=(uint32_t)b&&(a>>32)<=(b>>32);}
static uint64_t rng=0x9e3779b97f4a7c15ULL;
static unsigned roll(unsigned n){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return (unsigned)(rng%n);}
static unsigned failures,overflows;
/* the game's graphs: a reference for the current graph, one for each frame handed off with it and the build's own
   until its switch is made; the render targets in the pool from the build until the deferred release lets them go */
enum { GRAPHS=1<<15, LIST=1024 };
static struct { uint64_t ext; int refs,freed; } g[GRAPHS];
static unsigned ngraphs;
static uint64_t pool_used,pool_size,pool_peak;
static unsigned make_graph(uint64_t e){
 if(ngraphs==GRAPHS){printf("too many graphs\n");exit(4);}
 const unsigned i=ngraphs++;g[i].ext=e;g[i].refs=1;g[i].freed=0;
 pool_used+=area(e);if(pool_used>pool_peak)pool_peak=pool_used;
 if(pool_used>pool_size&&!overflows++)printf("the %ux%u build finds the pool full: %llu of %llu\n",(unsigned)e,(unsigned)(e>>32),
                                                (unsigned long long)pool_used,(unsigned long long)pool_size);
 return i;
}
/* the render context's deferred lists (main+0x2560e60): what is queued is closed by the next take's rc->vt[0x10] and
   released by the one after */
typedef struct { unsigned n; unsigned id[LIST]; unsigned char targets[LIST]; } list;
static list open_l,closed_l,prev_l;
static void queue(unsigned id,int targets){
 if(open_l.n==LIST){printf("deferred list full\n");exit(5);}
 open_l.id[open_l.n]=id;open_l.targets[open_l.n++]=(unsigned char)targets;
}
static void unref(unsigned id){if(--g[id].refs==0)queue(id,1);}
static void frame_end(void){
 prev_l=closed_l;closed_l=open_l;open_l.n=0;
 for(unsigned i=0;i<prev_l.n;i++){
  const unsigned id=prev_l.id[i];
  if(prev_l.targets[i]){pool_used-=area(g[id].ext);g[id].freed=1;}else unref(id);
 }
}
/* the game: sys+0x120, +0x130, +0x138 (graph ids, -1 none), the window's crop, the generations */
static int cur=-1,pending=-1,held=-1,rendered=-1;
static uint64_t window;
static uint8_t d8=1,d9,da;               /* next generation, handed off, taken */
static unsigned calls,every=1,between;   /* hand off every `every` switches; a take between [0x120] and [0x1d9] */
static int rt,callback=1;                /* the render thread: 0 takes next, 1 closes its lists next, 2 draws next */
static uint64_t taken_graph;
static unsigned draws,takes_mid;
static void take(void){   /* main+0x1fdfd60, then main+0x1fdceb4 after a new frame */
 taken_graph=g[cur].ext;rendered=cur;da=d9;
 if(pending>=0){if(held>=0)queue((unsigned)held,0);held=pending;pending=-1;rt=1;}else rt=2;
}
static void game_switch(int graph){   /* main+0x1fdd700 */
 if(graph>=0){g[graph].refs++;const int old=cur;cur=graph;if(old>=0)unref((unsigned)old);}
 if(between&&rt==0&&roll(2)){take();takes_mid++;}   /* the switch's wait releases the lock (main+0x1fdd9bc) */
 if(++calls%every==0){
  d9=d8;d8=d8==255?1:d8+1;
  if(pending>=0)queue((unsigned)pending,0);         /* an untaken frame is let go (main+0x1fddad0) */
  pending=cur;g[cur].refs++;                         /* the frame holds the current graph (main+0x1fddb00) */
 }
}
/* the producer: one frame of the submit node (pokopia_graph_submit) */
static pokopia_graph_state s;
static uint64_t crop,applied,cap,committed;
static unsigned builds,fail_in,others,overlaps,others_count,others_seen,late_every,lates;
static void draw(void){   /* inside the render: the native resize, then the UI's push */
 if(callback&&crop!=applied){applied=crop;window=crop;}
 if(!within(window,taken_graph)){if(!failures++)printf("push failed: crop %ux%u, graph %ux%u\n",(unsigned)window,(unsigned)(window>>32),(unsigned)taken_graph,(unsigned)(taken_graph>>32));}
 if(g[rendered].freed){if(!failures++)printf("a frame renders the %ux%u graph after its render targets went\n",(unsigned)g[rendered].ext,(unsigned)(g[rendered].ext>>32));}
 draws++;rt=0;
}
static void render_step(void){if(rt==0)take();else if(rt==1){frame_end();rt=2;}else draw();}
static void produce(void){
 unsigned events;int switched=0;
 if(s.stage==POKOPIA_SIZE_DRAIN&&others_seen!=others_count){others_seen=others_count;pokopia_graph_dropped(&s,d9);}
 const int action=pokopia_graph_step(&s,committed,cap,applied,da,1,&crop,&events);
 if(action==POKOPIA_GRAPH_BUILD){
  if(fail_in&&--fail_in==0)pokopia_graph_failed(&s,committed);
  else{
   const uint8_t before=d9;const unsigned stage=s.stage;int alone=1;
   if(others&&roll(3)==0){   /* another worker's switch hands a frame off with the old graph inside the window */
    alone=0;overlaps++;others_count++;game_switch(-1);if(rt==0)take();
   }
   const unsigned id=make_graph(s.build);
   game_switch((int)id);unref(id);   /* the build's own reference, let go after the switch (main+0x2030248) */
   pokopia_graph_switched(&s,s.build,before,d9,alone);builds++;switched=1;
   if(stage==POKOPIA_SIZE_SHRINK)others_seen=others_count;
  }
 }
 if(!switched){   /* while the old graph drains, a hand-off waits for the take of the one before (pokopia_graph_pace) */
  int late=0;
  if(s.stage==POKOPIA_SIZE_DRAIN&&da!=d9){if(late_every&&roll(late_every)==0)late=1;else while(da!=d9)render_step();}
  game_switch(-1);pokopia_graph_handed(&s,d9);
  if(late){lates++;pokopia_graph_dropped(&s,d9);}
 }
}
static void step(void){
 if(roll(2))produce();else render_step();
 if(!within(crop,g[cur].ext)){if(!failures++)printf("crop %ux%u outside the graph handed off %ux%u\n",(unsigned)crop,(unsigned)(crop>>32),(unsigned)g[cur].ext,(unsigned)(g[cur].ext>>32));}
}
static void boot(uint64_t size){
 ngraphs=0;pool_used=pool_peak=0;open_l.n=closed_l.n=0;pending=held=rendered=-1;rt=0;
 cur=(int)make_graph(size);rendered=cur;
 window=crop=size;applied=0;s=(pokopia_graph_state){0};s.graph=size;committed=size;
}
static int settles(uint64_t want,const char *what){
 for(unsigned k=0;k<6000;k++)step();
 if(s.graph!=want||g[cur].ext!=want||crop!=want||window!=want||s.pending||s.stage!=POKOPIA_SIZE_IDLE){
  printf("%s: graph %ux%u, current %ux%u, crop %ux%u, window %ux%u, pending %u, stage %u\n",what,(unsigned)s.graph,(unsigned)(s.graph>>32),
         (unsigned)g[cur].ext,(unsigned)(g[cur].ext>>32),(unsigned)crop,(unsigned)(crop>>32),(unsigned)window,(unsigned)(window>>32),s.pending,s.stage);
  return 1;
 }
 return 0;
}
int main(void){
 const uint64_t sizes[]={ext(2560,1440),ext(3360,1440),ext(1920,1080),ext(3840,1080),ext(2520,1080),ext(1280,720),ext(3840,2160),ext(4000,2000)};
 cap=ext(3840,2160);pool_size=area(cap)+area(cap)/8;   /* one graph of the largest size and two interims */
 /* generations: wrap 255 -> 1; 0 is none taken */
 if(!pokopia_gen_reached(1,255)||pokopia_gen_reached(255,1)||!pokopia_gen_reached(7,7)||pokopia_gen_reached(6,7)||pokopia_gen_reached(0,200)||pokopia_gen_reached(9,0))return 2;
 if(pokopia_gen_add(254,4)!=3||pokopia_gen_add(1,4)!=5||pokopia_gen_add(255,1)!=1)return 2;
 if(pokopia_extent_min(ext(2560,1440),ext(3840,1080))!=ext(2560,1080))return 3;
 /* the interim: a quarter of the committed size per axis, a multiple of 8, at least 64, within both graphs */
 if(pokopia_interim_extent(ext(2560,1440),ext(3360,1440))!=ext(840,360)||pokopia_interim_extent(ext(3360,1440),ext(1920,1080))!=ext(480,264)||
    pokopia_interim_extent(ext(200,100),ext(3840,2160))!=ext(200,100)||pokopia_interim_extent(ext(1920,1080),ext(160,90))!=ext(64,64))return 3;
 /* scripted: larger, smaller, wider and shorter, over the capacity, the interim not built */
 boot(ext(2560,1440));
 if(settles(ext(2560,1440),"boot"))return 10;
 committed=ext(3360,1440);if(settles(committed,"larger"))return 11;
 committed=ext(1920,1080);if(settles(committed,"smaller"))return 12;
 committed=ext(3840,1080);if(settles(committed,"wider and shorter"))return 13;
 const unsigned before=builds;committed=ext(4000,2000);
 for(unsigned k=0;k<4000;k++)step();
 if(builds!=before||s.graph!=ext(3840,1080)||crop!=ext(3840,1080)||s.refused!=committed)return 14;   /* over the capacity */
 fail_in=1;committed=ext(2520,1080);
 for(unsigned k=0;k<4000;k++)step();
 if(s.graph!=ext(3840,1080)||s.refused!=committed||crop!=ext(3840,1080)||s.stage!=POKOPIA_SIZE_IDLE)return 15;   /* not built: kept */
 committed=ext(1280,720);if(settles(committed,"after a failed build"))return 16;
 /* to the capacity, then a committed size whose graph is not built: the size before the change is built instead */
 committed=cap;if(settles(committed,"the capacity"))return 25;
 fail_in=2;committed=ext(2560,1440);
 for(unsigned k=0;k<6000;k++)step();
 if(s.graph!=cap||s.refused!=committed||crop!=cap||s.stage!=POKOPIA_SIZE_IDLE)return 26;
 committed=ext(1920,1080);if(settles(committed,"after the committed size was not built"))return 27;
 /* hand-offs every second switch: the generation comes from the next one */
 every=2;committed=ext(2560,1440);if(settles(committed,"every second hand-off"))return 17;
 /* no draw callback (the boot screens): nothing is applied, so the interim is not built */
 every=1;callback=0;const unsigned held_builds=builds;committed=ext(1920,1080);
 for(unsigned k=0;k<4000;k++)step();
 if(builds!=held_builds||crop!=pokopia_interim_extent(ext(2560,1440),committed)||s.graph!=ext(2560,1440))return 18;
 callback=1;if(settles(committed,"after the boot screens"))return 19;
 /* hand-offs every third switch, some past the host's wait */
 every=3;late_every=4;committed=ext(3360,1440);if(settles(committed,"every third hand-off"))return 24;
 /* random sizes, interleavings, takes inside the switch, other switches inside the window, hand-off rhythm, hand-offs
    past the wait, failed builds and callback stretches */
 between=1;others=1;
 for(unsigned round=0;round<800;round++){
  committed=sizes[roll(8)];every=1+roll(3);callback=roll(8)!=0;fail_in=roll(10)==0?1+roll(2):0;late_every=roll(3)?0:2+roll(6);
  for(unsigned k=roll(400);k;k--)step();
 }
 callback=1;every=1;fail_in=0;late_every=0;committed=ext(3360,1440);
 if(settles(committed,"random"))return 20;
 if(overflows)return 30;
 if(failures)return 21;
 if(!takes_mid||!overlaps||!lates||builds<40||draws<1000)return 22;   /* the model exercised what it is for */
 printf("builds %u, draws %u, takes inside a switch %u, other switches inside the window %u, hand-offs past the wait %u, pool peak %.3f of the largest graph\n",
        builds,draws,takes_mid,overlaps,lates,(double)pool_peak/(double)area(cap));
 return 0;
}
'''
  with tempfile.TemporaryDirectory() as d:
   c=pathlib.Path(d)/'order.c';c.write_text(source)
   for takes,want in ((None,0),(3,30),(2,30)):   # the drain the header counts; one or two takes fewer fill the pool
    exe=pathlib.Path(d)/f'order{takes or 0}'
    defines=[f'-DPOKOPIA_DRAIN_TAKES={takes}'] if takes else []
    built=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',*defines,'-I',str(ROOT/'games/totk/runtime'),str(c),'-o',str(exe)],capture_output=True,text=True)
    self.assertEqual(built.returncode,0,built.stderr)
    result=subprocess.run([str(exe)],capture_output=True,text=True)
    self.assertEqual(result.returncode,want,f'drain {takes or "as built"}: '+result.stdout+result.stderr)
 def test_pokopia_render_graph_patch_is_checked_and_mac_only(self):
  """The boot build the host repeats (the parameter at main+0xbfbeec / +0xbfbf00, the description at +0x882da0 /
  +0x882dac, every call of main+0x882c60's build), the switch's drive and job help, the generation it hands off and
  the render thread takes with the current graph, the submit node and the game's own switch are checked against 2.0.1
  before writing; only TOTK_LIVE_GRAPH=1 on the Mac turns it on, an iOS export never carries it; a graph that was not
  built leaves the render context's size as it was (game_patches_ns2.c)."""
  text=(ROOT/'games/totk/runtime/game_patches_ns2.c').read_text()
  body=text[text.index('static void patch_pokopia_display'):]
  body=body[:body.index('\n}\n')]
  for needle in ('#if TARGET_OS_IPHONE\n    const int graph=0;\n#else',
                 'const int graph=!getenv("TOTK_EXPORT_IOS")&&graph_env&&!strcmp(graph_env,"1");',
                 'submit_site=0x2658b58,game_site=0x2030238,fsr_site=0x22d6a4,engine_site=0x22d688',
                 '{0xbfbeec,0x52912162},{0xbfbf00,0x72b75ca2}','{0x882da0,0x528bf3c1},{0x882dac,0x72ac1301},{0x882dc0,0x2a1603e2}',
                 '{0x882f68,pokopia_call(0x882f68,0x1fdd700)}','{0x882fa8,pokopia_call(0x882fa8,0x69ed3c)}',
                 '{0x1fdd788,pokopia_call(0x1fdd788,0x9fc100)}','{0x1fdd7d4,pokopia_call(0x1fdd7d4,0x2044dc0)}',
                 '{0x1fddab4,0x39076678}','{0x1fdfe38,0xf9409268},{0x1fdfe40,0xf9401508}','{0x1fdfe48,0x39476677},{0x1fdfe4c,0x39076a77}',
                 '{0x2658b4c,0xf9400428},{0x2658b50,0xaa1f03e2},{0x2658b54,0xf9400900},{submit_site,bananza_display_branch(submit_site,0x1fdd700)}',
                 '{0x203022c,0xaa0003e2},{0x2030230,0xaa1403e0},{0x2030234,0xaa1503e1},{game_site,pokopia_call(game_site,0x1fdd700)}',
                 'runtime_fail("Pokopia render graph build differs from verified 2.0.1")',
                 'if(fsr_word!=0x29491664||engine_word!=0x29490a61)','Pokopia render graph text padding in use',
                 'runtime_hle_wrap_named((void *)pokopia_graph_submit,','runtime_hle_wrap_named((void *)pokopia_graph_game_switch,',
                 'submit_jump=bananza_display_branch(submit_site,submit_stub),game_call=pokopia_call(game_site,game_stub)',
                 'pokopia_display_graph_code(','resize_site+4,graph);','p[5]=p[1];p[6]=0;'):
   self.assertIn(needle,body)
  # the frame's set-up check (main+0x1fdce78) calls the host only after the take, the check and what follows it are
  # verified, and the host returns the game's own answer: no set-up is forced (12-13: forcing one on the rebuilt graph's
  # first frame hung the render loop, pkp-rebuild-shrink-1 and pkp-interim-1, and did not avoid pkp-graph-setup-1's crash)
  for needle in ('setup_site=0x1fdce78,setup_stub=(fsr_stub+POKOPIA_FSR_WORDS*4+15)&~15ULL',
                 '{0x1fdce1c,0x910063a1},{0x1fdce38,pokopia_call(0x1fdce38,0x1fdfd60)}',
                 '{setup_site,0xf94002c8},{0x1fdce7c,0xaa1603e0},{0x1fdce80,0xf9406908},{0x1fdce84,0xd63f0100}',
                 '{0x1fdce88,0xf9400fb8},{0x1fdce8c,0x2a0003f9},{0x1fdcea0,pokopia_call(0x1fdcea0,0x1fee420)}',
                 'for(uint64_t k=submit_stub;k<setup_stub+POKOPIA_GRAPH_TAIL_WORDS*4;k++)if(m->base[k])',
                 'runtime_hle_wrap_named((void *)pokopia_graph_setup_due,',
                 'pokopia_graph_setup_code(setup,(uintptr_t)m->base+setup_site,(uintptr_t)m->base+setup_stub);'):
   self.assertIn(needle,body)
  due=text[text.index('static uint32_t pokopia_graph_setup_due(uintptr_t rc,uintptr_t renderer) {'):]
  due=due[:due.index('\n}\n')]
  for needle in ('pokopia_graph_word(pokopia_graph_word(rc)+0xd0)','unsigned d=pokopia_graph_setup_decide(asked,renderer,unset);',
                 'atomic_compare_exchange_strong(&pokopia_graph_unset,&unset,0)','return d&POKOPIA_SETUP_DUE;'):
   self.assertIn(needle,due)
  self.assertNotIn('rc+0xf1c',due)   # nothing written to the set-up request word
  self.assertNotIn('TOTK_LIVE_GRAPH_SETUP',text)
  self.assertNotIn('POKOPIA_SETUP_FORCE',(ROOT/'shared/runtime/pokopia_display.h').read_text())
  self.assertNotIn('0x883190',text)    # the render thread's frame call: a switch made there waits for itself
  host=text[text.index('static void pokopia_graph_submit(uintptr_t sys,uintptr_t ctx) {'):]
  host=host[:host.index('\n}\n')]
  self.assertIn('enum { POKOPIA_GRAPH_DESC=0x60985f9e, POKOPIA_GRAPH_PARAM=0xbae5890b };',text)
  order=[host.index(x) for x in ('pokopia_graph_step(&pokopia_graph,committed,p[0],applied,taken,ours,&crop,&events)',
                                 'const uint64_t extent=pokopia_graph.build;','pokopia_graph_build(sys,ctx,rc,extent,&passes)',
                                 'pokopia_graph_switch(sys,ctx,holder);','pokopia_graph_drop(holder,ctx,sys);',
                                 'pokopia_graph_switched(&pokopia_graph,extent,before,after,alone);')]
  self.assertEqual(order,sorted(order))
  self.assertIn('if(!holder){\n            pokopia_graph_failed(&pokopia_graph,committed);',host)
  marker=host.index('atomic_store(&pokopia_graph_unset,(uintptr_t)pokopia_graph_word(holder+0x28));')
  self.assertLess(marker,host.index('pokopia_graph_switch(sys,ctx,holder);'))   # before any frame can take it
  # a frame not switched to a new graph is handed off as the node would, after the take of the one before while the
  # old graph drains (pokopia_display.h: an untaken frame is let go and the drain count would run ahead of the frames)
  self.assertIn('''    if(!switched){
        const int paced=pokopia_graph.stage!=POKOPIA_SIZE_DRAIN||pokopia_graph_pace(sys);
        pokopia_graph_switch(sys,ctx,0);
        const uint8_t handed=pokopia_graph_byte(sys+0x1d9);
        pokopia_graph_handed(&pokopia_graph,handed);
        if(!paced){pokopia_change.restarts++;pokopia_graph_dropped(&pokopia_graph,handed);}
    }''',host)
  self.assertEqual(host.count('pokopia_graph_switch(sys,ctx,0);'),3)   # the nested submit, before the boot size, the hand-off
  pace=text[text.index('static int pokopia_graph_pace(uintptr_t sys) {'):]
  pace=pace[:pace.index('\n}\n')]
  for needle in ('for(unsigned n=1;pokopia_graph_byte(sys+0x1da)!=pokopia_graph_byte(sys+0x1d9);n++){',
                 'if(runtime_now_ns()-t0>250000000ULL){taken=0;break;}'):
   self.assertIn(needle,pace)
  # another switch's hand-off while it drains counts again too
  self.assertIn('if(o!=pokopia_change.others){pokopia_change.others=o;pokopia_change.restarts++;pokopia_graph_dropped(&pokopia_graph,pokopia_graph_byte(sys+0x1d9));}',host)
  # presents are held from a size change's first crop until the committed size's first picture, 2 s at most;
  # TOTK_LIVE_GRAPH_HOLD=0 shows them
  self.assertIn('if(events&POKOPIA_GRAPH_CHANGE){',host)
  self.assertLess(host.index('if(events&POKOPIA_GRAPH_CHANGE){'),host.index('pokopia_graph_hold(1);'))
  self.assertIn('''    if(pokopia_change.held_ns&&((pokopia_graph.stage==POKOPIA_SIZE_IDLE&&!pokopia_graph.pending&&applied==crop)||
                                runtime_now_ns()-pokopia_change.held_ns>2000000000ULL))pokopia_graph_hold(0);''',host)
  hold=text[text.index('static void pokopia_graph_hold(int on) {'):]
  hold=hold[:hold.index('\n}\n')]
  for needle in ('if(!pokopia_graph_hold_on)return;','mtl_present_hold(1);','mtl_present_hold(0);'):
   self.assertIn(needle,hold)
  self.assertIn('{const char *e=getenv("TOTK_LIVE_GRAPH_HOLD");pokopia_graph_hold_on=!e||strcmp(e,"0");}',body)
  # what the interim's switch leaves: the old graph's strong count, the deferred lists' limits
  self.assertIn('pokopia_graph_flags(rc+0x818),pokopia_graph_flags(rc+0x81c),pokopia_graph_flags(rc+0x850),pokopia_graph_flags(rc+0x854)',host)
  self.assertIn('if(!atomic_compare_exchange_strong(&pokopia_graph_busy,&idle,1))',host)   # a nested submit only switches
  # every switch outside the producer is counted, so its hand-off is never taken as the new graph's
  self.assertIn('atomic_fetch_add(&pokopia_graph_others_started,1);\n        pokopia_graph_switch(sys,ctx,0);\n        atomic_fetch_add(&pokopia_graph_others_done,1);',host)
  game=text[text.index('static void pokopia_graph_game_switch('):]
  game=game[:game.index('\n}\n')]
  self.assertIn('atomic_fetch_add(&pokopia_graph_others_started,1);\n    pokopia_graph_switch(sys,ctx,holder);\n    atomic_fetch_add(&pokopia_graph_others_done,1);',game)
  self.assertIn('const int alone=others==others_done&&atomic_load(&pokopia_graph_others_started)==others;',host)
  build=text[text.index('static uintptr_t pokopia_graph_build('):]
  build=build[:build.index('\n}\n')]
  for needle in ('pokopia_graph_create(sys,ctx,POKOPIA_GRAPH_PARAM,pokopia_graph_desc)',
                 'pokopia_graph_drive(holder,ctx,sys,pokopia_graph_word(holder+0x58))',
                 'if(ctx)pokopia_graph_help(pokopia_graph_word(ctx+8),ctx,&help,2);else pokopia_graph_yield();',
                 'if(pokopia_graph_word(holder+0x28))return holder;'):
   self.assertIn(needle,build)
  self.assertEqual(build.count('memcpy((void *)(rc+0x658),&before,8);'),1)   # not built: the size as it was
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
 def test_pokopia_rebuild_marks_the_render_target_cache_stale(self):
  """The renderer's render-target cache (S+0x4058..+0x40a0, refreshed by main+0x8cb120 only while G+0x60 is set) held
  the old graph's targets after a rebuild, and entering the save crashed on them (12-13, pkp-crash-1/-2). The game
  marks it stale once, through G's vt[2] = main+0x8cb4dc right after making G (main+0xba3f54; pkp-dirty-3: the one call
  from boot into the field). After each switch the host marks it the same way, through G's own vtable and only when G
  is that class, with the words checked against 2.0.1; TOTK_LIVE_GRAPH_STALE=0 leaves it for comparison."""
  text=(ROOT/'games/totk/runtime/game_patches_ns2.c').read_text()
  body=text[text.index('static void patch_pokopia_display'):]
  body=body[:body.index('\n}\n')]
  for needle in ('{0xba3efc,0xd0014df6},{0xba3f00,0x912202d6},{0xba3f3c,pokopia_call(0xba3f3c,0x8cb468)},{0xba3f40,0xf90002d4}',
                 '{0xba3f50,0xf9400908},{0xba3f54,0xd63f0100}',
                 '{0x8cb478,0x90015de8},{0x8cb480,0xf945dd08},{0x8cb484,0x91004108},{0x8cb488,0xf8010408}',
                 '{0xbfc764,pokopia_call(0xbfc764,0x8cb120)},{0x8cb120,0x39414008},{0x8cb124,0x340018c8}',
                 '{0x8cb2c4,0xd00164a8},{0x8cb2c8,0x911d6108}',
                 '{0x8cb328,0xf9202ed5},{0x8cb360,0xf92036d5},{0x8cb398,0xf9203ed5},{0x8cb3d0,0xf92046d5},{0x8cb414,0xf92052d5},{0x8cb41c,0x3901427f}',
                 '{0x8cb4dc,0x52800028},{0x8cb4e0,0x39018008},{0x8cb4e4,0x52800020},{0x8cb4e8,0xd65f03c0}',
                 'pokopia_rt_cache_slot=(uintptr_t)m->base+0x3561880;pokopia_renderer_slot=(uintptr_t)m->base+0x3561758;',
                 'pokopia_rt_cache_vt=(uintptr_t)m->base+0x3280fd0;pokopia_rt_cache_mark=(uintptr_t)m->base+0x8cb4dc;',
                 'getenv("TOTK_LIVE_GRAPH_STALE")'):
   self.assertIn(needle,body)
  stale=text[text.index('static void pokopia_rt_cache_stale('):]
  stale=stale[:stale.index('\n}\n')]
  # only G's own class, through its own vtable: the call is the game's, never a byte written in its place
  self.assertIn('if(!g||vt!=pokopia_rt_cache_vt||mark!=pokopia_rt_cache_mark){',stale)
  self.assertIn('((uint32_t (*)(uintptr_t))mark)(g);',stale)
  self.assertLess(stale.index('if(!pokopia_rt_cache_on)'),stale.index('((uint32_t (*)(uintptr_t))mark)(g);'))
  # marked after every switch the producer makes, once the old graph is handed over and before the next frame
  submit=text[text.index('static void pokopia_graph_submit('):]
  submit=submit[:submit.index('\n}\n')]
  switch=submit.index('pokopia_graph_switch(sys,ctx,holder);   /* takes the graph')
  self.assertLess(switch,submit.index('pokopia_rt_cache_stale(extent);'))
  self.assertLess(submit.index('pokopia_rt_cache_stale(extent);'),submit.index('pokopia_graph_switched(&pokopia_graph,extent,before,after,alone);'))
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
  self.assertIn('#if defined(GAME_BOTW) || defined(GAME_BOTW2) || defined(GAME_POKOPIA)\n unsigned w=1920,h=1080,sw,sh;if(0){',romfs)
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
