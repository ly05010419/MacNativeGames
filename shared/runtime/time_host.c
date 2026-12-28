/* nn::time for the functions main imports, backed by the host clock and time zone.
   User and network system clocks both follow the (NTP-synchronised) host wall clock; the steady clock
   counts seconds of host continuous time with one source id per process. ClockSnapshot uses the public
   0xD0-byte layout because game code may read its fields through inline accessors. */
#include "runtime.h"
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_TMNT) || defined(GAME_XC3)
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <mach/mach_time.h>
#include <pthread.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include <stdatomic.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_TOMODACHI)
#include <CoreFoundation/CoreFoundation.h>
#endif

typedef struct { int64_t value; uint8_t source[16]; } SteadyClockTimePoint;
typedef struct { int64_t offset; SteadyClockTimePoint point; } SystemClockContext;
typedef struct { int16_t year; int8_t month, day, hour, minute, second, pad; } CalendarTime;
typedef struct { int32_t day_of_week, day_of_year; char name[8]; uint8_t dst, pad[3]; int32_t utc_offset; } CalendarAdditionalInfo;
typedef struct {
    SystemClockContext user, network; int64_t user_time, network_time;
    CalendarTime user_calendar, network_calendar; CalendarAdditionalInfo user_info, network_info;
    SteadyClockTimePoint steady; char location[0x24]; uint8_t automatic_correction, type, pad[2];
} ClockSnapshot;
_Static_assert(sizeof(SteadyClockTimePoint) == 0x18 && sizeof(CalendarTime) == 8 && sizeof(CalendarAdditionalInfo) == 0x18, "nn::time types");
_Static_assert(sizeof(ClockSnapshot) == 0xd0, "nn::time::ClockSnapshot");

#define R_INVALID 0x74u          /* time module 116: invalid argument family */
#define R_SOURCE_MISMATCH 0x18074u
static uint8_t source_id[16];
static int initialized;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void make_source(void) { arc4random_buf(source_id, sizeof source_id); }

__attribute__((weak)) uint64_t runtime_guest_time_ns(void) {
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    return (uint64_t)((__uint128_t)mach_continuous_time() * tb.numer / tb.denom);
}
static int64_t steady_seconds(void) {
    return (int64_t)(runtime_guest_time_ns() / 1000000000u);
}
static SteadyClockTimePoint steady_now(void) { pthread_once(&once, make_source); SteadyClockTimePoint p = {steady_seconds(), {0}}; memcpy(p.source, source_id, 16); return p; }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static int64_t posix_now(void) {
    static long off = -1; if (off < 0) { const char *e = getenv("TOTK_TIME_OFFSET"); off = e ? atol(e) : 0; if (off < 0) off = 0; }   /* diagnostic: shift the clock the game sees (seconds) */
    return (int64_t)time(NULL) + off;
#elif defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_XC3) || defined(GAME_XCX)
static int64_t posix_now(void) {
    static long off = -1; if (off < 0) { const char *e = getenv("TOTK_TIME_OFFSET"); off = e ? atol(e) : 0; if (off < 0) off = 0; }   /* diagnostic: shift the clock the game sees (seconds) */
    return (int64_t)time(NULL) + off;
#elif defined(GAME_PSV)
static int64_t posix_now(void) {
    static long off = -1; if (off < 0) { const char *e = getenv("PSV_TIME_OFFSET"); off = e ? atol(e) : 0; if (off < 0) off = 0; }   /* diagnostic: shift the clock the game sees (seconds) */
    return (int64_t)time(NULL) + off;
#else
static long time_offset(void) {   /* diagnostic: shift the clock the game sees (seconds) */
    static long off = -1; if (off < 0) { const char *e = getenv("TOTK_TIME_OFFSET"); off = e ? atol(e) : 0; if (off < 0) off = 0; }
    return off;
#endif
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_XC3) || defined(GAME_XCX)
#else
static int64_t posix_now(void) { return (int64_t)time(NULL) + time_offset(); }
#endif

static unsigned initialize(void) { initialized = 1; pthread_once(&once, make_source); return 0; }
static unsigned finalize(void) { initialized = 0; return 0; }
static unsigned char is_initialized(void) { return (unsigned char)initialized; }
static unsigned user_time(int64_t *out) { if (!out) return R_INVALID; *out = posix_now(); return 0; }
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
static SystemClockContext base_user_ctx;
static pthread_once_t ctx_once = PTHREAD_ONCE_INIT;
static void init_user_ctx(void) {
    SteadyClockTimePoint steady = steady_now();
    int64_t now = posix_now();
    base_user_ctx = (SystemClockContext){now - steady.value, steady};
}
static unsigned user_clock_context(SystemClockContext *out) {
    if (!out) return R_INVALID;
    pthread_once(&ctx_once, init_user_ctx);
    *out = base_user_ctx;
    return 0;
}
static unsigned to_posix_local(int *out_count, int64_t *out_list, int count, const CalendarTime *c) {
    if (!out_count || !out_list || count <= 0 || !c) return R_INVALID;
    struct tm tm = {0};
    tm.tm_year = c->year - 1900; tm.tm_mon = c->month - 1; tm.tm_mday = c->day;
    tm.tm_hour = c->hour; tm.tm_min = c->minute; tm.tm_sec = c->second;
    tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    if (t == (time_t)-1) return R_INVALID;
    out_list[0] = (int64_t)t;
    *out_count = 1;
    return 0;
}
#endif
/* StandardSteadyClock::now() returns the chrono-style time_point: the int64 seconds value only, 0 without a source
   (sdk+0x3d1d88 returns it in x0; returning the 0x18-byte struct made the host write through the caller's stale x8). */
static int64_t steady_clock_now(void) { return steady_now().value; }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): the steady clock is read into a time point, and a span is only defined between
   points of the same clock source. */
static uint32_t steady_time_point(SteadyClockTimePoint *out) { if (!out) runtime_fail("steady clock time point"); *out = steady_now(); return 0; }
static uint32_t span_between_points(int64_t *out, const SteadyClockTimePoint *a, const SteadyClockTimePoint *b) {
    if (!out || !a || !b) runtime_fail("time span between points");
    if (memcmp(a->source, b->source, 16)) return 0x2a6u;          /* time: not comparable (different clock sources) */
    *out = b->value - a->value; return 0;
}
#endif
#elif defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_XC3)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): the steady clock is read into a time point, and a span is only defined between
   points of the same clock source. */
static uint32_t steady_time_point(SteadyClockTimePoint *out) { if (!out) runtime_fail("steady clock time point"); *out = steady_now(); return 0; }
static uint32_t span_between_points(int64_t *out, const SteadyClockTimePoint *a, const SteadyClockTimePoint *b) {
    if (!out || !a || !b) runtime_fail("time span between points");
    if (memcmp(a->source, b->source, 16)) return 0x2a6u;          /* time: not comparable (different clock sources) */
    *out = b->value - a->value; return 0;
}
#elif defined(GAME_XCX)
/* This SDK's libc++ system_clock uses signed microseconds since the Unix epoch
   (verified from its now()/to_time_t() ABI); use that exact guest unit. */
static int64_t system_clock_now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_REALTIME, &t)) runtime_fail("host realtime clock");
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#else
/* StandardUserSystemClock::now() (The Witcher 3): the time point in seconds since 1970, as GetCurrentTime gives it. */
static int64_t user_clock_now(void) { return posix_now(); }
/* nn::time::Get{Standard,Adjustable}UserSystemClockCurrentTimespec. Once nntimeStartup has run, the SDK's libc reads
   CLOCK_REALTIME through one of them: clock_gettime, and time() and gettimeofday() through it (Tears of the Kingdom NS2:
   nntimeStartup at sdk+0x553660 stores the standard one in the hook at sdk+0xe00018). The SDK's own versions answer 0x74
   until the SDK's nn::time::Initialize, which the host replaces, has set up their clock object, so clock_gettime failed
   and left the timespec unwritten; time() returned whatever was on the stack, and the porter NRO aborted on the
   nanoseconds. Both give the user clock's second (GetCurrentTime above) with the Mac's nanoseconds; the SDK's timespec is
   two 64-bit words, as its own tick clock stores them (sdk+0x92848). */
