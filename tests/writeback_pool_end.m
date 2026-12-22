/* A rendering on its way back into memory, and a memory pool that is finalized meanwhile: one game's whole nvn_mtl.m
   (NVN_MTL_M, built by test_writeback_pool_end.py for every game) with its dirty-page tracker and the texture layout
   code. Only the Metal device is a stand-in: a copy out of a texture gives every level and layer its own byte, and the
   two places where the write-back waits, for the translation thread (nvn_x_drain) and for the GPU's copy, are where the
   game's other thread finalizes the pool. Whatever the game puts at that address next must stay as it is.
   With ON_THE_GPU the renderer's own probe of its write-back (nvn_writeback_probe.h) runs on this Mac's GPU instead. */
#include NVN_MTL_M
#include <execinfo.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/ucontext.h>

/* The runtime's part (gfx_bridge.c, loader.c): a write of the host's into game memory asks the tracker first, a page fault
   goes to the tracker, and a guarded read that faults is given up. */
static void (*g_prepare)(void *, size_t);
static int (*g_fault)(void *, int, void *);
void dm_guest_write_prep_register(void (*fn)(void *, size_t)) { g_prepare = fn; }
void dm_guest_write_prepare(void *at, size_t n) { if (g_prepare) g_prepare(at, n); }
void dm_fault_hook_register(int (*fn)(void *, int, void *)) { g_fault = fn; }
__thread sigjmp_buf *runtime_fault_guard;
static char g_case[200];   // what is being tried
static void stopped(int sig, siginfo_t *info, void *context) {
    if (sig == SIGSEGV || sig == SIGBUS) {
        if (g_fault && g_fault(info->si_addr, (((ucontext_t *)context)->uc_mcontext->__es.__esr & 0x40) != 0, context)) return;
        if (runtime_fault_guard) { sigjmp_buf *guard = runtime_fault_guard; runtime_fault_guard = NULL; siglongjmp(*guard, 1); }
    }
    char line[260]; void *frames[24]; int n = snprintf(line, sizeof line, "signal %d (%s) at: %s\n", sig, sig == SIGALRM ? "hangs" : "crashed", g_case);
    write(1, line, (size_t)n); backtrace_symbols_fd(frames, backtrace(frames, 24), 1);
    signal(sig, SIG_DFL); if (sig == SIGALRM) _exit(1); raise(sig);
}
static void start(unsigned seconds) {
    struct sigaction action = {.sa_sigaction = stopped, .sa_flags = SA_SIGINFO};
    for (int i = 0; i < 4; i++) sigaction((int[]){SIGSEGV, SIGBUS, SIGABRT, SIGALRM}[i], &action, NULL);
    alarm(seconds);   // a lock taken in the wrong order hangs
}

#ifdef ON_THE_GPU
int main(void) {
    start(60); setenv("TOTK_PROBE_GPU", "1", 1);
    if (![MTLCreateSystemDefaultDevice() supportsFamily:MTLGPUFamilyMetal4]) { puts("no Metal 4 device"); return 77; }
    int checked = mtl_probe_writeback();
    printf("%s: %d checks\n", checked > 0 ? "ok" : "FAILED", checked);
    return checked <= 0;
}
#else
enum { BEFORE_RENDERING = 0x21, NEIGHBOUR = 0x77, NEXT_OWNER = 0x3c };
static uint8_t rendered(unsigned level, unsigned layer) { return (uint8_t)(0x80 | level << 4 | layer); }

static void (*at_wait)(void), (*at_copy)(void);   // the other thread's work at the next wait of that kind
static void now(void (**hook)(void)) { void (*f)(void) = *hook; *hook = NULL; if (f) f(); }
void nvn_x_drain(void) { now(&at_wait); }

@interface FakeBuffer : NSObject { @public uint8_t *bytes; NSUInteger size; BOOL own; } @end
@implementation FakeBuffer
- (void *)contents { return bytes; }
- (NSUInteger)length { return size; }
- (NSUInteger)allocatedSize { return size; }
- (uint64_t)gpuAddress { return (uint64_t)bytes; }
- (void)dealloc { if (own) free(bytes); }
@end
static FakeBuffer *buffer(NSUInteger n) { FakeBuffer *b = [FakeBuffer new]; b->bytes = calloc(1, n); b->size = n; b->own = YES; return b; }

