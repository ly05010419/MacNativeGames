"""The guest libc++ clock returns microseconds, not Darwin chrono ticks."""
from pathlib import Path
import subprocess
import tempfile
import unittest
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from game_build import game_define  # noqa: E402  the game's own macros, as its Makefile passes (unification)

ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include "runtime.h"
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
_Noreturn void runtime_fail(const char *s){(void)s;exit(3);}
/* the network-clock task's finish event (time_host.c, PR #2383): threads.c in the runtime */
void hle_bind_system_event(void *event, int autoclear){(void)event;(void)autoclear;}
void hle_signal_system_event(void *event){(void)event;}
extern void *runtime_time_override(const char *);
static int64_t realtime_us(void){struct timespec t; if(clock_gettime(CLOCK_REALTIME,&t))exit(9);return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
int main(void){
 int64_t (*now)(void)=runtime_time_override("_ZNSt3__16chrono12system_clock3nowEv");
 if(!now||runtime_time_override("unknown"))return 9;
 int64_t before=realtime_us(),value=now(),after=realtime_us();
 return value<before||value>after?9:0;
}
'''


class TimeHostTest(unittest.TestCase):
    def test_guest_epoch_and_microsecond_abi(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'probe.c'
            binary = Path(tmp) / 'probe'
            source.write_text(HARNESS)
            subprocess.run(['xcrun', 'clang', *game_define('xcx'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'runtime'), str(source),
                            str(ROOT / 'runtime/time_host.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
