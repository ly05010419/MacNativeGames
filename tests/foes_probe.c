/* Standalone probe for games/totk/runtime/foes.h on synthetic guest memory (heap and alias_space) for both
   Tears of the Kingdom 1.4.3 (TOTK_GAME_V143) and the Nintendo Switch 2 Edition (GAME_TOTK2). No game content. */
#include <TargetConditionals.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "game_version.h"

static uint8_t fake_main_image[16];
static uint8_t *runtime_module_base(const char *name) { return !strcmp(name, "main") ? fake_main_image : NULL; }

static uint8_t *heap, *alias_space;
static size_t heap_size, alias_size_val;
#define ALIAS_START ((uintptr_t)alias_space)
#define ALIAS_SIZE alias_size_val

static _Atomic uint64_t fake_clock_ms = 100000;
static _Atomic unsigned full_scan_calls;
static double scan_now(void) { return (double)atomic_load(&fake_clock_ms) / 1000.0; }
static int scan_read(uint64_t at, void *to, uint64_t len) {
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), at, len, (mach_vm_address_t)(uintptr_t)to, &got) == KERN_SUCCESS && got == len;
}
static void scan_ranges(void (*each)(uint64_t start, uint64_t end)) {
    atomic_fetch_add(&full_scan_calls, 1);
    if (heap && heap_size) each((uintptr_t)heap, (uintptr_t)heap + heap_size);
    if (alias_space && alias_size_val) each((uintptr_t)alias_space, (uintptr_t)alias_space + alias_size_val);
}

#include "foes.h"

static int failures;
static void expect(int ok, const char *what) {
    if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; }
}

static void w64(uint8_t *base, size_t off, uint64_t v) { memcpy(base + off, &v, 8); }
static void wpos(uint8_t *base, size_t off, float x, float y, float z) {
    float p[3] = {x, y, z};
    memcpy(base + off, p, sizeof p);
}

typedef struct {
    uint8_t *actor_link, *actor_foe, *actor_own_shield, *actor_foe_shield;
    uint8_t *foe_player;
    char *foe_cmd_buf;
    size_t foe_name_at;
} Scene;

static void build_scene(uint8_t *region, uint64_t base, uint64_t actor_vtable, const char *foe_shield_name, Scene *out) {
    memset(region, 0, 0x40000);
    /* Strings above 0x100000000 (mmap region on arm64 macOS) */
    char *s_link = (char *)(region + 0x1000);
    char *s_foe = (char *)(region + 0x1040);
    char *s_own_shield = (char *)(region + 0x1080);
    char *s_foe_shield = (char *)(region + 0x10c0);
    char *s_cmd = (char *)(region + 0x1100);
    strcpy(s_link, "Player");
    strcpy(s_foe, "Enemy_Bokoblin_Senior");
    strcpy(s_own_shield, "Weapon_Shield_103");
    strcpy(s_foe_shield, foe_shield_name);
    strcpy(s_cmd, "GuardShock");

    /* Actors placed at 8-byte aligned offsets inside the region */
    uint8_t *link = region + 0x4000;
    uint8_t *foe = region + 0x6000;
    uint8_t *own_shield = region + 0x8000;
    uint8_t *foe_shield = region + 0xa000;

    w64(link, 0, base + actor_vtable);
    w64(link, FOE_ACTOR_NAME, (uintptr_t)s_link);
    wpos(link, FOE_ACTOR_POS, 0.0f, 0.0f, 0.0f);

    w64(foe, 0, base + actor_vtable);
    w64(foe, FOE_ACTOR_NAME, (uintptr_t)s_foe);
    wpos(foe, FOE_ACTOR_POS, 2.5f, 0.0f, 0.0f);

    w64(own_shield, 0, base + actor_vtable);
    w64(own_shield, FOE_ACTOR_NAME, (uintptr_t)s_own_shield);
    wpos(own_shield, FOE_ACTOR_POS, -0.3f, 0.9f, 0.0f);

    w64(foe_shield, 0, base + actor_vtable);
    w64(foe_shield, FOE_ACTOR_NAME, (uintptr_t)s_foe_shield);
    wpos(foe_shield, FOE_ACTOR_POS, 1.5f, 0.8f, 0.0f);

    /* Foe animation player chain: [foe+0x228]+0x40 -> [part+0x70]+0x58 -> player */
    uint8_t *list = region + 0xc000;
    uint8_t *part = region + 0xc400;
    uint8_t *step = region + 0xc800;
    uint8_t *player = region + 0xd000;
    const size_t name_at = 0x520;   /* earlier than Link's +0xa48, as enemies have fewer .asb values */

    w64(foe, MOVE_COMPONENTS, (uintptr_t)list);
    w64(list, MOVE_ANIMATION, (uintptr_t)part);
    w64(part, 0, base + MOVE_ANIMATION_VTABLE);
    w64(part, MOVE_STEP1, (uintptr_t)step);
    w64(step, MOVE_STEP2, (uintptr_t)player);
    w64(player, 0, base + MOVE_PLAYER_VTABLE);
    w64(player, name_at, (uintptr_t)s_foe);
    float frame = 1.0f;
    memcpy(player + name_at + FOE_FRAME, &frame, 4);
    w64(player, name_at + FOE_COMMAND, (uintptr_t)s_cmd);

    *out = (Scene){link, foe, own_shield, foe_shield, player, s_cmd, name_at};
}

