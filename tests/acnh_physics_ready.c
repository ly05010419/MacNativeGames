/* games/acnh/runtime/acnh_physics_ready.h, run on this Mac: the six words of main+0x6d6590 between a few of our own (the
   prologue, the registration's call and the epilogue), with a physics system that is not there, made in part, and whole. As
   shipped the second case stops the process (in a child); with the words the runtime puts there it does not. */
#include "acnh_physics_ready.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define IMAGE 0x5a08000u
#define CODE_PAGE 0x6d4000u
#define ENTRY 0x6d6570u
#define SYSTEM 0x5a05378u
typedef struct { uint8_t unused[0x18c]; int32_t registered; } Worker;
typedef struct { void **table; int calls; } Memory;
static int register_thread(Memory *m) { m->calls++; return 1; }

/* A main with these six words at the site. */
static uint8_t *image(const uint32_t *words, int patch, int expect) {
    uint8_t *m = mmap(NULL, IMAGE, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); exit(2); }
    static const uint32_t before[] = {
        0xa9be7bfdu,    /* stp x29, x30, [sp, #-0x20]! */
        0xf9000bf3u,    /* str x19, [sp, #0x10] */
        0xaa0003f3u,    /* mov x19, x0: the worker */
        0x14000005u,    /* b   +0x20 (the site) */
    };
    static const uint32_t after[] = {
        0xf9400008u,    /* ldr x8, [x0] */
        0xf9401108u,    /* ldr x8, [x8, #0x20] */
        0xd63f0100u,    /* blr x8 */
        0x12000008u,    /* and w8, w0, #1 */
        0xb9018e68u,    /* str w8, [x19, #0x18c] */
        0xf9400bf3u,    /* ldr x19, [sp, #0x10] */
        0xa8c27bfdu,    /* ldp x29, x30, [sp], #0x20 */
        0xd65f03c0u,    /* ret */
    };
    memcpy(m + ENTRY, before, sizeof before);
    memcpy(m + ACNH_PHYSICS_SITE, words, 4 * ACNH_PHYSICS_WORDS);
    memcpy(m + ACNH_PHYSICS_SITE + 4 * ACNH_PHYSICS_WORDS, after, sizeof after);
    if (patch && acnh_physics_ready_apply(m) != expect) { printf("FAIL: apply did not return %d\n", expect); exit(1); }
    if (mprotect(m + CODE_PAGE, 0x4000, PROT_READ | PROT_EXEC)) { perror("mprotect"); exit(2); }
    __builtin___clear_cache((char *)m + CODE_PAGE, (char *)m + CODE_PAGE + 0x4000);
    return m;
}

/* What the worker's +0x18c is after one message, or the negative of the signal that ended the child. */
static int message(uint8_t *m, void *system) {
    fflush(stdout);
    pid_t child = fork();
    if (!child) {
        signal(SIGSEGV, SIG_DFL); signal(SIGBUS, SIG_DFL);
        memcpy(m + SYSTEM, &system, sizeof system);
        Worker w; w.registered = -1;
        ((void (*)(Worker *))(uintptr_t)(m + ENTRY))(&w);
        _exit(w.registered == -1 ? 100 : w.registered);
    }
    int status; waitpid(child, &status, 0);
    return WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
}

int main(void) {
    void *table[5] = {0, 0, 0, 0, (void *)(uintptr_t)register_thread};
    Memory memory = {table, 0};
    void *holder[2] = {0, &memory}, *partly[2] = {0, 0}, *whole[2] = {0, holder};
    uint8_t *shipped = image(acnh_physics_shipped, 0, 0), *ready = image(acnh_physics_shipped, 1, 1);
    int failures = 0;
#define EXPECT(what, got, want) do { int g = (got); if (g != (want)) { failures++; printf("FAIL %s: %d, not %d\n", what, g, want); } } while (0)
    EXPECT("shipped, no system", message(shipped, NULL), 100);
    int crash = message(shipped, partly);
    if (crash != -SIGSEGV && crash != -SIGBUS) { failures++; printf("FAIL shipped, a system without its memory: %d, not a crash\n", crash); }
    EXPECT("shipped, a whole system", message(shipped, whole), 1);
    EXPECT("ready, no system", message(ready, NULL), 100);
    EXPECT("ready, a system without its memory", message(ready, partly), 100);
    EXPECT("ready, a whole system", message(ready, whole), 1);
    image(acnh_physics_ready, 1, 1);    /* already there (iOS): said so, left as it is */
    uint32_t other[ACNH_PHYSICS_WORDS]; memcpy(other, acnh_physics_shipped, sizeof other); other[4] ^= 0x400;
    uint8_t *m = image(other, 1, 0);
    if (memcmp(m + ACNH_PHYSICS_SITE, other, sizeof other)) { failures++; printf("FAIL: other words were written over\n"); }
    if (failures) return 1;
    printf("acnh physics ready ok\n");
    return 0;
}
