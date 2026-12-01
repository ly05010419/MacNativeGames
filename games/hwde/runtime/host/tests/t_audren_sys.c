// Where the AudioRenderSystem sits inside AudioRendererImpl: measured off the SDK's own prologue, never defaulted to +0x60.
//
// This game played in silence for exactly that reason (measured 2026-12-01): h_ar_ImplExec passed `impl + 0x60`, SDK 3.5.1
// puts the AudioRenderSystem at `impl + 0x50`, and the two getters render_once calls read the execution mode and the
// rendering device at AudioRenderSystem +0x260 / +0x264 — so sixteen bytes of error meant reading +0x270 / +0x274, neither
// was 1, and every one of ~8,500 calls returned 0x40299 before generating a command. What this test holds:
//
//   * THE REAL PROLOGUE IS READ. g_exec below is the actual instruction stream of this game's
//     AudioRendererManagerImpl::AudioRendererImpl::ExecuteAudioRendererRendering (sdk+0x188a00, 24 words, copied out of the
//     card's own sdk module), with only the first bl retargeted onto this test's stand-in for GetExecutionMode.
//     render_system_off() has to report +0x50 — not the +0x60 the host carried.
//   * THE REGISTER IS FOLLOWED, NOT THE SHAPE. The prologue is `add x19, x0, #0x50` … `mov x0, x19` … `bl GetExecutionMode`,
//     so "the last add before the first bl" is right here by accident. Point that mov at a register that never held
//     `this + imm` and the measurement must fail, not report 0x50 anyway.
//   * THE CALLEE IS CHECKED. Aim the first bl at anything other than the GetExecutionMode this host resolved by name and the
//     measurement must fail: an offset that feeds some other call proves nothing about the renderer's base.
//   * AN UNMODELLED INSTRUCTION COSTS A STOP, NOT A WRONG ANSWER. Load x0 from somewhere the reader does not model and the
//     measurement must fail rather than keep believing its last value.
//   * NO FALLBACK. A prologue this cannot read stops the host; +0x60 is not a default to fall into.
//
// The die() path runs in a forked child: die() is a macro around abort(), so the only way to test it is to let it happen.
//
// Build and run:  make -C runtime/host/tests GAME=0100AE00096EA000 build/t_audren_sys && runtime/host/tests/build/t_audren_sys
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

// ---- what hle_audren.c reaches for outside itself; none of it is exercised here
static const char *g_want[8]; static void *g_have[8]; static int g_nsym;
void *guest_sym(const char *name) {
    for (int i = 0; i < g_nsym; i++) if (!strcmp(g_want[i], name)) return g_have[i];
    return NULL;
}
static void sdk(const char *name, void *addr) { g_want[g_nsym] = name; g_have[g_nsym++] = addr; }
static void reset(void) { g_nsym = 0; }
uint64_t now_ns(void) { return 0; }
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t sz) { (void)fn; (void)arg; (void)prio; (void)sz; return NULL; }
void dm_guest_thread_join(void *tt) { (void)tt; }
void *dm_pcmout_open(int ch) { (void)ch; return NULL; }
void dm_pcmout_close(void *k) { (void)k; }
void dm_pcmout_start(void *k) { (void)k; }
int dm_pcmout_append(void *k, void *b, void *p, uint64_t n) { (void)k; (void)b; (void)p; (void)n; return 0; }
void *dm_pcmout_released(void *k) { (void)k; return NULL; }
void dm_pcmout_wait(void *k, int ms) { (void)k; (void)ms; }
void hle_bind_system_event(void *g, int autoclear) { (void)g; (void)autoclear; }
#include "../hle_audren.c"

#define EXEC_SYM "_ZN2nn5audio6server24AudioRendererManagerImpl17AudioRendererImpl29ExecuteAudioRendererRenderingEv"
#define MODE_SYM "_ZNK2nn5audio6server17AudioRenderSystem16GetExecutionModeEv"

// Stand-ins for the SDK's functions: addresses, never called. Zero words, so plt_target() finds no adrp/ldr stub in front
// of them and hands back the address itself, as it does for a direct call
static uint32_t f_getmode[4], f_other[4];

