// TOTK: what a player's game adds to the shared shader list (docs/shader-list.md).
// The prepared seed holds every variant the list names, so a variant the Mac has to translate while playing, or that an
#if defined(GAME_MVDK) || defined(GAME_WONDER)
// iPhone / iPad misses, is one the list does not have yet. With a seed that has every shader's default variant
// (all_default), only states those variants do not serve are written (totk_shader_rt.m contrib_wanted): the list keeps
// non-default variants. Render pipelines the game builds in play that the app's warm-up lists lack are written too
// (nvn_mtl.m pso_contribute; user 2026-10-22), their shaders named as a build names them (totk_contrib_listed_name).
// Each row is written once to the player's contribution file (TOTK_SHADER_CONTRIB, set by app/launcher.m and
// ios/Sources/main.m; unset in development runs, which then write nothing) as a shader-list V, R or B row: shader keys,
// bind states and pipeline descriptors, no game data. Once the file holds TOTK_CONTRIB_STEP new rows, the
// Mac launcher asks once, before the game starts, whether to contribute them automatically over HTTPS
// (totk_contrib_upload.h; a switch in Settings changes it later); games/totk/scripts/collect_shaders.py --inbox merges what
// arrives. Header-only: the runtime and the Mac launcher share it.
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
// iPhone / iPad misses, is one the list does not have yet. Such a variant is written once to the player's contribution
// file (TOTK_SHADER_CONTRIB, set by the game's launcher; unset in development runs, which then write nothing) as a
// shader-list V row: the shader key and the bind state, no game data. Render and compute pipelines the game builds in play
// that the app's warm-up lists lack go in too, as R and C rows, their shaders named as a build names them
// (totk_contrib_listed_name; nvn_mtl.m pso_contribute, as games/totk's: user 2026-12-09 "必须和 塞尔达 统一"). The settings
// panel's switch "Contribute shaders automatically" sends them over HTTPS while playing (totk_contrib_upload.h; this
// game's plain C launcher asks no question); games/totk/scripts/collect_shaders.py --inbox merges what arrives.
// Header-only: the runtime and the Mac launcher share it.
// A row is a whole line, kind and all, as in games/totk's: this copy kept rows without their kind ("V\t" cut off) until
// 2026-12-09, so the upload sent them so, the inbox refused every one ("unknown row kind") and none left the file
// (tests/test_shader_contrib.py test_every_copy_sends_rows_the_inbox_takes).
#else
#if defined(GAME_XC3)
// iPhone / iPad misses, is one the list does not have yet. With a seed that has every shader's default variant
// (all_default), only states those variants do not serve are written (totk_shader_rt.m contrib_wanted): the list keeps
// non-default variants. Render pipelines the game builds in play that the app's warm-up lists lack are written too
// (nvn_mtl.m pso_contribute; user 2026-10-22), their shaders named as a build names them (totk_contrib_listed_name).
// Each row is written once to the player's contribution file (TOTK_SHADER_CONTRIB, set by app/launcher.m and
// ios/Sources/main.m; unset in development runs, which then write nothing) as a shader-list V, R or B row: shader keys,
// bind states and pipeline descriptors, no game data. Contributions reach the
// shared lists only through the shader inbox (totk_contrib_upload.h, collected with
// games/totk/scripts/collect_shaders.py --inbox; the GitHub issue route ended 2026-11-12). This game does not
// upload yet, so its file stays where it is. Header-only: the runtime and the Mac launcher share it.
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
// iPhone / iPad misses, is one the list does not have yet. With a seed that has every shader's default variant
// (all_default), only states those variants do not serve are written (totk_shader_rt.m contrib_wanted): the list keeps
// non-default variants. Render pipelines the game builds in play that the app's warm-up lists lack are written too
// (nvn_mtl.m pso_contribute; user 2026-10-22), their shaders named as a build names them (totk_contrib_listed_name).
// Each row is written once to the player's contribution file (TOTK_SHADER_CONTRIB, set by app/launcher.m and
// ios/Sources/main.m; unset in development runs, which then write nothing) as a shader-list V, R or B row: shader keys,
// bind states and pipeline descriptors, no game data. Once the file holds TOTK_CONTRIB_STEP new rows, the
// Mac launcher asks once, before the game starts, whether to contribute them automatically over HTTPS
// (totk_contrib_upload.h; a switch in Settings changes it later); games/totk/scripts/collect_shaders.py --inbox merges what
// arrives. Header-only: the runtime and the Mac launcher share it.
#else
#if defined(GAME_ALC)
// iPhone / iPad misses, is one the list does not have yet. With a seed that has every shader's default variant
// (all_default), only states those variants do not serve are written (totk_shader_rt.m contrib_wanted): the list keeps
// non-default variants. Render pipelines the game builds in play that the app's warm-up lists lack are written too
// (nvn_mtl.m pso_contribute; user 2026-10-22), their shaders named as a build names them (totk_contrib_listed_name).
// Each row is written once to the player's contribution file (TOTK_SHADER_CONTRIB, set by app/launcher.m and
// ios/Sources/main.m; unset in development runs, which then write nothing) as a shader-list V, R or B row: shader keys,
// bind states and pipeline descriptors, no game data. Contributions reach the
// shared lists only through the shader inbox (totk_contrib_upload.h, collected with
// games/totk/scripts/collect_shaders.py --inbox; the GitHub issue route ended 2026-11-12). This game does not
// upload yet, so its file stays where it is. Header-only: the runtime and the Mac launcher share it.
#else
// iPhone / iPad misses, is one the list does not have yet. Such a variant is written once to the player's contribution
#if defined(GAME_ACNH)
// file (TOTK_SHADER_CONTRIB, set by the game's launcher; unset in development runs, which then write nothing) as a
// shader-list V row: the shader key and the bind state, no game data. Render and compute pipelines the game builds in play
// that the app's warm-up lists lack go in too, as R and C rows, their shaders named as a build names them
// (totk_contrib_listed_name; nvn_mtl.m pso_contribute, as games/totk's: user 2026-12-09 "必须和 塞尔达 统一"). The settings
// panel's switch "Contribute shaders automatically" sends them over HTTPS while playing (totk_contrib_upload.h; this
// game's plain C launcher asks no question); games/totk/scripts/collect_shaders.py --inbox merges what arrives.
// Header-only: the runtime and the Mac launcher share it.
// A row is a whole line, kind and all, as in games/totk's: this copy kept rows without their kind ("V\t" cut off) until
// 2026-12-09, so the upload sent them so, the inbox refused every one ("unknown row kind") and none left the file
// (tests/test_shader_contrib.py test_every_copy_sends_rows_the_inbox_takes).
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
// file (TOTK_SHADER_CONTRIB, set by the game's launcher; unset in development runs, which then write nothing) as a
// shader-list V row: the shader key and the bind state, no game data. Render and compute pipelines the game builds in play
// that the app's warm-up lists lack go in too, as R and C rows, their shaders named as a build names them
// (totk_contrib_listed_name; nvn_mtl.m pso_contribute, as games/totk's: user 2026-12-09 "必须和 塞尔达 统一"). The settings
// panel's switch "Contribute shaders automatically" sends them over HTTPS while playing (totk_contrib_upload.h; this
// game's plain C launcher asks no question); games/totk/scripts/collect_shaders.py --inbox merges what arrives.
// Header-only: the runtime and the Mac launcher share it.
// A row is a whole line, kind and all, as in games/totk's: this copy kept rows without their kind ("V\t" cut off) until
// 2026-12-09, so the upload sent them so, the inbox refused every one ("unknown row kind") and none left the file
// (tests/test_shader_contrib.py test_every_copy_sends_rows_the_inbox_takes).
#else
// file (TOTK_SHADER_CONTRIB, set by app/launcher.m and ios/Sources/main.m; unset in development runs, which then write
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
// nothing) as a shader-list V row: the shader key and the bind state, no game data.
// DAVE currently records locally only; no upload or contribution prompt is installed by its launcher.
#else
// nothing) as a shader-list V row: the shader key and the bind state, no game data. Contributions reach the
// shared lists only through the shader inbox (totk_contrib_upload.h, collected with
// games/totk/scripts/collect_shaders.py --inbox; the GitHub issue route ended 2026-11-12). This game does not
// upload yet, so its file stays where it is. Header-only: the runtime and the Mac launcher share it.
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#pragma once
#import <Foundation/Foundation.h>
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#include <CommonCrypto/CommonDigest.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <CommonCrypto/CommonDigest.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#else
#if defined(GAME_XC3)
#include <CommonCrypto/CommonDigest.h>
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#include <CommonCrypto/CommonDigest.h>
#else
#if defined(GAME_ALC)
#include <CommonCrypto/CommonDigest.h>
#else
#if defined(GAME_ACNH)
#include <CommonCrypto/CommonDigest.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include <CommonCrypto/CommonDigest.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#endif
#endif
#endif
#endif
#endif
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(GAME_MVDK)
#ifndef TOTK_CONTRIB_STEP
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
/* This game's own shader list, games/mvdk/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-mvdk.txt"
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"   // the star button (launcher, settings panel): the page, where the player stars it
#elif defined(GAME_WONDER)
#ifndef TOTK_CONTRIB_STEP
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
/* This game's own shader list, games/wonder/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-wonder.txt"
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"   // the star button (launcher, settings panel): the page, where the player stars it
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#define TOTK_CONTRIB_STEP 500
/* This game's own shader list, games/odyssey/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-odyssey.txt"
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"
#else
#if defined(GAME_XC3)
#ifndef TOTK_CONTRIB_STEP
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"   // the star button (launcher, settings panel): the page, where the player stars it
#elif defined(GAME_SSBU)
#ifndef TOTK_CONTRIB_STEP   /* runtime/game_version.h keeps Breath of the Wild's at 500 */
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
/* This game's own shader list, games/ssbu/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-ssbu.txt"
#elif defined(GAME_TMNT)
#ifndef TOTK_CONTRIB_STEP   /* runtime/game_version.h keeps Breath of the Wild's at 500 */
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
/* This game's own shader list, games/tmnt/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-tmnt.txt"
#else
#if defined(GAME_ALC)
#ifndef TOTK_CONTRIB_STEP
#define TOTK_CONTRIB_STEP 100   // rows of both kinds (user 2026-10-22; 500 shaders only before)
#endif
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"   // the star button (launcher, settings panel): the page, where the player stars it
#else
#define TOTK_CONTRIB_STEP 500
#if defined(GAME_ACNH)
/* This game's own shader list, games/odyssey/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-odyssey.txt"
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* This game's own shader list, games/odyssey/assets/shader_list.tsv (user 2026-10-28: every game its own list, never mixed
   into Tears of the Kingdom's): a contribution file named after it, uploaded under
   the game's inbox id (GAME_INBOX_ID, totk_contrib_upload.h). */