typedef struct { int64_t sec, nsec; } GuestTimespec;
static unsigned user_timespec(GuestTimespec *out) {
    if (!out) return R_INVALID;
    struct timespec now; clock_gettime(CLOCK_REALTIME, &now);
    *out = (GuestTimespec){(int64_t)now.tv_sec + time_offset(), (int64_t)now.tv_nsec};
    return 0;
}
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
/* SDK 7 (Breath of the Wild 1.6.0, botw.md): the steady clock is read into a time point, and a span is only defined between
   points of the same clock source. */
static uint32_t steady_time_point(SteadyClockTimePoint *out) { if (!out) runtime_fail("steady clock time point"); *out = steady_now(); return 0; }
static uint32_t span_between_points(int64_t *out, const SteadyClockTimePoint *a, const SteadyClockTimePoint *b) {
    if (!out || !a || !b) runtime_fail("time span between points");
    if (memcmp(a->source, b->source, 16)) return 0x2a6u;          /* time: not comparable (different clock sources) */
    *out = b->value - a->value; return 0;
}
#endif
#endif

static void fill_calendar(CalendarTime *c, CalendarAdditionalInfo *info, int64_t posix, int local) {
    time_t t = (time_t)posix; struct tm tm;
    if (!(local ? localtime_r(&t, &tm) : gmtime_r(&t, &tm))) runtime_fail("calendar conversion");
    *c = (CalendarTime){(int16_t)(tm.tm_year + 1900), (int8_t)(tm.tm_mon + 1), (int8_t)tm.tm_mday, (int8_t)tm.tm_hour, (int8_t)tm.tm_min, (int8_t)tm.tm_sec, 0};
    if (info) {
        memset(info, 0, sizeof *info);
        info->day_of_week = tm.tm_wday; info->day_of_year = tm.tm_yday;
        snprintf(info->name, sizeof info->name, "%s", local && tm.tm_zone ? tm.tm_zone : "UTC");
        info->dst = local && tm.tm_isdst > 0; info->utc_offset = local ? (int32_t)tm.tm_gmtoff : 0;
    }
}
static unsigned to_calendar(CalendarTime *c, CalendarAdditionalInfo *info, const int64_t *posix) {
    if (!c || !posix) return R_INVALID; fill_calendar(c, info, *posix, 1); return 0;
}
static CalendarTime to_calendar_utc(const int64_t *posix) { CalendarTime c; fill_calendar(&c, NULL, posix ? *posix : 0, 0); return c; }
static int64_t to_posix_utc(const CalendarTime *c) {
    struct tm tm = {0}; tm.tm_year = c->year - 1900; tm.tm_mon = c->month - 1; tm.tm_mday = c->day; tm.tm_hour = c->hour; tm.tm_min = c->minute; tm.tm_sec = c->second;
    return (int64_t)timegm(&tm);
}

