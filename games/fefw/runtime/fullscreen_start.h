/* Starting a game in full screen, one way for every game (#2357, user 2026-11-30 "好 做"). A game started from
 * somewhere other than the Mac's own screen (a Steam shortcut over Steam Link / Remote Play) opened in a window, and
 * someone had to press Ctrl-Cmd-F at the Mac every launch; Steam on macOS passes launch arguments but no environment
 * ("OS Error 260"), and the games that had a variable used ten different names.
 *
 * Asked, in this order (the first that says something wins):
 *   1. the process's arguments: --fullscreen or --windowed (the last of them counts): Steam launch options,
 *      `open -a <App> --args --fullscreen`, a Dock alias;
 *   2. the environment: MNG_FULLSCREEN = 1 / on / yes, or 0 / off / no;
 *   3. the setting file fullscreen.txt in the game's data folder (next to controls.txt): on / off.
 * Nothing said: the window as before. An unknown word is not guessed (it falls through to the next).
 * The frontend asks once its window is on screen and enters full screen as the menu's Ctrl-Cmd-F does. */
#pragma once
#include <ctype.h>
#include <string.h>

/* 1 full screen, 0 a window, -1 a word this does not know (or none) */
static inline int mng_fullscreen_word(const char *word) {
    if (!word) return -1;
    while (*word && isspace((unsigned char)*word)) word++;
    char w[16]; size_t n = 0;
    while (word[n] && !isspace((unsigned char)word[n]) && n + 1 < sizeof w) { w[n] = (char)tolower((unsigned char)word[n]); n++; }
    w[n] = 0;
    if (!strcmp(w, "1") || !strcmp(w, "on") || !strcmp(w, "yes") || !strcmp(w, "fullscreen")) return 1;
    if (!strcmp(w, "0") || !strcmp(w, "off") || !strcmp(w, "no") || !strcmp(w, "window") || !strcmp(w, "windowed")) return 0;
    return -1;
}

/* argc / argv: the process's own arguments (argv[0] included or not: only the two flags are looked at); env: the value
   of MNG_FULLSCREEN or NULL; file: fullscreen.txt's word or NULL. *from names what decided ("" when nothing did). */
static inline int mng_fullscreen_requested(int argc, const char *const *argv, const char *env, const char *file, const char **from) {
    int v = -1;
    for (int i = 0; i < argc; i++) {
        if (!argv[i]) continue;
        if (!strcmp(argv[i], "--fullscreen")) v = 1;
        else if (!strcmp(argv[i], "--windowed")) v = 0;
    }
    if (v >= 0) { if (from) *from = "argument"; return v; }
    if ((v = mng_fullscreen_word(env)) >= 0) { if (from) *from = "MNG_FULLSCREEN"; return v; }
    if ((v = mng_fullscreen_word(file)) >= 0) { if (from) *from = "fullscreen.txt"; return v; }
    if (from) *from = "";
    return -1;
}