@interface FakeTexture : NSObject { @public NSUInteger levels; } @end
@implementation FakeTexture
- (NSUInteger)mipmapLevelCount { return levels; }
- (NSUInteger)allocatedSize { return 0; }
@end

@interface FakeCommands : NSObject @end   // the queue, its command buffers and their blit encoders
@implementation FakeCommands
- (id)commandBuffer { return [FakeCommands new]; }
- (id)commandBufferWithDescriptor:(id)d { (void)d; return [FakeCommands new]; }
- (void)addCompletedHandler:(id)handler { (void)handler; }   // it only reports errors
- (id)blitCommandEncoder { return self; }
- (void)copyFromTexture:(FakeTexture *)texture sourceSlice:(NSUInteger)layer sourceLevel:(NSUInteger)level sourceOrigin:(MTLOrigin)origin sourceSize:(MTLSize)size
               toBuffer:(FakeBuffer *)to destinationOffset:(NSUInteger)offset destinationBytesPerRow:(NSUInteger)row destinationBytesPerImage:(NSUInteger)image {
    (void)texture; (void)origin; (void)size; (void)row;
    if (offset + image > to->size) MDIE("the copy of level %d layer %d runs past its buffer", (int)level, (int)layer);
    memset(to->bytes + offset, rendered((unsigned)level, (unsigned)layer), image);
}
- (void)endEncoding {}
- (void)commit {}
- (void)waitUntilCompleted { now(&at_copy); }
@end

@interface FakeDevice : NSObject @end
@implementation FakeDevice
- (id)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)o { (void)o; return buffer(n); }
- (id)newBufferWithBytesNoCopy:(void *)p length:(NSUInteger)n options:(MTLResourceOptions)o deallocator:(id)d {
    (void)o; (void)d; FakeBuffer *b = [FakeBuffer new]; b->bytes = p; b->size = n; return b;
}
- (NSUInteger)maxBufferLength { return 1ull << 40; }
- (BOOL)supportsBCTextureCompression { return YES; }
@end

/* The game's side: a heap block with a memory pool over it, and one texture some way into it. */
static struct { uint8_t *mem; size_t size, at; int live, readable; pool_t pool; tex_t t; } g;
static void pool_begin(void) { mtl_pool_add(g.mem, g.size); nvn_dirty_add_range(g.mem, g.size); g.live = 1; }
static void pool_end(void) { nvn_dirty_remove_range(g.mem); mtl_pool_del(g.mem); g.live = 0; }   // as nvnMemoryPoolFinalize does
static void pool_replaced(void) { pool_end(); memset(g.mem, NEXT_OWNER, g.size); pool_begin(); }
static void pool_given_back(void) { pool_end(); memset(g.mem, NEXT_OWNER, g.size); }
static void pool_unmapped(void) { pool_end(); g.readable = 0; if (mprotect(g.mem, g.size, PROT_NONE)) MDIE("mprotect"); }

static size_t rows_size(unsigned level, size_t *pitch) {
    int bw, bh, bpb = nvn_fmt_bpb(g.t.d.format, &bw, &bh);
    *pitch = (size_t)(((g.t.d.width >> level ?: 1) + bw - 1) / bw) * bpb;
    return *pitch * (((g.t.d.height >> level ?: 1) + bh - 1) / bh);
}
static unsigned layers(void) { return g.t.L.layers ? g.t.L.layers : 1; }
static FakeBuffer *copied_out(void) {   // the rendering as a submission copies it: level by level, each with all its layers
    size_t total = 0, pitch; for (unsigned l = 0; l < (unsigned)g.t.d.levels; l++) total += rows_size(l, &pitch) * layers();
    FakeBuffer *b = buffer(total); size_t off = 0;
    for (unsigned l = 0; l < (unsigned)g.t.d.levels; l++) for (unsigned y = 0; y < layers(); y++) { size_t n = rows_size(l, &pitch); memset(b->bytes + off, rendered(l, y), n); off += n; }
    return b;
}
static int texture_is_rendered(void) {
    for (unsigned l = 0; l < (unsigned)g.t.d.levels; l++) for (unsigned y = 0; y < layers(); y++) {
        size_t pitch, n = rows_size(l, &pitch); uint8_t *rows = malloc(n); int same = !nvn_deswizzle(&g.t.d, l, y, g.t.mem, rows, pitch);
        for (size_t i = 0; same && i < n; i++) same = rows[i] == rendered(l, y);
        free(rows); if (!same) return 0;
    }
    return 1;
}
static size_t count(size_t from, size_t to, uint8_t want) { size_t n = 0; for (size_t i = from; i < to; i++) n += g.mem[i] == want; return n; }

