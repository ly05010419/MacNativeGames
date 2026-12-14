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

    /* as recorded in the game, ms and frame: a miss, two hits, a miss with a late picture */
    static const struct { int hits; double at[16][2]; } swings[] = {
        {0, {{0, 0}, {25, 0.5}, {74, 2}, {106, 3}, {131, 4}, {178, 5}, {191, 5.5}, {229, 6.5}, {248, 7.5}, {273, 8}, {311, 9}, {326, 9.5}, {375, 11}}},
        {1, {{0, 0}, {47, 0.2}, {66, 0.2}, {81, 0.3}, {104, 0.5}, {154, 1.6}, {194, 3.1}, {209, 3.6}, {229, 4.1}, {257, 4.6}, {280, 5.6}, {310, 6.6}}},
        {1, {{0, 0}, {12, 0.5}, {24, 0.5}, {55, 0.6}, {77, 0.7}, {92, 0.8}, {128, 1.3}, {140, 1.3}, {185, 2.6}, {219, 3.6}, {238, 4.1}, {249, 4.6}}},
        {0, {{0, 0}, {20, 0.5}, {120, 1}, {140, 1.5}, {160, 2}, {290, 5.5}, {310, 6}, {327, 6.5}}}};
    for (unsigned s = 0; s < sizeof swings / sizeof *swings; s++) {
        LinkHit h = {{0}, 0, 0, 0}; int hits = 0;
        for (int i = 0; i < 16 && (!i || swings[s].at[i][0]); i++) hits += link_move_hit(&h, 1, "CutS1", (float)swings[s].at[i][1], swings[s].at[i][0]);
        expect(hits == swings[s].hits, "hit: once for a swing that connects, never for a miss");
        expect(!link_move_hit(&h, 1, "Wait", 0.1f, 1000) && !link_move_hit(&h, 0, "", 0, 1001), "hit: only an attack");
    }
    LinkMoves m;
    expect(link_moves_parse(LINK_MOVES_DEFAULT, &m) == 0 && m.count == 57, "list: the built-in one reads");
    expect(sizeof LINK_MOVES_DEFAULT < 8192, "list: the built-in one fits the buffer that reads it");
    for (int i = 0; i < m.count; i++) for (int k = 0; k < i; k++) expect(strcmp(m.at[i].name, m.at[k].name), m.at[i].name);   /* once each */
    const RumblePulse *jump = link_move_pulse(&m, "ClimbJump");
    expect(jump && rumble_pulse_length(jump) == 610 && !link_move_pulse(&m, "Move") && !link_move_pulse(&m, "Climb"), "list: found by the whole name");
    expect(link_moves_parse("# only words\n\nSwimDash 0:0.2@60 150:0 # a dash\r\nBad\nSwimDash 0:9@60 150:0\nJump 0:0.1@80\nJump\t5:0.1 9:0", &m) == 3 && m.count == 2, "list: comments, and lines that do not read");
    char *big = calloc(1, 4000); for (int i = 0; i < MOVES_MAX + 6; i++) strcat(big, "Jump 0:0.1 80:0\n");
    expect(link_moves_parse(big, &m) == 6 && m.count == MOVES_MAX, "list: no more than fits");
    memset(big, 'a', 600); big[600] = 0; strcat(big, "\nJump 0:0.1 80:0"); expect(link_moves_parse(big, &m) == 1 && m.count == 1, "list: a line too long"); free(big);

    static LinkMoves own, all; link_moves_parse(LINK_MOVES_DEFAULT, &all); int built = all.count;
    link_moves_parse("SwimDash 0:0.5 80:0\nTalk 0:0.1 50:0", &own); link_moves_over(&all, &own);
    expect(all.count == built + 1 && link_move_pulse(&all, "SwimDash")->count == 2 && link_move_pulse(&all, "Talk") && link_move_pulse(&all, "ClimbJump")->count > 5, "list: the player's changes what it names");

    RumblePulse p;
    static const char *const bad[] = {"", "0:0.1", "0:0.1 0:0", "10:0.1 5:0", "0:0.1@20 5:0", "0:0.1~60 5:0", "0:0.1+ 5:0", "0:0.1* 5:0", "0:0.1* 5:0* 9:0*", "0:0.1y 5:0", "0 0.1", "0:nan 5:0", "0:0.1 9000:0",
                                      "0:0 1:0 2:0 3:0 4:0 5:0 6:0 7:0 8:0 9:0 10:0 11:0 12:0 13:0 14:0 15:0 16:0"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) expect(!rumble_pulse_parse(bad[i], &p), bad[i]);
    expect(rumble_pulse_parse("10:0.4@60+0.1@200 110:0.2@80+0 210:0", &p) && p.count == 3 && p.at[2].hz[0] == 80 && p.at[2].hz[1] == 200, "points: a frequency holds on");
    float v[4] = {0, 160, 0, 320}; rumble_pulse_mix(&p, 0, 5, v); expect(v[0] == 0, "mix: nothing before the first point");
    rumble_pulse_mix(&p, 0, 60, v); expect(fabsf(v[0] - 0.3f) < 1e-5f && fabsf(v[1] - 70) < 1e-3f && fabsf(v[2] - 0.05f) < 1e-5f && v[3] == 200, "mix: halfway between two points, in both bands");
    float w[4] = {0.5f, 160, 0, 320}; rumble_pulse_mix(&p, 0, 60, w); expect(w[0] == 0.5f && w[1] == 160 && w[2] > 0, "mix: in each band the stronger stays");
    float e[4] = {0, 160, 0, 320}; rumble_pulse_mix(&p, 0, 210, e); rumble_pulse_mix(&p, 1, -1, e); expect(e[0] == 0, "mix: over at the last point");
    expect(rumble_pulse_parse("0:0.1 20:0.2~10x* 120:0.2* 150:0", &p) && p.again == 20 && p.until == 120 && p.at[1].turns, "points: what repeats");
    expect(rumble_pulse_parse("0:0.2@60~10x 1000:0.2", &p) && p.until == 0, "points: a flutter");
    float l[4] = {0, 160, 0, 320}, r[4] = {0, 160, 0, 320}; rumble_pulse_mix(&p, 0, 100, l); rumble_pulse_mix(&p, 1, 100, r);
    expect(l[0] > 0.199f && r[0] < 0.001f, "flutter: the sides take turns");
    float l2[4] = {0, 160, 0, 320}; rumble_pulse_mix(&p, 0, 150, l2); expect(l2[0] < 0.001f, "flutter: down to nothing between");
    if (failures) return 1;
    puts("link_moves: ok");
    return 0;
}