// AudioRendererImpl::ExecuteAudioRendererRendering, sdk+0x188a00, the card's own bytes. Reading down:
//   [4] add x19, x0, #0x50     <- the AudioRenderSystem, sixteen bytes below where this host looked
//   [5] mov w20, #0x40000      }  the 0x40299 it returns when the renderer is not CPU + manual —
//   [7] movk w20, #0x299       }  the same value render_once returns in its place
//   [6] mov x0, x19
//   [8] bl  PLT:AudioRenderSystem::GetExecutionMode   (retargeted below)
static const uint32_t g_exec_orig[24] = {
    0xf81d0ff5, 0xa9014ff4, 0xa9027bfd, 0x910083fd, 0x91014013, 0x52a00094, 0xaa1303e0, 0x72805334,
    0x940914b2, 0x7100041f, 0x54000541, 0xaa1303e0, 0x94090136, 0x7100041f, 0x540004c1, 0xf0004055,
    0x912f02b5, 0x08dffea8, 0x37000148, 0xf0004054, 0x912f0294, 0xaa1403e0, 0x94093168, 0x340000a0,
};
enum { BL = 8, MOV_X0 = 6, AFTER_MOV = 7 };
static uint32_t g_exec[24];
static void prologue(void *bl_target) {        // the card's words, with the first bl aimed at bl_target
    memcpy(g_exec, g_exec_orig, sizeof g_exec);
    long d = ((char *)bl_target - (char *)&g_exec[BL]) / 4;
    g_exec[BL] = 0x94000000u | ((uint32_t)d & 0x03ffffffu);
}

static int g_fail, g_n;
#define EXPECT(name, want, got) do { long long w_ = (long long)(want), g_ = (long long)(got); g_n++;                      \
    printf("%-66s expected %-10lld → got %-10lld %s\n", name, w_, g_, w_ == g_ ? "✓" : "✗"); if (w_ != g_) g_fail++; } while (0)

static void expect_die(const char *name, void (*fn)(void), const char *needle) {
    int fd[2]; if (pipe(fd)) { printf("%-66s ✗ pipe\n", name); g_fail++; g_n++; return; }
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) { dup2(fd[1], 2); close(fd[0]); close(fd[1]); fn(); _exit(0); }   // _exit(0) = it did NOT die
    close(fd[1]);
    char buf[4096]; size_t n = 0; ssize_t r;
    while (n < sizeof buf - 1 && (r = read(fd[0], buf + n, sizeof buf - 1 - n)) > 0) n += (size_t)r;
    buf[n] = 0; close(fd[0]);
    int st; waitpid(p, &st, 0);
    int died = WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT, said = strstr(buf, needle) != NULL;
    g_n++; printf("%-66s %s\n", name, died && said ? "✓" : "✗");
    if (!(died && said)) { g_fail++; printf("    died=%d (status %#x), looked for \"%s\" in: %s", died, st, needle, buf); }
}
static void die_unreadable(void) { render_system_offset(); }

int main(void) {
    // ---------- 1. the measurement itself, over this game's real prologue ----------
    reset(); prologue(f_getmode); sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    size_t off = 0xdead;
    EXPECT("render_system_off reads this game's prologue", 1, render_system_off(&off));
    EXPECT("the AudioRenderSystem is at +0x50", 0x50, off);
    EXPECT("  and not at the +0x60 this host carried", 0, off == 0x60);

    // ---------- 2. the register is followed, not the shape ----------
    // Same prologue, same `add x19, x0, #0x50`, but x0 is loaded from x21, which never held `this + imm`.
    // A reader that took the last add before the first bl would still answer 0x50 here
    reset(); prologue(f_getmode); g_exec[MOV_X0] = 0xaa1503e0;   // mov x0, x21
    sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    off = 0xdead;
    EXPECT("an add that does not reach x0 measures nothing", 0, render_system_off(&off));
    EXPECT("  and leaves the offset untouched", 0xdead, off);

    // ---------- 3. the callee is checked ----------
    reset(); prologue(f_other); sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    off = 0xdead;
    EXPECT("a first call that is not GetExecutionMode measures nothing", 0, render_system_off(&off));

    // ---------- 4. an instruction the reader does not model clobbers its register ----------
    reset(); prologue(f_getmode); g_exec[AFTER_MOV] = 0xf9400400;   // ldr x0, [x0, #8]: x0 is no longer this + imm
    sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    off = 0xdead;
    EXPECT("an unmodelled write to x0 measures nothing", 0, render_system_off(&off));

    // ---------- 5. no prologue, and no symbol ----------
    reset(); memset(g_exec, 0, sizeof g_exec); sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    off = 0xdead;
    EXPECT("an unreadable prologue measures nothing", 0, render_system_off(&off));
    reset(); prologue(f_getmode); sdk(EXEC_SYM, g_exec);            // GetExecutionMode not exported
    off = 0xdead;
    EXPECT("without GetExecutionMode there is nothing to check against", 0, render_system_off(&off));

    // ---------- 6. no fallback to +0x60 ----------
    reset(); memset(g_exec, 0, sizeof g_exec); sdk(EXEC_SYM, g_exec); sdk(MODE_SYM, f_getmode);
    expect_die("an unreadable prologue stops the host, it does not default", die_unreadable, "does not fall back to +0x60");

    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail != 0;
}