#define GAME_CONTRIB_FILE "shader-list-contribution-odyssey.txt"
#define TOTK_REPO_URL "https://github.com/ly05010419/MacNativeGames"
#endif
#endif
#endif
#endif
#endif
#endif

#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (one such session wrote 1,670 false rows and set off the reminder). */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (games/totk: one such session wrote 1,670 false rows). */
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (one such session wrote 1,670 false rows and set off the reminder). */
#else
#if defined(GAME_ALC)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (one such session wrote 1,670 false rows and set off the reminder). */
#else
#if defined(GAME_ACNH)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (games/totk: one such session wrote 1,670 false rows). */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Nothing is written without the seed (TOTK_SHADER_SEED=off, a test of a first run): every variant is translated in play
   then, so each would look new to the list (games/totk: one such session wrote 1,670 false rows). */
#endif
#endif
#endif
#endif
#endif
#endif
static inline NSString *totk_contrib_path(void) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
#if defined(GAME_ALC)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
#if defined(GAME_ACNH)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    const char *e = getenv("TOTK_SHADER_CONTRIB"), *seed = getenv("TOTK_SHADER_SEED");
    if (seed && !strcmp(seed, "off")) return nil;
#else
    const char *e = getenv("TOTK_SHADER_CONTRIB");
#endif
#endif
#endif
#endif
#endif
#endif
    return e && *e ? @(e) : nil;
}

