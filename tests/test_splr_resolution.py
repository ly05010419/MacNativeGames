"""Execute the production ARM64 display and texture-budget veneers; no game data."""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'native Apple ARM64')
class NativeDisplay(unittest.TestCase):
    def test_native_extents_and_unrelated_controller_bytes(self):
        source = r'''
#include "splr_display.h"
#include "splr_drs.h"
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
__asm__(".text\n.globl _invoke_splr_display\n_invoke_splr_display:\n"
        "stp x19,x30,[sp,#-16]!\nmov x16,x0\nmov x19,x1\nblr x16\n"
        "stp w10,w11,[x2]\nstp w13,w14,[x2,#8]\n"
        "ldp x19,x30,[sp],#16\nret\n");
extern void invoke_splr_display(void *,void *,void *);
__asm__(".text\n.globl _invoke_splr_pool\n_invoke_splr_pool:\n"
        "stp x19,x30,[sp,#-16]!\n"
        "mov x16,x0\nmov x19,x1\nblr x16\nstp x8,x9,[x2]\n"
        "ldp x19,x30,[sp],#16\nret\n");
extern void invoke_splr_pool(void *,void *,void *);
int main(void) {
 size_t page=(size_t)sysconf(_SC_PAGESIZE);
 uint8_t *m=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(m==MAP_FAILED)return 1;
 const unsigned sizes[][2]={{1280,720},{1920,1080},{2560,1440},{3840,2160}};
 for(unsigned k=0;k<4;k++){
  if(mprotect(m,page,PROT_READ|PROT_WRITE))return 2;
  unsigned w=sizes[k][0],h=sizes[k][1];uint32_t code[SPLR_DISPLAY_WORDS],ret=0xd65f03c0;
  splr_display_code(code,(uintptr_t)m,(uintptr_t)m+sizeof code,w,h);
  memcpy(m,code,sizeof code);memcpy(m+sizeof code,&ret,4);
  sys_icache_invalidate(m,sizeof code+4);if(mprotect(m,page,PROT_READ|PROT_EXEC))return 3;
  uint8_t controller[0x600];memset(controller,0xa5,sizeof controller);unsigned regs[4];
  invoke_splr_display(m,controller,regs);
  if(regs[0]!=w||regs[1]!=h||regs[2]!=w||regs[3]!=h)return 4;
  for(unsigned i=0;i<sizeof controller;i++){
   unsigned expected=0xa5;
   for(unsigned bank=0;bank<2;bank++)for(unsigned n=0;n<40;n++){
    unsigned start=0xf4+bank*0x208+n*12;
    if(i>=start&&i<start+8){uint64_t size=(uint64_t)h<<32|w;expected=((uint8_t *)&size)[i-start];}
   }
   if(controller[i]!=expected)return 5;
  }
  if(mprotect(m,page,PROT_READ|PROT_WRITE))return 6;
  uint32_t pool[SPLR_POOL_WORDS];splr_pool_code(pool,(uintptr_t)m,(uintptr_t)m+sizeof pool,w,h);
  memcpy(m,pool,sizeof pool);memcpy(m+sizeof pool,&ret,4);sys_icache_invalidate(m,sizeof pool+4);
  if(mprotect(m,page,PROT_READ|PROT_EXEC))return 7;
  const uint64_t budgets[]={128ULL<<20,300ULL<<20,(300ULL<<20)+1};
  for(unsigned j=0;j<3;j++){
   memset(controller,0xa5,sizeof controller);uint64_t fallback=160ULL<<20;
   memcpy(controller+0x30,&budgets[j],8);memcpy(controller+0x38,&fallback,8);
   uint8_t before[sizeof controller];memcpy(before,controller,sizeof before);uint64_t values[2];
   invoke_splr_pool(m,controller,values);
   uint64_t primary=values[0],other=values[1];
   uint64_t pixels=(uint64_t)w*h,base=1920ULL*1080;
   uint64_t want=pixels<=base?budgets[j]:((budgets[j]*pixels+base-1)/base+65535)&~65535ULL;
   if(primary!=want||other!=fallback)return 8;
   if(memcmp(controller,before,sizeof controller))return 9;
  }
 }
 SplrDrs d={.height=1440};
 for(int i=0;i<120;i++)if(splr_drs_step(&d,0,24,26)!=1440)return 10;
 for(int i=0;i<42;i++)splr_drs_step(&d,1,17,19);
 if(d.height!=1260)return 11;
 for(int i=0;i<324;i++)if(splr_drs_step(&d,1,17,19)!=1260)return 12;
 for(int i=0;i<299;i++)if(splr_drs_step(&d,1,10,16.67)!=1260)return 13;
 if(splr_drs_step(&d,1,10,16.67)!=1350)return 14;
 for(int i=0;i<300;i++)if(splr_drs_step(&d,1,13,16.67)!=1350)return 15;
 for(int i=0;i<324;i++)splr_drs_step(&d,1,10,16.67);
 if(d.height!=1440)return 16;
 for(int i=0;i<90;i++)if(splr_drs_step(&d,1,-1,100)!=1440)return 17;
 if(mprotect(m,page,PROT_READ|PROT_WRITE))return 18;
 uint32_t scale[SPLR_SCALE_WORDS],end[]={0x1e204020,0xd65f03c0};
 float factor=1;
 splr_scale_code(scale,(uintptr_t)m,(uintptr_t)m+sizeof scale,(uintptr_t)&factor);
 memcpy(m,scale,sizeof scale);memcpy(m+sizeof scale,end,sizeof end);
 sys_icache_invalidate(m,sizeof scale+sizeof end);
 if(mprotect(m,page,PROT_READ|PROT_EXEC))return 19;
 for(int h=1260;h<=1440;h+=90) {
  factor=h/1440.0f;
  if(((float (*)(void))m)()!=factor)return 20;
 }
 return munmap(m,page)!=0;
}
'''
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / 'probe.c'
            binary = Path(folder) / 'probe'
            src.write_text(source)
            build = subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                                    '-I', str(ROOT / 'games/totk/runtime'), str(src), '-o', str(binary)],
                                   capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