static void location_name(char out[0x24]) {
    memset(out, 0, 0x24); char link[512]; ssize_t n = readlink("/etc/localtime", link, sizeof link - 1);
    if (n > 0) { link[n] = 0; const char *z = strstr(link, "zoneinfo/"); snprintf(out, 0x24, "%s", z ? z + 9 : "UTC"); }
    else snprintf(out, 0x24, "UTC");
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_OT0) || defined(GAME_XC3)
static unsigned device_location_name(char *out) { if (!out) return R_INVALID; location_name(out); return 0; }

#define RULE_TAG "MNGTZR1"
typedef struct { char tag[8]; char location[0x24]; } HostZoneRule;
static unsigned load_time_zone_rule(HostZoneRule *rule, const char *location) {
    if (!rule || !location) return R_INVALID;
    char name[0x25] = {0}; memcpy(name, location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) { fprintf(stderr, "[totk] LoadTimeZoneRule: unknown location \"%s\"\n", name); return R_INVALID; }
    CFRelease(tz);
    memset(rule, 0, sizeof *rule); memcpy(rule->tag, RULE_TAG, sizeof rule->tag); memcpy(rule->location, name, 0x24);
    return 0;
}
static unsigned to_calendar_rule(CalendarTime *c, CalendarAdditionalInfo *info, const int64_t *posix, const HostZoneRule *rule) {
    if (!c || !posix || !rule) return R_INVALID;
    if (memcmp(rule->tag, RULE_TAG, sizeof rule->tag)) runtime_fail("ToCalendarTime: time zone rule not loaded by LoadTimeZoneRule");
    char name[0x25] = {0}; memcpy(name, rule->location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) runtime_fail("ToCalendarTime: time zone vanished");
    CFAbsoluteTime at = (CFAbsoluteTime)*posix - kCFAbsoluteTimeIntervalSince1970;
    int32_t offset = (int32_t)CFTimeZoneGetSecondsFromGMT(tz, at);
    fill_calendar(c, info, *posix + offset, 0);
    if (info) {
        info->utc_offset = offset; info->dst = CFTimeZoneIsDaylightSavingTime(tz, at) ? 1 : 0;
        memset(info->name, 0, sizeof info->name);
        CFStringRef abbr = CFTimeZoneCopyAbbreviation(tz, at);
        if (!abbr || !CFStringGetCString(abbr, info->name, sizeof info->name, kCFStringEncodingUTF8)) snprintf(info->name, sizeof info->name, "UTC");
        if (abbr) CFRelease(abbr);
    }
    CFRelease(tz);
    return 0;
}
#elif defined(GAME_PSV)
static unsigned device_location_name(char *out) { if (!out) return R_INVALID; location_name(out); return 0; }

#define RULE_TAG "MNGTZR1"
typedef struct { char tag[8]; char location[0x24]; } HostZoneRule;
static unsigned load_time_zone_rule(HostZoneRule *rule, const char *location) {
    if (!rule || !location) return R_INVALID;
    char name[0x25] = {0}; memcpy(name, location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) { fprintf(stderr, "[psv] LoadTimeZoneRule: unknown location \"%s\"\n", name); return R_INVALID; }
    CFRelease(tz);
    memset(rule, 0, sizeof *rule); memcpy(rule->tag, RULE_TAG, sizeof rule->tag); memcpy(rule->location, name, 0x24);
    return 0;
}
static unsigned to_calendar_rule(CalendarTime *c, CalendarAdditionalInfo *info, const int64_t *posix, const HostZoneRule *rule) {
    if (!c || !posix || !rule) return R_INVALID;
    if (memcmp(rule->tag, RULE_TAG, sizeof rule->tag)) runtime_fail("ToCalendarTime: time zone rule not loaded by LoadTimeZoneRule");
    char name[0x25] = {0}; memcpy(name, rule->location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) runtime_fail("ToCalendarTime: time zone vanished");
    CFAbsoluteTime at = (CFAbsoluteTime)*posix - kCFAbsoluteTimeIntervalSince1970;
    int32_t offset = (int32_t)CFTimeZoneGetSecondsFromGMT(tz, at);
    fill_calendar(c, info, *posix + offset, 0);
    if (info) {
        info->utc_offset = offset; info->dst = CFTimeZoneIsDaylightSavingTime(tz, at) ? 1 : 0;
        memset(info->name, 0, sizeof info->name);
        CFStringRef abbr = CFTimeZoneCopyAbbreviation(tz, at);
        if (!abbr || !CFStringGetCString(abbr, info->name, sizeof info->name, kCFStringEncodingUTF8)) snprintf(info->name, sizeof info->name, "UTC");
        if (abbr) CFRelease(abbr);
    }
    CFRelease(tz);
    return 0;
}
/* ToPosixTime with a rule: the local calendar time of the rule's zone as POSIX times, 0 in a DST gap, 2 in an overlap. */
static unsigned to_posix_rule(int *count, int64_t *out, int n, const CalendarTime *c, const HostZoneRule *rule) {
    if (!count || !out || n <= 0 || !c || !rule) return R_INVALID;
    if (memcmp(rule->tag, RULE_TAG, sizeof rule->tag)) runtime_fail("ToPosixTime: time zone rule not loaded by LoadTimeZoneRule");
    char name[0x25] = {0}; memcpy(name, rule->location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) runtime_fail("ToPosixTime: time zone vanished");
    int64_t local = to_posix_utc(c), found[2]; int k = 0;
    for (int d = -1; d <= 1; d += 2) {   /* the zone's offsets half a day either side cover any transition */
        int64_t t = local - (int64_t)CFTimeZoneGetSecondsFromGMT(tz, (CFAbsoluteTime)(local + d * 43200) - kCFAbsoluteTimeIntervalSince1970);
        if (t + (int64_t)CFTimeZoneGetSecondsFromGMT(tz, (CFAbsoluteTime)t - kCFAbsoluteTimeIntervalSince1970) == local && !(k && found[0] == t)) found[k++] = t;
    }
    CFRelease(tz);
    if (k == 2 && found[1] < found[0]) { int64_t x = found[0]; found[0] = found[1]; found[1] = x; }
    *count = k < n ? k : n; for (int i = 0; i < *count; i++) out[i] = found[i];
    return 0;
}
#elif defined(GAME_TMNT)
/* TMNT reads the device location and passes an opaque rule back to the SDK
   when converting timestamps. Keep the rule tied to a validated host zone. */