#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* A row of the file, a whole line (shader-list rows): what is counted, sent and moved to the done file. */
/* C (compute) pipelines since 2026-11-30 (games/totk 68c61df4): none was contributed before. */
static inline BOOL totk_contrib_is_row(NSString *line) {
    return [line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"] || [line hasPrefix:@"T\t"]
        || [line hasPrefix:@"C\t"];
}
/* The rows already in the file, whole lines: "V\t<shader>\t<deps>" per shader and bind state, "R\t<pipeline key>" and
   "B\t<pipeline key>\t<vertex>\t<fragment>" per render pipeline (shader_list.py rows). */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* A row of the file, a whole line (shader_list.py rows): "V\t<shader>\t<deps>" per shader and bind state,
   "R\t<pipeline key>" per render pipeline, "C\t<variant>" per compute pipeline; B, T and M rows as games/totk writes
   them (this game writes none). What is counted, sent and moved to the done file. */
static inline BOOL totk_contrib_is_row(NSString *line) {
    return [line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"] || [line hasPrefix:@"T\t"]
        || [line hasPrefix:@"M\t"] || [line hasPrefix:@"C\t"];
}
/* The rows in the file, whole lines. */
#else
#if defined(GAME_XC3)
/* The rows already in the file, whole lines: "V\t<shader>\t<deps>" per shader and bind state, "R\t<pipeline key>" and
   "B\t<pipeline key>\t<vertex>\t<fragment>" per render pipeline (shader_list.py rows). */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* A row of the file, a whole line (shader-list rows): what is counted, sent and moved to the done file. */
/* C (compute) pipelines since 2026-11-30 (games/totk 68c61df4): none was contributed before. */
static inline BOOL totk_contrib_is_row(NSString *line) {
    return [line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"] || [line hasPrefix:@"T\t"]
        || [line hasPrefix:@"C\t"];
}
/* The rows already in the file, whole lines: "V\t<shader>\t<deps>" per shader and bind state, "R\t<pipeline key>" and
   "B\t<pipeline key>\t<vertex>\t<fragment>" per render pipeline (shader_list.py rows). */
#else
#if defined(GAME_ALC)
/* The rows already in the file, whole lines: "V\t<shader>\t<deps>" per shader and bind state, "R\t<pipeline key>" and
   "B\t<pipeline key>\t<vertex>\t<fragment>" per render pipeline (shader_list.py rows). */
#else
#if defined(GAME_ACNH)
/* A row of the file, a whole line (shader_list.py rows): "V\t<shader>\t<deps>" per shader and bind state,
   "R\t<pipeline key>" per render pipeline, "C\t<variant>" per compute pipeline; B, T and M rows as games/totk writes
   them (this game writes none). What is counted, sent and moved to the done file. */
static inline BOOL totk_contrib_is_row(NSString *line) {
    return [line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"] || [line hasPrefix:@"T\t"]
        || [line hasPrefix:@"M\t"] || [line hasPrefix:@"C\t"];
}
/* The rows in the file, whole lines. */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* A row of the file, a whole line (shader_list.py rows): "V\t<shader>\t<deps>" per shader and bind state,
   "R\t<pipeline key>" per render pipeline, "C\t<variant>" per compute pipeline; B, T and M rows as games/totk writes
   them (this game writes none). What is counted, sent and moved to the done file. */
static inline BOOL totk_contrib_is_row(NSString *line) {
    return [line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"] || [line hasPrefix:@"T\t"]
        || [line hasPrefix:@"M\t"] || [line hasPrefix:@"C\t"];
}
/* The rows in the file, whole lines. */
#else
/* The rows already in the file: "<shader>\t<deps>", one per shader and bind state. */
#endif
#endif
#endif
#endif
#endif
#endif
static inline NSMutableSet<NSString *> *totk_contrib_read(NSString *path) {
    NSMutableSet *rows = [NSMutableSet set];
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        if (totk_contrib_is_row(line)) [rows addObject:line];
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        if (totk_contrib_is_row(line)) [rows addObject:line];
#else
#if defined(GAME_XC3)
        if ([line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"]) [rows addObject:line];
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        if (totk_contrib_is_row(line)) [rows addObject:line];
#else
#if defined(GAME_ALC)
        if ([line hasPrefix:@"V\t"] || [line hasPrefix:@"R\t"] || [line hasPrefix:@"B\t"]) [rows addObject:line];
#else
#if defined(GAME_ACNH)
        if (totk_contrib_is_row(line)) [rows addObject:line];
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        if (totk_contrib_is_row(line)) [rows addObject:line];
#else
        if ([line hasPrefix:@"V\t"]) [rows addObject:[line substringFromIndex:2]];
#endif
#endif
#endif
#endif
#endif
#endif
    return rows;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
}

/* A hidden file beside the contribution file, .<name>.<ext> (the shader inbox port, 2026-11-10): "done" holds the rows the
   inbox took (never written or sent again), "upload" the player's choice, "install" a random id. */
static inline NSString *totk_contrib_side(NSString *path, NSString *ext) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.%@", path.lastPathComponent, ext]];
}
/* The game a contribution file belongs to: its line "# Inbox game: <id>" (the shader inbox's id for the game, GAME_INBOX_ID),
   or nil. Every game's shaders stay apart from writing to sending (user 2026-11-12: "每个游戏的着色器都独立"): the launcher
   claims the file before the game starts (totk_contrib_upload.h totk_inbox_claim) and gives the game the id in
   TOTK_CONTRIB_GAME_ID; the game writes only to a file of its own id (totk_contrib_writable) and the upload sends only such a
   file (totk_inbox_send). Before, a file could hold several games' rows and the app that sent it named its own game for all
   of them (2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines; 2026-11-12: 464 Pokopia rows came
   as Breath of the Wild's, the two games sharing one file). */
#define TOTK_CONTRIB_OWNER "# Inbox game: "
static inline NSString *totk_contrib_owner(NSString *path) {
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@TOTK_CONTRIB_OWNER]) return [line substringFromIndex:strlen(TOTK_CONTRIB_OWNER)];
    return nil;
}
/* This game's id as the launcher's claim gave it (TOTK_CONTRIB_GAME_ID), or nil (a development run: no check). */
static inline NSString *totk_contrib_writer_id(void) {
    const char *id = getenv("TOTK_CONTRIB_GAME_ID");
    return id && *id && !strchr(id, '\n') ? @(id) : nil;
}
/* Whether this game may write to the file: it is this game's, or not there yet (the first row names the game). */
static inline BOOL totk_contrib_writable(NSString *path) {
    NSString *id = totk_contrib_writer_id();
    if (!id || !path) return YES;
    NSString *found = [NSFileManager.defaultManager fileExistsAtPath:path] ? totk_contrib_owner(path) : id;
    if ([found isEqualToString:id]) return YES;
    fprintf(stderr, "[shader-contrib] %s is %s, not %s's: nothing is written to it\n", path.UTF8String,
            found.length ? [NSString stringWithFormat:@"%@'s", found].UTF8String : "no game's", id.UTF8String);
    return NO;
}

/* The file opened with these flags and locked (flock, exclusive), or -1. totk_contrib_retire replaces the file by a rename,
   so a descriptor opened before it names the old one: then the file is opened again. */
static inline int totk_contrib_lock(NSString *path, int flags) {
    for (int tries = 0; tries < 8; tries++) {
        int fd = open(path.fileSystemRepresentation, flags | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        struct stat held, now;
        if (flock(fd, LOCK_EX) == 0 && fstat(fd, &held) == 0 && stat(path.fileSystemRepresentation, &now) == 0 &&
            held.st_ino == now.st_ino && held.st_dev == now.st_dev) return fd;
        close(fd);
    }
    return -1;
}
/* Moves these rows from the file to its done file, under the file's lock: header lines and every other row stay, in
   order; the file is replaced by a rename. Returns how many moved; 0 when the done file could not be written. */
static inline NSUInteger totk_contrib_retire(NSString *path, NSSet<NSString *> *rows) {
    if (!path || !rows.count) return 0;
    int fd = totk_contrib_lock(path, O_RDONLY);
    if (fd < 0) return 0;
    NSMutableData *data = [NSMutableData data]; char buf[1 << 16]; ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) [data appendBytes:buf length:(NSUInteger)n];
    NSString *text = n < 0 ? nil : [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    NSMutableString *kept = [NSMutableString string], *moved = [NSMutableString string];
    NSMutableSet *seen = [NSMutableSet set];
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (i + 1 == lines.count && !line.length) break;   // after the last newline
        if (!totk_contrib_is_row(line) || ![rows containsObject:line]) { [kept appendFormat:@"%@\n", line]; continue; }
        if (![seen containsObject:line]) { [seen addObject:line]; [moved appendFormat:@"%@\n", line]; }
    }
    NSUInteger count = seen.count;
    if (count) {
        NSString *done = totk_contrib_side(path, @"done"), *tmp = totk_contrib_side(path, @"tmp");
        FILE *f = fopen(done.fileSystemRepresentation, "a");
        BOOL wrote = f && fputs(moved.UTF8String, f) >= 0;
        if (f && fclose(f)) wrote = NO;
        if (!wrote) count = 0;
        else if (![kept writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil] ||
                 rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation)) unlink(tmp.fileSystemRepresentation);
    }
    close(fd);
    return count;
}

/* Where the last reminder's row count (or "never") is kept: a hidden file beside the contribution file,
   .<name>.reminded, so a player's folder shows only the files to send (the project folder's shader-list-contribution/). */
static inline NSString *totk_contrib_state(NSString *path) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.reminded", path.lastPathComponent]];
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
}

/* A hidden file beside the contribution file, .<name>.<ext> (the shader inbox port, 2026-11-10): "done" holds the rows the
   inbox took (never written or sent again), "upload" the player's choice, "install" a random id. */
static inline NSString *totk_contrib_side(NSString *path, NSString *ext) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.%@", path.lastPathComponent, ext]];
}
/* The older reminder's state, "never" after "Don't remind me again" (games/totk's totk_shader_contrib.h): the shader
   inbox's question reads it (totk_contrib_upload.h totk_inbox_should_ask). This game never had that reminder, so the
   file is absent and nothing changes; without the function the upload header did not compile here (9e212f52). */
static inline NSString *totk_contrib_state(NSString *path) { return totk_contrib_side(path, @"reminded"); }
/* The game a contribution file belongs to: its line "# Inbox game: <id>" (the shader inbox's id for the game, GAME_INBOX_ID),
   or nil. Every game's shaders stay apart from writing to sending (user 2026-11-12: "每个游戏的着色器都独立"): the launcher
   claims the file before the game starts (totk_contrib_upload.h totk_inbox_claim) and gives the game the id in
   TOTK_CONTRIB_GAME_ID; the game writes only to a file of its own id (totk_contrib_writable) and the upload sends only such a
   file (totk_inbox_send). Before, a file could hold several games' rows and the app that sent it named its own game for all
   of them (2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines; 2026-11-12: 464 Pokopia rows came
   as Breath of the Wild's, the two games sharing one file). */
#define TOTK_CONTRIB_OWNER "# Inbox game: "
static inline NSString *totk_contrib_owner(NSString *path) {
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@TOTK_CONTRIB_OWNER]) return [line substringFromIndex:strlen(TOTK_CONTRIB_OWNER)];
    return nil;
}
/* This game's id as the launcher's claim gave it (TOTK_CONTRIB_GAME_ID), or nil (a development run: no check). */
static inline NSString *totk_contrib_writer_id(void) {
    const char *id = getenv("TOTK_CONTRIB_GAME_ID");
    return id && *id && !strchr(id, '\n') ? @(id) : nil;
}
/* Whether this game may write to the file: it is this game's, or not there yet (the first row names the game). */
static inline BOOL totk_contrib_writable(NSString *path) {
    NSString *id = totk_contrib_writer_id();
    if (!id || !path) return YES;
    NSString *found = [NSFileManager.defaultManager fileExistsAtPath:path] ? totk_contrib_owner(path) : id;
    if ([found isEqualToString:id]) return YES;
    fprintf(stderr, "[shader-contrib] %s is %s, not %s's: nothing is written to it\n", path.UTF8String,
            found.length ? [NSString stringWithFormat:@"%@'s", found].UTF8String : "no game's", id.UTF8String);
    return NO;
}

