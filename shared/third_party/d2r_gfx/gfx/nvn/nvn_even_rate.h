#ifndef NVN_EVEN_RATE_H
#define NVN_EVEN_RATE_H
#include <stdint.h>
/* A game rate a ProMotion display shows evenly, chosen by what the machine manages. The display holds a picture for a whole
   number of 1/240 s (8.33 to 41.67 ms): 120, 80, 60, 48 and 40 pictures a second each last equally long, any rate between
   them does not. The game runs at the fastest of these it keeps up with, up to `cap`: down as soon as frames come late,
   up again on trial after a while without any, and longer until the next trial each time one fails. Pure C (tests). */
static const int nvn_even_rates[] = {120, 80, 60, 48, 40};
enum { NVN_EVEN_N = 5, NVN_EVEN_WIN = 48, NVN_EVEN_LATE = 8 };
typedef struct { int at, cap, n, late, trial; uint8_t hist[NVN_EVEN_WIN]; uint64_t since, wait; double gpu; } nvn_even_rate;
static inline int nvn_even_top(int cap) { for (int i = 0; i < NVN_EVEN_N; i++) if (nvn_even_rates[i] <= cap) return i; return NVN_EVEN_N - 1; }
static inline void nvn_even_move(nvn_even_rate *s, int at, uint64_t now, int trial) {
    s->at = at; s->n = s->late = 0; s->since = now; s->trial = trial;
    for (int i = 0; i < NVN_EVEN_WIN; i++) s->hist[i] = 0;
}
/* One frame: late_ns, how far behind its slot the frame started; gpu_ms, the last known GPU time. Returns the rate to hold. */
static inline int nvn_even_step(nvn_even_rate *s, int cap, uint64_t now, uint64_t late_ns, double gpu_ms) {
    if (s->cap != cap) { s->cap = cap; s->wait = 3000000000ull; nvn_even_move(s, nvn_even_top(cap), now, 0); return nvn_even_rates[s->at]; }
    if (late_ns > 100000000ull) { nvn_even_move(s, s->at, now, s->trial); return nvn_even_rates[s->at]; }   // a loading pause says nothing about the rate
    s->gpu += (gpu_ms - s->gpu) / (s->gpu > 0 ? 32 : 1);   // over about half a second: one light frame is no reason for a trial
    int i = s->n % NVN_EVEN_WIN, l = late_ns > 1000000ull;
    s->late += l - s->hist[i]; s->hist[i] = (uint8_t)l; s->n++;
    if (s->late >= NVN_EVEN_LATE && s->at < NVN_EVEN_N - 1) {
        if (s->trial && now - s->since < 4000000000ull) s->wait = s->wait < 24000000000ull ? s->wait * 2 : 48000000000ull;   // the trial failed
        nvn_even_move(s, s->at + 1, now, 0);
    } else if (s->at > nvn_even_top(cap) && now - s->since > s->wait && s->late <= 1 && s->gpu < 1300.0 / nvn_even_rates[s->at - 1]) {   // the GPU clock is lower at a lower rate: some allowance
        nvn_even_move(s, s->at - 1, now, 1);
    } else if (s->trial && now - s->since > 10000000000ull) { s->trial = 0; s->wait = 3000000000ull; }   // it holds
    return nvn_even_rates[s->at];
}
/* The rate to ask the display link for: a multiple of the game's it can tick at. */
static inline int nvn_even_link_hz(int rate) { return rate == 80 ? 80 : rate == 48 ? 48 : 120; }
#endif
