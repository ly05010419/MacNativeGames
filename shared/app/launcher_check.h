/* --check for the launchers that show a window of their own before the game (app/launcher.m of Astral Chain, Bayonetta 3, Metroid
   Dread, Octopath Traveler 0, Pokémon Legends: Arceus, Pokémon Violet, Unicorn Overlord and Xenoblade Chronicles 3); the
   launchers written in C have it in app_launcher.h (launcher_check_asked).

   macOS reads the whole of a new app when the first program in it is started: 121 s for 13 GB, with nothing on the screen
   (2026-12-23). So packaging starts the app's launcher once with --check (tools/first_start.py), and the player's first
   start does not wait. It only looks that the game is there: no window, nothing written, the game not started; so it is the
   first thing main does. Any other words stay the app's own, as they were (-fps 60 is how macOS gives a program one of its
   settings). */
#ifndef MNG_LAUNCHER_CHECK_H
#define MNG_LAUNCHER_CHECK_H
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static inline int launcher_only_checks(int argc, char **argv) { return argc == 2 && !strcmp(argv[1], "--check"); }

/* What main returns then. program: the one the launcher starts, NULL when the app does not say where its game is. */
static inline int launcher_check(const char *program) {
    if (program && !access(program, X_OK)) { puts("ok: the game is there; it was not started"); return 0; }
    fprintf(stderr, "the game is not there: %s\n", program ? program : "the app does not name its folder");
    return 1;
}
#endif