static unsigned tmnt_get_location(char *out) {
    if (!out) return R_INVALID;
    location_name(out);
    return 0;
}
#define RULE_TAG "MNGTZR1"
typedef struct { char tag[8]; char location[0x24]; } HostZoneRule;
static unsigned load_time_zone_rule(HostZoneRule *rule, const char *location) {
    if (!rule || !location) return R_INVALID;
    char name[0x25] = {0}; memcpy(name, location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) return R_INVALID;
    CFRelease(tz);
    memset(rule, 0, sizeof *rule);
    memcpy(rule->tag, RULE_TAG, sizeof rule->tag);
    memcpy(rule->location, name, 0x24);
    return 0;
}
static unsigned to_calendar_rule(CalendarTime *c, CalendarAdditionalInfo *info,
                                 const int64_t *posix, const HostZoneRule *rule) {
    if (!c || !posix || !rule) return R_INVALID;
    if (memcmp(rule->tag, RULE_TAG, sizeof rule->tag))
        runtime_fail("ToCalendarTime: time zone rule not loaded");
    char name[0x25] = {0}; memcpy(name, rule->location, 0x24);
    CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFTimeZoneRef tz = s ? CFTimeZoneCreateWithName(NULL, s, true) : NULL;
    if (s) CFRelease(s);
    if (!tz) runtime_fail("ToCalendarTime: time zone vanished");
    CFAbsoluteTime at = (CFAbsoluteTime)*posix - kCFAbsoluteTimeIntervalSince1970;
    int32_t offset = (int32_t)CFTimeZoneGetSecondsFromGMT(tz, at);
    fill_calendar(c, info, *posix + offset, 0);
    if (info) {
        info->utc_offset = offset;
        info->dst = CFTimeZoneIsDaylightSavingTime(tz, at) ? 1 : 0;
        memset(info->name, 0, sizeof info->name);
        CFStringRef abbr = CFTimeZoneCopyAbbreviation(tz, at);
        if (!abbr || !CFStringGetCString(abbr, info->name, sizeof info->name,
                                         kCFStringEncodingUTF8))
            snprintf(info->name, sizeof info->name, "UTC");
        if (abbr) CFRelease(abbr);
    }
    CFRelease(tz);
    return 0;
}
#endif
static void snapshot_init(ClockSnapshot *s) { memset(s, 0, sizeof *s); }
static unsigned snapshot_create(ClockSnapshot *s) {
    if (!s) return R_INVALID;
    SteadyClockTimePoint steady = steady_now(); int64_t now = posix_now();
    memset(s, 0, sizeof *s);
    s->user = (SystemClockContext){now - steady.value, steady}; s->network = s->user;
    s->user_time = now; s->network_time = now;
    fill_calendar(&s->user_calendar, &s->user_info, now, 1); fill_calendar(&s->network_calendar, &s->network_info, now, 1);
    s->steady = steady; location_name(s->location); s->automatic_correction = 1; s->type = 0;
    return 0;
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
static unsigned span_between(int64_t *out_ns, const ClockSnapshot *a, const ClockSnapshot *b) {
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Snapshots of different steady clock sources (this host draws a new source each run, so every snapshot a save holds from
   an earlier run) are measured by their network clock times, as the time service does (Ryujinx IStaticServiceForPsc and
   yuzu psc/time/static.cpp CalculateSpanBetween); only without both network times is the span not found.
   The SDK's nn::time::CalculateSpanBetween returns a bool, not an nn::Result (sdk+0x38f030: 1 after storing the span, 0
   when the service failed), so span_between answers 1 / 0. It answered 0 on success and a nonzero result on failure, the
   game read every computed span as failed, and Super Smash Bros. Ultimate's Spirit Board replayed its refill animation
   without end (2026-10-24, Q66; about 970 comparisons a second, only on the board). */
static unsigned span_between_raw(int64_t *out_ns, const ClockSnapshot *a, const ClockSnapshot *b, int *how) {
#elif defined(GAME_XCX)
/* Periodic benefit claim (the daily bonus the game claims when Continue loads a save): without the
   Switch time service the SDK aborts (its service state never exists on the host), so answer
   "nothing claimed". The game's wrapper (main+0x13d9dc0) maps every non-success result to one
   failure kind and main+0x57bc80 skips the bonus on it — the same state as a save whose bonus was
   already claimed on a real console. The out context stays untouched, as on the SDK failure paths. */
static unsigned claim_benefit(void *context, const ClockSnapshot *snapshot, const int64_t *period, const int64_t *window, const void *callback) {
    (void)context; (void)snapshot; (void)period; (void)window; (void)callback;
    return 1;
}
/* Async network-clock task (the game also imports its methods): the host answers it directly,
   the pattern shared/runtime/time_host.c uses for the other ports (from Pokopia, e349d140).
   The finish event is pre-signalled so a wait on it never blocks. */
static uint8_t clock_task_event[0x80] __attribute__((aligned(16)));
static void clock_task_noop(void *self) { (void)self; }
static unsigned clock_task_ok(void *self) { (void)self; return 0; }
static void *clock_task_event_get(void *self) { (void)self; static int bound; if (!bound) { bound = 1; hle_bind_system_event(clock_task_event, 0); hle_signal_system_event(clock_task_event); } return clock_task_event; }
static unsigned span_between(int64_t *out_ns, const ClockSnapshot *a, const ClockSnapshot *b) {
#else
static unsigned span_between(int64_t *out_ns, const ClockSnapshot *a, const ClockSnapshot *b) {
#endif
    if (!out_ns || !a || !b) return R_INVALID;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if (memcmp(a->steady.source, b->steady.source, 16)) return R_SOURCE_MISMATCH;
    *out_ns = (b->steady.value - a->steady.value) * 1000000000LL; return 0;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if (!memcmp(a->steady.source, b->steady.source, 16)) { *how = 0; *out_ns = (b->steady.value - a->steady.value) * 1000000000LL; return 0; }
    if (!a->network_time || !b->network_time) { *how = 2; return R_SOURCE_MISMATCH; }
    *how = 1; *out_ns = (b->network_time - a->network_time) * 1000000000LL; return 0;
}
/* Q66 diagnostic: what the game compares. The first 24 calls in full (steady values, same source or not, network times,
   result, span), then a summary every 20,000 calls: same source / network fallback / not found, empty snapshots (never
   filled: zero source and zero network time) on either side, and the smallest and largest span. Logging only. */
static int snapshot_empty(const ClockSnapshot *s) { static const uint8_t z[16]; return !s->network_time && !memcmp(s->steady.source, z, 16); }
static uint8_t span_between(int64_t *out_ns, const ClockSnapshot *a, const ClockSnapshot *b) {
    int how = -1; unsigned r = span_between_raw(out_ns, a, b, &how);
    static _Atomic uint64_t calls, kind[3], empty_a, empty_b; static _Atomic int64_t lo = INT64_MAX, hi = INT64_MIN;
    uint64_t n = ++calls;
    if (how >= 0 && how < 3) kind[how]++;
    if (a && snapshot_empty(a)) empty_a++;
    if (b && snapshot_empty(b)) empty_b++;
    if (!r) { int64_t s = *out_ns / 1000000000LL, v;
        while (s < (v = lo) && !atomic_compare_exchange_weak(&lo, &v, s)) {}
        while (s > (v = hi) && !atomic_compare_exchange_weak(&hi, &v, s)) {} }
    if (n <= 24 && a && b)
        fprintf(stderr, "[totk-time] span #%llu: steady %lld -> %lld (%s source), network %lld -> %lld, result %#x, span %lld s\n", (unsigned long long)n,
                (long long)a->steady.value, (long long)b->steady.value, how == 0 ? "same" : "other", (long long)a->network_time, (long long)b->network_time,
                r, r ? 0LL : (long long)(*out_ns / 1000000000LL));
    if (n % 20000 == 0)
        fprintf(stderr, "[totk-time] %llu spans: same source %llu, by network time %llu, not found %llu; empty snapshot first %llu second %llu; span %lld..%lld s\n",
                (unsigned long long)n, (unsigned long long)kind[0], (unsigned long long)kind[1], (unsigned long long)kind[2], (unsigned long long)empty_a,
                (unsigned long long)empty_b, (long long)lo, (long long)hi);
    return r == 0;   // the SDK's bool: span stored
#else
    if (memcmp(a->steady.source, b->steady.source, 16)) return R_SOURCE_MISMATCH;
    *out_ns = (b->steady.value - a->steady.value) * 1000000000LL; return 0;
#endif
}
/* Change of the user clock offset between snapshots, i.e. manual adjustments, as a TimeSpan. */
static int64_t user_difference(const ClockSnapshot *a, const ClockSnapshot *b) {
    if (memcmp(a->user.point.source, b->user.point.source, 16)) return 0;
    return (b->user.offset - a->user.offset) * 1000000000LL;
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)

#elif defined(GAME_ACNH)

static void adjustable_adjust(void) { }
static unsigned get_user_clock_context(SystemClockContext *out) {
    if (!out) return R_INVALID;
    SteadyClockTimePoint steady = steady_now(); int64_t now = posix_now();
    *out = (SystemClockContext){now - steady.value, steady};
    return 0;
}
static unsigned get_device_location(char out[0x24]) {
    if (!out) return R_INVALID;
    location_name(out);
    return 0;
}
static unsigned load_timezone_rule(void *rule, const char loc[0x24]) {
    (void)loc;
    if (!rule) return R_INVALID;
    memset(rule, 0, 0x4000);
    return 0;
}
static unsigned to_calendar_rule(CalendarTime *c, CalendarAdditionalInfo *info, const int64_t *posix, const void *rule) {
    (void)rule;
    return to_calendar(c, info, posix);
}
static unsigned steady_time_point(SteadyClockTimePoint *out) {
    if (!out) return R_INVALID;
    *out = steady_now();
    return 0;
}
static unsigned elapsed_seconds(int64_t *out, const SteadyClockTimePoint *a, const SteadyClockTimePoint *b) {
    if (!out || !a || !b) return R_INVALID;
    if (memcmp(a->source, b->source, 16)) return R_SOURCE_MISMATCH;
    *out = b->value - a->value;
    return 0;
}
static unsigned char is_valid_date(int y, int m, int d) {
    if (y < 1 || m < 1 || m > 12 || d < 1 || d > 31) return 0;
    return 1;
}
static int day_of_week(int y, int m, int d) {
    struct tm tm = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d };
    timegm(&tm);
    return tm.tm_wday;
}
static unsigned char location_equal(const char a[0x24], const char b[0x24]) {
    return (unsigned char)(!strncmp(a, b, 0x24));
}
static int calendar_cmp(const CalendarTime *a, const CalendarTime *b) {
    if (a->year != b->year) return a->year < b->year ? -1 : 1;
    if (a->month != b->month) return a->month < b->month ? -1 : 1;
    if (a->day != b->day) return a->day < b->day ? -1 : 1;
    if (a->hour != b->hour) return a->hour < b->hour ? -1 : 1;
    if (a->minute != b->minute) return a->minute < b->minute ? -1 : 1;
    if (a->second != b->second) return a->second < b->second ? -1 : 1;
    return 0;
}
static unsigned char calendar_le(const CalendarTime *a, const CalendarTime *b) {
    return (unsigned char)(calendar_cmp(a, b) <= 0);
}
static unsigned char calendar_lt(const CalendarTime *a, const CalendarTime *b) {
    return (unsigned char)(calendar_cmp(a, b) < 0);
}
static const char *snapshot_location(const ClockSnapshot *s) {
    return s ? s->location : "UTC";
}

#elif defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_UNICORN) || defined(GAME_XC3) || defined(GAME_XCX)

#elif defined(GAME_TOMODACHI)
static void adjustable_adjust(void) { /* The adjustable clock follows macOS wall time. */ }
static unsigned clock_context(SystemClockContext *out) {
 if(!out)return R_INVALID;SteadyClockTimePoint point=steady_now();
 *out=(SystemClockContext){posix_now()-point.value,point};return 0;
}
static unsigned device_location(char *out){if(!out)return R_INVALID;location_name(out);return 0;}
typedef struct {char magic[8],name[0x24];} HostZoneRule;
static CFTimeZoneRef rule_zone(const HostZoneRule *rule){
 if(!rule||memcmp(rule->magic,"MNGTZ001",8)||!memchr(rule->name,0,sizeof rule->name))return NULL;
 CFStringRef name=CFStringCreateWithCString(NULL,rule->name,kCFStringEncodingUTF8);
 if(!name)return NULL;CFTimeZoneRef zone=CFTimeZoneCreateWithName(NULL,name,false);CFRelease(name);return zone;
}
static unsigned load_zone_rule(void *output,const char *location){
 if(!output||!location||!memchr(location,0,0x24))return R_INVALID;
 HostZoneRule rule={0};memcpy(rule.magic,"MNGTZ001",8);strcpy(rule.name,location);
 CFTimeZoneRef zone=rule_zone(&rule);if(!zone)return R_INVALID;CFRelease(zone);
 memset(output,0,0x4000);memcpy(output,&rule,sizeof rule);return 0;
}
static unsigned calendar_with_rule(CalendarTime *calendar,CalendarAdditionalInfo *info,const int64_t *posix,const HostZoneRule *rule){
 if(!calendar||!posix)return R_INVALID;CFTimeZoneRef zone=rule_zone(rule);if(!zone)return R_INVALID;
 CFAbsoluteTime absolute=(double)*posix-kCFAbsoluteTimeIntervalSince1970;
 int32_t offset=(int32_t)CFTimeZoneGetSecondsFromGMT(zone,absolute);
 fill_calendar(calendar,info,*posix+offset,0);
 if(info){
  info->utc_offset=offset;info->dst=CFTimeZoneIsDaylightSavingTime(zone,absolute);
  CFStringRef abbreviation=CFTimeZoneCopyAbbreviation(zone,absolute);
  if(abbreviation){CFStringGetCString(abbreviation,info->name,sizeof info->name,kCFStringEncodingUTF8);CFRelease(abbreviation);}
 }
 CFRelease(zone);return 0;
}
static unsigned posix_with_rule(int *count,int64_t *out,int capacity,const CalendarTime *calendar,const HostZoneRule *rule){
 if(!count||!out||capacity<1||!calendar)return R_INVALID;
 CFTimeZoneRef zone=rule_zone(rule);if(!zone)return R_INVALID;
 int64_t naive=to_posix_utc(calendar);int n=0;
 for(int day=-2;day<=2;day++){
  CFAbsoluteTime when=(double)(naive+day*86400)-kCFAbsoluteTimeIntervalSince1970;
  int64_t candidate=naive-(int64_t)CFTimeZoneGetSecondsFromGMT(zone,when);
  CalendarTime check;unsigned result=calendar_with_rule(&check,NULL,&candidate,rule);
  if(result||memcmp(&check,calendar,7))continue;
  int duplicate=0;for(int i=0;i<n;i++)if(out[i]==candidate)duplicate=1;
  if(!duplicate&&n<capacity)out[n++]=candidate;
 }
 CFRelease(zone);*count=n;return 0;
}
static SystemClockContext snapshot_context(const ClockSnapshot *s){return s->user;}
static int64_t snapshot_posix(const ClockSnapshot *s){return s->user_time;}
static CalendarTime snapshot_calendar(const ClockSnapshot *s){return s->user_calendar;}

#else

/* Time zone rules (SDK 20, Pokemon Pokopia): the device's location is the Mac's zone, and conversions with a rule use the
   Mac's local time as the rule-less ones do (the rule the game loads stays unused). */
void hle_signal_system_event(void *event);
static unsigned device_location(char *out) {
    if (!out) return R_INVALID;
    char link[256] = {0}; ssize_t n = readlink("/etc/localtime", link, sizeof link - 1);
    const char *zone = n > 0 && strstr(link, "zoneinfo/") ? strstr(link, "zoneinfo/") + 9 : "UTC";
    memset(out, 0, 0x24); snprintf(out, 0x24, "%s", zone); return 0;
}
static unsigned load_zone_rule(void *rule, const char *location) { (void)rule; (void)location; return 0; }
static unsigned to_calendar_rule(CalendarTime *c, CalendarAdditionalInfo *info, const int64_t *posix, const void *rule) { (void)rule; return to_calendar(c, info, posix); }
static unsigned to_posix_rule(int *count, int64_t *out, int n, const CalendarTime *c, const void *rule) {
    (void)rule; if (!c) return R_INVALID;
    struct tm tm = {0}; tm.tm_year = c->year - 1900; tm.tm_mon = c->month - 1; tm.tm_mday = c->day; tm.tm_hour = c->hour; tm.tm_min = c->minute; tm.tm_sec = c->second; tm.tm_isdst = -1;
    time_t v = mktime(&tm); if (count) *count = n > 0; if (n > 0 && out) out[0] = (int64_t)v; return 0;
}
static int64_t network_clock_now(void) { return (int64_t)time(NULL); }   /* StandardNetworkSystemClock::now: the Mac's clock, as GetCurrentTime */
/* SDK 21 asks whether the network clock was synchronized recently enough; offline it never was. The SDK's own reads a
   time-service context the host does not create and aborts (Splatoon Raiders sdk+0x5ce2f0). */
static unsigned network_clock_accurate(void) { return 0; }

/* AsyncEnsureNetworkClockAvailabilityTask: the network clock is the Mac's, available at once; its finish event is signalled. */
static uint8_t clock_task_event[0x80] __attribute__((aligned(16)));
static void clock_task_noop(void *self) { (void)self; }
static unsigned clock_task_ok(void *self) { (void)self; return 0; }
static void *clock_task_event_get(void *self) { (void)self; static int bound; if (!bound) { bound = 1; hle_bind_system_event(clock_task_event, 0); hle_signal_system_event(clock_task_event); } return clock_task_event; }

#endif
void *runtime_time_override(const char *name) {
    static const struct { const char *name; void *fn; } map[] = {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_TMNT)
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", tmnt_get_location},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_time_zone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", to_calendar_rule},
#elif defined(GAME_XCX)
        {"_ZNSt3__16chrono12system_clock3nowEv", system_clock_now},
#endif
        {"_ZN2nn4time10InitializeEv", initialize}, {"_ZN2nn4time8FinalizeEv", finalize}, {"_ZN2nn4time13IsInitializedEv", is_initialized},
        {"_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", user_time},
        {"_ZN2nn4time26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", user_time},
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
        {"_ZN2nn4time23StandardUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", user_clock_context},
        {"_ZN2nn4time26StandardNetworkSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", user_clock_context},
#endif
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#elif defined(GAME_ACNH)
        {"_ZN2nn4time25AdjustableUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", user_time},
        {"_ZN2nn4time25AdjustableUserSystemClock6AdjustEv", adjustable_adjust},
        {"_ZN2nn4time23StandardUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", get_user_clock_context},
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", get_device_location},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_timezone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", to_calendar_rule},
        {"_ZN2nn4time38GetStandardSteadyClockCurrentTimePointEPNS0_20SteadyClockTimePointE", steady_time_point},
        {"_ZN2nn4time24GetElapsedSecondsBetweenEPlRKNS0_20SteadyClockTimePointES4_", elapsed_seconds},
        {"_ZN2nn4time11IsValidDateEiii", is_valid_date},
        {"_ZN2nn4time12GetDayOfWeekEiii", day_of_week},
        {"_ZN2nn4timeeqERKNS0_12LocationNameES3_", location_equal},
        {"_ZN2nn4timeleERKNS0_12CalendarTimeES3_", calendar_le},
        {"_ZN2nn4timeltERKNS0_12CalendarTimeES3_", calendar_lt},
        {"_ZNK2nn4time13ClockSnapshot15GetLocationNameEv", snapshot_location},
#elif defined(GAME_TOMODACHI)
        {"_ZN2nn4time25AdjustableUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", user_time},
        {"_ZN2nn4time25AdjustableUserSystemClock6AdjustEv", adjustable_adjust},
        {"_ZN2nn4time28AdjustableNetworkSystemClock6AdjustEv", adjustable_adjust},
        {"_ZN2nn4time23StandardUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", clock_context},
        {"_ZN2nn4time25AdjustableUserSystemClock21GetSystemClockContextEPNS0_18SystemClockContextE", clock_context},
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", device_location},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_zone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", calendar_with_rule},
        {"_ZN2nn4time11ToPosixTimeEPiPNS0_9PosixTimeEiRKNS0_12CalendarTimeERKNS0_12TimeZoneRuleE", posix_with_rule},
