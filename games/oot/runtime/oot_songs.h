/* Pure-C Ocarina of Time note table and six-song list shared by macOS (oot_touchpad_guide.h)
   and iOS (oot_ingame_panel.m). Zero AppKit/UIKit dependencies. */
#pragma once
#include "oot_touchpad.h"

typedef struct {
    int button;  /* DualSense physical indices, as in the default in-game prompts */
    const char *symbol, *pitch, *key, *zh, *en;
    double hz;
    unsigned color;
} OotNote;

static const OotNote oot_notes[OOT_NOTE_COUNT] = {
    [OOT_B4] = { 2, "□",  "B4", "←", "左上", "Top left",     493.88, 0xc3b3ff },
    [OOT_D5] = { 3, "△",  "D5", "↑", "中上", "Top middle",   587.33, 0xffa9c1 },
    [OOT_A4] = { 1, "○",  "A4", "→", "右上", "Top right",    440.00, 0xffc48b },
    [OOT_D4] = { 6, "L1", "D4", "A", "左下", "Bottom left",  293.66, 0x9bd2ff },
    [OOT_F4] = { 7, "R1", "F4", "↓", "右下", "Bottom right", 349.23, 0x80e5ce },
};

/* All six songs repeat a three-note phrase twice. */
typedef struct { const char *zh, *en; int phrase[3]; } OotSong;

static const OotSong oot_songs[] = {
    {"塞尔达摇篮曲", "Zelda's Lullaby", {OOT_B4, OOT_D5, OOT_A4}},
    {"艾波娜之歌",   "Epona's Song",    {OOT_D5, OOT_B4, OOT_A4}},
    {"萨里亚之歌",   "Saria's Song",    {OOT_F4, OOT_A4, OOT_B4}},
    {"太阳之歌",     "Sun's Song",      {OOT_A4, OOT_F4, OOT_D5}},
    {"时之歌",       "Song of Time",    {OOT_A4, OOT_D4, OOT_F4}},
    {"暴风雨之歌",   "Song of Storms",  {OOT_D4, OOT_F4, OOT_D5}},
};

enum { OOT_SONG_COUNT = (int)(sizeof oot_songs / sizeof *oot_songs) };

static inline void oot_song_fill_hz(const OotSong *song, double out[6]) {
    if (!song || !out) return;
    for (int i = 0; i < 6; i++) {
        int z = song->phrase[i % 3];
        out[i] = (z > OOT_NO_NOTE && z < OOT_NOTE_COUNT) ? oot_notes[z].hz : 0.0;
    }
}
