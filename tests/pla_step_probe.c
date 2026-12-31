/* Pokémon Legends: Arceus's experimental 60 fps track (shared/runtime/game_patches.c) run on this Mac, no game content: a
   made-up main holds the main loop's seven original words, followed by a return, and is sealed as the loader seals text.
   The key 5 switch must leave the text alone and change what the words compute (crash reports 2213 and 2217). */
#include "game_patches.c"
#include <sys/mman.h>

_Noreturn void runtime_fail(const char *m) { printf("FAIL runtime_fail: %s\n", m); exit(1); }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int value) { (void)name; (void)value; }
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL " __VA_ARGS__); printf("\n"); exit(1); } } while (0)

enum { SITE = 0x27814b4, TEXT = 0x2784000, DATA = 0x4000 };
static struct { uint64_t other; int64_t ns; } game_clock;
static uint8_t *image;
static float step_of(int64_t ns) {
    game_clock.ns = ns;
    return ((float (*)(void *))(void *)(image + SITE))(&game_clock);
}
static float games_own(int64_t ns) { return (float)((double)ns / 1e9); }

int main(void) {
    static const uint32_t words[8] = {0xfd400400, 0xd2d9aca8, 0xf2e839a8, 0x9e670101, 0x5e61d800, 0x1e611800, 0x1e624000, 0xd65f03c0};
    image = mmap(NULL, TEXT + DATA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(image != MAP_FAILED, "no memory");
    memcpy(image + SITE, words, sizeof words);
    Module m = {0};
    m.base = image; m.text_end = TEXT; m.file_size = TEXT; m.size = TEXT + DATA;
    setenv("PLA_REALTIME", "1", 1);
    CHECK(apply_realtime(&m, 1), "the track was not applied");
    CHECK(!mprotect(image, TEXT, PROT_READ | PROT_EXEC), "sealing the text");
    uint32_t sealed[8]; memcpy(sealed, image + SITE, sizeof sealed);

    CHECK(runtime_frame_step_active(), "on at the start");
    CHECK(step_of(33333333) == 1.0f / 60.0f, "on: %.9g", step_of(33333333));
    for (int i = 0; i < 6; i++) {
        runtime_frame_step_toggle();
        int on = runtime_frame_step_active();
        CHECK(on == (i & 1), "key %d: active %d", i, on);
        float want = on ? 1.0f / 60.0f : games_own(33333333);
        CHECK(step_of(33333333) == want, "key %d: %.9g, not %.9g", i, step_of(33333333), want);
    }
    /* the presents go on: they set the step while the track is on and leave the game's clock alone while it is off */
    uint64_t now = 1000000000;
    for (int i = 0; i < 12; i++) runtime_frame_step_update(now += 20000000);
    CHECK(step_of(33333333) > .0199f && step_of(33333333) < .0201f, "on, 50 fps: %.9g", step_of(33333333));
    runtime_frame_step_toggle();
    unsigned differ = 0; const unsigned n = 2000000;
    for (unsigned i = 0; i < n; i++) {
        int64_t ns = (int64_t)(i * 7919ull % 250000000);
        if (i % 1000 == 0) runtime_frame_step_update(now += 20000000);
        differ += step_of(ns) != games_own(ns);
    }
    CHECK(!differ, "off: %u of %u steps are not the game's own", differ, n);
    CHECK(!memcmp(sealed, image + SITE, sizeof sealed), "the text changed while the game ran");
    puts("ok"); return 0;
}
