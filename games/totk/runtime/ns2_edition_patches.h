/* What the patch files of the Switch 1 games' Nintendo Switch 2 Editions share (tk2_patches.h, bw2_patches.h; included
   once, by the one the build takes, after it defines EDITION_NAME): words checked against the verified program before any
   is written, veneers in the rewriter's patch-area tail, and the measured frame step on main's data page.

   The step is the mean of the last five present intervals: no floor (a 1/120 s floor ran the game fast above 120 fps,
   2338bb0), a hitch cut at 1/15 s, a gap over 0.25 s or under 1 ms starting the mean again. Its data is the page after
   main's file (loader.c: main's size is page_up(file_size) + 0x4000, readable and writable): +0 seconds * 30 (the
   frame ratio), +4 seconds, +8 seconds * 60. */
#pragma once
#ifndef EDITION_NAME
#error "define EDITION_NAME (the game's name in messages) first"
#endif
#include "runtime.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <TargetConditionals.h>

typedef struct { uint64_t off; uint32_t original, patched; } EditionWord;

static uint32_t edition_branch(uint64_t from, uint64_t to) {
    const int64_t delta = (int64_t)to - (int64_t)from;
    if ((delta & 3) || delta < -(1LL << 27) || delta >= (1LL << 27)) runtime_fail(EDITION_NAME ": veneer branch out of range");
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x3ffffffu);
}
static uint32_t edition_adrp(unsigned reg, uint64_t pc, uint64_t target) {
    int64_t pages = (int64_t)(target >> 12) - (int64_t)(pc >> 12);
    if (pages < -(1 << 20) || pages >= (1 << 20)) runtime_fail(EDITION_NAME ": frame-step data outside ADRP range");
    uint32_t imm = (uint32_t)pages & 0x1fffff;
    return 0x90000000u | ((imm & 3) << 29) | ((imm >> 2) << 5) | reg;
}
/* Every original word, all inside main's text, before any is written. On iOS the patched words are already baked
   into the signed executable at build time (export-ios) and verified by edition_write below. */
static void edition_check(const Module *m, const EditionWord *w, unsigned n, const char *failure) {
#if TARGET_OS_IPHONE
    (void)m; (void)w; (void)n; (void)failure;
#else
    for (unsigned i = 0; i < n; i++) {
        uint32_t word;
        if (w[i].off + 4 > m->text_end) runtime_fail(failure);
        memcpy(&word, m->base + w[i].off, 4);
        if (word != w[i].original) {
            fprintf(stderr, "[totk] " EDITION_NAME ": main+%#llx is %08x where the verified program has %08x\n",
                    (unsigned long long)w[i].off, word, w[i].original);
            runtime_fail(failure);
        }
    }
#endif
}
static void edition_write(Module *m, const EditionWord *w, unsigned n) {
#if TARGET_OS_IPHONE
    for (unsigned i = 0; i < n; i++) {
        uint32_t word;
        if (w[i].off + 4 > m->text_end) runtime_fail(EDITION_NAME ": patched word outside text");
        memcpy(&word, m->base + w[i].off, 4);
        if (word != w[i].patched) {
            fprintf(stderr, "[totk] " EDITION_NAME ": main+%#llx is %08x where iOS export expects %08x\n",
                    (unsigned long long)w[i].off, word, w[i].patched);
            runtime_fail(EDITION_NAME ": patched code not exported at build time");
        }
    }
#else
    for (unsigned i = 0; i < n; i++) memcpy(m->base + w[i].off, &w[i].patched, 4);
#endif
}
/* The veneer block: the patch-area tail, from main's file end up to the data page. */
static uint64_t edition_veneer_block(const Module *m, uint64_t bytes) {
    const uint64_t at = (m->file_size + 15) & ~15ULL, end = (m->file_size + 0x3fff) & ~0x3fffULL;
    if (at < m->patch_off || at + bytes > end) runtime_fail(EDITION_NAME ": no room for the veneers in the patch-area tail");
    return at;
}
static void edition_place(Module *m, uint64_t at, const uint32_t *code, size_t bytes, const char *failure) {
#if TARGET_OS_IPHONE
    if (memcmp(m->base + at, code, bytes)) runtime_fail(failure);
#else
    for (size_t i = 0; i < bytes; i++) if (m->base[at + i]) runtime_fail(failure);
    memcpy(m->base + at, code, bytes);
#endif
}

static _Atomic uint64_t *frame_step_data;
static _Atomic uint32_t *frame_interval_data;
static _Atomic uint32_t pinned_step_us;
static uint64_t last_present_ns;
static double frame_samples[5];
static unsigned frame_sample_count, frame_sample_next;
static void frame_step_store(float seconds) {
    float values[3] = {seconds * 30.0f, seconds, seconds * 60.0f};
    uint64_t bits; uint32_t interval;
    memcpy(&bits, values, 8); memcpy(&interval, values + 2, 4);
    atomic_store_explicit(frame_step_data, bits, memory_order_release);
    atomic_store_explicit(frame_interval_data, interval, memory_order_release);
}
static void edition_frame_step_pin(double ms) {
    uint32_t us = ms > 0 ? (uint32_t)(ms * 1000.0 + 0.5) : 0;
    atomic_store(&pinned_step_us, us);
    if (frame_step_data && us) frame_step_store((float)(us / 1e6));
    fprintf(stderr, "[totk] " EDITION_NAME " frame step %s (pin %.3f ms)%s\n", us ? "pinned" : "real time", us / 1000.0,
            frame_step_data ? "" : " -- but the real-time patch is off, nothing changes");
}
static void edition_frame_step_update(uint64_t now_ns) {
    if (!frame_step_data || !now_ns) return;
    if (atomic_load_explicit(&pinned_step_us, memory_order_relaxed)) { last_present_ns = now_ns; return; }
    if (!last_present_ns) { last_present_ns = now_ns; return; }
    double dt = (double)(now_ns - last_present_ns) * 1e-9;
    last_present_ns = now_ns;
    if (dt > 0.25 || dt < 0.001) { frame_sample_count = frame_sample_next = 0; return; }
    if (dt > 1.0 / 15.0) dt = 1.0 / 15.0;
    frame_samples[frame_sample_next++ % 5] = dt;
    if (frame_sample_count < 5) frame_sample_count++;
    double sum = 0;
    for (unsigned i = 0; i < frame_sample_count; i++) sum += frame_samples[i];
    frame_step_store((float)(sum / frame_sample_count));
}
/* The game time the frame being presented added, in seconds (0 with the real-time step off): the graphics layer's
   transition hold (#2138, gfx/nvn/botw_transition_hold.h) counts it from the last frame that drew the world. */
double runtime_frame_step_seconds(void) {
    if (!frame_step_data) return 0;
    uint32_t hi = (uint32_t)(atomic_load_explicit(frame_step_data, memory_order_relaxed) >> 32);
    float seconds; memcpy(&seconds, &hi, 4);
    return seconds > 0 && seconds < 1 ? seconds : 0;
}
/* The data page at <data> (offset in main) holds the step from here on; 1/60 s until the first presents are measured. */
static void edition_frame_step_start(Module *m, uint64_t data) {
    frame_step_data = (_Atomic uint64_t *)(void *)(m->base + data);
    frame_interval_data = (_Atomic uint32_t *)(void *)(m->base + data + 8);
    frame_step_store(1.0f / 60.0f);
}