/* The file opened with these flags and locked (flock, exclusive), or -1. totk_contrib_retire replaces the file by a rename,
   so a descriptor opened before it names the old one: then the file is opened again. */
static inline int totk_contrib_lock(NSString *path, int flags) {
    for (int tries = 0; tries < 8; tries++) {
        int fd = open(path.fileSystemRepresentation, flags | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        struct stat held, now;
        if (flock(fd, LOCK_EX) == 0 && fstat(fd, &held) == 0 && stat(path.fileSystemRepresentation, &now) == 0 &&
            held.st_ino == now.st_ino && held.st_dev == now.st_dev) return fd;
        close(fd);
    }
    return -1;
}
/* Moves these rows from the file to its done file, under the file's lock: header lines and every other row stay, in
   order; the file is replaced by a rename. Returns how many moved; 0 when the done file could not be written. */
static inline NSUInteger totk_contrib_retire(NSString *path, NSSet<NSString *> *rows) {
    if (!path || !rows.count) return 0;
    int fd = totk_contrib_lock(path, O_RDONLY);
    if (fd < 0) return 0;
    NSMutableData *data = [NSMutableData data]; char buf[1 << 16]; ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) [data appendBytes:buf length:(NSUInteger)n];
    NSString *text = n < 0 ? nil : [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    NSMutableString *kept = [NSMutableString string], *moved = [NSMutableString string];
    NSMutableSet *seen = [NSMutableSet set];
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (i + 1 == lines.count && !line.length) break;   // after the last newline
        if (!totk_contrib_is_row(line) || ![rows containsObject:line]) { [kept appendFormat:@"%@\n", line]; continue; }
        if (![seen containsObject:line]) { [seen addObject:line]; [moved appendFormat:@"%@\n", line]; }
    }
    NSUInteger count = seen.count;
    if (count) {
        NSString *done = totk_contrib_side(path, @"done"), *tmp = totk_contrib_side(path, @"tmp");
        FILE *f = fopen(done.fileSystemRepresentation, "a");
        BOOL wrote = f && fputs(moved.UTF8String, f) >= 0;
        if (f && fclose(f)) wrote = NO;
        if (!wrote) count = 0;
        else if (![kept writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil] ||
                 rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation)) unlink(tmp.fileSystemRepresentation);
    }
    close(fd);
    return count;
}

#else
#if defined(GAME_XC3)
}

/* Where the last reminder's row count (or "never") is kept: a hidden file beside the contribution file,
   .<name>.reminded, so a player's folder shows only the files to send (the project folder's shader-list-contribution/). */
static inline NSString *totk_contrib_state(NSString *path) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.reminded", path.lastPathComponent]];
}
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
}

/* A hidden file beside the contribution file, .<name>.<ext> (the shader inbox port, 2026-11-10): "done" holds the rows the
   inbox took (never written or sent again), "upload" the player's choice, "install" a random id. */
static inline NSString *totk_contrib_side(NSString *path, NSString *ext) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.%@", path.lastPathComponent, ext]];
}
/* The game a contribution file belongs to: its line "# Inbox game: <id>" (the shader inbox's id for the game, GAME_INBOX_ID),
   or nil. Every game's shaders stay apart from writing to sending (user 2026-11-12: "每个游戏的着色器都独立"): the launcher
   claims the file before the game starts (totk_contrib_upload.h totk_inbox_claim) and gives the game the id in
   TOTK_CONTRIB_GAME_ID; the game writes only to a file of its own id (totk_contrib_writable) and the upload sends only such a
   file (totk_inbox_send). Before, a file could hold several games' rows and the app that sent it named its own game for all
   of them (2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines; 2026-11-12: 464 Pokopia rows came
   as Breath of the Wild's, the two games sharing one file). */
#define TOTK_CONTRIB_OWNER "# Inbox game: "
static inline NSString *totk_contrib_owner(NSString *path) {
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@TOTK_CONTRIB_OWNER]) return [line substringFromIndex:strlen(TOTK_CONTRIB_OWNER)];
    return nil;
}
/* This game's id as the launcher's claim gave it (TOTK_CONTRIB_GAME_ID), or nil (a development run: no check). */
static inline NSString *totk_contrib_writer_id(void) {
    const char *id = getenv("TOTK_CONTRIB_GAME_ID");
    return id && *id && !strchr(id, '\n') ? @(id) : nil;
}
/* Whether this game may write to the file: it is this game's, or not there yet (the first row names the game). */
static inline BOOL totk_contrib_writable(NSString *path) {
    NSString *id = totk_contrib_writer_id();
    if (!id || !path) return YES;
    NSString *found = [NSFileManager.defaultManager fileExistsAtPath:path] ? totk_contrib_owner(path) : id;
    if ([found isEqualToString:id]) return YES;
    fprintf(stderr, "[shader-contrib] %s is %s, not %s's: nothing is written to it\n", path.UTF8String,
            found.length ? [NSString stringWithFormat:@"%@'s", found].UTF8String : "no game's", id.UTF8String);
    return NO;
}

/* The file opened with these flags and locked (flock, exclusive), or -1. totk_contrib_retire replaces the file by a rename,
   so a descriptor opened before it names the old one: then the file is opened again. */
static inline int totk_contrib_lock(NSString *path, int flags) {
    for (int tries = 0; tries < 8; tries++) {
        int fd = open(path.fileSystemRepresentation, flags | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        struct stat held, now;
        if (flock(fd, LOCK_EX) == 0 && fstat(fd, &held) == 0 && stat(path.fileSystemRepresentation, &now) == 0 &&
            held.st_ino == now.st_ino && held.st_dev == now.st_dev) return fd;
        close(fd);
    }
    return -1;
}
/* Moves these rows from the file to its done file, under the file's lock: header lines and every other row stay, in
   order; the file is replaced by a rename. Returns how many moved; 0 when the done file could not be written. */
static inline NSUInteger totk_contrib_retire(NSString *path, NSSet<NSString *> *rows) {
    if (!path || !rows.count) return 0;
    int fd = totk_contrib_lock(path, O_RDONLY);
    if (fd < 0) return 0;
    NSMutableData *data = [NSMutableData data]; char buf[1 << 16]; ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) [data appendBytes:buf length:(NSUInteger)n];
    NSString *text = n < 0 ? nil : [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    NSMutableString *kept = [NSMutableString string], *moved = [NSMutableString string];
    NSMutableSet *seen = [NSMutableSet set];
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (i + 1 == lines.count && !line.length) break;   // after the last newline
        if (!totk_contrib_is_row(line) || ![rows containsObject:line]) { [kept appendFormat:@"%@\n", line]; continue; }
        if (![seen containsObject:line]) { [seen addObject:line]; [moved appendFormat:@"%@\n", line]; }
    }
    NSUInteger count = seen.count;
    if (count) {
        NSString *done = totk_contrib_side(path, @"done"), *tmp = totk_contrib_side(path, @"tmp");
        FILE *f = fopen(done.fileSystemRepresentation, "a");
        BOOL wrote = f && fputs(moved.UTF8String, f) >= 0;
        if (f && fclose(f)) wrote = NO;
        if (!wrote) count = 0;
        else if (![kept writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil] ||
                 rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation)) unlink(tmp.fileSystemRepresentation);
    }
    close(fd);
    return count;
}

/* Where the reminder's state is kept, <file>.reminded (this game's place for it; totk_contrib_upload.h reads the player's choice
   there). totk_contrib_upload.h called it since 9e212f52 without this copy having it, so the launcher did not build. */
static inline NSString *totk_contrib_state(NSString *path) { return [path stringByAppendingString:@".reminded"]; }
#else
#if defined(GAME_ALC)
}

/* Where the last reminder's row count (or "never") is kept: a hidden file beside the contribution file,
   .<name>.reminded, so a player's folder shows only the files to send (the project folder's shader-list-contribution/). */
