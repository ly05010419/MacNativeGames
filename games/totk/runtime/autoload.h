/* TOTK_AUTOLOAD=1 (desktop launcher, user test sessions): load the newest save -- the first entry of the title's load
   list, the one "继续" loads -- without the user pressing through the title. See runtime/autoload.c. */
#pragma once

int runtime_save_opened(void);   /* 1 once the game has opened a slot's progress.sav: a save was loaded, or a new game saved. 0 at the title a start shows */
void runtime_autoload_save_file_opened(const char *path);   /* fs_host.c: a host (save) file was opened */
void runtime_autoload_user_input(void);                     /* input.c: the user pressed a key or controller button */
void runtime_input_key_synthetic(unsigned code, int down);  /* input.c: a key press that is not the user's */
int runtime_autoload_marker(const char *path);             /* app/launcher.m: one load of the newest save after a restart */