static void reset_foes_state(void) {
    foes_lo = foes_hi = 0;
    pthread_mutex_lock(&foes_lock);
    foes_count = foe_shields_count = 0;
    foes_link = foes_own = 0;
    pthread_mutex_unlock(&foes_lock);
}

int main(void) {
    const uint64_t base = (uintptr_t)fake_main_image;

#if defined(GAME_TOTK2)
    expect(FOE_ACTOR_CLASS == 0x3776860, "tk2: FOE_ACTOR_CLASS is 0x3776860");
    expect(FOE_ACTOR_NAME == 0x218 && FOE_ACTOR_POS == 0x2b4, "tk2: actor name +0x218, pos +0x2b4");
    const uint64_t other_vtable = 0x3633078;
#else
    expect(FOE_ACTOR_CLASS == 0x3633078, "v143: FOE_ACTOR_CLASS is 0x3633078");
    expect(FOE_ACTOR_NAME == 0x218 && FOE_ACTOR_POS == 0x2b4, "v143: actor name +0x218, pos +0x2b4");
    const uint64_t other_vtable = 0x3776860;
#endif
    expect(FOE_FRAME == 0x164 && FOE_COMMAND == 0x168, "foe frame +0x164 and command +0x168");

    heap_size = 0x100000;
    alias_size_val = 0x100000;
    heap = mmap(NULL, heap_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    alias_space = mmap(NULL, alias_size_val, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    expect(heap != MAP_FAILED && alias_space != MAP_FAILED, "mmap heap and alias regions");
    expect((uintptr_t)heap >= 0x100000000ull && (uintptr_t)alias_space >= 0x100000000ull, "regions above 4 GiB");

    /* 1. Actors in heap (NS1 layout): full scan + cached narrow scan + shield hit kinds */
    Scene sc;
    reset_foes_state();
    build_scene(heap, base, FOE_ACTOR_CLASS, "Weapon_Shield_022", &sc);
    expect(foes_search(base) == 1, "heap: finds Link");
    expect(foes_count == 1 && foe_shields_count == 2, "heap: finds 1 enemy and 2 shields");
    expect(foes_lo >= (uintptr_t)heap && foes_hi <= (uintptr_t)heap + heap_size && foes_lo < foes_hi, "heap: clamps part window to heap");
    expect(runtime_foe_shield_hit() == SHIELD_METAL, "heap: GuardShock on metal shield -> SHIELD_METAL");

    strcpy(sc.foe_cmd_buf, "GuardBreak");
    expect(runtime_foe_shield_hit() == SHIELD_METAL, "heap: GuardBreak -> SHIELD_METAL");
    strcpy(sc.foe_cmd_buf, "GuardJust");
    expect(runtime_foe_shield_hit() == SHIELD_METAL, "heap: GuardJust -> SHIELD_METAL");
    strcpy(sc.foe_cmd_buf, "SmallDamage");
    expect(runtime_foe_shield_hit() == SHIELD_NONE, "heap: SmallDamage -> SHIELD_NONE");

    strcpy(sc.foe_cmd_buf, "GuardShock");
    float late = 3.5f;
    memcpy(sc.foe_player + sc.foe_name_at + FOE_FRAME, &late, 4);
    expect(runtime_foe_shield_hit() == SHIELD_NONE, "heap: frame >= 3 -> SHIELD_NONE");
    float early = 0.5f;
    memcpy(sc.foe_player + sc.foe_name_at + FOE_FRAME, &early, 4);
    wpos(sc.actor_foe, FOE_ACTOR_POS, 9.0f, 0.0f, 0.0f);
    expect(runtime_foe_shield_hit() == SHIELD_NONE, "heap: foe >= 7 m away -> SHIELD_NONE");
    wpos(sc.actor_foe, FOE_ACTOR_POS, 2.5f, 0.0f, 0.0f);
    expect(foes_search(base) == 1 && runtime_foe_shield_hit() == SHIELD_METAL, "heap: second (cached-window) search finds shield hit");

    /* 2. Actors in alias_space (NS2 VAMM layout): must clamp window inside alias_space, not heap! */
    memset(heap, 0, heap_size);
    reset_foes_state();
    build_scene(alias_space, base, FOE_ACTOR_CLASS, "Weapon_Shield_002", &sc);
    expect(foes_search(base) == 1, "alias: finds Link");
    expect(foes_count == 1 && foe_shields_count == 2, "alias: finds 1 enemy and 2 shields");
    expect(foes_lo >= ALIAS_START && foes_hi <= ALIAS_START + ALIAS_SIZE && foes_lo < foes_hi, "alias: clamps part window to alias_space");
    expect(runtime_foe_shield_hit() == SHIELD_WOOD, "alias: GuardShock on wooden shield -> SHIELD_WOOD");
    expect(foes_search(base) == 1 && runtime_foe_shield_hit() == SHIELD_WOOD, "alias: second (cached-window) search finds wooden shield hit");

    /* 3. Negative control: wrong version's actor vtable is ignored */
    reset_foes_state();
    build_scene(alias_space, base, other_vtable, "Weapon_Shield_022", &sc);
    expect(foes_search(base) == 0 && foes_count == 0 && foes_hi == 0, "negative: rejects other version's FOE_ACTOR_CLASS");

    /* 4. Mixed heap + alias_space regression: window clears (foes_hi = 0) and foes_thread keeps the 2 s rate limit */
    reset_foes_state();
    build_scene(heap, base, FOE_ACTOR_CLASS, "Weapon_Shield_022", &sc);
    memset(alias_space, 0, alias_size_val);
    char *s_extra = (char *)(alias_space + 0x1000);
    strcpy(s_extra, "Weapon_Shield_002");
    uint8_t *extra_shield = alias_space + 0x4000;
    w64(extra_shield, 0, base + FOE_ACTOR_CLASS);
    w64(extra_shield, FOE_ACTOR_NAME, (uintptr_t)s_extra);
    wpos(extra_shield, FOE_ACTOR_POS, 50.0f, 0.0f, 0.0f);
    expect(foes_search(base) == 1, "mixed: finds Link across heap + alias_space");
    expect(foes_lo == 0 && foes_hi == 0, "mixed: clears narrow window when actors span both regions");
    expect(foes_count == 1 && foe_shields_count == 3, "mixed: finds enemy and shields in both regions");
    expect(runtime_foe_shield_hit() == SHIELD_METAL, "mixed: still detects nearby metal shield hit");

    /* Verify foes_thread does not reset the 2 s full-scan rate limit when foes_hi remains 0 */
    atomic_store(&full_scan_calls, 0);
    atomic_store(&fake_clock_ms, 100000);
    runtime_foes_look();
    for (int i = 0; i < 200 && atomic_load(&full_scan_calls) < 1; i++) usleep(1000);
    expect(atomic_load(&full_scan_calls) == 1, "mixed thread: first full scan runs");
    usleep(20000);   /* let first scan finish storing last */
    atomic_store(&fake_clock_ms, 100500);   /* only 0.5 s later: must be rate-limited */
    runtime_foes_look();
    runtime_foes_look();
    usleep(40000);
    expect(atomic_load(&full_scan_calls) == 1, "mixed thread: queued signals within 2 s do not trigger back-to-back full scans");
    atomic_store(&fake_clock_ms, 103000);   /* 3.0 s later: next full scan runs */
    runtime_foes_look();
    for (int i = 0; i < 200 && atomic_load(&full_scan_calls) < 2; i++) usleep(1000);
    expect(atomic_load(&full_scan_calls) == 2, "mixed thread: full scan resumes after 2 s");
    usleep(20000);   /* let foes_thread return to semaphore wait before process exit */

    if (failures) return 1;
    puts("foes_probe: ok");
    return 0;
}
