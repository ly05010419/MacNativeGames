/* What Link is doing right now, by the name of his animation command (ClimbJump, SwimDash, ...), and a short rumble of our
   own for some of it: Tears of the Kingdom has none for his moves (its animation events only rumble for creatures and
   horses, whose AI listens for them; Link's does not). Version 1.4.3 and Nintendo Switch 2 Edition (GAME_TOTK2, 1.4.3's
   code rebuilt with identical ASComponent / as::Controller layouts and identical AS/Player.root.asb.zs). Found 2026-12-13
   with runtime/mem_scan.h in the running 1.4.3 game, from the Player actor (runtime/bow_state.h finds it):
     [actor+0x228]   his components; [+0x40] the animation one (ASComponent), vtable main+0x3947c00 (NS2: main+0x3a8cd40)
     [[that+0x70]+0x58]  the animation player (as::Controller), vtable main+0x3923f00 (NS2: main+0x3a69008); its
       +0xbb0        the command's name, text in Link's .asb
       +0xbac        float: frames (30 a second) since the command began. It starts again with each, so a repeat shows too.
       +0xf0         int: his weapon, the .asb's WeaponType: 0 in no hand, 1 one-handed, 2 heavy, 3 spear (2026-12-17; 3 from
                     the file). +0xec..: the .asb's other int values, in its order
   Only reads, through the caller's read function; a pointer or type that does not fit is "unknown", never a move.
   Pure C: tests/test_link_moves.c. */
#pragma once
#include <math.h>
#include "bow_state.h"       /* BowRead, bow_read_u64 */
#include "rumble_pulse.h"
#include <ctype.h>
#include <stdio.h>

enum { MOVE_NAME = 48, MOVE_COMPONENTS = 0x228, MOVE_ANIMATION = 0x40, MOVE_STEP1 = 0x70, MOVE_STEP2 = 0x58, MOVE_FRAME = 0xbac,
       MOVE_COMMAND = 0xbb0, MOVE_WEAPON = 0xf0, MOVES_MAX = 96 };
