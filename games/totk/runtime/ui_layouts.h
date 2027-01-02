/* The game's UI layouts for a 16:10 picture (Tears of the Kingdom 1.4.3 / NS2 Edition on the Mac): which set a start loads.
   The game lays its UI out for 16:9. scripts/tall_layout.py makes the same layouts for 16:10 from the player's own game
   files; build_app.py puts them beside romfs-patches (its manifest.tsv, and live.tsv for layouts_live.h). app/launcher.m takes
   them when the saved aspect ratio is 16:10 and names their shape in TOTK_LAYOUT_ASPECT; nvn_mtl.m squeezes the UI from the
   shape of the layouts in force (totk_ui_squeeze.h ui_layout_relative). The game reads its layouts once, at boot: a ratio picked while playing
   brings its own into the running game through layouts_live.h. Plain C; tested in tests/test_aspect.c. */
#pragma once
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_LAYOUT_TALL 1.6
#define UI_LAYOUT_TALL_FOLDER "romfs-patches-16x10"   /* in extracted/<version>/ */
#define UI_LAYOUT_ARCHIVE "UI/LayoutArchive/Common.Product."

/* The shape of the layouts for a picture of ratio a: 16:10 for one within 1% of it, else the game's own 16:9. */
static inline double ui_layout_for(double a) { return fabs(a / UI_LAYOUT_TALL - 1) < 0.01 ? UI_LAYOUT_TALL : 16.0 / 9.0; }
/* TOTK_LAYOUT_ASPECT's value: the shape of the layouts loaded, 16:9 when unset or no ratio. */
static inline double ui_layout_loaded(const char *e) {
    double a = e ? strtod(e, NULL) : 0;
    return a >= 0.5 && a <= 8 ? a : 16.0 / 9.0;
}
/* Whether TOTK_LAYOUT_AUTO marks the launcher's own 16:10 choice (non-empty and not "0"). */
static inline int ui_layout_auto_active(const char *e) { return e && *e && strcmp(e, "0") != 0; }
/* Whether the player's mods (TOTK_ROMFS_MODS, a folder with manifest.tsv) bring their own layout archive: it is the one
   the game reads (romfs.c), so the 16:10 set is not used. */
static inline int ui_layout_modded(const char *mods) {
    char line[1024]; int hit = 0; if (!mods || !*mods || !strcmp(mods, "0")) return 0;
    if (snprintf(line, sizeof line, "%s/manifest.tsv", mods) >= (int)sizeof line) return 0;
    FILE *f = fopen(line, "r"); if (!f) return 0;
    while (!hit && fgets(line, sizeof line, f)) hit = !strncmp(line, UI_LAYOUT_ARCHIVE, sizeof UI_LAYOUT_ARCHIVE - 1);
    fclose(f); return hit;
}
