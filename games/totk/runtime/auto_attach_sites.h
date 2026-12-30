/* Original instruction guards for optional arrow auto-attach.
   NS2 1.4.3 (GAME_TOTK2): 37 words, offline verified 2026-12-29 (see docs/auto-attach-ns2.md).
   NS1 1.4.3 (TOTK_GAME_V143): 13 words, verified in PR #1632 by @baromas.
   This table is patch metadata, not an extracted program. */
#pragma once
#include <stdint.h>
typedef struct { uint64_t off; uint32_t word; } AutoAttachGuard;
#if defined(GAME_TOTK2) && defined(TOTK_GAME_V143)
#error "auto_attach_sites.h: GAME_TOTK2 and TOTK_GAME_V143 are mutually exclusive"
#elif defined(GAME_TOTK2)
enum {
    AUTO_ATTACH_POLL_CALL     = 0x1da18e0u,
    AUTO_ATTACH_REQUEST_CALL  = 0xe53284u,
    AUTO_ATTACH_POLL_ENTRY    = 0x1bdcc64u,
    AUTO_ATTACH_REQUEST_ENTRY = 0x1bdcd88u,
    AUTO_ATTACH_STOCK_QUERY   = 0xdc36d8u,
    AUTO_ATTACH_REMOVE_ENTRY  = 0x1da1d68u,
    AUTO_ATTACH_STOCK_MANAGER = 0x3aa53b0u,
};
#define AUTO_ATTACH_VERSION_LABEL "TOTK NS2 1.4.3"
#define AUTO_ATTACH_DECIDE_NAME   "TOTK NS2 arrow repeat decision"
#define AUTO_ATTACH_MANUAL_NAME   "TOTK NS2 manual arrow material"
static const AutoAttachGuard auto_attach_guards[]={
    {0x1da18e0,0x97f8ece1},
    {0xe53284,0x943626c1},
    {0x1da16e8,0xf9402808},
    {0x1da171c,0xaa0003f4},
    {0x1da17c0,0xf9409915},
    {0x1da18a8,0xf9411408},
    {0x1da18b8,0xf9410500},
    {0x1bdcc64,0xd503237f},
    {0x1bdcc7c,0x910a6014},
    {0x1bdcc80,0xaa0003f5},
    {0x1bdcc84,0xaa0203f3},
    {0x1bdcc8c,0xaa0103f6},
    {0x1bdcc94,0xf9415ea8},
    {0x1bdcd88,0xd503237f},
    {0x1bdcd8c,0xa9ba7bfd},
    {0x1bdcdb0,0x910a6013},
    {0x1bdcdb4,0xaa0003f6},
    {0x1bdcdb8,0xaa0103f4},
    {0x1bdcde4,0x910ae2d7},
    {0xe53260,0xf9411508},
    {0xe53268,0xf9410500},
    {0xe53270,0xf9414e68},
    {0xe53274,0x910a6261},
    {0xdc36d8,0xd503237f},
    {0xdc36dc,0xd10303ff},
    {0x1da1cf0,0x9000e828},
    {0x1da1cf8,0xf941d908},
    {0x1da1cfc,0x52800022},
    {0x1da1d00,0x2a1f03e3},
    {0x1da1d04,0xf9400100},
    {0x1da1d0c,0x52800024},
    {0x1da1d18,0x97c08670},
    {0x1da1d68,0xd503237f},
    {0x1da1d6c,0xd103c3ff},
    {0x1da1d84,0xf9402808},
    {0x1da1d8c,0xf9409915},
    {0x1da0f1c,0xb9438008},
};
#elif defined(TOTK_GAME_V143)
enum {
    AUTO_ATTACH_POLL_CALL     = 0x1d1f9c8u,
    AUTO_ATTACH_REQUEST_CALL  = 0xe261b0u,
    AUTO_ATTACH_POLL_ENTRY    = 0x1b64a9cu,
    AUTO_ATTACH_REQUEST_ENTRY = 0x1b64bb0u,
    AUTO_ATTACH_STOCK_QUERY   = 0xd62b58u,
    AUTO_ATTACH_REMOVE_ENTRY  = 0x1d1fe48u,
    AUTO_ATTACH_STOCK_MANAGER = 0x39601e8u,
};
#define AUTO_ATTACH_VERSION_LABEL "TOTK 1.4.3"
#define AUTO_ATTACH_DECIDE_NAME   "TOTK arrow repeat decision"
#define AUTO_ATTACH_MANUAL_NAME   "TOTK manual arrow material"
static const AutoAttachGuard auto_attach_guards[]={
    {0x1d1f9c8,0x97f91435},
    {0xe261b0,0x9434fa80},
    {0x1d1f7d0,0xf9402808},
    {0x1d1f804,0xaa0003f4},
    {0x1d1f9a0,0xf9410500},
    {0x1b64ac8,0xf9415ea8},
    {0x1b64bb0,0xa9ba7bfd},
    {0x1b64bd4,0x910a6013},
    {0xe2619c,0xf9414e68},
    {0xe261a0,0x910a6261},
    {0xd62b58,0xd10303ff},
    {0x1d1fe48,0xd103c3ff},
    {0x1d1eeb0,0xf9409917},
};
#else
#error "auto_attach_sites.h requires GAME_TOTK2 or TOTK_GAME_V143"
#endif
