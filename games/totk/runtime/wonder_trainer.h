/* runtime/wonder_trainer.c */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[64], group[32], note[200];
    int has_value, is_float, on, refused;
    double value, min, max;
} wonder_cheat_t;

int wonder_trainer_load(void);                       /* the number of cheats; 0: no file */
const wonder_cheat_t *wonder_trainer_cheat(int i);
/* NULL: done; else why not. main_base / size: the game's main module. */
const char *wonder_trainer_set(int i, int on, uint8_t *main_base, size_t size);
void wonder_trainer_value(int i, double value);
uint8_t *runtime_main_module(size_t *size);          /* loader.c */