#endif
        {"_ZN2nn4time19StandardSteadyClock3nowEv", steady_clock_now},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#ifdef GAME_BOTW
        {"_ZN2nn4time19StandardSteadyClock19GetCurrentTimePointEPNS0_20SteadyClockTimePointE", steady_time_point},
        {"_ZN2nn4time14GetSpanBetweenEPlRKNS0_20SteadyClockTimePointES4_", span_between_points},
#endif
#elif defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_TOMODACHI) || defined(GAME_UNICORN) || defined(GAME_XC3) || defined(GAME_XCX)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        {"_ZN2nn4time19StandardSteadyClock19GetCurrentTimePointEPNS0_20SteadyClockTimePointE", steady_time_point},
        {"_ZN2nn4time14GetSpanBetweenEPlRKNS0_20SteadyClockTimePointES4_", span_between_points},
#else
        {"_ZN2nn4time23StandardUserSystemClock3nowEv", user_clock_now},
        {"_ZN2nn4time41GetStandardUserSystemClockCurrentTimespecEP8timespec", user_timespec},
        {"_ZN2nn4time43GetAdjustableUserSystemClockCurrentTimespecEP8timespec", user_timespec},
#if defined(GAME_BOTW) || defined(GAME_BOTW2)
        {"_ZN2nn4time19StandardSteadyClock19GetCurrentTimePointEPNS0_20SteadyClockTimePointE", steady_time_point},
        {"_ZN2nn4time14GetSpanBetweenEPlRKNS0_20SteadyClockTimePointES4_", span_between_points},
