/* nvn_pool_buffer.inc with a stand-in for Metal and one for the write tracking (test_pool_buffer.py): how often Metal is
   asked for a memory pool's buffer, and how a game ends that cannot have it. What the tracking does with the pages is
   nvn_dirty_reuse_race.c's, and that every game's pools come through here writeback_pool_end.m's (shared_pages). */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>

static char g_log[4096], g_end[1024];   // what was logged; the message the process would have ended with
static jmp_buf g_ended;
#define MLOG(...) do { size_t n_ = strlen(g_log); snprintf(g_log + n_, sizeof g_log - n_, __VA_ARGS__); } while (0)
#define MDIE(...) do { snprintf(g_end, sizeof g_end, __VA_ARGS__); longjmp(g_ended, 1); } while (0)

static int g_notices; static uint64_t g_notice[2];   // on the player's screen: the bytes asked for, the longest buffer
static void stop_notice_pool(uint64_t bytes, uint64_t longest) { g_notices++; g_notice[0] = bytes; g_notice[1] = longest; }

static int g_window, g_no_window; static size_t g_read_only;   // the tracking: its pages are writable now; it has no memory; pages it had read-only
static void *nvn_dirty_map_begin(const void *addr, size_t len, size_t *read_only) {
    (void)addr; (void)len; *read_only = 0; if (g_no_window) return NULL;
    g_window++; *read_only = g_read_only; return &g_window;
}
static void nvn_dirty_map_end(void *window) { if (window) g_window--; }

static unsigned g_slept;
#define usleep(us) (void)(g_slept += (us))

enum { MiB = 1 << 20 };
static int g_asked, g_outside, g_refuse; static uint64_t g_longest;   // Metal: times asked; of them outside the window; how many to refuse
@interface FakeDevice : NSObject @end
@implementation FakeDevice
- (id)newBufferWithBytesNoCopy:(void *)p length:(NSUInteger)n options:(MTLResourceOptions)o deallocator:(id)d {
    (void)p; (void)n; (void)o; (void)d; g_asked++; g_outside += g_window != 1;
    return g_asked > g_refuse ? [NSObject new] : nil;
}
- (NSUInteger)maxBufferLength { return g_longest; }
- (uint64_t)recommendedMaxWorkingSetSize { return 5461ull * MiB; }
- (NSUInteger)currentAllocatedSize { return 1234ull * MiB; }
@end
static id<MTLDevice> g_dev;

#ifdef LIMIT
#define POOL_BUFFER_MAX ((uint64_t)LIMIT)
#endif
#include "nvn_pool_buffer.inc"

static int g_checks, g_wrong; static const char *g_case = "";
#define CHECK(x) do { g_checks++; if (!(x)) { g_wrong++; printf("%s: %s is not so\n  log: %s\n  end: %s\n", g_case, #x, g_log, g_end); } } while (0)

static int ask(const char *what, int refuse, uintptr_t a, size_t bytes) {   // 1: a buffer, 0: the process ended
    g_case = what; g_refuse = refuse; g_asked = g_outside = g_notices = 0; g_slept = 0; *g_log = *g_end = 0;
    if (setjmp(g_ended)) return 0;
    return pool_buffer_make(a, a + bytes, (void *)a, bytes) != nil;
}

int main(void) {
    g_dev = (id)[FakeDevice new]; g_longest = 4096ull * MiB;
    size_t page = (size_t)getpagesize(), size = 4 * page;
    uint8_t *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) return 1;
    uintptr_t a = (uintptr_t)mem;
#ifdef LIMIT
    CHECK(!ask("a range over this game's own limit", 0, a, 2 * MiB) && !g_asked && !g_window && strstr(g_end, "2 MiB zero-copy GPU buffer refused (limit 1 MiB)"));
    CHECK(ask("a range within it", 0, a, size) && g_asked == 1);
#else
    CHECK(ask("a good range", 0, a, size) && g_asked == 1 && !g_slept && !*g_log && !g_notices);
    g_read_only = 2;
    CHECK(ask("a range with read-only pages", 0, a, size) && g_asked == 1 && strstr(g_log, ": 2 of its pages were read-only"));
    g_read_only = 0;

    CHECK(ask("Metal refuses three times", 3, a, size) && g_asked == 4 && !g_notices);
    CHECK(g_slept == 2000 + 4000 && strstr(g_log, "第 2 次重试失败：Metal 拒绝") && strstr(g_log, "第 3 次重试成功"));

    CHECK(!ask("Metal always refuses", 99, a, size) && g_asked == 9 && g_slept == 254000);
    CHECK(g_notices == 1 && g_notice[0] == size && g_notice[1] == g_longest);
    CHECK(strstr(g_end, "建零拷贝缓冲失败：重试 8 次仍被拒绝") && strstr(g_end, "单个缓冲最多 4096 MiB") && strstr(g_end, "推荐工作集 5461 MiB")
          && strstr(g_end, "已分配 1234 MiB") && strstr(g_end, "内存 ") && !strstr(g_end, "内存 0 MiB"));

    // Reports 1272-1289: a pool of 4.4 GiB on a Mac with 8 GB, whose longest buffer has 4 GiB. No retry can help.
    g_longest = size - 1;
    CHECK(!ask("a range longer than any buffer of this Mac", 99, a, size) && g_asked == 1 && !g_slept);
    CHECK(g_notices == 1 && g_notice[0] > g_notice[1] && strstr(g_end, "比 Metal 单个缓冲的上限还长"));
    g_longest = size;
    CHECK(ask("a range as long as the longest", 1, a, size) && g_asked == 2);

    // A range that is no memory of the game's: Metal is not asked, and the words are not about the Mac's memory
    mprotect(mem + page, page, PROT_READ);
    CHECK(!ask("a page the game cannot write", 0, a, size) && !g_asked && !g_notices && strstr(g_end, " have protection 1（"));
    munmap(mem + 2 * page, page); mprotect(mem + page, page, PROT_READ | PROT_WRITE);
    char hole[64]; snprintf(hole, sizeof hole, "unmapped hole at %#llx（", (unsigned long long)(a + 2 * page));
    CHECK(!ask("a hole", 0, a, size) && !g_asked && !g_notices && strstr(g_end, hole));
    g_no_window = 1;
    CHECK(!ask("no memory for the tracking's list", 0, a, page) && !g_asked && !g_notices && strstr(g_end, "no memory for the list of its pages"));
    g_no_window = 0;
#endif
    g_case = "at the end";
    CHECK(!g_window && !g_outside);
    printf("%s: %d checks, %d wrong\n", g_wrong ? "FAILED" : "ok", g_checks, g_wrong);
    return g_wrong != 0;
}