static inline NSString *totk_contrib_state(NSString *path) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.reminded", path.lastPathComponent]];
}
#else
#if defined(GAME_ACNH)
}

/* A hidden file beside the contribution file, .<name>.<ext> (the shader inbox port, 2026-11-10): "done" holds the rows the
   inbox took (never written or sent again), "upload" the player's choice, "install" a random id. */
static inline NSString *totk_contrib_side(NSString *path, NSString *ext) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.%@", path.lastPathComponent, ext]];
}
/* The older reminder's state, "never" after "Don't remind me again" (games/totk's totk_shader_contrib.h): the shader
   inbox's question reads it (totk_contrib_upload.h totk_inbox_should_ask). This game never had that reminder, so the
   file is absent and nothing changes; without the function the upload header did not compile here (9e212f52). */
static inline NSString *totk_contrib_state(NSString *path) { return totk_contrib_side(path, @"reminded"); }
/* The game a contribution file belongs to: its line "# Inbox game: <id>" (the shader inbox's id for the game, GAME_INBOX_ID),
   or nil. Every game's shaders stay apart from writing to sending (user 2026-11-12: "每个游戏的着色器都独立"): the launcher
   claims the file before the game starts (totk_contrib_upload.h totk_inbox_claim) and gives the game the id in
   TOTK_CONTRIB_GAME_ID; the game writes only to a file of its own id (totk_contrib_writable) and the upload sends only such a
   file (totk_inbox_send). Before, a file could hold several games' rows and the app that sent it named its own game for all
   of them (2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines; 2026-11-12: 464 Pokopia rows came
   as Breath of the Wild's, the two games sharing one file). */
#define TOTK_CONTRIB_OWNER "# Inbox game: "
static inline NSString *totk_contrib_owner(NSString *path) {
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@TOTK_CONTRIB_OWNER]) return [line substringFromIndex:strlen(TOTK_CONTRIB_OWNER)];
    return nil;
}
/* This game's id as the launcher's claim gave it (TOTK_CONTRIB_GAME_ID), or nil (a development run: no check). */
static inline NSString *totk_contrib_writer_id(void) {
    const char *id = getenv("TOTK_CONTRIB_GAME_ID");
    return id && *id && !strchr(id, '\n') ? @(id) : nil;
}
/* Whether this game may write to the file: it is this game's, or not there yet (the first row names the game). */
static inline BOOL totk_contrib_writable(NSString *path) {
    NSString *id = totk_contrib_writer_id();
    if (!id || !path) return YES;
    NSString *found = [NSFileManager.defaultManager fileExistsAtPath:path] ? totk_contrib_owner(path) : id;
    if ([found isEqualToString:id]) return YES;
    fprintf(stderr, "[shader-contrib] %s is %s, not %s's: nothing is written to it\n", path.UTF8String,
            found.length ? [NSString stringWithFormat:@"%@'s", found].UTF8String : "no game's", id.UTF8String);
    return NO;
}

/* The file opened with these flags and locked (flock, exclusive), or -1. totk_contrib_retire replaces the file by a rename,
   so a descriptor opened before it names the old one: then the file is opened again. */
static inline int totk_contrib_lock(NSString *path, int flags) {
    for (int tries = 0; tries < 8; tries++) {
        int fd = open(path.fileSystemRepresentation, flags | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        struct stat held, now;
        if (flock(fd, LOCK_EX) == 0 && fstat(fd, &held) == 0 && stat(path.fileSystemRepresentation, &now) == 0 &&
            held.st_ino == now.st_ino && held.st_dev == now.st_dev) return fd;
        close(fd);
    }
    return -1;
}
/* Moves these rows from the file to its done file, under the file's lock: header lines and every other row stay, in
   order; the file is replaced by a rename. Returns how many moved; 0 when the done file could not be written. */
static inline NSUInteger totk_contrib_retire(NSString *path, NSSet<NSString *> *rows) {
    if (!path || !rows.count) return 0;
    int fd = totk_contrib_lock(path, O_RDONLY);
    if (fd < 0) return 0;
    NSMutableData *data = [NSMutableData data]; char buf[1 << 16]; ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) [data appendBytes:buf length:(NSUInteger)n];
    NSString *text = n < 0 ? nil : [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    NSMutableString *kept = [NSMutableString string], *moved = [NSMutableString string];
    NSMutableSet *seen = [NSMutableSet set];
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (i + 1 == lines.count && !line.length) break;   // after the last newline
        if (!totk_contrib_is_row(line) || ![rows containsObject:line]) { [kept appendFormat:@"%@\n", line]; continue; }
        if (![seen containsObject:line]) { [seen addObject:line]; [moved appendFormat:@"%@\n", line]; }
    }
    NSUInteger count = seen.count;
    if (count) {
        NSString *done = totk_contrib_side(path, @"done"), *tmp = totk_contrib_side(path, @"tmp");
        FILE *f = fopen(done.fileSystemRepresentation, "a");
        BOOL wrote = f && fputs(moved.UTF8String, f) >= 0;
        if (f && fclose(f)) wrote = NO;
        if (!wrote) count = 0;
        else if (![kept writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil] ||
                 rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation)) unlink(tmp.fileSystemRepresentation);
    }
    close(fd);
    return count;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
}

/* A hidden file beside the contribution file, .<name>.<ext> (the shader inbox port, 2026-11-10): "done" holds the rows the
   inbox took (never written or sent again), "upload" the player's choice, "install" a random id. */
static inline NSString *totk_contrib_side(NSString *path, NSString *ext) {
    return [path.stringByDeletingLastPathComponent stringByAppendingPathComponent:[NSString stringWithFormat:@".%@.%@", path.lastPathComponent, ext]];
}
/* The older reminder's state, "never" after "Don't remind me again" (games/totk's totk_shader_contrib.h): the shader
   inbox's question reads it (totk_contrib_upload.h totk_inbox_should_ask). This game never had that reminder, so the
   file is absent and nothing changes; without the function the upload header did not compile here (9e212f52). */
static inline NSString *totk_contrib_state(NSString *path) { return totk_contrib_side(path, @"reminded"); }
/* The game a contribution file belongs to: its line "# Inbox game: <id>" (the shader inbox's id for the game, GAME_INBOX_ID),
   or nil. Every game's shaders stay apart from writing to sending (user 2026-11-12: "每个游戏的着色器都独立"): the launcher
   claims the file before the game starts (totk_contrib_upload.h totk_inbox_claim) and gives the game the id in
   TOTK_CONTRIB_GAME_ID; the game writes only to a file of its own id (totk_contrib_writable) and the upload sends only such a
   file (totk_inbox_send). Before, a file could hold several games' rows and the app that sent it named its own game for all
   of them (2026-11-11: an Ocarina of Time install sent 418 Tears of the Kingdom pipelines; 2026-11-12: 464 Pokopia rows came
   as Breath of the Wild's, the two games sharing one file). */
#define TOTK_CONTRIB_OWNER "# Inbox game: "
static inline NSString *totk_contrib_owner(NSString *path) {
    NSString *text = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@TOTK_CONTRIB_OWNER]) return [line substringFromIndex:strlen(TOTK_CONTRIB_OWNER)];
    return nil;
}
/* This game's id as the launcher's claim gave it (TOTK_CONTRIB_GAME_ID), or nil (a development run: no check). */
static inline NSString *totk_contrib_writer_id(void) {
    const char *id = getenv("TOTK_CONTRIB_GAME_ID");
    return id && *id && !strchr(id, '\n') ? @(id) : nil;
}
/* Whether this game may write to the file: it is this game's, or not there yet (the first row names the game). */
static inline BOOL totk_contrib_writable(NSString *path) {
    NSString *id = totk_contrib_writer_id();
    if (!id || !path) return YES;
    NSString *found = [NSFileManager.defaultManager fileExistsAtPath:path] ? totk_contrib_owner(path) : id;
    if ([found isEqualToString:id]) return YES;
    fprintf(stderr, "[shader-contrib] %s is %s, not %s's: nothing is written to it\n", path.UTF8String,
            found.length ? [NSString stringWithFormat:@"%@'s", found].UTF8String : "no game's", id.UTF8String);
    return NO;
}

