/* Standalone Apple ARM64 BRK/SIGTRAP round-trip CPU microbenchmark. */
#if !defined(__APPLE__) || !defined(__aarch64__)
#error This probe requires Apple ARM64
#endif
#include <signal.h>
#include <sys/ucontext.h>
#include <time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
static volatile sig_atomic_t hits;
static void trap(int n,siginfo_t *info,void *context){(void)n;(void)info;((ucontext_t *)context)->uc_mcontext->__ss.__pc+=4;hits++;}
static uint64_t cpu_ns(void){struct timespec t;assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t));return (uint64_t)t.tv_sec*1000000000ULL+t.tv_nsec;}
int main(void){
 stack_t stack={.ss_sp=malloc(131072),.ss_size=131072};assert(stack.ss_sp);assert(!sigaltstack(&stack,NULL));
 struct sigaction a={0};a.sa_sigaction=trap;a.sa_flags=SA_SIGINFO|SA_ONSTACK;sigemptyset(&a.sa_mask);assert(!sigaction(SIGTRAP,&a,NULL));
 enum{N=50000};printf("{\"iterations_per_batch\":%d,\"cpu_ns_per_trap\":[",N);
 for(int b=0;b<5;b++){
  uint64_t start=cpu_ns();for(int i=0;i<N;i++)__asm__ volatile("nop");uint64_t baseline=cpu_ns()-start;
  hits=0;start=cpu_ns();for(int i=0;i<N;i++)__asm__ volatile("brk #0");uint64_t elapsed=cpu_ns()-start;assert(hits==N);
  printf("%s%.3f",b?",":"",(double)(elapsed-baseline)/N);
 }puts("]}");
}