enum { READ_BACK, STAGED, PREFETCHED, PATHS };   // how the rendering comes out of the GPU
static const char *const path_name[] = {"read back", "copied by its submission", "copied ahead"};
static int has_path(int path) {
#ifndef HAS_STAGE
    if (path == STAGED) return 0;
#endif
#ifndef HAS_AHEAD
    if (path == PREFETCHED) return 0;
#endif
    return path < PATHS;
}
static void copy_ahead(int path) {   // what the submission leaves behind for that way back
    (void)copied_out;
#ifdef HAS_STAGE
    if (path == STAGED) {
        uint64_t k = g.t.serial; wb_ent *e = nvn_hm_get(&g_wb, &k); if (!e) MDIE("the rendering was not noted");
        e->stage = (void *)CFBridgingRetain(copied_out()); e->stage_fence = e->fence;
    }
#endif
#ifdef HAS_AHEAD
    if (path == PREFETCHED) {
        uint64_t k = g.t.serial; wb_ent *e = nvn_hm_get(&g_wb, &k); if (!e) MDIE("the rendering was not noted");
        NvPre *p = [NvPre new]; p->buf[0] = (id)copied_out(); p->fence[0] = e->fence; p->t[0] = g.t;
        if (!g_pre) g_pre = [NSMutableDictionary dictionary];
        g_pre[@(g.t.serial)] = p;
    }
#endif
    (void)path;
}

typedef struct { const char *what; int width, height, levels, layers, flags; } shape;
enum { LINEAR = 0x40 };
static const shape shapes[] = {{"16x16", 16, 16, 1, 0, 0}, {"64x64 linear", 64, 64, 1, 0, LINEAR}, {"96x40, 3 levels, 2 layers", 96, 40, 3, 2, 0}, {"512x300", 512, 300, 1, 0, 0}};
typedef struct { const char *what; void (*first)(void), (*wait)(void), (*copy)(void); } ending;
static const ending endings[] = {
    {"the pool stays", NULL, NULL, NULL},
    {"replaced before the game asks", pool_replaced, NULL, NULL},
    {"replaced while the list waits", NULL, pool_replaced, NULL},
    {"given back while the list waits", NULL, pool_given_back, NULL},
    {"unmapped while the list waits", NULL, pool_unmapped, NULL},
    {"replaced while the GPU copies", NULL, NULL, pool_replaced},
    {"given back while the GPU copies", NULL, NULL, pool_given_back},
    {"unmapped while the GPU copies", NULL, NULL, pool_unmapped},
};

static int g_checked, g_bad;
#define CHECK(ok, ...) do { g_checked++; if (!(ok)) { g_bad++; printf("WRONG %s, %s, %s%s: ", s->what, path_name[path], x->what, neighbour ? ", a neighbour's write on the same page" : ""); printf(__VA_ARGS__); puts(""); } } while (0)

