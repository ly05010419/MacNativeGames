/* A rendering on its way back into memory, and a memory pool that is finalized meanwhile: one game's whole nvn_mtl.m
   (NVN_MTL_M, built by test_writeback_pool_end.py for every game) with its dirty-page tracker and the texture layout
   code. Only the Metal device is a stand-in: a copy out of a texture gives every level and layer its own byte, and the
   two places where the write-back waits, for the translation thread (nvn_x_drain) and for the GPU's copy, are where the
   game's other thread finalizes the pool. Whatever the game puts at that address next must stay as it is.
   The device also looks at the pages when it is asked for a pool's buffer (shared_pages).
   With ON_THE_GPU this Mac's GPU takes its place: it writes into such a pool (pools_share_a_page), then the renderer's own
   probe of its write-back runs, if it has one (nvn_writeback_probe.h). */
#include NVN_MTL_M
#include <execinfo.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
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
/* The new pool begins in the middle of an older one's last page, which the write tracking makes read-only before the new
   pool's buffer is made, then at any moment while it is. What the GPU writes into the new pool, out of nothing and out of a
   texture, must be in its memory afterwards (nvn_pool_buffer.inc). */
static struct { uint8_t *page; _Atomic int stop; } g_other;
static void *never_stops_protecting(void *unused) {
    while (!atomic_load(&g_other.stop)) { nvn_dirty_protect(g_other.page, 1); dm_guest_write_prepare(g_other.page, 1); }
    return unused;
}
static int pools_share_a_page(void) {
    enum { TIMES = 40, PICTURE = 4096 };
    size_t page = (size_t)getpagesize(), n = 2 * page - 4096; pthread_t other;
    uint8_t *mem = mmap(NULL, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0), *pool = mem + page + 4096;
    if (mem == MAP_FAILED) MDIE("mmap");
    mtl_init(); mtl_pool_add(mem, page + 4096); nvn_dirty_add_range(mem, page + 4096); g_other.page = mem + page;
    id<MTLTexture> picture = [g_dev newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:16 height:PICTURE / 64 mipmapped:NO]];
    for (int i = 0; i < TIMES; i++) @autoreleasepool {
        snprintf(g_case, sizeof g_case, "pools share a page, time %d", i);
        if (!i) nvn_dirty_protect(g_other.page, 1);
        if (i == 1 && pthread_create(&other, NULL, never_stops_protecting, NULL)) MDIE("pthread_create");
        uint8_t rows[PICTURE]; memset(rows, 0x80 + i, sizeof rows);
        [picture replaceRegion:MTLRegionMake2D(0, 0, 16, PICTURE / 64) mipmapLevel:0 withBytes:rows bytesPerRow:64];
        mtl_pool_add(pool, n); void *buffer = NULL; uint64_t at = 0;
        if (!mtl_addr((uint64_t)pool, n, &buffer, &at)) MDIE("%s: the GPU has no buffer for it", g_case);
        id<MTLCommandBuffer> cb = q_cb(); id<MTLBlitCommandEncoder> b = enc_b_begin(cb);
        [b fillBuffer:(__bridge id<MTLBuffer>)buffer range:NSMakeRange(at, n - PICTURE) value:(uint8_t)(i + 1)];
        [b copyFromTexture:picture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(16, PICTURE / 64, 1)
                  toBuffer:(__bridge id<MTLBuffer>)buffer destinationOffset:at + n - PICTURE destinationBytesPerRow:64 destinationBytesPerImage:PICTURE];
        enc_b_end(b); cb_commit(cb); cb_wait(cb);
        if (cb.error) MDIE("%s: %s", g_case, cb.error.description.UTF8String);
        for (size_t k = 0; k < n; k++) if (pool[k] != (uint8_t)(k < n - PICTURE ? i + 1 : 0x80 + i)) MDIE("%s: the GPU's write did not arrive, byte %zu is %#x", g_case, k, pool[k]);
        mtl_pool_del(pool);
    }
    atomic_store(&g_other.stop, 1); pthread_join(other, NULL);
    nvn_dirty_remove_range(mem); mtl_pool_del(mem); munmap(mem, 3 * page);
    return TIMES;
}
int main(void) {
    start(60); setenv("TOTK_PROBE_GPU", "1", 1); setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1); setenv("PSV_GPU_ALLOW_SUBMIT", "1", 1);
    if (![MTLCreateSystemDefaultDevice() supportsFamily:MTLGPUFamilyMetal4]) { puts("no Metal 4 device"); return 77; }
    int checked = pools_share_a_page();
