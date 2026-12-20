/* The display link that drives the guest's vsync events, and what stands in for it while macOS gives none.

   A player's Tears of the Kingdom ended 0.4 s after its start with "native display link initialization" (2026-12-15):
   three calls in one condition, so the log named neither the call nor its code. Octopath Traveler 0 and Pokémon Violet
   already went on with a 60 Hz timer there. Here the log says which call failed, its CVReturn and how many displays
   macOS counts as active and online; the events come from a 60 Hz timer; and the link is tried again whenever the
   screens change (vsync_link_retry), the timer ending once it runs.

   TOTK_VSYNC_LINK=0 (diagnostic): never a link, the timer alone.

   Main thread only. callback is the link's, tick the same work without the link's arguments, for the timer. */
#pragma once
#include <CoreVideo/CoreVideo.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static dispatch_source_t vsync_link_timer;   /* runs only while there is no display link */

/* The running link, or NULL with the failure in the log. */
static CVDisplayLinkRef vsync_link_create(CVDisplayLinkOutputCallback callback) {
    CVDisplayLinkRef link = NULL;
    const char *off = getenv("TOTK_VSYNC_LINK");
    if (off && !strcmp(off, "0")) { fprintf(stderr, "[vsync] no display link: TOTK_VSYNC_LINK=0\n"); return NULL; }
    const char *call = "CVDisplayLinkCreateWithActiveCGDisplays";
    CVReturn err = CVDisplayLinkCreateWithActiveCGDisplays(&link);
    if (!err && !link) err = kCVReturnError;
    if (!err) { call = "CVDisplayLinkSetOutputCallback"; err = CVDisplayLinkSetOutputCallback(link, callback, NULL); }
    if (!err) { call = "CVDisplayLinkStart"; err = CVDisplayLinkStart(link); }
    if (!err) return link;
    uint32_t active = 0, online = 0;
    CGGetActiveDisplayList(0, NULL, &active);
    CGGetOnlineDisplayList(0, NULL, &online);
    fprintf(stderr, "[vsync] no display link: %s returned %d (%u active, %u online displays)\n", call, (int)err, active, online);
    if (link) CVDisplayLinkRelease(link);
    return NULL;
}

/* At start: 1 when the guest's vsync events come from the link or the timer, 0 when neither could be made. */
static int vsync_link_start(CVDisplayLinkRef *link, CVDisplayLinkOutputCallback callback, void (*tick)(void)) {
    if ((*link = vsync_link_create(callback))) return 1;
    vsync_link_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0));
    if (!vsync_link_timer) return 0;
    dispatch_source_set_timer(vsync_link_timer, dispatch_time(DISPATCH_TIME_NOW, 0), NSEC_PER_SEC / 60, NSEC_PER_SEC / 2000);
    dispatch_source_set_event_handler(vsync_link_timer, ^{ tick(); });
    dispatch_resume(vsync_link_timer);
    fprintf(stderr, "[vsync] events from a 60 Hz timer until a display link starts\n");
    return 1;
}

/* The screens changed: 1 when a link has just taken over from the timer (the caller points it at the window's display). */
static int vsync_link_retry(CVDisplayLinkRef *link, CVDisplayLinkOutputCallback callback) {
    if (*link || !vsync_link_timer || !(*link = vsync_link_create(callback))) return 0;
    dispatch_source_cancel(vsync_link_timer);
    vsync_link_timer = NULL;
    fprintf(stderr, "[vsync] the display link runs, the timer ended\n");
    return 1;
}
