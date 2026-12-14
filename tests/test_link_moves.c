/* games/totk/runtime/link_moves.h: Link's move by name from a fake memory, when one begins, the list; and the pulse's shape
   (shared/runtime/rumble_pulse.h). */
#include <stdlib.h>
#include "../games/totk/runtime/link_moves.h"
static int failures;
static void expect(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAIL: %s\n", what); failures++; } }
enum { MAIN = 0x10000000, ACTOR = 0x1000, LIST = 0x2000, PART = 0x3000, STEP = 0x4000, PLAYER = 0x5000, TEXT = 0x7ff0, END = 0x8000 };
static uint8_t mem[END];
static int fake_read(uint64_t a, void *out, size_t n) { if (a < 0x1000 || a + n > END) return 0; memcpy(out, mem + a, n); return 1; }
static void p64(uint64_t a, uint64_t v) { memcpy(mem + a, &v, 8); }
static void world(const char *name, float frame) {
    memset(mem, 0, sizeof mem);
    p64(ACTOR + 0x228, LIST); p64(LIST + 0x40, PART); p64(PART, MAIN + 0x3947c00); p64(PART + 0x70, STEP); p64(STEP + 0x58, PLAYER);
    p64(PLAYER, MAIN + 0x3923f00); p64(PLAYER + 0xbb0, TEXT); memcpy(mem + PLAYER + 0xbac, &frame, 4);
    memcpy(mem + TEXT, name, strlen(name) + 1 > END - TEXT ? END - TEXT : strlen(name) + 1);
}
int main(void) {
    char name[MOVE_NAME]; float frame;
    world("SwimDash", 3.5f);
    expect(link_move_read(MAIN, ACTOR, fake_read, name, &frame) && !strcmp(name, "SwimDash") && frame == 3.5f, "read: the move and its frame");
    world("ClimbJump", 0); p64(PART, MAIN + 0x3947c08); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: another kind of component is unknown");
    world("ClimbJump", 0); p64(PLAYER, 7); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: another kind of player is unknown");
    world("ClimbJump", 0); p64(LIST + 0x40, 0); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: an empty place is unknown");
    world("ClimbJump", 0); p64(STEP + 0x58, 0xdead0000); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: an unreadable place is unknown");
    world("ABCDEFGHIJKLMNOPQRST", 0); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: a name that runs off the memory is unknown");
    world("Cl\x01mb", 0); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: not a name is unknown");
    world("", 0); expect(!link_move_read(MAIN, ACTOR, fake_read, name, &frame), "read: an empty name is unknown");

    LinkNow now = {{0}, 0, 0};
    expect(!link_move_began(&now, 1, "SwimDash", 5), "began: not the first one seen");
    expect(!link_move_began(&now, 1, "SwimDash", 6), "began: not while it goes on");
    expect(link_move_began(&now, 1, "SwimDash", 0.2f), "began: the same again from its start");
    expect(link_move_began(&now, 1, "SwimMove", 0.1f) && link_move_began(&now, 1, "SwimDash", 0), "began: another one");
    expect(!link_move_began(&now, 1, "SwimDash", 0), "began: not twice on one frame");
    expect(!link_move_began(&now, 0, "", 0) && !link_move_began(&now, 1, "ClimbJump", 0), "began: not right after a load");

    LinkMoves m;
    expect(link_moves_parse(LINK_MOVES_DEFAULT, &m) == 0 && m.count == 5, "list: the built-in one reads");
    const RumblePulse *fall = link_move_pulse(&m, "SwimWaterfallUp");
    expect(fall && fall->tail_ms == 700 && link_move_pulse(&m, "ClimbJump") && !link_move_pulse(&m, "Move") && !link_move_pulse(&m, "Climb"), "list: found by the whole name");
    expect(link_moves_parse("# only words\n\nSwimDash 0.2 60 150 # a dash\r\nBad\nSwimDash 9 60 150\nSwimDash 0.2 60 150 0.1\nJump 0.1 80 50 0.05 100", &m) == 3 && m.count == 2, "list: comments, and lines that do not read");
    char *big = calloc(1, 4000); for (int i = 0; i < 70; i++) strcat(big, "Jump 0.1 80 50\n");
    expect(link_moves_parse(big, &m) == 6 && m.count == MOVES_MAX, "list: no more than fits"); free(big);

    RumblePulse p = {0.4f, 60, 90, 0.05f, 100};
    expect(rumble_pulse_level(&p, -1) == 0 && rumble_pulse_level(&p, 0) == 0.4f && rumble_pulse_level(&p, 29) == 0.4f, "pulse: full at once");
    expect(rumble_pulse_level(&p, 60) < 0.3f && rumble_pulse_level(&p, 60) > 0.1f, "pulse: dies away");
    expect(rumble_pulse_level(&p, 120) == 0.05f && rumble_pulse_level(&p, 190) == 0, "pulse: the tail, then nothing");
    float v[4] = {0.1f, 160, 0.2f, 320}; rumble_pulse_mix(&p, 0, v); expect(v[0] == 0.4f && v[1] == 60 && v[2] == 0.2f && v[3] == 320, "mix: the stronger wins");
    float w[4] = {0.5f, 160, 0, 320}; rumble_pulse_mix(&p, 0, w); expect(w[0] == 0.5f && w[1] == 160, "mix: a stronger one of the game's stays");
    if (failures) return 1;
    puts("link_moves: ok");
    return 0;
}
