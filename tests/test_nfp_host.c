/* Portable regression for the Mac Zelda reader's imported-tag queue and built-in selector. */
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
static int nfp_state, activated, deactivated, picker;
#define NFP_DEVICE_NOT_FOUND 0x8073u
void hle_bind_system_event(void *event, int clear) { (void)event; (void)clear; }
uint64_t hle_system_event_binding(void *event) { return (uint64_t)(uintptr_t)event; }
void hle_signal_system_event_binding(uint64_t id) { if (id == 2) deactivated++; }
void hle_signal_system_event(void *event) { if (event == (void *)1) activated++; if (event == (void *)2) deactivated++; }
void runtime_front_amiibo_picker(int show) { picker = show; }
int runtime_handheld_mode(void) { return 0; }
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL: %s\n", message); exit(1); }
#include "../games/totk/runtime/amiibo_reader.h"
static void write_dump(const char *path, uint8_t uid, uint8_t character) {
    uint8_t dump[540] = {0};
    dump[0] = 4; dump[4] = uid;
    memcpy(dump + 0x0c, "\xf1\x10\xff\xee", 4);
    dump[0x54] = character; dump[0x57] = 9; dump[0x5b] = 2;
    FILE *file = fopen(path, "wb"); assert(file);
    assert(fwrite(dump, 1, sizeof dump, file) == sizeof dump && !fclose(file));
}
int main(void) {
    char folder[] = "/tmp/mng-amiibo-XXXXXX"; assert(mkdtemp(folder));
    char first[256], second[256], bad[256];
    snprintf(first, sizeof first, "%s/first.bin", folder);
    snprintf(second, sizeof second, "%s/second.bin", folder);
    snprintf(bad, sizeof bad, "%s/invalid.bin", folder);
    write_dump(first, 5, 0xaa); write_dump(second, 6, 0xbb);
    char controls[256]; snprintf(controls, sizeof controls, "%s/controls.txt", folder);
    assert(!setenv("TOTK_CONTROLS", controls, 1));
    FILE *file = fopen(bad, "wb"); assert(file);
    assert(fwrite("invalid", 1, 7, file) == 7 && !fclose(file));
    assert(runtime_amiibo_valid(first) && !runtime_amiibo_valid(bad));
    assert(runtime_amiibo_scan(bad) == 0);
    uint64_t handle = 1; int count;
    assert(!nfp_list(&handle, &count, 1) && count == 1);
    nfp_attach_activate((void *)1, &handle); nfp_attach_deactivate((void *)2, &handle);
    const char *paths[] = {first, second}; runtime_amiibo_queue_set(paths, 2);
    assert(runtime_amiibo_next() == 1 && runtime_amiibo_next() == -1 && runtime_amiibo_queue_next_index() == 0);
    assert(!nfp_start_detection(&handle) && activated == 1 && nfp_device_state(&handle) == DEVICE_ACTIVE);
    TagInfo tag; ModelInfo model;
    assert(!nfp_tag_info(&tag, &handle) && tag.uuid[0] == 4 && tag.uuid[3] == 5);
    assert(!nfp_mount(&handle, 0) && !nfp_model_info(&model, &handle) && model.character_id[0] == 0xaa);
    assert(runtime_amiibo_queue_next_index() == 1 && nfp_mount(&handle, 0) == NFP_WRONG_DEVICE_STATE);
    struct timespec delay = {0, 650000000}; nanosleep(&delay, NULL);
    assert(!runtime_amiibo_present() && deactivated == 1);
    assert(!nfp_stop_detection(&handle));
    assert(runtime_amiibo_next() == 1 && !nfp_start_detection(&handle));
    assert(!nfp_mount(&handle, 0) && runtime_amiibo_queue_next_index() == 0);
    assert(!nfp_tag_info(&tag, &handle) && tag.uuid[3] == 6);
    uint8_t info[24] = {0}, initial = 0x31; uint32_t id = 42; const void *initial_ptr = &initial; uint64_t one = 1;
    memcpy(info, &id, 4); memcpy(info + 8, &initial_ptr, 8); memcpy(info + 16, &one, 8);
    assert(nfp_open_application_area(&handle, id) == NFP_NO_APPLICATION_AREA);
    assert(!nfp_create(&handle, info) && !nfp_open_application_area(&handle, id));
    uint8_t value = 0; size_t size = 0;
    assert(!nfp_application_area(&value, &size, &handle, 1) && size == 1 && value == initial);
    value = 0x77; assert(!nfp_set_area(&handle, &value, 1));
    nanosleep(&delay, NULL); assert(runtime_amiibo_present());
    assert(!nfp_flush(&handle)); nanosleep(&delay, NULL);
    assert(!runtime_amiibo_present());
    assert(!nfp_stop_detection(&handle) && runtime_amiibo_scan(second) == 1 && !nfp_start_detection(&handle));
    assert(!nfp_mount(&handle, 0) && !nfp_open_application_area(&handle, id));
    assert(!nfp_application_area(&value, &size, &handle, 1) && value == 0x77);
    runtime_amiibo_remove(); assert(!runtime_amiibo_present());
    assert(!nfp_stop_detection(&handle) && !nfp_start_detection(&handle) && picker == 1);
    runtime_amiibo_place(0); assert(runtime_amiibo_current() == 0 && !nfp_mount(&handle, 0));
    assert(!nfp_stop_detection(&handle) && runtime_amiibo_current() == -1);
    assert(runtime_amiibo_rescan_current() == 1 && runtime_amiibo_current() == 0);
    assert(!nfp_start_detection(&handle) && !nfp_mount(&handle, 0));
    assert(!nfp_stop_detection(&handle) && runtime_amiibo_current() == -1);
    assert(runtime_amiibo_scan(first) == 1 && !nfp_start_detection(&handle) && !nfp_mount(&handle, 0));
    assert(runtime_amiibo_queue_next_index() == 0);
    /* A cancelled scan lifts an imported tag immediately, and finalizing the
       library must not leave a tag available to the next game. */
    assert(runtime_amiibo_present());
    assert(!nfp_stop_detection(&handle) && !runtime_amiibo_present() && nfp_device_state(&handle) == 0);
    assert(runtime_amiibo_scan(first) == 1 && !nfp_start_detection(&handle) && !nfp_mount(&handle, 0));
    assert(runtime_amiibo_present());
    nfp_finalize(); assert(!runtime_amiibo_present() && nfp_device_state(&handle) == 0);
    runtime_amiibo_queue_set(NULL, 0);
    char area[4096]; nfp_area_path(area, sizeof area, 0); unlink(area);
    snprintf(area, sizeof area, "%s/amiibo-area", folder); rmdir(area);
    unlink(first); unlink(second); unlink(bad); rmdir(folder);
    puts("nfp host: OK");
}