/* The file opened with these flags and locked (flock, exclusive), or -1. totk_contrib_retire replaces the file by a rename,
   so a descriptor opened before it names the old one: then the file is opened again. */
static inline int totk_contrib_lock(NSString *path, int flags) {
    for (int tries = 0; tries < 8; tries++) {
        int fd = open(path.fileSystemRepresentation, flags | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        struct stat held, now;
        if (flock(fd, LOCK_EX) == 0 && fstat(fd, &held) == 0 && stat(path.fileSystemRepresentation, &now) == 0 &&
            held.st_ino == now.st_ino && held.st_dev == now.st_dev) return fd;
        close(fd);
    }
    return -1;
}
/* Moves these rows from the file to its done file, under the file's lock: header lines and every other row stay, in
   order; the file is replaced by a rename. Returns how many moved; 0 when the done file could not be written. */
static inline NSUInteger totk_contrib_retire(NSString *path, NSSet<NSString *> *rows) {
    if (!path || !rows.count) return 0;
    int fd = totk_contrib_lock(path, O_RDONLY);
    if (fd < 0) return 0;
    NSMutableData *data = [NSMutableData data]; char buf[1 << 16]; ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) [data appendBytes:buf length:(NSUInteger)n];
    NSString *text = n < 0 ? nil : [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    NSMutableString *kept = [NSMutableString string], *moved = [NSMutableString string];
    NSMutableSet *seen = [NSMutableSet set];
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSString *line = lines[i];
        if (i + 1 == lines.count && !line.length) break;   // after the last newline
        if (!totk_contrib_is_row(line) || ![rows containsObject:line]) { [kept appendFormat:@"%@\n", line]; continue; }
        if (![seen containsObject:line]) { [seen addObject:line]; [moved appendFormat:@"%@\n", line]; }
    }
    NSUInteger count = seen.count;
    if (count) {
        NSString *done = totk_contrib_side(path, @"done"), *tmp = totk_contrib_side(path, @"tmp");
        FILE *f = fopen(done.fileSystemRepresentation, "a");
        BOOL wrote = f && fputs(moved.UTF8String, f) >= 0;
        if (f && fclose(f)) wrote = NO;
        if (!wrote) count = 0;
        else if (![kept writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil] ||
                 rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation)) unlink(tmp.fileSystemRepresentation);
    }
    close(fd);
    return count;
#endif
#endif
}

#endif
#endif
#endif
#endif
/* The reminder is due when the file holds TOTK_CONTRIB_STEP rows more than at the last one (<file>.reminded), unless the
   player chose "Don't remind me again" ("never" there). Returns the row count then, else 0. */
