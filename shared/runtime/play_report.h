#pragma once
/* nn::prepo, play reports: the library in the game's files builds them, the host answers for the console's service.
 *
 * PlayReport, Array and Struct only write a report into the game's own buffer, so the library does all of that and the
 * host replaces none of it. Never replace part of these classes: until 2026-12-22 sixteen games had a constructor and a
 * SetBuffer that did nothing next to the library's own Add and Clear, which then read and wrote through a buffer pointer
 * nobody had set (players' reports: Ocarina of Time at a treasure chest in Add, 945 and 1102; Pokemon Legends: Arceus in
 * Clear, 411, 416, 971 and 973).
 *
 * What talks to the service is answered here, and leaves what the library would leave behind: a saved report is empty
 * again, and sending gives an answer that is already there. Nothing is transmitted.
 *
 * applet_host.c puts PLAY_REPORT_ROWS in its table. tests/test_play_report.py asks every game's own lookup. */
#include <stdint.h>
#include <stdio.h>
#include "runtime.h"

#ifdef GAME_PSV
#define PLAY_REPORT_LOG "[psv]"
#else
#define PLAY_REPORT_LOG "[totk]"
#endif

/* PlayReport::Save(): the last thing the library does with a report the service took is to empty it. */
static uint32_t report_save(void *report) {
    static uint64_t saved;
    uint64_t count = __atomic_add_fetch(&saved, 1, __ATOMIC_RELAXED);
    if (count % 100 == 1)
        fprintf(stderr, PLAY_REPORT_LOG " play report kept local (not transmitted), count %llu\n", (unsigned long long)count);
    void (*clear)(void *) = (void (*)(void *))runtime_symbol("_ZN2nn5prepo10PlayReport5ClearEv");
    if (clear) clear(report);
    return 0;
}
static uint32_t report_save_for(void *report, const void *uid) { (void)uid; return report_save(report); }

/* PlayReport::Send() gives an nn::prepo::AsyncContext, {the request, its result}, in the caller's memory (a C++ object, so
   through x8). No request and result 0: the library's GetCompletionEvent() then makes an event that is already signalled,
   GetResult() gives the 0, and Cancel() and the destructor have nothing to do. */
__attribute__((naked)) static void report_send(void) { __asm__("stp xzr, xzr, [x8]\n\tret"); }

static void report_initialize(void) { }                     /* opens the service */
static uint32_t report_transmit(void) { return 0; }         /* RequestImmediateTransmission() */
/* AddInternetConnectionStatus(): three places in the report that the service fills in when it transmits. */
static uint32_t report_connection(void *report, const char *a, const char *b, const char *c) {
    (void)report; (void)a; (void)b; (void)c; return 0;
}
#ifdef GAME_XCX   /* the library's own AddSessionId() asks the service in games/xcx/runtime/prepo_host.c */
#define PLAY_REPORT_SESSION_ID
#else
static uint32_t report_session_id(void *report, const char *key) { (void)report; (void)key; return 0; }
#define PLAY_REPORT_SESSION_ID {"_ZN2nn5prepo12AddSessionIdEPNS0_10PlayReportEPKc", report_session_id},
#endif

#define PLAY_REPORT_ROWS \
        {"_ZN2nn5prepo10InitializeEv", report_initialize}, \
        {"_ZN2nn5prepo10PlayReport4SaveEv", report_save}, {"_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE", report_save_for}, \
        {"_ZN2nn5prepo10PlayReport4SendERKNS_7account3UidE", report_send}, \
        {"_ZN2nn5prepo28RequestImmediateTransmissionEv", report_transmit}, PLAY_REPORT_SESSION_ID \
        {"_ZN2nn5prepo27AddInternetConnectionStatusEPNS0_10PlayReportEPKcS4_S4_", report_connection}
