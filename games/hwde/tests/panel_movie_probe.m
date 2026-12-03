// The real settings panel and the real performance pane, built and read: what a player sees about a movie
// while one plays and once it is over. Ours, after games/aoc/tests/settings_preview.m's shape (AppKit lays
// the views out and we read the labels back); no guest, no game data, no Metal device and no movie - the
// snapshot this hands the panel is the one front_mac.m's settings_snapshot() fills from dm_movie_stats.
// The window is real so AppKit lays it out, and never shown: fully transparent, no shadow, mouse through.
#import "../runtime/host/front_settings.h"
#include <stdio.h>
#include <string.h>

static DmMacSettings g_state = {.screen_fps = 120, .output_width = 1920, .output_height = 1080,
                                .scene_width = 1280, .scene_height = 720, .scene_age_s = 0.0,
                                .game_width = 1920, .game_height = 1080, .game_age_s = 0.0,
                                .movie_age_s = -1, .stats_mode = 2};
static DmSettingsSnapshot snapshot = ^DmMacSettings(void) { return g_state; };
static DmSettingsChange change = ^(DmMacSetting key, NSInteger value) { (void)key; (void)value; };

static int checks, failures;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; fprintf(stderr, "FAIL: %s\n", name); } } while (0)

static NSTextField *find(NSView *view, NSString *identifier) {
    if ([view.identifier isEqualToString:identifier] && [view isKindOfClass:NSTextField.class]) return (NSTextField *)view;
    for (NSView *child in view.subviews) { NSTextField *hit = find(child, identifier); if (hit) return hit; }
    return nil;
}
// Every label of the pane, joined: the performance text is one field, but which one is not this probe's business
static NSString *all_text(NSView *view) {
    NSMutableString *out = [NSMutableString string];
    if ([view isKindOfClass:NSTextField.class]) [out appendFormat:@"%@\n", ((NSTextField *)view).stringValue];
    for (NSView *child in view.subviews) [out appendString:all_text(child)];
    return out;
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720)
                       styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        w.alphaValue = 0; w.hasShadow = NO; w.ignoresMouseEvents = YES;
        DmSettingsPanel *panel = [[DmSettingsPanel alloc] initWithParent:w snapshot:snapshot change:change];
        DmPerformanceHUD *hud = [[DmPerformanceHUD alloc] initWithSnapshot:snapshot];
        [w.contentView addSubview:hud];

        // 1. No movie has played: the row says so, and nothing of a movie is in the pane
        [panel refresh]; [hud refresh];
        NSString *res = find(panel.window.contentView, @"settings-resolution").stringValue;
        CHECK("the resolution row names the movie", [res containsString:@"movie"]);
        CHECK("with no movie the row shows --", [res containsString:@"movie --"]);
        CHECK("with no movie the pane says nothing of one", ![all_text(hud) containsString:@"Movie"]);
        CHECK("the game's own picture is still there", [res containsString:@"1280"]);

        // 2. A movie is playing: its own size and its decode rate, apart from the game's
        g_state.movie_width = 1920; g_state.movie_height = 1080; g_state.movie_dec_fps = 29.97; g_state.movie_age_s = 0.1;
        [panel refresh]; [hud refresh];
        res = find(panel.window.contentView, @"settings-resolution").stringValue;
        NSString *pane = all_text(hud);
        CHECK("the movie's size is shown", [res containsString:@"1920 × 1080"]);
        CHECK("the movie's rate is shown", [res containsString:@"30.0 decoded/s"] || [res containsString:@"29.97"]);
        CHECK("the game's picture is still its own", [res containsString:@"1280 × 720"]);
        CHECK("the pane has a movie line", [pane containsString:@"Movie"]);
        CHECK("the pane says the rate is not frames shown", [pane containsString:@"not frames shown"]);
        CHECK("the movie's rate is not the game's FPS line", ![pane containsString:@"Game 30.0 FPS"]);

        // 3. The movie is over: the host gives the numbers up, so the panel goes back to --
        g_state.movie_width = 0; g_state.movie_height = 0; g_state.movie_dec_fps = 0; g_state.movie_age_s = -1;
        [panel refresh]; [hud refresh];
        res = find(panel.window.contentView, @"settings-resolution").stringValue;
        CHECK("after the movie the row shows -- again", [res containsString:@"movie --"]);
        // Only the movie's own segment: the game's OUTPUT is 1920 x 1080 too, so looking for that size
        // anywhere in the row would fail on a number that is legitimately there (found by this probe).
        NSString *tail = [res substringFromIndex:[res rangeOfString:@"movie "].location];
        CHECK("no trace of the finished movie's size", [tail isEqualToString:@"movie --"]);
        CHECK("and no rate left either", ![tail containsString:@"decoded/s"]);
        CHECK("after the movie the pane drops its line", ![all_text(hud) containsString:@"Movie"]);
        CHECK("the game's picture survived all of it", [res containsString:@"1280 × 720"]);

        printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "ok", checks, failures);
        return failures ? 1 : 0;
    }
}
