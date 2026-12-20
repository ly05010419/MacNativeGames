#pragma once
#include "dm.h"
typedef struct {const char *name;void *fn;const char *why;} hle_force_ent;
#if defined(GAME_PSV)
#define HLE_FORCE(mangled,reason,ret,cname,...) static ret cname(__VA_ARGS__); __attribute__((used,section("__DATA,psvgfx"))) static const hle_force_ent ent_##cname={mangled,(void *)cname,reason}; static ret cname(__VA_ARGS__)
#else
#define HLE_FORCE(mangled,reason,ret,cname,...) static ret cname(__VA_ARGS__); __attribute__((used,section("__DATA,totkgfx"))) static const hle_force_ent ent_##cname={mangled,(void *)cname,reason}; static ret cname(__VA_ARGS__)
#endif
