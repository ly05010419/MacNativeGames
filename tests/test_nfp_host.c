/* Run: cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -pthread tests/test_nfp_host.c -o /tmp/test_nfp && /tmp/test_nfp */
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1   /* mkdtemp with _POSIX_C_SOURCE on macOS */
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
static int activated, deactivated;
uint64_t runtime_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }
void hle_bind_system_event(void *ev, int clear) { (void)ev; (void)clear; }
uint64_t hle_system_event_binding(void *ev) { return (uint64_t)(uintptr_t)ev; }
void hle_signal_system_event_binding(uint64_t binding) {
    if (binding == 1) activated++;
    if (binding == 2) deactivated++;
}
#include "../shared/runtime/nfp_host.h"
int main(void) {
    char folder[] = "/tmp/mng-nfp-XXXXXX";
    assert(mkdtemp(folder));
    char controls[256], path[256], other[256];
    snprintf(controls, sizeof controls, "%s/controls.txt", folder);
    snprintf(path, sizeof path, "%s/first.bin", folder);
    snprintf(other, sizeof other, "%s/second.bin", folder);
    assert(!setenv("TOTK_CONTROLS", controls, 1));
    uint8_t dump[540] = {0};
    memcpy(dump + 0xc, "\xf1\x10\xff\xee", 4); dump[0x5b] = 2;
    dump[0] = 4; dump[4] = 5; dump[0x54] = 0xaa; dump[0x5a] = 0x12;
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(dump, 1, sizeof dump, f) == sizeof dump && !fclose(f));
    dump[0x54] = 0xbb; dump[4] = 6;
    f = fopen(other, "wb"); assert(f);
    assert(fwrite(dump, 1, sizeof dump, f) == sizeof dump && !fclose(f));
    assert(runtime_amiibo_valid(path));
    char invalid[256]; snprintf(invalid, sizeof invalid, "%s/invalid.bin", folder);
    f = fopen(invalid, "wb"); assert(f);
    assert(fwrite(dump, 1, 519, f) == 519); assert(!fclose(f));
    assert(!runtime_amiibo_valid(invalid) && runtime_amiibo_scan(invalid) == 0);
    unlink(invalid);
    f = fopen(invalid, "wb"); assert(f);
    dump[0x0c] = 0;
    assert(fwrite(dump, 1, sizeof dump, f) == sizeof dump); assert(!fclose(f));
    assert(!runtime_amiibo_valid(invalid) && runtime_amiibo_scan(invalid) == 0);
    unlink(invalid);
    assert(runtime_amiibo_valid(path));
    nfp_initialize();
    NfpDeviceHandle h = {0}; int count = 0;
    assert(nfp_get_state() == 1 && !nfp_list(&h, &count, 1) && count == 1 && h.id == NFP_DEVICE_ID);
    assert(!nfp_attach_on((void *)1, &h) && !nfp_attach_off((void *)2, &h));
    const char *queue[] = {path, other};
    runtime_amiibo_queue_set(queue, 2);
    assert(runtime_amiibo_next() == 1 && runtime_amiibo_next() == -1 && runtime_amiibo_queue_next_index() == 0);
    assert(nfp_device_state(&h) == NFP_INIT);
    assert(!nfp_start(&h) && nfp_device_state(&h) == NFP_FOUND && activated == 1);
    uint8_t info[0x100]; assert(!nfp_tag_info(info, &h) && info[0] == 4 && info[3] == 5);
    assert(!nfp_mount(&h, 0, 0) && runtime_amiibo_queue_next_index() == 1);
    assert(nfp_mount(&h, 0, 0) == NFP_WRONG_STATE && runtime_amiibo_queue_next_index() == 1);
    assert(!nfp_model_info(info, &h) && info[0] == 0xaa && info[3] == 0x12);
    assert(nfp_open_area(&h, 42) == NFP_NO_AREA);
    uint8_t data[0x18] = {0}; uint32_t id = 42; uint64_t size = 1; const uint8_t initial = 0x7e; const void *initial_ptr = &initial;
    memcpy(data, &id, 4); memcpy(data + 8, &initial_ptr, 8); memcpy(data + 16, &size, 8);
    assert(!nfp_create(&h, data) && !nfp_open_area(&h, 42));
    uint8_t saved; uint64_t got;
    assert(!nfp_get_area(&saved, &got, &h, 1) && got == 1 && saved == initial);
    saved = 0x61; assert(!nfp_set_area(&h, &saved, 1) && !nfp_flush(&h));
    struct timespec hold = {0, 650000000}; nanosleep(&hold, NULL);
    assert(!runtime_amiibo_present() && nfp_device_state(&h) == NFP_REMOVED && deactivated == 1);
    assert(runtime_amiibo_next() == 1 && nfp_device_state(&h) == NFP_FOUND);
    assert(!nfp_mount(&h, 0, 0) && runtime_amiibo_queue_next_index() == 0);
    assert(!nfp_create(&h, data) && !nfp_open_area(&h, 42));
    saved = 0x44; assert(!nfp_set_area(&h, &saved, 1));
    nanosleep(&hold, NULL);
    assert(runtime_amiibo_present() && nfp_device_state(&h) == NFP_MOUNTED); /* pending writes defer lift */
    assert(!nfp_flush(&h));
    nanosleep(&hold, NULL);
    assert(!runtime_amiibo_present());
    runtime_amiibo_remove();
    assert(!nfp_start(&h) && runtime_amiibo_next() == 1 && !nfp_mount(&h, 0, 0));
    assert(runtime_amiibo_queue_next_index() == 1);
    assert(!nfp_open_area(&h, 42) && !nfp_get_area(&saved, &got, &h, 1) && saved == 0x61);
    runtime_amiibo_remove();
    assert(runtime_amiibo_scan(path) == 1 && !nfp_start(&h) && !nfp_mount(&h, 0, 0));
    assert(runtime_amiibo_queue_next_index() == 1); /* manual scans never advance the queue */
    runtime_amiibo_remove(); nfp_finalize(); assert(!nfp_get_state());
    unlink(path); unlink(other);
    char area[4096]; nfp_area_path(area, sizeof area, 0); unlink(area);
    /* The other UID's application area is not shared with this one. */
    nfp_tag.dump[4] = 6; nfp_area_path(area, sizeof area, 0); unlink(area);
    snprintf(area, sizeof area, "%s/amiibo-area", folder); rmdir(area); rmdir(folder);
    puts("nfp host: OK");
}
