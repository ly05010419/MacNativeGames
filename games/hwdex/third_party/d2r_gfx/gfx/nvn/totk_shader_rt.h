// TOTK runtime shader translation (totk_shader_rt.m).
#pragma once
#ifdef __OBJC__
#import <Foundation/Foundation.h>
#include <stdint.h>
#include <string.h>
NSString *totk_rt_dir(void);
// A file of the translation cache by name, as games/totk's: the cache folder, or the seed inside the signed app for the
// files it brings (read in place, never copied; totk_shader_seed.h totk_seed_sealed). totk_rt_list: every file name of
// both, sorted.
NSString *totk_rt_file(NSString *name);
NSArray<NSString *> *totk_rt_list(void);
// A file of totk_rt_file's: its bytes, whether it exists, its text. The seed's per-shader files may be in its image
// (<seed>.img.000 ..., totk_seed_image.h) rather than its folder; these read either. nil / 0 when there is no such file.
NSData *totk_rt_read(NSString *path);
int totk_rt_exists(NSString *path);
NSString *totk_rt_text(NSString *path);
// Returns the variant name whose <dir>/<variant>_b.{metal,json} match the answers, translating when needed.
// stage: NVN shader stage (0 vertex, 1 fragment, 5 compute). answers: {"tex","img","attr","fout"} dictionaries.
// The variants of a shader already in the translation cache (or the seed), without translating anything; empty when none.
NSArray<NSString *> *totk_rt_known_variants(NSString *shader);
NSString *totk_rt_portable_variant(NSString *name);   // "<variant>_b" as another player's build names it (pipeline contributions)
int totk_rt_contrib_on(void);                       // a contribution file is kept (TOTK_SHADER_CONTRIB set, seed on)
void totk_rt_contrib_line(NSString *line);           // one row into the contribution file (totk_shader_contrib.h)
// may_defer (Mac, async shaders): queue the translation in the background and return nil; totk_rt_completed() moves when
// it is recorded. Without may_defer a queued job is taken back and translated now, and a running one is waited for.
NSString *totk_rt_variant(NSString *shader, int stage, const uint8_t *control, const uint8_t *code, NSDictionary *answers, NSArray *local, int may_defer);   // nil on iOS when the variant is not translated yet (request recorded)
#endif
#include <stdint.h>
#include <string.h>
/* Variants new to the translation cache this run, the variants in the cache (-1 until counted in the background) and
   the CLOCK_UPTIME_RAW time of the last new one (0: none yet). Any pointer may be NULL. */
/* TOTK_SHADER_ASYNC: background translations finished so far (0 otherwise); a missing variant is worth asking for
   again once this has moved. */
uint64_t totk_rt_completed(void);
int totk_rt_async_on(void);   // background translation is on (Mac; TOTK_SHADER_ASYNC, default on for Odyssey)
void totk_rt_counts(uint64_t *fresh, int64_t *total, uint64_t *last_new_ns);
