/* nvn_even_rate.h on a simulated game: each scene needs `work` ms a frame for 20 s. Prints one JSON line. */
#include <stdio.h>
#include <string.h>
#include "nvn_even_rate.h"
int main(void) {
    static const double work[] = {7, 15, 19, 23, 15, 7}; static const int want[] = {120, 60, 48, 40, 60, 120};
    nvn_even_rate s; memset(&s, 0, sizeof s); uint64_t now = 1, slot = 1; int rate = 120, bad = 0;
    printf("{\"scenes\":[");
    for (int k = 0; k < 6; k++) {
        uint64_t end = now + 20000000000ull; int moves = 0, late = 0, n = 0;
        while (now < end) {
            uint64_t period = 1000000000ull / (uint64_t)rate, done = now + (uint64_t)(work[k] * 1e6), next = slot + period, l = done > next ? done - next : 0;
            now = done > next ? done : next; slot = now;
            int r = nvn_even_step(&s, 120, now, l, work[k]); moves += r != rate; rate = r; late += l > 1000000; n++;
        }
        bad += rate != want[k] || moves > 6 || late * 20 > n;
        printf("%s[%g,%d,%d,%d,%d]", k ? "," : "", work[k], rate, moves, late, n);
    }
    int before = rate; nvn_even_step(&s, 120, now, 400000000ull, 7);   /* a loading pause moves nothing */
    bad += nvn_even_step(&s, 120, now + 8333333, 0, 7) != before;
    for (int i = 0; i < NVN_EVEN_N; i++) bad += nvn_even_link_hz(nvn_even_rates[i]) % nvn_even_rates[i] != 0;
    printf("],\"bad\":%d}\n", bad);
    return bad != 0;
}