#endif
#endif
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeE", to_calendar},
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
        {"_ZN2nn4time11ToPosixTimeEPiPNS0_9PosixTimeEiRKNS0_12CalendarTimeE", to_posix_local},
#endif
        {"_ZN2nn4time19ToCalendarTimeInUtcERKNS0_9PosixTimeE", to_calendar_utc},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", location_name},
#elif defined(GAME_ACNH) || defined(GAME_ALC) || defined(GAME_BY3) || defined(GAME_DREAD) || defined(GAME_KIRBY) || defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_UNICORN)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
#elif defined(GAME_OT0) || defined(GAME_XC3)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", device_location_name},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_time_zone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", to_calendar_rule},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
#elif defined(GAME_PSV)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", device_location_name},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_time_zone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", to_calendar_rule},
        {"_ZN2nn4time11ToPosixTimeEPiPNS0_9PosixTimeEiRKNS0_12CalendarTimeERKNS0_12TimeZoneRuleE", to_posix_rule},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
#elif defined(GAME_TOMODACHI)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time13ClockSnapshot31CreateWithAdjustableSystemClockEPS1_", snapshot_create},
        {"_ZNK2nn4time13ClockSnapshot33GetStandardUserSystemClockContextEv", snapshot_context},
        {"_ZNK2nn4time13ClockSnapshot35GetStandardUserSystemClockPosixTimeEv", snapshot_posix},
        {"_ZNK2nn4time13ClockSnapshot38GetStandardUserSystemClockCalendarTimeEv", snapshot_calendar},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
