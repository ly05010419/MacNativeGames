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
/* One move a line: its name, then its rumble's points (rumble_pulse.h). '#' starts a comment. Strengths are as the game's
   own: its creatures use 0.1 to 0.15. Returns how many lines did not read. */
static inline int link_moves_parse(const char *text, LinkMoves *out) {
    int bad = 0; out->count = 0;
    while (*text) {
        char line[512]; size_t n = strcspn(text, "\n"), k = n < sizeof line ? n : 0;
        if (n && !k) bad++;   /* too long */
        memcpy(line, text, k); line[k] = 0; text += n + (text[n] == '\n');
        line[strcspn(line, "#\r")] = 0;
        LinkMove m; int at = 0;
        memset(&m, 0, sizeof m);
        if (strspn(line, " \t") == strlen(line)) continue;
        if (sscanf(line, " %47[A-Za-z0-9_]%n", m.name, &at) != 1 || (line[at] != ' ' && line[at] != '\t') ||
            !rumble_pulse_parse(line + at, &m.pulse) || out->count == MOVES_MAX) { bad++; continue; }
        out->at[out->count++] = m;
    }
    return bad;
}
/* Timed to his animations at 30 frames a second: a climbing jump takes 18 frames until he can move again, a dash 18. */
#define LINK_MOVES_DEFAULT \
    "# the push off the wall, then one hand and the other catching it\n" \
    "ClimbJump 0:0.01@55 60:0.03@65 65:0.07@85+0.006@200 150:0.02@60+0 220:0 470:0 475:0.03@110+0.01@260 505:0.008@90+0 530:0 570:0 575:0.015@100+0.004@240 610:0+0\n" \
    "# the kick, then the water rushing past\n" \
    "SwimDash 0:0.04@50 80:0.22@62 180:0.12@75~14x 420:0.04@95~18x 600:0\n" \
    "# the burst into the fall, then water beating down\n" \
    "SwimWaterfallUp 0:0.4@50+0.02@160 130:0.22@58+0.004@180 240:0.04@62+0.003@180~16x 900:0.03@70+0.002@200~16x 1100:0+0\n" \
    "# metal on metal, then it rings\n" \
    "GuardJust 0:0.3@160+0.25@420 25:0.15@150+0.06@400 45:0.01+0.01 60:0.02@190+0.012@440~30 280:0+0\n" \
    "# the handle, the cloth catching the air, then a little flapping\n" \
    "ParaEquipOn 0:0.008@90+0.002@240 30:0+0 95:0 100:0.03@70+0.005@180 145:0.01@60+0 150:0.012@65~18x 480:0\n"
