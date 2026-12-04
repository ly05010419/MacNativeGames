/* Persistent, opt-in spatial audio. The running graph changes only at restart. */
#pragma once
#include "runtime.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static inline int spatial_audio_choice(void) {
    const char *override = getenv("TOTK_SPATIAL_OVERRIDE");
    if (override) return !strcmp(override, "1");
    char word[16];
    if (!runtime_setting_word("spatial-audio.txt", word, sizeof word)) return 0;
    char *end;
    long value = strtol(word, &end, 10);
    if (end == word) return 0;
    while (isspace((unsigned char)*end)) end++;
    return !*end && value == 1;
}
