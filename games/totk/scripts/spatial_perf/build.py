from pathlib import Path
import subprocess,shlex,os
import argparse
parser=argparse.ArgumentParser(description="Build an instrumented TOTK 1.4.3 test binary without changing the installed App.")
parser.add_argument('--work',type=Path,required=True,help='Existing work/totk folder containing Makefile, build and rewritten/v143')
parser.add_argument('--out',type=Path,required=True,help='Private directory for generated instrumentation sources')
args=parser.parse_args()
repo=Path(__file__).resolve().parents[2]
work=args.work.expanduser().resolve()
r=args.out.expanduser().resolve();r.mkdir(parents=True,exist_ok=True)
# Keep relative runtime includes valid; only these temporary files are instrumented.
header=(repo/'runtime/spatial_audio_trace.h').read_text().replace('static int spatial_trace_trap(ucontext_t *u) {','static int spatial_trace_trap_inner(ucontext_t *u) {')
metrics=r'''\n#include <time.h>
#include <sys/resource.h>
enum { PERF_CAPACITY = 32768 };
typedef struct { uint64_t tick, wall_ns, cpu_ns; unsigned ready; } SpatialPerfSample;
static SpatialPerfSample spatial_perf_samples[4][PERF_CAPACITY];
static uint64_t spatial_perf_calls[4];
static unsigned spatial_perf_count[4];
static uint64_t perf_cpu_ns(void) {
 struct timespec ts;
 if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts))return 0;
 return (uint64_t)ts.tv_sec*1000000000ULL+(uint64_t)ts.tv_nsec;
}
static uint64_t perf_to_ns(uint64_t ticks) {
 static mach_timebase_info_data_t tb;
 if(!tb.denom)mach_timebase_info(&tb);
 return ticks*tb.numer/tb.denom;
}
static int spatial_trace_trap(ucontext_t *u) {
 uintptr_t pc=u->uc_mcontext->__ss.__pc;
 int site=-1;
 for(int i=0;i<4;i++)if(spatial_sites[i]&&pc==spatial_sites[i]){site=i;break;}
 if(site<0)return spatial_trace_trap_inner(u);
 uint64_t call=__atomic_fetch_add(&spatial_perf_calls[site],1,__ATOMIC_RELAXED);
 /* Acquisition is rare: time each call. Player updates: sample one in 16. */
 uint64_t pick=call+UINT64_C(0x9e3779b97f4a7c15);
 pick=(pick^(pick>>30))*UINT64_C(0xbf58476d1ce4e5b9);pick=(pick^(pick>>27))*UINT64_C(0x94d049bb133111eb);pick^=pick>>31;
 if(site!=1&&(pick&15))return spatial_trace_trap_inner(u);
 uint64_t c0=perf_cpu_ns(),w0=mach_absolute_time();
 int handled=spatial_trace_trap_inner(u);
 uint64_t w1=mach_absolute_time(),c1=perf_cpu_ns();
 unsigned n=__atomic_fetch_add(&spatial_perf_count[site],1,__ATOMIC_RELAXED);
 if(n<PERF_CAPACITY){SpatialPerfSample *s=&spatial_perf_samples[site][n];s->tick=w1;s->wall_ns=perf_to_ns(w1-w0);s->cpu_ns=c0?c1-c0:0;__atomic_store_n(&s->ready,1,__ATOMIC_RELEASE);}
 return handled;
}
extern uint64_t dm_nvn_frame_count(void);
void runtime_spatial_perf_report(const char *path) {
 struct rusage ru;getrusage(RUSAGE_SELF,&ru);
 uint64_t tick=mach_absolute_time(),frames=dm_nvn_frame_count();
 uint64_t cpu_overhead=0,wall_overhead=0;
 for(int i=0;i<10000;i++){
  uint64_t c0=perf_cpu_ns(),w0=mach_absolute_time();
  uint64_t w1=mach_absolute_time(),c1=perf_cpu_ns();
  if(!c0)runtime_fail("thread CPU clock unavailable");
  cpu_overhead+=c1-c0;wall_overhead+=perf_to_ns(w1-w0);
 }
 char clean[4096];snprintf(clean,sizeof clean,"%s",path);clean[strcspn(clean,"\r\n")]=0;
 FILE *f=fopen(clean,"wx");if(!f)runtime_fail("perf report file");
 mach_timebase_info_data_t tb;mach_timebase_info(&tb);
 fprintf(f,"{\"tick\":%llu,\"timebase_numer\":%u,\"timebase_denom\":%u,\"frames\":%llu,\"user_us\":%llu,\"system_us\":%llu,\"empty_cpu_ns\":%.3f,\"empty_wall_ns\":%.3f,\"sites\":[",(unsigned long long)tick,tb.numer,tb.denom,(unsigned long long)frames,(unsigned long long)ru.ru_utime.tv_sec*1000000+ru.ru_utime.tv_usec,(unsigned long long)ru.ru_stime.tv_sec*1000000+ru.ru_stime.tv_usec,cpu_overhead/10000.,wall_overhead/10000.);
 for(int i=0;i<4;i++){
  unsigned count=__atomic_load_n(&spatial_perf_count[i],__ATOMIC_ACQUIRE);
  fprintf(f,"%s{\"site\":%d,\"calls\":%llu,\"sample_count\":%u,\"samples\":[",i?",":"",i,(unsigned long long)__atomic_load_n(&spatial_perf_calls[i],__ATOMIC_RELAXED),count);
  int comma=0;
  for(unsigned j=0;j<count&&j<PERF_CAPACITY;j++){
   SpatialPerfSample *s=&spatial_perf_samples[i][j];if(!__atomic_load_n(&s->ready,__ATOMIC_ACQUIRE))continue;
   fprintf(f,"%s[%llu,%llu,%llu]",comma++?",":"",(unsigned long long)s->tick,(unsigned long long)s->wall_ns,(unsigned long long)s->cpu_ns);
  }fprintf(f,"]}");
 }fprintf(f,"]}\n");fclose(f);
}
'''.replace('\\n#include','\n#include')
# Insert wrapper before init; the original signal handler still calls spatial_trace_trap.
header=header.replace('static void spatial_trace_init(void) {',metrics+'\nstatic void spatial_trace_init(void) {')
(r/'spatial_audio_trace.h').write_text(header)
loader=(repo/'runtime/loader.c').read_text().replace('#include "spatial_audio_trace.h"',f'#include "{r}/spatial_audio_trace.h"')
# Runtime-local quoted includes are otherwise found via -I.
(r/'loader.c').write_text(loader)
input_source=(repo/'runtime/input.c').read_text().replace('    int page, used = 0;','    int page, used = 0;\n    if(!strncmp(line,"spatialperf ",12)){extern void runtime_spatial_perf_report(const char *);runtime_spatial_perf_report(line+12);return 1;}')
(r/'input.c').write_text(input_source)
deps=Path.home()/'Library/Caches/MacNativeGames/deps'
args=subprocess.check_output(['make','-n','-W','runtime/audio_mixer.c','build/totk-native-v143',f'OPUS_PREFIX={deps/"opus-1.6.1"}',f'VPX_PREFIX={deps/"libvpx-1.16.0-1024874c5919"}'],cwd=work,text=True)
cmd=shlex.split(next(l for l in args.splitlines() if l.startswith('xcrun clang -std=c11') and ' -o ' in l))
for i,a in enumerate(cmd):
 if a=='-Ithird_party/d2r_gfx/gfx/nvn/include':cmd[i]='-I'+str(repo/'third_party/d2r_gfx/gfx/nvn/include')
 elif a=='runtime/loader.c':cmd[i]=str(r/'loader.c')
 elif a=='runtime/input.c':cmd[i]=str(r/'input.c')
 elif a.startswith(('runtime/','app/')) and a.endswith(('.c','.m','.S')):cmd[i]=str(repo/a)
cmd.extend(['-I'+str(repo/'runtime')])
cmd[cmd.index('-o')+1]=str(work/'build/totk-native-perf-v143')
subprocess.run(cmd,cwd=work,env={**os.environ,'MACOSX_DEPLOYMENT_TARGET':'26.0'},check=True)