#elif defined(GAME_XCX)
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
        {"_ZN2nn4time39ClaimPeriodicBenefitWithUserSystemClockEPNS0_27PeriodicBenefitClaimContextERKNS0_13ClockSnapshotERKNS_8TimeSpanES8_PKNS0_25CheckCalendarTimeCallbackE", claim_benefit},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskC1Ev", clock_task_noop}, {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskD1Ev", clock_task_noop},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask10InitializeENS_2os14EventClearModeE", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9StartTaskEv", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask14GetFinishEventEv", clock_task_event_get},
#else
        {"_ZN2nn4time21GetDeviceLocationNameEPNS0_12LocationNameE", device_location},
        {"_ZN2nn4time16LoadTimeZoneRuleEPNS0_12TimeZoneRuleERKNS0_12LocationNameE", load_zone_rule},
        {"_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeERKNS0_12TimeZoneRuleE", to_calendar_rule},
        {"_ZN2nn4time11ToPosixTimeEPiPNS0_9PosixTimeEiRKNS0_12CalendarTimeERKNS0_12TimeZoneRuleE", to_posix_rule},
        {"_ZN2nn4time26StandardNetworkSystemClock3nowEv", network_clock_now},
        {"_ZN2nn4time26StandardNetworkSystemClock20IsAccuracySufficientEv", network_clock_accurate},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskC1Ev", clock_task_noop}, {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskD1Ev", clock_task_noop},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask10InitializeENS_2os14EventClearModeE", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9StartTaskEv", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv", clock_task_ok},
        {"_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask14GetFinishEventEv", clock_task_event_get},
        {"_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", to_posix_utc},
        {"_ZN2nn4time13ClockSnapshotC1Ev", snapshot_init},
        {"_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", snapshot_create},
        {"_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", span_between},
        {"_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_", user_difference},
#endif
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(name, map[i].name)) return map[i].fn;
    return NULL;
}
