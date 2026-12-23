/* Animal Crossing 3.0.3: a worker thread takes the physics system only once it is whole.

   At the first message it gets after the physics system (the game's "phive") exists, each task worker registers its thread
   with that system's memory (main+0x6d6588 to +0x6d65b8: the system's pointer at main+0x5a05378, its memory at +8 of the
   system). The thread that starts the game makes the two in two steps: main+0x3dfc054 stores the pointer, main+0x3dfc2b8
   makes a 32 MB heap and only then stores +8; and every task put on the queue wakes every worker. A worker woken between
   the two read +8 while it was null, and the game stopped five seconds after its start (website crash reports 1441 and
   1444, 2026-12-23). The game's other reader of that field asks for null (main+0x3e01aac).

   The worker asks too now, and goes on as it does before the system exists: it registers at its next message. In place, in
   the words that were there: the pointer's load takes its offset itself, which frees the word for the second question. */
#ifndef ACNH_PHYSICS_READY_H
#define ACNH_PHYSICS_READY_H
#include <stdint.h>
#include <string.h>

#define ACNH_PHYSICS_SITE 0x6d6590u
#define ACNH_PHYSICS_WORDS 6
static const uint32_t acnh_physics_shipped[ACNH_PHYSICS_WORDS] = {
    0xf0029968u,    /* adrp x8, main+0x5a05000 */
    0x910de108u,    /* add  x8, x8, #0x378 */
    0xf9400108u,    /* ldr  x8, [x8]: the system */
    0xb4000108u,    /* cbz  x8, main+0x6d65bc: none yet */
    0xf9400508u,    /* ldr  x8, [x8, #8]: its memory */
    0xf9400500u,    /* ldr  x0, [x8, #8] */
};
static const uint32_t acnh_physics_ready[ACNH_PHYSICS_WORDS] = {
    0xf0029968u,    /* adrp x8, main+0x5a05000 */
    0xf941bd08u,    /* ldr  x8, [x8, #0x378]: the system */
    0xb4000128u,    /* cbz  x8, main+0x6d65bc: none yet */
    0xf9400508u,    /* ldr  x8, [x8, #8]: its memory */
    0xb40000e8u,    /* cbz  x8, main+0x6d65bc: not made yet */
    0xf9400500u,    /* ldr  x0, [x8, #8] */
};

/* 1: main asks (or already did: iOS, whose text is patched when the app is made); 0: other words are there, nothing written. */
static inline int acnh_physics_ready_apply(uint8_t *main_base) {
    uint8_t *site = main_base + ACNH_PHYSICS_SITE;
    if (!memcmp(site, acnh_physics_ready, sizeof acnh_physics_ready)) return 1;
    if (memcmp(site, acnh_physics_shipped, sizeof acnh_physics_shipped)) return 0;
    memcpy(site, acnh_physics_ready, sizeof acnh_physics_ready);
    return 1;
}
#endif
