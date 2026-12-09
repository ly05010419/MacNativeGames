/* Hyrule Warriors: Definitive Edition 1.0.1 (update v65536, Koei Tecmo's KTGL on NVN): main build ID 815a2c19...,
   subsdk0 8e7d6d12... (GLSLC, NVN's run-time shader compiler), subsdk1 798c30e1... (NintendoSDK_movie 3.5.1),
   sdk ae34e759... (SDK 3.5.1, OCTOPATH TRAVELER's build), rtld a75512be..., measured from the owner's own cartridge
   and pinned in this port's own assets/expected-1.0.1.json (the same build IDs games/hwde measured, re-measured
   here; its rewritten-module SHA-256 are this port's).
   No game-specific address is defined until it is verified. */
#pragma once
#define GAME_HWDEX 1
#define GAME_FOLDER "HWDEX"
#define GAME_NAME "Hyrule Warriors Definitive Edition"   /* the screenshots' file names and note (runtime/screenshot.h) */
#define GAME_LOG "hwdex"
#define TOTK_GAME_VERSION "1.0.1"
#define TOTK_GAME_DIR "local"
#define GAME_TITLE_ID 0x0100AE00096EA000ULL
/* The game's id for the shader inbox, the frame-rate board and screenshot sharing (totk_contrib_upload.h; it is
   "odyssey" there by default, which this game must not report as). */
#define GAME_INBOX_ID "hwdex"