static void run(const shape *s, int path, const ending *x, int neighbour) {
    static uint64_t serial = 0x7000;
    size_t page = (size_t)getpagesize();
    memset(&g, 0, sizeof g); g.readable = 1; g.at = 1024;   // the texture shares its first page with the neighbour in front of it
    g.t = (tex_t){.serial = ++serial, .d = {.width = s->width, .height = s->height, .depth = s->layers ? s->layers : 1, .levels = s->levels,
        .target = s->layers ? 4 : 1, .format = NVN_FORMAT_RGBA8, .flags = s->flags, .swizzle_r = 2, .swizzle_g = 3, .swizzle_b = 4, .swizzle_a = 5}};
    nvn_tex_layout(&g.t.d, &g.t.L);
    if (!g.t.L.size || (int)layers() != (s->layers ? s->layers : 1)) MDIE("%s: %u layers, %#llx bytes", s->what, layers(), (unsigned long long)g.t.L.size);
    g.size = (g.at + g.t.L.size + 2 * page) & ~(page - 1);
    g.mem = mmap(NULL, g.size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); if (g.mem == MAP_FAILED) MDIE("mmap");
    memset(g.mem, BEFORE_RENDERING, g.size);
    g.pool.mem = g.mem; g.pool.size = g.size; g.pool.flags = 0x24; g.t.mem = g.mem + g.at; g.t.pool = &g.pool;
    pool_begin(); pool_end(); pool_begin();   // not the first pool at this address
    FakeTexture *mt = [FakeTexture new]; mt->levels = (NSUInteger)s->levels; serial_put(g.t.serial, mt);

    wb_note(&g.t);
    int written_back = !neighbour;   // after the neighbour's write the page counts as written since the rendering
#ifdef OWN_BYTES   // unless this game kept the texture's own bytes, which are still the same
    { uint64_t k = g.t.serial; wb_ent *e = nvn_hm_get(&g_wb, &k); if (e && e->OWN_BYTES) written_back = 1; }
#endif
    g_fence = g_done = g_fence + 1;   // the submission with the rendering is committed and done
    if (neighbour) g.mem[0] = NEIGHBOUR;   // the page is read-only now: a fault, as in the game
    copy_ahead(path);
    uint64_t before = nvn_dirty_now();
    if (x->first) { x->first(); CHECK(!g_wb.n, "still noted after its pool ended"); }
    at_wait = x->wait; at_copy = x->copy;
    mtl_pool_invalidate(&g.pool, 0, g.size);
    int waits = x->wait || x->copy, ended = !at_wait && !at_copy; at_wait = at_copy = NULL;

    if (waits) CHECK(ended == (x->wait || written_back), "the write-back %s", ended ? "asked the GPU for a rendering it does not need" : "never waited there");
    if ((x->first || waits) && ended && g.readable)   // the bytes are somebody else's now
        CHECK(count(0, g.size, NEXT_OWNER) == g.size, "%zu bytes of the next owner's memory were overwritten", g.size - count(0, g.size, NEXT_OWNER));
    if (!waits && !x->first) {
        if (written_back) CHECK(texture_is_rendered(), "the rendering is not in memory");
        else CHECK(count(g.at, g.at + g.t.L.size, BEFORE_RENDERING) == g.t.L.size, "written back over a write of the CPU");
        CHECK(!nvn_dirty_since(g.mem, g.size, before), "the GPU's bytes count as a write of the CPU, and a neighbour's rendering on the page would be skipped");
        CHECK(g.mem[0] == (neighbour ? NEIGHBOUR : BEFORE_RENDERING) && count(1, g.at, BEFORE_RENDERING) == g.at - 1 &&
              count(g.at + g.t.L.size, g.size, BEFORE_RENDERING) == g.size - g.at - g.t.L.size, "bytes around the texture were changed");
    }
    CHECK(!g_wb.n, "%u renderings are still noted", (unsigned)g_wb.n);
    if (g.live) pool_end();
    serial_del(g.t.serial); munmap(g.mem, g.size);
}

int main(void) {
    start(10);
    setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1); setenv("PSV_GPU_ALLOW_SUBMIT", "1", 1);   // nogpu(): the stand-in's command buffers are committed and waited for
    g_dev = (id)[FakeDevice new]; g_q = (id)[FakeCommands new]; g_keep = [NSMutableArray array];   // mtl_init has nothing left to do
    for (size_t i = 0; i < sizeof shapes / sizeof *shapes; i++) for (int path = 0; path < PATHS; path++) for (size_t j = 0; j < sizeof endings / sizeof *endings; j++) for (int neighbour = 0; neighbour < 2; neighbour++)
        if (has_path(path) && !(path != READ_BACK && endings[j].copy))
            @autoreleasepool { snprintf(g_case, sizeof g_case, "%s, %s, %s%s", shapes[i].what, path_name[path], endings[j].what, neighbour ? ", neighbour" : ""); run(&shapes[i], path, &endings[j], neighbour); }
    printf("%s: %d checks, %d wrong\n", g_bad ? "FAILED" : "ok", g_checked, g_bad);
    return g_bad != 0;
}
#endif
