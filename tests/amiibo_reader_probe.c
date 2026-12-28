/* The virtual amiibo reader (games/totk/runtime/amiibo_reader.h) through the overrides the games get, no window, no game: a scan
   with the picker, one with a figure waiting, a cancelled one, and every nn::nfp call the games import.
   Built once per game's defines by tests/test_amiibo_reader.py. */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include "../games/totk/runtime/applet_host.c"
#ifdef RUNTIME_AMIIBO
static int bound, signals[3], picker = -1; static int events[3];
void hle_bind_system_event(void *e, int autoclear) { (void)autoclear; assert(e); bound++; }
void hle_signal_system_event(void *e) { signals[(int *)e - events]++; }
uint64_t hle_system_event_binding(void *event) { return (uint64_t)(uintptr_t)event; }
void hle_signal_system_event_binding(uint64_t binding) { (void)binding; }
void runtime_front_amiibo_picker(int show) { picker = show; }
#else
void hle_bind_system_event(void *e, int autoclear) { (void)e; (void)autoclear; }
#endif
uint64_t runtime_now_ns(void) { return 1; }
int runtime_handheld_mode(void) { return 0; }
int runtime_core_away(void) { return 0; }
void runtime_core_back(int *away) { (void)away; }
void *runtime_symbol(const char *name) { (void)name; return NULL; }
_Noreturn void runtime_fail(const char *s) { fprintf(stderr, "FAIL: %s\n", s); exit(1); }
#define H "ERKNS0_12DeviceHandleE"
static void *f(const char *name) { void *p = runtime_applet_override(name); if (!p) { fprintf(stderr, "no override: %s\n", name); exit(1); } return p; }
int main(void) {
    static const char *const both[] = {"10InitializeEv", "8FinalizeEv", "8GetStateEv", "11ListDevicesEPNS0_12DeviceHandleEPii", "9GetNpadIdEPjRKNS0_12DeviceHandleE",
        "14GetDeviceState" H, "14StartDetection" H, "13StopDetection" H, "10GetTagInfoEPNS0_7TagInfo" H, "12GetModelInfoEPNS0_9ModelInfo" H,
        "19AttachActivateEventEPNS_2os15SystemEventType" H, "21AttachDeactivateEventEPNS_2os15SystemEventType" H, "5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE",
        "29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE"};
    char name[256];
    for (size_t i = 0; i < sizeof both / sizeof *both; i++) { snprintf(name, sizeof name, "_ZN2nn3nfp%s", both[i]); f(name); }
#ifdef RUNTIME_AMIIBO
    static const char *const botw[] = {"13GetCommonInfoEPNS0_10CommonInfo" H, "15GetRegisterInfoEPNS0_12RegisterInfo" H, "18GetApplicationAreaEPvPmRKNS0_12DeviceHandleEm",
        "19OpenApplicationAreaERKNS0_12DeviceHandleEj", "5MountERKNS0_12DeviceHandleENS0_9ModelTypeE", "7Unmount" H};
    for (size_t i = 0; i < sizeof botw / sizeof *botw; i++) { snprintf(name, sizeof name, "_ZN2nn3nfp%s", botw[i]); f(name); }
    unsigned (*start)(const void *) = f("_ZN2nn3nfp14StartDetection" H), (*stop)(const void *) = f("_ZN2nn3nfp13StopDetection" H);
    int (*state)(const void *) = f("_ZN2nn3nfp14GetDeviceState" H);
    unsigned (*mount)(const void *, int, int) = f("_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE");
    unsigned (*model)(void *, const void *) = f("_ZN2nn3nfp12GetModelInfoEPNS0_9ModelInfo" H), (*tag)(void *, const void *) = f("_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfo" H);
    unsigned (*attach)(void *, const void *) = f("_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventType" H), (*detach)(void *, const void *) = f("_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventType" H);
    unsigned (*list)(uint64_t *, int *, int) = f("_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii"), (*finalize)(void) = f("_ZN2nn3nfp8FinalizeEv");
    uint64_t h = 0; int n = 0; assert(!list(&h, &n, 1) && n == 1);
    attach(&events[1], &h); detach(&events[2], &h); assert(bound == 2);
    int wolf = -1;
    for (int i = 0; i < runtime_amiibo_count(); i++) {   /* every figure: a Zelda-series or Smash id, a name, no id twice */
        assert(runtime_amiibo_name(i) && (figures[i].id & 0xff) == 2); if (strstr(runtime_amiibo_name(i), "Wolf")) wolf = i;
        for (int j = 0; j < i; j++) assert(figures[i].id != figures[j].id);
    }
    assert(wolf >= 0 && !runtime_amiibo_name(-1) && !runtime_amiibo_name(runtime_amiibo_count()));
    uint8_t m[0x40], t1[0x58], t2[0x58];
    /* a scan with nothing waiting: the picker, then the figure picked is seen at once */
    assert(!start(&h) && picker == 1 && state(&h) == DEVICE_SEARCH && !signals[1] && mount(&h, 0, 0));
    runtime_amiibo_place(wolf); assert(state(&h) == DEVICE_ACTIVE && signals[1] == 1);
    assert(!tag(t1, &h) && t1[0] == 4 && t1[10] == 7 && model(m, &h));   /* the model is read from a mounted figure only */
    assert(!mount(&h, 0, 0) && state(&h) == DEVICE_MOUNT && !model(m, &h));
    assert(m[0] == 0x01 && m[1] == 0x03 && !m[2] && !m[3] && m[4] == 0x4f && m[5] == 0x02 && m[6] == 9);   /* 01030000024f0902 */
    assert(!stop(&h) && picker == 0 && state(&h) == DEVICE_INIT && runtime_amiibo_current() == -1);   /* one choice, one scan */
    /* chosen in the menu first: no picker */
    picker = -1; runtime_amiibo_place(0); assert(signals[1] == 1);
    assert(!start(&h) && picker == -1 && state(&h) == DEVICE_ACTIVE && signals[1] == 2 && !tag(t2, &h) && memcmp(t1, t2, 10));
    runtime_amiibo_place(-1); assert(state(&h) == DEVICE_DEACTIVE && signals[2] == 1 && tag(t2, &h) == NFP_TAG_NOT_FOUND);   /* lifted */
    assert(!stop(&h));
    /* cancelled, then the game ends without stopping its scan */
    assert(!start(&h) && picker == 1); assert(!finalize() && picker == 0 && state(&h) == DEVICE_INIT);
    runtime_amiibo_place(1); assert(signals[1] == 2 && runtime_amiibo_current() == 1);   /* no event of a finished library is touched */
    puts("reader: scans pass");
#else
    unsigned (*list)(uint64_t *, int *, int) = f("_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii"); int n = 5;
    assert(list(NULL, &n, 1) == NFP_DEVICE_NOT_FOUND && !n); puts("reader: none");
#endif
    return 0;
}