static inline NSUInteger totk_contrib_due(NSString *path) {
    if (!path) return 0;
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    NSString *last = [NSString stringWithContentsOfFile:[path stringByAppendingString:@".reminded"] encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_XC3)
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    NSString *last = [NSString stringWithContentsOfFile:[path stringByAppendingString:@".reminded"] encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_ALC)
    NSString *last = [NSString stringWithContentsOfFile:totk_contrib_state(path) encoding:NSUTF8StringEncoding error:nil];
#else
    NSString *last = [NSString stringWithContentsOfFile:[path stringByAppendingString:@".reminded"] encoding:NSUTF8StringEncoding error:nil];
#endif
#endif
#endif
#endif
    if ([last hasPrefix:@"never"]) return 0;
    NSUInteger rows = totk_contrib_read(path).count;
    NSUInteger at = last ? (NSUInteger)strtoull(last.UTF8String, NULL, 10) : 0;
    return rows >= at + TOTK_CONTRIB_STEP ? rows : 0;
}
static inline void totk_contrib_reminded(NSString *path, NSUInteger rows) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:totk_contrib_state(path)
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:[path stringByAppendingString:@".reminded"]
#else
#if defined(GAME_XC3)
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:totk_contrib_state(path)
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:[path stringByAppendingString:@".reminded"]
#else
#if defined(GAME_ALC)
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:totk_contrib_state(path)
#else
    [[NSString stringWithFormat:@"%lu\n", (unsigned long)rows] writeToFile:[path stringByAppendingString:@".reminded"]
#endif
#endif
#endif
#endif
                                                                 atomically:YES encoding:NSUTF8StringEncoding error:nil];
}
/* "Don't remind me again": no more reminders for this file. The game still notes the shaders. */
static inline void totk_contrib_never(NSString *path) {
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    [@"never\n" writeToFile:totk_contrib_state(path) atomically:YES encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    [@"never\n" writeToFile:[path stringByAppendingString:@".reminded"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_XC3)
    [@"never\n" writeToFile:totk_contrib_state(path) atomically:YES encoding:NSUTF8StringEncoding error:nil];
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    [@"never\n" writeToFile:[path stringByAppendingString:@".reminded"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
#else
#if defined(GAME_ALC)
    [@"never\n" writeToFile:totk_contrib_state(path) atomically:YES encoding:NSUTF8StringEncoding error:nil];
#else
    [@"never\n" writeToFile:[path stringByAppendingString:@".reminded"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
#endif
#endif
#endif
#endif
}

/* Compact JSON with keys in code-point order, as scripts/shader_list.py canonical() writes it (Python's json.dumps with
   sort_keys; NSJSONWritingSortedKeys would put "9" before "10"). Deps hold only dictionaries and strings. */
static inline void totk_contrib_json(NSMutableString *out, id value) {
    if ([value isKindOfClass:[NSDictionary class]]) {
        NSArray *keys = [[value allKeys] sortedArrayUsingComparator:^NSComparisonResult(NSString *a, NSString *b) { return [a compare:b options:NSLiteralSearch]; }];
        [out appendString:@"{"];
        for (NSUInteger i = 0; i < keys.count; i++) {
            if (i) [out appendString:@","];
            totk_contrib_json(out, keys[i]); [out appendString:@":"]; totk_contrib_json(out, value[keys[i]]);
        }
        [out appendString:@"}"];
        return;
    }
    NSString *text = [value description];
    [out appendString:@"\""];
    for (NSUInteger i = 0; i < text.length; i++) {
        unichar c = [text characterAtIndex:i];
        if (c == '"' || c == '\\') [out appendFormat:@"\\%C", c];
        else if (c < 0x20 || c > 0x7f) [out appendFormat:@"\\u%04x", c];
        else [out appendFormat:@"%C", c];
    }
    [out appendString:@"\""];
}

#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* Appends one row (a whole line without its newline), once. Not thread-safe: the runtime calls it under its translation
   lock. */
static inline void totk_contrib_add_line(NSString *line) {
    static NSString *path; static NSMutableSet<NSString *> *rows; static int off;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Appends one row (a whole line without its newline), once: not when the file or its done file has it. Not thread-safe:
   the runtime calls it under its translation lock (totk_shader_rt.m g_rt_lock: totk_contrib_add and totk_rt_contrib_line);
   the file's lock (flock) keeps it apart from totk_contrib_retire in another process. */
static inline void totk_contrib_add_line(NSString *line) {
    static NSString *path; static NSMutableSet<NSString *> *rows; static int off;
#else
#if defined(GAME_XC3)
/* Appends one row (a whole line without its newline), once. Not thread-safe: the runtime calls it under its translation
   lock. TOTK_CONTRIB_GAME (the iPhone / iPad app: "TOTK 1.4.3") adds a "# Game: " line, once per file and game, so the file
   names the game and version its rows came from. */
static inline void totk_contrib_add_line(NSString *line) {
    static NSString *path, *gameLine; static NSMutableSet<NSString *> *rows; static int off, tagged;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Appends one row (a whole line without its newline), once. Not thread-safe: the runtime calls it under its translation
   lock. */
static inline void totk_contrib_add_line(NSString *line) {
    static NSString *path; static NSMutableSet<NSString *> *rows; static int off;
#else
#if defined(GAME_ALC)
/* Appends one row (a whole line without its newline), once. Not thread-safe: the runtime calls it under its translation
   lock. TOTK_CONTRIB_GAME (the iPhone / iPad app: "TOTK 1.4.3") adds a "# Game: " line, once per file and game, so the file
   names the game and version its rows came from. */
static inline void totk_contrib_add_line(NSString *line) {
    static NSString *path, *gameLine; static NSMutableSet<NSString *> *rows; static int off, tagged;
#else
#if defined(GAME_ACNH)
/* Appends one row (a whole line without its newline), once: not when the file or its done file has it. Not thread-safe:
   the runtime calls it under its translation lock (totk_shader_rt.m g_rt_lock: totk_contrib_add and totk_rt_contrib_line);
   the file's lock (flock) keeps it apart from totk_contrib_retire in another process. */
static inline void totk_contrib_add_line(NSString *line) {
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Appends one row (a whole line without its newline), once: not when the file or its done file has it. Not thread-safe:
   the runtime calls it under its translation lock (totk_shader_rt.m g_rt_lock: totk_contrib_add and totk_rt_contrib_line);
   the file's lock (flock) keeps it apart from totk_contrib_retire in another process. */
static inline void totk_contrib_add_line(NSString *line) {
#else
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once.
   Not thread-safe: the runtime calls it under its translation lock. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#endif
#endif
    static NSString *path; static NSMutableSet<NSString *> *rows; static int off;
#endif
#endif
#endif
#endif
    if (off) return;
    if (!rows) {
        path = totk_contrib_path();
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        if (!path || !totk_contrib_writable(path)) { off = 1; return; }
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        if (!path || !totk_contrib_writable(path)) { off = 1; return; }
#else
#if defined(GAME_XC3)
        if (!path) { off = 1; return; }
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        if (!path || !totk_contrib_writable(path)) { off = 1; return; }
#else
#if defined(GAME_ALC)
        if (!path) { off = 1; return; }
#else
#if defined(GAME_ACNH)
        if (!path || !totk_contrib_writable(path)) { off = 1; return; }
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        if (!path || !totk_contrib_writable(path)) { off = 1; return; }
#else
        if (!path) { off = 1; return; }
#endif
#endif
#endif
#endif
#endif
#endif
        rows = totk_contrib_read(path);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
        [rows unionSet:totk_contrib_read(totk_contrib_side(path, @"done"))];   /* rows the inbox took */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
        [rows unionSet:totk_contrib_read(totk_contrib_side(path, @"done"))];   /* rows the inbox took */
#else
#if defined(GAME_XC3)
        const char *game = getenv("TOTK_CONTRIB_GAME");
        if (game && *game && !strchr(game, '\n')) {
            gameLine = [NSString stringWithFormat:@"# Game: %s", game];
            NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
            tagged = text && [[text componentsSeparatedByString:@"\n"] containsObject:gameLine];
        } else tagged = 1;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
        [rows unionSet:totk_contrib_read(totk_contrib_side(path, @"done"))];   /* rows the inbox took */
#else
#if defined(GAME_ALC)
        const char *game = getenv("TOTK_CONTRIB_GAME");
        if (game && *game && !strchr(game, '\n')) {
            gameLine = [NSString stringWithFormat:@"# Game: %s", game];
            NSString *text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
            tagged = text && [[text componentsSeparatedByString:@"\n"] containsObject:gameLine];
        } else tagged = 1;
#else
#if defined(GAME_ACNH)
        [rows unionSet:totk_contrib_read(totk_contrib_side(path, @"done"))];   /* rows the inbox took */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
        [rows unionSet:totk_contrib_read(totk_contrib_side(path, @"done"))];   /* rows the inbox took */
#endif
#endif
#endif
#endif
#endif
#endif
    }
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    if ([rows containsObject:line]) return;
    int fd = totk_contrib_lock(path, O_WRONLY | O_APPEND | O_CREAT);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "a");
    if (!f) { if (fd >= 0) close(fd); return; }
    fseek(f, 0, SEEK_END);
    int fresh = ftell(f) == 0;
    if (fresh)
        fputs("# Shaders and render pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n"
              "# This game sends it to the shader inbox when contributing is on in Settings (docs/shader-list.md).\n", f);
    if (fresh && totk_contrib_writer_id()) fprintf(f, TOTK_CONTRIB_OWNER "%s\n", totk_contrib_writer_id().UTF8String);
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    if ([rows containsObject:line]) return;
    int fd = totk_contrib_lock(path, O_WRONLY | O_APPEND | O_CREAT);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "a");
    if (!f) { if (fd >= 0) close(fd); return; }
    fseek(f, 0, SEEK_END);
    int fresh = ftell(f) == 0;
    if (fresh)
        fputs("# Shaders and pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n"
              "# This game sends it to the shader inbox when contributing is on in Settings (docs/shader-list.md).\n", f);
    if (fresh && totk_contrib_writer_id()) fprintf(f, TOTK_CONTRIB_OWNER "%s\n", totk_contrib_writer_id().UTF8String);
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);   // the lock goes with the descriptor
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#else
#if defined(GAME_XC3)
    if ([rows containsObject:line]) return;
    FILE *f = fopen(path.fileSystemRepresentation, "a");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fputs("# Shaders and render pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n", f);
    if (!tagged) { fprintf(f, "%s\n", gameLine.UTF8String); tagged = 1; }   /* an older file, or another version since */
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
    if ([rows containsObject:line]) return;
    int fd = totk_contrib_lock(path, O_WRONLY | O_APPEND | O_CREAT);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "a");
    if (!f) { if (fd >= 0) close(fd); return; }
    fseek(f, 0, SEEK_END);
    int fresh = ftell(f) == 0;
    if (fresh)
        fputs("# Shaders and render pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n"
              "# This game sends it to the shader inbox when contributing is on in Settings (docs/shader-list.md).\n", f);
    if (fresh && totk_contrib_writer_id()) fprintf(f, TOTK_CONTRIB_OWNER "%s\n", totk_contrib_writer_id().UTF8String);
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#else
#if defined(GAME_ALC)
    if ([rows containsObject:line]) return;
    FILE *f = fopen(path.fileSystemRepresentation, "a");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fputs("# Shaders and render pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n", f);
    if (!tagged) { fprintf(f, "%s\n", gameLine.UTF8String); tagged = 1; }   /* an older file, or another version since */
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#else
#if defined(GAME_ACNH)
    if ([rows containsObject:line]) return;
    int fd = totk_contrib_lock(path, O_WRONLY | O_APPEND | O_CREAT);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "a");
    if (!f) { if (fd >= 0) close(fd); return; }
    fseek(f, 0, SEEK_END);
    int fresh = ftell(f) == 0;
    if (fresh)
        fputs("# Shaders and pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n"
              "# This game sends it to the shader inbox when contributing is on in Settings (docs/shader-list.md).\n", f);
    if (fresh && totk_contrib_writer_id()) fprintf(f, TOTK_CONTRIB_OWNER "%s\n", totk_contrib_writer_id().UTF8String);
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);   // the lock goes with the descriptor
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    if ([rows containsObject:line]) return;
    int fd = totk_contrib_lock(path, O_WRONLY | O_APPEND | O_CREAT);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "a");
    if (!f) { if (fd >= 0) close(fd); return; }
    fseek(f, 0, SEEK_END);
    int fresh = ftell(f) == 0;
    if (fresh)
        fputs("# Shaders and pipelines this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
              "# Only shader keys, bind states and pipeline descriptors: no game data, saves or personal information.\n"
              "# This game sends it to the shader inbox when contributing is on in Settings (docs/shader-list.md).\n", f);
    if (fresh && totk_contrib_writer_id()) fprintf(f, TOTK_CONTRIB_OWNER "%s\n", totk_contrib_writer_id().UTF8String);
    fprintf(f, "%s\n", line.UTF8String);
    fclose(f);   // the lock goes with the descriptor
    [rows addObject:line];
}
/* Adds the shader with these bind-state answers or translator deps (only tex / img / attr / fout are kept), once. */
static inline void totk_contrib_add(NSString *shader, NSDictionary *deps) {
#endif
#endif
#endif
#endif
#endif
#endif
    NSMutableDictionary *kept = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        if ([deps[kind] isKindOfClass:[NSDictionary class]]) kept[kind] = deps[kind];
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
#if defined(GAME_ALC)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
#if defined(GAME_ACNH)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    NSMutableString *row = [NSMutableString stringWithFormat:@"V\t%@\t", shader];
#else
    NSMutableString *row = [NSMutableString stringWithFormat:@"%@\t", shader];
#endif
#endif
#endif
#endif
#endif
#endif
    totk_contrib_json(row, kept);
#if defined(GAME_MVDK) || defined(GAME_WONDER)
    totk_contrib_add_line(row);
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
    totk_contrib_add_line(row);
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
    totk_contrib_add_line(row);
#else
#if defined(GAME_ALC)
    totk_contrib_add_line(row);
#else
#if defined(GAME_ACNH)
    totk_contrib_add_line(row);
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
    totk_contrib_add_line(row);
#else
    if ([rows containsObject:row]) return;
    FILE *f = fopen(path.fileSystemRepresentation, "a");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fputs("# Shaders this game met that the shared shader list does not have yet (docs/shader-list.md).\n"
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
              "# Only shader keys and bind states: no game data, saves or personal information.\n"
              "# Local DAVE shader keys; no automatic upload.\n", f);
#else
              "# Only shader keys and bind states: no game data, saves or personal information.\n", f);
#endif
    fprintf(f, "V\t%s\n", row.UTF8String);
    fclose(f);
    [rows addObject:row];
#endif
#endif
#endif
#endif
#endif
#endif
}
#if defined(GAME_MVDK) || defined(GAME_WONDER)
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)) (no answers for a kind but the deps', "*" / "*_depth" as 2D textures). Pipeline
   rows name their shaders so, since a variant translated on the spot is named after this Mac's answers instead. */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, answers);
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* The bind state a list row of these deps is translated with: prepare_shader_seed.py answers_for (no answers for a kind
   but the deps', "*" / "*_depth" as 2D textures). */
static inline NSDictionary *totk_contrib_answers(NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    return answers;
}
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)). Pipeline rows name their shaders so, since a variant translated on the spot is
   named after this Mac's answers instead (totk_shader_rt.m totk_rt_portable_variant). */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, totk_contrib_answers(deps));
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
/* A warm list's line (pso_title.tsv, pso_manifest.tsv, iOS's pso_list.tsv) as the contribution row it stands for: an R
   row by its key, a B or T row whole, an M row by its task and key, a C row by its variant (a list's C and M rows may
   carry flags after them); nil for any other line. nvn_mtl.m pso_contribute leaves out the rows the lists have by it. */
static inline NSString *totk_contrib_list_row(NSString *line) {
    NSArray<NSString *> *f = [line componentsSeparatedByString:@"\t"];
    if (f.count >= 2 && [f[0] isEqualToString:@"R"]) return [@"R\t" stringByAppendingString:f[1]];
    if (f.count >= 3 && [f[0] isEqualToString:@"M"]) return [NSString stringWithFormat:@"M\t%@\t%@", f[1], f[2]];
    if (f.count >= 2 && [f[0] isEqualToString:@"C"]) return [@"C\t" stringByAppendingString:f[1]];
    if ((f.count >= 4 && [f[0] isEqualToString:@"B"]) || (f.count >= 3 && [f[0] isEqualToString:@"T"])) return line;
    return nil;
}
#else
#if defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)) (no answers for a kind but the deps', "*" / "*_depth" as 2D textures). Pipeline
   rows name their shaders so, since a variant translated on the spot is named after this Mac's answers instead. */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, answers);
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
#else
#if defined(GAME_ALC)
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)) (no answers for a kind but the deps', "*" / "*_depth" as 2D textures). Pipeline
   rows name their shaders so, since a variant translated on the spot is named after this Mac's answers instead. */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, answers);
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
#else
#if defined(GAME_ACNH)
/* The bind state a list row of these deps is translated with: prepare_shader_seed.py answers_for (no answers for a kind
   but the deps', "*" / "*_depth" as 2D textures). */
static inline NSDictionary *totk_contrib_answers(NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    return answers;
}
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)). Pipeline rows name their shaders so, since a variant translated on the spot is
   named after this Mac's answers instead (totk_shader_rt.m totk_rt_portable_variant). */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, totk_contrib_answers(deps));
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
/* A warm list's line (pso_title.tsv, pso_manifest.tsv, iOS's pso_list.tsv) as the contribution row it stands for: an R
   row by its key, a B or T row whole, an M row by its task and key, a C row by its variant (a list's C and M rows may
   carry flags after them); nil for any other line. nvn_mtl.m pso_contribute leaves out the rows the lists have by it. */
