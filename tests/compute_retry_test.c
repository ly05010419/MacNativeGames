/* nvn_compute_retry.h: when a compute shader that did not build is tried again. */
#include <assert.h>
#include <stdio.h>
#include "nvn_compute_retry.h"
int main(void) {
    assert(cs_build_due(0, 0));
    assert(!cs_build_due(1, 0.5) && cs_build_due(1, 1));
    assert(!cs_build_due(2, 7.9) && cs_build_due(2, 8));
    assert(!cs_build_due(3, 63) && cs_build_due(3, 64));
    assert(!cs_build_due(CS_BUILD_TRIES, 1e9));
    /* a dispatch at every frame of an hour at 60 fps, the build failing each time: four builds, not 216,000 */
    int fails = 0; double at = 0;
    for (int f = 0; f < 216000; f++) { double now = f / 60.0; if (cs_build_due(fails, now - at)) { fails++; at = now; } }
    assert(fails == CS_BUILD_TRIES);
    puts("compute_retry_test OK");
    return 0;
}
