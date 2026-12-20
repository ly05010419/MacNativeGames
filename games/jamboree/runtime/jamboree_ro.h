/* The shared loader and permissions used by this SDK's dynamically loaded games. */
#pragma once
#include <stdint.h>
void *runtime_ro_override(const char *name);
void *runtime_ro_symbol(const char *name);
int runtime_ro_code_pc(uint64_t pc);
int runtime_ro_module_offset(uint64_t pc,const char **name,uint64_t *off);
uint64_t runtime_ro_permission(uint64_t address,uint64_t size,unsigned permission);
uint64_t runtime_ro_lock_permission(uint64_t address,uint64_t size,unsigned mask,unsigned attribute);
int runtime_ro_query(uint64_t address,uint64_t *base,uint64_t *size,unsigned *state,unsigned *permission,unsigned *attribute);
extern const char *runtime_rewritten_dir;   /* loader.c: the rewritten-module folder (argv[1]) */
