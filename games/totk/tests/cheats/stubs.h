/* The 金手指 page's runtime calls (runtime/cheats.c) for the probes that build the settings panel without the cheat
   engine: no cheat file, nothing to switch. tests/settings_panel_probe.m has its own fakes that list four cheats. */
#pragma once
#include <stddef.h>
#include <stdio.h>
int runtime_cheats_ready(void) { return 0; }
int runtime_cheats_code_ok(void) { return 0; }
int runtime_cheats_count(void) { return 0; }
const char *runtime_cheats_name(int i) { (void)i; return ""; }
int runtime_cheats_state(int i) { (void)i; return 0; }
void runtime_cheats_problem(int i, char *out, size_t n) { (void)i; if (n) out[0] = 0; }
int runtime_cheats_set(int i, int on) { (void)i; (void)on; return 0; }
int runtime_cheats_reload(void) { return 0; }
int runtime_cheats_path(char *out, size_t n, const char *suffix) { (void)suffix; if (n) out[0] = 0; return 0; }
int runtime_cheats_dir(char *out, size_t n) { if (n) out[0] = 0; return 0; }
const char *runtime_cheats_build_id(void) { return ""; }
const char *runtime_cheats_name_zh(int i) { (void)i; return NULL; }