enum { WEAPON_NONE, WEAPON_SWORD, WEAPON_HEAVY, WEAPON_SPEAR };
#if defined(GAME_TOTK2)
static const uint64_t MOVE_ANIMATION_VTABLE = 0x3a8cd40, MOVE_PLAYER_VTABLE = 0x3a69008;
#else
static const uint64_t MOVE_ANIMATION_VTABLE = 0x3947c00, MOVE_PLAYER_VTABLE = 0x3923f00;
#endif
static inline uint64_t link_move_player(uint64_t main_base, uint64_t actor, BowRead read) {   /* the animation player; 0: none */
    uint64_t list, part, vtable, step, player;
    return bow_read_u64(read, actor + MOVE_COMPONENTS, &list) && bow_read_u64(read, list + MOVE_ANIMATION, &part) &&
           bow_read_u64(read, part, &vtable) && vtable == main_base + MOVE_ANIMATION_VTABLE &&
           bow_read_u64(read, part + MOVE_STEP1, &step) && bow_read_u64(read, step + MOVE_STEP2, &player) &&
           bow_read_u64(read, player, &vtable) && vtable == main_base + MOVE_PLAYER_VTABLE ? player : 0;
}
static inline int link_weapon_read(uint64_t main_base, uint64_t actor, BowRead read) {
    uint64_t player = link_move_player(main_base, actor, read); int32_t w;
    return player && read(player + MOVE_WEAPON, &w, 4) && w >= WEAPON_NONE && w <= WEAPON_SPEAR ? w : WEAPON_NONE;
}
static inline int link_move_read(uint64_t main_base, uint64_t actor, BowRead read, char name[MOVE_NAME], float *frame) {
    uint64_t player = link_move_player(main_base, actor, read), text;
    if (!player || !read(player + MOVE_FRAME, frame, 4) || !isfinite(*frame) || !bow_read_u64(read, player + MOVE_COMMAND, &text)) return 0;
    if (read(text, name, 24) && memchr(name, 0, 24)) {   /* nearly every name, in one read */
        for (int i = 0; name[i]; i++) if (!isalnum((unsigned char)name[i]) && name[i] != '_') return 0;
        return name[0] != 0;
    }
    for (int i = 0; i < MOVE_NAME; i++) {   /* a long one, or one that ends near a page's end */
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
/* 1 when an attack connects with an enemy. The game then plays his swing at a fifth of its speed for about a tenth of a
   second (recorded 2026-12-13: most swings of three fights, no swing at the air; but not for a tree, a rock or a fox either,
   and nothing else found yet shows those): the frames go on in steps of 0.1 where a late
   picture makes one step longer, not shorter. Call it with every look; once for each time it slows. */
typedef struct { char name[MOVE_NAME]; float frame; double ms; int slow; } LinkHit;
static inline int link_move_hit(LinkHit *h, int known, const char *name, float frame, double ms) {
    if (!known || (strncmp(name, "Cut", 3) && strncmp(name, "Charge", 6)) || !strcmp(name, "ChargeWait") || !strcmp(name, "ChargeMove")) { h->name[0] = 0; return 0; }
    if (strcmp(h->name, name) || frame < h->frame) { snprintf(h->name, sizeof h->name, "%s", name); h->frame = frame; h->ms = ms; h->slow = 0; return 0; }
    float step = frame - h->frame; double took = ms - h->ms;
    if (step < 0.02f) return 0;   /* the same picture still */
    int slow = step < 0.3f && step < took * 0.015, hit = slow && !h->slow;   /* under half of 30 frames a second */
    h->frame = frame; h->ms = ms; h->slow = slow;
    return hit;
}
/* In a flurry rush the game does not slow his swings when they connect (recorded 2026-12-17: eight of a spear and the finish),
   so link_move_hit says nothing there. Every one is aimed at the enemy he dodged, so the hit is taken to be at the frame where
   the weapon starts to hit (AtCollision in Link's .asb; weapon: link_weapon_read). Call it with every look; 1 once for each. */
typedef struct { char name[MOVE_NAME]; float frame; int nth, done; } LinkRush;
static inline float link_rush_contact(const char *name, int nth, int weapon) {   /* -1: not a swing of a flurry rush */
    static const float sword[] = {2, 3, 10, 6, 4};
    const int heavy = weapon == 2, spear = weapon == 3;
    if (!strcmp(name, "CutJustRush")) return spear ? 0 : heavy ? 15 : sword[nth < 4 ? nth : 4];
    if (!strcmp(name, "CutJustFinish")) return spear ? 4 : heavy ? 22 : 9;
    if (!strcmp(name, "CutAfterJust")) return heavy ? 9 : 7;
    return -1;
}
static inline int link_rush_hit(LinkRush *r, int known, const char *name, float frame, int weapon) {
    if (!known) { r->name[0] = 0; return 0; }
    const int same = !strcmp(r->name, name);
    if (!same || frame + 1 < r->frame) { r->nth = same ? r->nth + 1 : 0; r->done = 0; snprintf(r->name, sizeof r->name, "%s", name); }
    r->frame = frame;
    const float at = link_rush_contact(name, r->nth, weapon);
    if (at < 0 || r->done || frame < at) return 0;
    return r->done = 1;
}
static inline const RumblePulse *link_move_pulse(const LinkMoves *m, const char *name) {
    for (int i = 0; i < m->count; i++) if (!strcmp(m->at[i].name, name)) return &m->at[i].pulse;
    return NULL;
}
/* A shield by its actor's name: 0 none, SHIELD_WOOD, SHIELD_METAL. Metal as the game has it: the shields whose pack uses
   Weapon_Chemical_Iron (they draw lightning). The zonaite ones (101 to 103) are neither there, and count as wood. */
enum { SHIELD_NONE, SHIELD_WOOD, SHIELD_METAL };
static inline int link_shield_kind(const char *actor) {
    static const short metal[] = {3, 7, 8, 9, 16, 17, 18, 21, 22, 25, 26, 30, 33, 36, 37, 57}; int number = 0, end = 0;
    if (sscanf(actor, "Weapon_Shield_%3d%n", &number, &end) != 1 || actor[end]) return SHIELD_NONE;
    for (unsigned i = 0; i < sizeof metal / sizeof *metal; i++) if (metal[i] == number) return SHIELD_METAL;
    return SHIELD_WOOD;
}
/* Which of the loaded shields the enemy at `foe` took a hit on: the nearest to him within 3 m that is not Link's. In a fight an
   enemy holds his shield out nearer to Link than to himself, so distance cannot tell whose it is: `own` is Link's (0: not known,
   then the one nearest to Link is taken for his, if there is another). */
typedef struct { uint64_t actor; int kind; float at[3]; } LinkShield;
static inline float link_apart(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
static inline int link_shield_taken(const LinkShield *s, unsigned n, const float foe[3], const float link[3], uint64_t own) {
    unsigned near = 0, known = 0; float closest = 3, best = 3; int kind = SHIELD_WOOD;
    for (unsigned i = 0; i < n; i++) { known |= own && s[i].actor == own; near += link_apart(s[i].at, foe) < 3; }
    if (!known) {
        own = 0;
        for (unsigned i = 0; near > 1 && i < n; i++) { float d = link_apart(s[i].at, link); if (d < closest) { closest = d; own = s[i].actor; } }
    }
    for (unsigned i = 0; i < n; i++) { float d = link_apart(s[i].at, foe); if (s[i].actor != own && d < best) { best = d; kind = s[i].kind; } }
    return kind;
}
/* A move's own rumble for the weapon in his hand when the list has one ("CutS1_Heavy", "CutS1_Spear"), else the move's. */
static inline const RumblePulse *link_move_pulse_with(const LinkMoves *m, const char *name, int weapon) {
    const char *kind = weapon == WEAPON_HEAVY ? "_Heavy" : weapon == WEAPON_SPEAR ? "_Spear" : NULL; char own[MOVE_NAME];
    const RumblePulse *p = kind && snprintf(own, sizeof own, "%s%s", name, kind) < (int)sizeof own ? link_move_pulse(m, own) : NULL;
    return p ? p : link_move_pulse(m, name);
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
/* The player's own list over the built-in one: a move it names is as it says, the others stay. */
static inline void link_moves_over(LinkMoves *moves, const LinkMoves *own) {
    for (int i = 0; i < own->count; i++) {
        int at = 0; while (at < moves->count && strcmp(moves->at[at].name, own->at[i].name)) at++;
        if (at == MOVES_MAX) continue;
        moves->at[at] = own->at[i]; if (at == moves->count) moves->count++;
    }
}
/* Timed to his animations at 30 frames a second: a climbing jump takes 18 frames until he can move again, a dash 18. */
#define LINK_MOVES_DEFAULT \
    "# the push off the wall, then one hand and the other catching it\n" \
    "ClimbJump 0:0.01@55 60:0.03@65 65:0.07@85+0.006@200 150:0.02@60+0 220:0 470:0 475:0.03@110+0.01@260 505:0.008@90+0 530:0 570:0 575:0.015@100+0.004@240 610:0+0\n" \
    "# the kick, then the water rushing past\n" \
    "SwimDash 0:0.04@50 80:0.22@62 180:0.12@75~14x 420:0.04@95~18x 600:0\n" \
    "# the burst into the fall, then water beating down until the top\n" \
    "SwimWaterfallUp 0:0.4@50+0.02@160 130:0.22@58+0.004@180 240:0.05@60+0.003@180~16x* 740:0.03@70+0.002@200~16x 1240:0.05@60+0.003@180* 1450:0+0\n" \
    "# metal on metal, then it rings\n" \
    "GuardJust 0:0.3@160+0.25@420 25:0.15@150+0.06@400 45:0.01+0.01 60:0.02@190+0.012@440~30 280:0+0\n" \
    "# the handle, the cloth catching the air, then a little flapping\n" \
    "ParaEquipOn 0:0.008@90+0.002@240 30:0+0 95:0 100:0.03@70+0.005@180 145:0.01@60+0 150:0.012@65~18x 480:0\n" \
    "# the rest is soft, apart from combat\n" \
    "# air: the wind in the cloth, and around him as he falls\n" \
    "ParasailGlide 0:0@55 200:0.003@55~7x* 1200:0.005@65~9x 2200:0.003@55* 2400:0\n" \
    "ParasailGlideSageWind 0:0@55 200:0.006@60~9x* 1200:0.009@70~11x 2200:0.006@60* 2400:0\n" \
    "Fall 0:0@50 300:0 1500:0.008@60~11x* 2500:0.008@60* 2600:0\n" \
    "GlideStart 0:0.01@70 120:0\n" \
    "Glide 0:0.003@55 500:0.008@60~11x* 1500:0.011@70~13x 2500:0.008@60* 2700:0\n" \
    "# feet\n" \
    "Jump 0:0.012@80 50:0\n" \
    "BackFlip 0:0.012@80 50:0\n" \
    "SideStep 0:0.012@80 50:0\n" \
    "Land 0:0.025@55 70:0\n" \
    "# climbing: his weight going from hand to hand\n" \
    "ClimbMove 0:0@95 150:0.004@95~1x* 1150:0.004@95* 1250:0\n" \
    "ClimbEd 0:0.01@90 50:0 200:0 205:0.015@75 270:0\n" \
    "ClimbSlip 0:0.02@70~18 400:0\n" \
    "WallOff 0:0.01@80 60:0\n" \
    "LadderUp 0:0@95 150:0.003@95~1x* 1150:0.003@95* 1250:0\n" \
    "LadderDown 0:0@95 150:0.003@95~1x* 1150:0.003@95* 1250:0\n" \
    "# water\n" \
    "SwimMove 0:0@60 150:0.001@60* 500:0.007@65 900:0.001@60 1150:0.001* 1250:0\n" \
    "SwimDiveLanding 0:0.12@50+0.01@150 120:0.03@70+0~15x 500:0\n" \
    "SwimAttack 0:0.04@60 180:0\n" \
    "SwimWaterfallJump 0:0.08@65+0.004@170 150:0.015@75+0 350:0\n" \
    "# the shield under his feet\n" \
    "SurfingOn 0:0.04@60+0.005@180 90:0+0\n" \
    "SurfingSlide 0:0.006@75 150:0.009@75+0.001@200~17x* 1150:0.012@85+0.001@220~19x 2150:0.009@75+0.001@200* 2250:0+0\n" \
    "SurfingJump 0:0.03@70 70:0\n" \
    "SurfingLand 0:0.06@55+0.004@150 110:0+0\n" \
    "# weapons: the swing, and Hit as one connects\n" \
    "Hit 0:0.25@75+0.03@210 35:0.14@62+0.006@180 110:0.025@58+0 190:0\n" \
    "CutS1 0:0@80 50:0.02@80 120:0.035@105+0.001@220 190:0+0\n" \
    "CutS2 0:0@80 50:0.02@80 120:0.035@105+0.001@220 190:0+0\n" \
    "CutS3 0:0@80 50:0.02@80 120:0.035@105+0.001@220 190:0+0\n" \
    "CutS4 0:0@75 50:0.025@75 130:0.05@100+0.002@220 220:0+0\n" \
    "CutSF 0:0@70 70:0.03@70 160:0.07@95+0.003@220 270:0+0\n" \
    "CutDash 0:0@75 50:0.025@75 130:0.05@100+0.002@220 220:0+0\n" \
    "# a heavy weapon comes round late: it can hit from frame 7 to 12 of CutS1 (which starts nine into its animation), 11 to 17 of CutSF, 3 to 12 of CutDash,\n" \
    "# 15 to 21 of CutJustRush and 22 to 28 of CutJustFinish (Link's .asb)\n" \
    "Hit_Heavy 0:0.32@64+0.035@190 45:0.2@55+0.008@170 140:0.045@52+0 270:0\n" \
    "# on an enemy's shield: a tighter thump than a body, and metal rings a little; a heavy weapon knocks it away\n" \
    "Hit_Shield 0:0.28@95+0.04@220 30:0.16@80+0.008@190 75:0.03@70+0 130:0+0\n" \
    "Hit_Shield_Heavy 0:0.36@78+0.045@200 45:0.22@62+0.01@170 130:0.05@55+0 270:0+0\n" \
    "Hit_ShieldMetal 0:0.26@120+0.14@410 30:0.15@95+0.05@390 60:0.03@80+0.012@420~30 200:0+0\n" \
    "Hit_ShieldMetal_Heavy 0:0.36@82+0.16@370 45:0.22@64+0.06@350 120:0.05@56+0.014@400~24 310:0+0\n" \
    "# the landing of a plunging attack, which throws back all around him\n" \
    "CutFallLand 0:0.22@54+0.02@160 80:0.1@58+0.004 260:0+0\n" \
    "CutFallLand_Heavy 0:0.36@50+0.035@150 90:0.18@54+0.01 220:0.05@60+0~14 480:0+0\n" \
    "CutS1_Heavy 0:0.02@60 130:0.03@64 230:0.07@80+0.002@180 310:0.085@88+0.003@200 400:0.045@72+0 620:0+0\n" \
    "CutSF_Heavy 0:0@60 150:0.012@60 360:0.06@75+0.002@180 470:0.11@88+0.004@200 580:0.05@68+0 820:0+0\n" \
    "CutDash_Heavy 0:0@65 90:0.04@72+0.001@180 210:0.08@88+0.003@200 400:0.04@70+0 560:0+0\n" \
    "CutJustRush_Heavy 0:0@60 400:0.015@62 500:0.06@78+0.002@180 600:0.085@88+0.003@200 720:0.04@70+0 900:0+0\n" \
    "CutJustFinish_Heavy 0:0@60 500:0.015@62 730:0.07@75+0.002@180 830:0.13@88+0.005@200 950:0.05@66+0 1250:0+0\n" \
    "CutJumpLand 0:0.18@55+0.015@160 150:0.02@60+0 260:0\n" \
    "CutJustRush 0:0@80 50:0.015@80 250:0.03@100+0.001@220 330:0.035@105+0.001@220 420:0+0\n" \
    "CutJustFinish 0:0@72 100:0.02@72 250:0.05@92+0.002@210 310:0.06@95+0.003@220 420:0+0\n" \
    "ChargeWait 0:0@80 200:0.001@80 1200:0.015@110~20* 2200:0.015@110* 2280:0\n" \
    "ChargeAttack 0:0.05@70 60:0.14@60+0.008@180 200:0.03@75+0.001 360:0+0\n" \
    "ChargeLSwordSpin 0:0.03@70 150:0.04@75~5x* 1150:0.04@75* 1300:0\n" \
    "BowShoot 0:0.06@110+0.008@260 40:0.01@120+0.001 100:0+0\n" \
    "# blocked, broken, hurt\n" \
    "GuardFailHit 0:0.1@90+0.01@200 60:0.02@80+0.001 120:0+0\n" \
    "GuardBreak 0:0.25@60+0.04@180 130:0.06@65+0.004 320:0+0\n" \
    "DamageS 0:0.08@70+0.004@160 100:0+0\n" \
    "DamageM 0:0.16@60+0.01@150 160:0.03@60+0 280:0\n" \
    "DamageL 0:0.3@52+0.02@140 200:0.06@55+0.002 450:0+0\n" \
    "DamageShock 0:0.08@140+0.02@300~30x 600:0.04@140+0.01@300~30x 900:0+0\n" \
    "LandDamage 0:0.25@50+0.015@140 140:0.04@55+0 320:0\n" \
    "# hands\n" \
    "LiftUp 0:0.004@60 150:0.02@65 220:0\n" \
    "LiftPut 0:0.03@60 90:0\n" \
    "LiftThrow 0:0.01@70 80:0.04@80 160:0\n" \
    "UltraHandStart 0:0.002@100 300:0.015@160+0.004@320 420:0+0\n" \
    "UltraHandWait 0:0@90 300:0.002@90~2x* 1300:0.002@90* 1400:0\n" \
    "# Ascend: up through the rock, and out\n" \
    "WarpHeightInJump 0:0.04@65 120:0\n" \
    "WarpHeightInDive 0:0.02@60 200:0.012@65~12x* 1200:0.012@65* 1400:0\n" \
    "WarpHeightOut 0:0.05@60+0.004@160 200:0+0\n"