static inline NSString *totk_contrib_list_row(NSString *line) {
    NSArray<NSString *> *f = [line componentsSeparatedByString:@"\t"];
    if (f.count >= 2 && [f[0] isEqualToString:@"R"]) return [@"R\t" stringByAppendingString:f[1]];
    if (f.count >= 3 && [f[0] isEqualToString:@"M"]) return [NSString stringWithFormat:@"M\t%@\t%@", f[1], f[2]];
    if (f.count >= 2 && [f[0] isEqualToString:@"C"]) return [@"C\t" stringByAppendingString:f[1]];
    if ((f.count >= 4 && [f[0] isEqualToString:@"B"]) || (f.count >= 3 && [f[0] isEqualToString:@"T"])) return line;
    return nil;
}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* The bind state a list row of these deps is translated with: prepare_shader_seed.py answers_for (no answers for a kind
   but the deps', "*" / "*_depth" as 2D textures). */
static inline NSDictionary *totk_contrib_answers(NSDictionary *deps) {
    NSMutableDictionary *answers = [NSMutableDictionary dictionary];
    for (NSString *kind in @[@"tex", @"img", @"attr", @"fout"])
        answers[kind] = [deps[kind] isKindOfClass:[NSDictionary class]] ? deps[kind] : @{};
    NSMutableDictionary *tex = [NSMutableDictionary dictionary];
    for (NSString *slot in answers[@"tex"]) {
        id kind = answers[@"tex"][slot];
        tex[slot] = [kind isEqual:@"*"] ? @"2d" : [kind isEqual:@"*_depth"] ? @"2d_depth" : kind;
    }
    answers[@"tex"] = tex;
    return answers;
}
/* The name a build gives the variant it translates for a list row of this shader and deps: prepare_shader_seed.py
   key + "-" + suffix(answers_for(deps)). Pipeline rows name their shaders so, since a variant translated on the spot is
   named after this Mac's answers instead (totk_shader_rt.m totk_rt_portable_variant). */
static inline NSString *totk_contrib_listed_name(NSString *shader, NSDictionary *deps) {
    NSMutableString *json = [NSMutableString string];
    totk_contrib_json(json, totk_contrib_answers(deps));
    NSData *d = [json dataUsingEncoding:NSUTF8StringEncoding];
    uint8_t md[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(d.bytes, (CC_LONG)d.length, md);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x%02x%02x", shader, md[0], md[1], md[2], md[3], md[4], md[5]];
}
/* A warm list's line (pso_title.tsv, pso_manifest.tsv, iOS's pso_list.tsv) as the contribution row it stands for: an R
   row by its key, a B or T row whole, an M row by its task and key, a C row by its variant (a list's C and M rows may
   carry flags after them); nil for any other line. nvn_mtl.m pso_contribute leaves out the rows the lists have by it. */
static inline NSString *totk_contrib_list_row(NSString *line) {
    NSArray<NSString *> *f = [line componentsSeparatedByString:@"\t"];
    if (f.count >= 2 && [f[0] isEqualToString:@"R"]) return [@"R\t" stringByAppendingString:f[1]];
    if (f.count >= 3 && [f[0] isEqualToString:@"M"]) return [NSString stringWithFormat:@"M\t%@\t%@", f[1], f[2]];
    if (f.count >= 2 && [f[0] isEqualToString:@"C"]) return [@"C\t" stringByAppendingString:f[1]];
    if ((f.count >= 4 && [f[0] isEqualToString:@"B"]) || (f.count >= 3 && [f[0] isEqualToString:@"T"])) return line;
    return nil;
}
#endif
#endif
#endif
#endif
#endif
#endif
