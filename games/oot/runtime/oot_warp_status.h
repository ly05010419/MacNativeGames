/* What a 瞬移 warp says (oot_warp.h sets it on the game's thread, warp_page.h shows it): shared by the two. */
#pragma once
enum { WARP_NONE, WARP_RUNNING, WARP_TEMPLE, WARP_AGE, WARP_DONE, WARP_LOADING, WARP_SCENE, WARP_BUSY, WARP_REFUSED,
       WARP_NO_AGE, WARP_NO_START, WARP_NO_AGE_CHANGE, WARP_NO_ARRIVAL, WARP_NO_HOOK };
