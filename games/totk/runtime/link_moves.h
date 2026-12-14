/* What Link is doing right now, by the name of his animation command (ClimbJump, SwimDash, ...), and a short rumble of our
   own for some of it: Tears of the Kingdom has none for his moves (its animation events only rumble for creatures and
   horses, whose AI listens for them; Link's does not). Version 1.4.3 only. Found 2026-12-13 with runtime/mem_scan.h in the
   running game, from the Player actor (runtime/bow_state.h finds it):
     [actor+0x228]   his components; [+0x40] the animation one, vtable main+0x3947c00
     [[that+0x70]+0x58]  the animation player, vtable main+0x3923f00; its
       +0xbb0        the command's name, text in Link's .asb
       +0xbac        float: frames (30 a second) since the command began. It starts again with each, so a repeat shows too.
   Only reads, through the caller's read function; a pointer or type that does not fit is "unknown", never a move.
   Pure C: tests/test_link_moves.c. */
#pragma once
#include "bow_state.h"       /* BowRead, bow_read_u64 */
#include "rumble_pulse.h"
#include <ctype.h>
#include <stdio.h>

enum { MOVE_NAME = 48, MOVE_COMPONENTS = 0x228, MOVE_ANIMATION = 0x40, MOVE_STEP1 = 0x70, MOVE_STEP2 = 0x58, MOVE_FRAME = 0xbac,
       MOVE_COMMAND = 0xbb0, MOVES_MAX = 64 };
static const uint64_t MOVE_ANIMATION_VTABLE = 0x3947c00, MOVE_PLAYER_VTABLE = 0x3923f00;
static inline int link_move_read(uint64_t main_base, uint64_t actor, BowRead read, char name[MOVE_NAME], float *frame) {
    uint64_t list, part, vtable, step, player, text;
    if (!bow_read_u64(read, actor + MOVE_COMPONENTS, &list) || !bow_read_u64(read, list + MOVE_ANIMATION, &part) ||
        !bow_read_u64(read, part, &vtable) || vtable != main_base + MOVE_ANIMATION_VTABLE ||
        !bow_read_u64(read, part + MOVE_STEP1, &step) || !bow_read_u64(read, step + MOVE_STEP2, &player) ||
        !bow_read_u64(read, player, &vtable) || vtable != main_base + MOVE_PLAYER_VTABLE ||
        !read(player + MOVE_FRAME, frame, 4) || !isfinite(*frame) || !bow_read_u64(read, player + MOVE_COMMAND, &text))
        return 0;
    for (int i = 0; i < MOVE_NAME; i++) {   /* one at a time: the name may end near a page's end */
        if (!read(text + (uint64_t)i, name + i, 1)) return 0;
        if (!name[i]) return i > 0;
        if (!isalnum((unsigned char)name[i]) && name[i] != '_') return 0;
    }
    return 0;
}

typedef struct { char name[MOVE_NAME]; RumblePulse pulse; } LinkMove;
typedef struct { LinkMove at[MOVES_MAX]; int count; } LinkMoves;
typedef struct { char name[MOVE_NAME]; float frame; int known; } LinkNow;
/* 1 when a move began since the last call: another name, or the same one from its start. Not for the first after an
   unknown stretch (a load), which may be well under way. */
static inline int link_move_began(LinkNow *now, int known, const char *name, float frame) {
    int began = known && now->known && (strcmp(now->name, name) || frame + 1 < now->frame);
    now->known = known;
    if (known) { snprintf(now->name, sizeof now->name, "%s", name); now->frame = frame; }
    return began;
}
static inline const RumblePulse *link_move_pulse(const LinkMoves *m, const char *name) {
    for (int i = 0; i < m->count; i++) if (!strcmp(m->at[i].name, name)) return &m->at[i].pulse;
    return NULL;
}
/* One move a line: its name, strength (0-1, as the game's own: its creatures use 0.1 to 0.15), Hz, ms, and for a tail
   after the first push its strength and ms. '#' starts a comment. Returns how many lines did not read. */
static inline int link_moves_parse(const char *text, LinkMoves *out) {
    int bad = 0; out->count = 0;
    while (*text) {
        char line[160]; size_t n = strcspn(text, "\n"), k = n < sizeof line - 1 ? n : sizeof line - 1;
        memcpy(line, text, k); line[k] = 0; text += n + (text[n] == '\n');
        line[strcspn(line, "#\r")] = 0;
        LinkMove m = {{0}, {0, 0, 0, 0, 0}}; char rest;
        int got = sscanf(line, " %47[A-Za-z0-9_] %f %f %f %f %f %c", m.name, &m.pulse.amp, &m.pulse.hz, &m.pulse.ms, &m.pulse.tail, &m.pulse.tail_ms, &rest);
        if (got < 1 && strspn(line, " \t") == strlen(line)) continue;
        if ((got != 4 && got != 6) || !rumble_pulse_ok(&m.pulse) || out->count == MOVES_MAX) { bad++; continue; }
        out->at[out->count++] = m;
    }
    return bad;
}
#define LINK_MOVES_DEFAULT \
    "# Move          strength  Hz   ms   tail  ms\n" \
    "ClimbJump       0.10      75   90\n" \
    "SwimDash        0.22      60   150\n" \
    "SwimWaterfallUp 0.40      55   220  0.04  700\n" \
    "GuardJust       0.35      170  60\n" \
    "ParaEquipOn     0.03      120  50\n"
