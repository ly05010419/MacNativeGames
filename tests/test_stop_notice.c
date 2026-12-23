/* What a player reads when the renderer has to end the game, run by tests/test_stop_notice.py: each case ends a process of
 * its own through mng_abort, as the renderer does (nvn_mtl.m MDIE), after the call the renderer makes right before it
 * (shared/runtime/start_notice.h stop_notice_pool, stop_notice_gpu). No notice reaches the screen: the call to macOS is
 * replaced and writes the title and the text to a file. This Mac's memory and what is free of it are the test's.
 *   test_stop_notice <case> <file the notice goes to>   with HOME a folder of the test's own */
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/sysctl.h>
static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button);
static kern_return_t pages_left(host_t host, host_flavor_t flavor, host_info64_t info, mach_msg_type_number_t *count);
static int memory_of_8_gb(const char *name, void *value, size_t *size, void *set, size_t set_size);
#define CFUserNotificationDisplayNotice shown_notice
#define host_statistics64 pages_left
#define sysctlbyname memory_of_8_gb
#define NOTICE_SECONDS 1
#include "start_notice.h"
#undef CFUserNotificationDisplayNotice
#undef host_statistics64
#undef sysctlbyname

#define MIB (1024ull * 1024)
#define ABORTED 99   /* the process came to abort(): tests/test_stop_notice.py ABORTED */
static const char *notice_file;
static unsigned free_mb = 300;
static int never_answers, refuses;
static char held[64 * MIB];   /* the least "the game used" can say */

_Noreturn void runtime_fail(const char *message) { mng_fail(1, "exit-fail", "%s", message); }

static SInt32 shown_notice(CFTimeInterval timeout, CFOptionFlags flags, CFURLRef icon, CFURLRef sound, CFURLRef localization,
                           CFStringRef header, CFStringRef message, CFStringRef button) {
    (void)timeout; (void)flags; (void)icon; (void)sound; (void)localization; (void)button;
    char title[300], text[4000], path[1200], line[1500] = "";
    CFStringGetCString(header, title, sizeof title, kCFStringEncodingUTF8);
    CFStringGetCString(message, text, sizeof text, kCFStringEncodingUTF8);
    snprintf(path, sizeof path, "%s/Library/Logs/MacNativeGames/exits.log", getenv("HOME"));   /* what is on the disk by now */
    FILE *f = fopen(path, "r");
    if (f) { if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); }
    if (!(f = fopen(notice_file, "a"))) _exit(3);
    fprintf(f, "TITLE %s\nTEXT %s\nON THE DISK %s\n", title, text, line);
    fclose(f);
    while (never_answers) sleep(1);
    return refuses;
}
static kern_return_t pages_left(host_t host, host_flavor_t flavor, host_info64_t info, mach_msg_type_number_t *count) {
    kern_return_t result = host_statistics64(host, flavor, info, count);
    vm_statistics64_t pages = (vm_statistics64_t)info;
    pages->free_count = pages->inactive_count = (natural_t)(free_mb * MIB / vm_kernel_page_size / 2);   /* half and half */
    return result;
}
static int memory_of_8_gb(const char *name, void *value, size_t *size, void *set, size_t set_size) {
    (void)set; (void)set_size;
    if (strcmp(name, "hw.memsize") || *size != sizeof(uint64_t)) return -1;
    *(uint64_t *)value = 8ull << 30;
    return 0;
}
/* abort() ends in this: for every process SIGABRT kills, macOS writes a crash report of its own and, for an app, puts up
 * its "quit unexpectedly" window */
static void aborted(int sig) { (void)sig; _exit(ABORTED); }
/* the end is another thread's than the one that has a notice */
static void *ends(void *unused) {
    (void)unused;
    mng_abort("exit-metal-fatal", "the other thread's reason");
    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    const char *what = argv[1];
    notice_file = argv[2];
    signal(SIGABRT, aborted);
    memset(held, 1, sizeof held);
    __asm__ volatile("" : : "r"(held) : "memory");   /* or the compiler drops a fill nobody reads */
    if (!strcmp(what, "pool-too-long")) stop_notice_pool(4512 * MIB, 4096 * MIB);        /* Tears of the Kingdom NS2, M1 / M2 8 GB */
    else if (!strcmp(what, "pool-refused")) stop_notice_pool(3610 * MIB, 4096 * MIB);
    else if (!strcmp(what, "pool-of-the-limit")) stop_notice_pool(4096 * MIB, 4096 * MIB);   /* Metal makes one of just that length */
    else if (!strcmp(what, "gpu-no-memory")) { free_mb = 9000; stop_notice_gpu(1); }     /* Metal's own word counts, whatever is free */
    else if (!strcmp(what, "gpu-hang-full")) { free_mb = 1104; stop_notice_gpu(0); }     /* report 1179 */
    else if (!strcmp(what, "gpu-hang-free")) { free_mb = 2057; stop_notice_gpu(0); }     /* report 400 */
    else if (!strcmp(what, "no-answer")) { never_answers = 1; stop_notice_gpu(1); }
    else if (!strcmp(what, "macos-refuses")) { refuses = 1; stop_notice_gpu(1); }
    else if (!strcmp(what, "another-thread")) {
        stop_notice_gpu(1);
        pthread_t t;
        pthread_create(&t, NULL, ends, NULL);
        pthread_join(t, NULL);
    } else if (strcmp(what, "none")) return 2;    /* none: an end the renderer has no notice for */
    mng_abort("exit-metal-fatal", "内部原因 pool 0x1234 of the renderer");
}
