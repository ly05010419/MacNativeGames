/* When a compute shader whose pipeline did not build is tried again. Every dispatch used to try: with a shader Metal's
   compiler dies on (Ocarina of Time on an Apple M5 with macOS 26, two of its 4,125) that is a compile of seconds, ending in
   the compiler service's restart, on the submission thread for every dispatch. A failure can also pass (the service was
   away for another shader's crash, or under memory pressure), so the shader is tried again after 1, 8 and 64 seconds, then
   no more in this run; its dispatches are skipped meanwhile, as they were. tests/compute_retry_test.c. */
#pragma once

enum { CS_BUILD_TRIES = 4 };

/* fails: how many builds failed so far; since: seconds since the last one. */
static inline int cs_build_due(int fails, double since) {
    if (fails <= 0) return 1;
    if (fails >= CS_BUILD_TRIES) return 0;
    double wait = 1.0;
    for (int i = 1; i < fails; i++) wait *= 8.0;
    return since >= wait;
}