#ifdef HAS_PROBE
    snprintf(g_case, sizeof g_case, "the renderer's own probe"); puts(g_case);
    int probed = mtl_probe_writeback(); checked = probed > 0 ? checked + probed : 0;
#endif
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

static int g_copy_fails;   // the GPU's copies fail: they leave the buffer as it was, and the command buffer has an error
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
    if (!g_copy_fails) memset(to->bytes + offset, rendered((unsigned)level, (unsigned)layer), image);
}
- (void)endEncoding {}
- (void)commit {}
- (NSError *)error { return g_copy_fails ? [NSError errorWithDomain:MTLCommandBufferErrorDomain code:MTLCommandBufferErrorPageFault userInfo:nil] : nil; }
- (void)waitUntilCompleted { now(&at_copy); }
@end

static int page_protection(const void *at) {
    mach_vm_address_t a = (uintptr_t)at; mach_vm_size_t n = 0; vm_region_basic_info_data_64_t info; mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t object;
    if (mach_vm_region(mach_task_self(), &a, &n, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object) || a > (uintptr_t)at) return 0;
    return info.protection & (VM_PROT_READ | VM_PROT_WRITE);
}
static int g_refuse, g_made, g_made_read_only;   // zero-copy buffers: how many to refuse next; made; made with a read-only page
@interface FakeDevice : NSObject @end
@implementation FakeDevice
- (id)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)o { (void)o; return buffer(n); }
- (id)newBufferWithBytesNoCopy:(void *)p length:(NSUInteger)n options:(MTLResourceOptions)o deallocator:(id)d {
    (void)o; (void)d; if (g_refuse) { g_refuse--; return nil; }
    int writable = 1; for (size_t i = 0; i < n; i += (size_t)getpagesize()) writable &= page_protection((uint8_t *)p + i) == (VM_PROT_READ | VM_PROT_WRITE);
    g_made++; g_made_read_only += !writable;
    FakeBuffer *b = [FakeBuffer new]; b->bytes = p; b->size = n; return b;
}
- (NSUInteger)maxBufferLength { return 1ull << 40; }
- (NSUInteger)currentAllocatedSize { return 1ull << 40; }   // more than any Mac has: no renderer stops a game over a limit of its own (report 1313)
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
typedef struct { const char *what; void (*first)(void), (*wait)(void), (*copy)(void); int fails; } ending;
static const ending endings[] = {
    {"the pool stays", NULL, NULL, NULL},
    {"replaced before the game asks", pool_replaced, NULL, NULL},
    {"replaced while the list waits", NULL, pool_replaced, NULL},
    {"given back while the list waits", NULL, pool_given_back, NULL},
    {"unmapped while the list waits", NULL, pool_unmapped, NULL},
    {"replaced while the GPU copies", NULL, NULL, pool_replaced},
    {"given back while the GPU copies", NULL, NULL, pool_given_back},
    {"unmapped while the GPU copies", NULL, NULL, pool_unmapped},
    {"the GPU's copy fails", NULL, NULL, NULL, 1},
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
    at_wait = x->wait; at_copy = x->copy; g_copy_fails = x->fails;
    mtl_pool_invalidate(&g.pool, 0, g.size);
    g_copy_fails = 0;
    int waits = x->wait || x->copy, ended = !at_wait && !at_copy; at_wait = at_copy = NULL;

    if (waits) CHECK(ended == (x->wait || written_back), "the write-back %s", ended ? "asked the GPU for a rendering it does not need" : "never waited there");
    if ((x->first || waits) && ended && g.readable)   // the bytes are somebody else's now
        CHECK(count(0, g.size, NEXT_OWNER) == g.size, "%zu bytes of the next owner's memory were overwritten", g.size - count(0, g.size, NEXT_OWNER));
    if (!waits && !x->first) {
        if (written_back && !x->fails) CHECK(texture_is_rendered(), "the rendering is not in memory");
        else CHECK(count(g.at, g.at + g.t.L.size, BEFORE_RENDERING) == g.t.L.size, "%s", written_back ? "a copy that failed was written into the game's memory" : "written back over a write of the CPU");
        CHECK(!nvn_dirty_since(g.mem, g.size, before), "the GPU's bytes count as a write of the CPU, and a neighbour's rendering on the page would be skipped");
        CHECK(g.mem[0] == (neighbour ? NEIGHBOUR : BEFORE_RENDERING) && count(1, g.at, BEFORE_RENDERING) == g.at - 1 &&
              count(g.at + g.t.L.size, g.size, BEFORE_RENDERING) == g.size - g.at - g.t.L.size, "bytes around the texture were changed");
    }
    CHECK(!g_wb.n, "%u renderings are still noted", (unsigned)g_wb.n);
    if (g.live) pool_end();
    serial_del(g.t.serial); munmap(g.mem, g.size);
}

