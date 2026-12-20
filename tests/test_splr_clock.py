"""Check the 60 Hz simulation accumulator and execute its ARM64 calc loop."""
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SplrClock(unittest.TestCase):
    def probe(self, text):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'clock'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'games/totk/runtime'), '-x', 'c',
                            '-', '-o', str(exe)], input=text, text=True, check=True)
            subprocess.run([str(exe)], timeout=10, check=True)

    def test_ink_initialization_and_return_to_play(self):
        self.probe(r"""
#include "splr_clock.h"
#include <assert.h>
int main(void) {
    SplrClock c={0};
    uint64_t now=1;
    for (int visit=0; visit<3; visit++) {
        for (int i=0; i<40; i++)
            assert(splr_frame_ticks(&c,now+=50000000,0)==1);
        /* A single previous-scene draw must not rearm catch-up. */
        assert(splr_frame_ticks(&c,now+=50000000,1)==1);
        assert(splr_frame_ticks(&c,now+=50000000,0)==1);
        assert(splr_frame_ticks(&c,now+=50000000,1)==1);
        assert(splr_frame_ticks(&c,now+=50000000,1)==1);
        assert(c.remainder==0);
        assert(splr_frame_ticks(&c,now+=50000000,1)==3);
        unsigned total=0;
        for (int i=0; i<400; i++)
            total+=splr_frame_ticks(&c,now+=25000000,1);
        assert(total==600);
        assert(splr_frame_ticks(&c,now+=30000000,1)==1);
        assert(c.remainder>0);
        assert(splr_frame_ticks(&c,now+=25000000,0)==1 && !c.remainder);
    }
}
""")

    def test_short_frames_after_catch_up_do_not_accelerate_gameplay(self):
        self.probe(r"""
#include "splr_clock.h"
#include <assert.h>
int main(void) {
    /* 11 renders in 200 ms. The short frames follow a three-tick calc. */
    const unsigned ms[]={21,21,21,21,21,12,12,12,12,23,24};
    SplrClock c={0};
    uint64_t now=1;
    unsigned total=0;
    assert(splr_ticks(&c,now)==1);
    for(unsigned i=0;i<100;i++) {
        for(unsigned j=0;j<sizeof ms/sizeof *ms;j++) {
            unsigned n=splr_ticks(&c,now+=(uint64_t)ms[j]*1000000);
            assert(n==1 || n==3);
            total+=n;
        }
    }
    assert(now==20000000001ULL && total==1200 && !c.remainder);
}
""")

    def test_same_elapsed_time_when_interpolation_toggles(self):
        self.probe(r"""
#include "splr_clock.h"
#include <assert.h>
int main(void) {
    SplrClock c={0};
    uint64_t now=1;
    /* Two paint frames prime the map. Only real presents reach the clock.
       Compare equal ten-second spans across mode switches, including the
       52 and 41 FPS real-frame rates observed on M3. */
    assert(splr_frame_ticks(&c, now, 1)==1);
    assert(splr_frame_ticks(&c, now+=16666667, 1)==1);
    unsigned rates[]={60,52,41,60,40,30,60};
    for (unsigned i=0; i<sizeof rates/sizeof rates[0]; ++i) {
        uint64_t start=now;
        unsigned total=0;
        for (unsigned f=1; f<=rates[i]*10; ++f) {
            now=start+f*1000000000ULL/rates[i];
            total+=splr_frame_ticks(&c, now, 1);
        }
        assert(now-start==10000000000ULL);
        assert(total==600);
    }
}
""")

    def test_cadence(self):
        self.probe(r"""
#include "splr_clock.h"
#include <assert.h>
int main(void) {
    for (unsigned hz=20; hz<=60; hz++) {
        SplrClock c={0};
        unsigned count=0;
        assert(splr_ticks(&c,1)==1);
        for (unsigned i=1; i<=hz*10; i++) {
            unsigned n=splr_ticks(&c,1+i*1000000000ULL/hz);
            assert(n==1 || n==3);
            count+=n;
        }
        assert(count>=599 && count<=601);
    }
    /* A mixed 25/50 Hz feed, with no dependence on render size. */
    SplrClock mixed={0};
    unsigned total=0;
    uint64_t now=1;
    assert(splr_ticks(&mixed,now)==1);
    for (unsigned i=0; i<100; i++) {
        now+=i%2 ? 40000000 : 20000000;
        total+=splr_ticks(&mixed,now);
        int64_t drift=(int64_t)total*1000000000LL-(int64_t)(now-1)*60;
        assert(drift>=-1000000000 && drift<=1000000000);
    }
    assert(total==180);
    SplrClock s={0};
    assert(splr_ticks(&s,1)==1);
    assert(splr_ticks(&s,95000001)==3);
    assert(splr_ticks(&s,395000001)==1 && s.remainder==0);
    assert(splr_ticks(&s,1)==1 && s.remainder==0);
    assert(splr_ticks(&s,1)==1);
    return 0;
}
""")

    @unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64',
                         'native Apple ARM64')
    def test_tick_call_and_registers(self):
        self.probe(r"""
#define _DARWIN_C_SOURCE
#include "splr_clock.h"
#include <stdatomic.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
#include <assert.h>
__asm__(".text\n.globl _invoke_ticks\n_invoke_ticks:\n"
        "stp x19,x30,[sp,#-32]!\nstp x20,x21,[sp,#16]\n"
        "mov x19,x1\nmov x20,#91\nmov x21,#33\nblr x0\n"
        "add w0,w20,w21\nldp x20,x21,[sp,#16]\nldp x19,x30,[sp],#32\nret\n");
extern int invoke_ticks(void *,void *);
int main(void) {
    size_t page=sysconf(_SC_PAGESIZE);
    uint32_t *p=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
    assert(p!=MAP_FAILED);
    _Atomic uint32_t ticks[2]={1,0};
    p[0]=0xaa1e03ef; // mov x15,x30
    splr_tick_code(p+2,(uintptr_t)(p+2),(uintptr_t)(p+26),(uintptr_t)(p+25),
                   (uintptr_t)(p+34),(uintptr_t)ticks);
    p[1]=0xd503201f; // nop
    p[25]=0xd65f01e0; // ret x15
    p[26]=0xb9400008; p[27]=0x11000508; p[28]=0xb9000008; // ++visits[0]
    p[29]=0xb9400801; // ldr w1,[x0,#8] (phase)
    p[30]=bananza_display_branch(30*4,(2+SPLR_UI_WORD)*4);
    p[34]=0xb9400408; p[35]=0x11000508; p[36]=0xb9000408; // ++visits[1]
    p[37]=0xaa1f03e0; p[38]=0xd65f0fff; // clobber x0, retab
    sys_icache_invalidate(p,page);
    assert(!mprotect(p,page,PROT_READ|PROT_EXEC));
    for (unsigned i=1; i<=3; i++) {
        unsigned visits[3]={0,0,(unsigned)-2};
        atomic_store(ticks,i);
        assert(invoke_ticks(p,visits)==124);
        assert(visits[0]==i && visits[1]==1 && ticks[1]==0);
        unsigned other[3]={0,0,1};
        assert(invoke_ticks(p,other)==124);
        assert(other[0]==i && other[1]==i && ticks[1]==0);
    }
    return munmap(p,page)!=0;
}
""")