/* A pool that starts on the last page of one pool and ends on the first page of another, and the textures in those two keep
   their pages read-only. The GPU gets the protection the pages have when the pool's buffer is made: over one read-only page
   it can write nowhere in the buffer (nvn_pool_buffer.inc). Metal also refuses such a buffer now and then, for a moment. */
static void shared_pages(int refused) {
    size_t page = (size_t)getpagesize(), n = 8 * page, half = page / 2;
    uint8_t *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); if (m == MAP_FAILED) MDIE("mmap");
    struct { uint8_t *at; size_t size; } before = {m, 2 * page + half}, pool = {m + 2 * page + half, 3 * page}, after = {m + 5 * page + half, 2 * page + half};
    mtl_pool_add(before.at, before.size); nvn_dirty_add_range(before.at, before.size); nvn_dirty_protect(before.at, before.size);
    mtl_pool_add(after.at, after.size); nvn_dirty_add_range(after.at, after.size); nvn_dirty_protect(after.at, after.size);
    uint64_t stamp = nvn_dirty_now(); int made = g_made, read_only = g_made_read_only;
    snprintf(g_case, sizeof g_case, "a pool between two others, its buffer refused %d times", refused); g_refuse = refused;
    mtl_pool_add(pool.at, pool.size);
    void *buf = NULL; uint64_t off = 0; int found = mtl_addr((uint64_t)pool.at, pool.size, &buf, &off);   // one game makes the buffer only now
#define POOL(ok, ...) do { g_checked++; if (!(ok)) { g_bad++; printf("WRONG %s: ", g_case); printf(__VA_ARGS__); puts(""); } } while (0)
    POOL(found && buf && g_made > made && !g_refuse, "the GPU has no buffer for it");
    POOL(g_made_read_only == read_only, "the buffer was made over read-only pages: the GPU's writes are lost");
    FakeBuffer *b = (__bridge FakeBuffer *)buf;
    POOL(found && off + pool.size <= b->size && b->bytes + off == pool.at, "the buffer does not hold the pool");
    for (size_t i = 0; i < 8; i++) if (i < 3 || i >= 5) POOL(page_protection(m + i * page) == VM_PROT_READ, "page %zu of a neighbour is no longer read-only: the game's writes go unseen", i);
    POOL(!nvn_dirty_since(before.at, before.size, stamp) && !nvn_dirty_since(after.at, after.size, stamp), "the neighbours count as written, their textures go to the GPU again");
    mtl_pool_del(pool.at);
    nvn_dirty_remove_range(before.at); mtl_pool_del(before.at); nvn_dirty_remove_range(after.at); mtl_pool_del(after.at);
    munmap(m, n);
}

int main(void) {
    start(10);
    setenv("TOTK_GPU_ALLOW_SUBMIT", "1", 1); setenv("PSV_GPU_ALLOW_SUBMIT", "1", 1);   // nogpu(): the stand-in's command buffers are committed and waited for
    g_dev = (id)[FakeDevice new]; g_q = (id)[FakeCommands new]; g_keep = [NSMutableArray array];   // mtl_init has nothing left to do
    shared_pages(0); shared_pages(1); shared_pages(3);
    for (size_t i = 0; i < sizeof shapes / sizeof *shapes; i++) for (int path = 0; path < PATHS; path++) for (size_t j = 0; j < sizeof endings / sizeof *endings; j++) for (int neighbour = 0; neighbour < 2; neighbour++)
        if (has_path(path) && !(path != READ_BACK && (endings[j].copy || endings[j].fails)))
            @autoreleasepool { snprintf(g_case, sizeof g_case, "%s, %s, %s%s", shapes[i].what, path_name[path], endings[j].what, neighbour ? ", neighbour" : ""); run(&shapes[i], path, &endings[j], neighbour); }
    printf("%s: %d checks, %d wrong\n", g_bad ? "FAILED" : "ok", g_checked, g_bad);
    return g_bad != 0;
}
#endif
