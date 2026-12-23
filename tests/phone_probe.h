/* What the phone controller's probes share: a phone controller that leaves the player's networks, clipboard and
   certificates alone, and a reader for the code it shows. Included after phone_panel.h. */
#pragma once
#include <assert.h>

/* Its listener is the game's own. Who is connected is told, so no probe waits on a phone's timing. */
@interface ProbeServer : MNGPhoneServer
@property int seats;   // a bit for each connected seat
@end
@implementation ProbeServer
- (BOOL)connected:(int)seat { return _seats >> seat & 1; }
@end

@interface ProbePhone : MNGPhone
@property (copy) NSArray<NSString *> *found;   // the networks this Mac is on
@property NSURL *certificates;
@property NSPasteboard *board;
@property (readonly) ProbeServer *probe;
@end
@implementation ProbePhone
- (instancetype)init {
    if (!(self = [super init])) return nil;
    ProbeServer *server = [ProbeServer new];
    server.changed = self.server.changed;
    server.ready = self.server.ready;
    self.server = server;
    _found = @[@"127.0.0.1"];
    _certificates = [NSURL fileURLWithPath:@(getenv("PHONE_TEST_DIR") ?: "/nonexistent") isDirectory:YES];
    _board = [NSPasteboard pasteboardWithUniqueName];
    return self;
}
- (ProbeServer *)probe { return (ProbeServer *)self.server; }
- (NSArray<NSString *> *)networks { return _found; }
- (NSURL *)folder { return _certificates; }
- (NSPasteboard *)pasteboard { return _board; }
- (void)connect:(int)seats {
    self.probe.seats = seats;
    self.probe.changed();
}
@end

static void phone_wait(BOOL (^ready)(void)) {   // the main queue is served meanwhile
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:60];
    while (!ready() && limit.timeIntervalSinceNow > 0)
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    assert(ready());
}

static CIImage *phone_picture(NSView *view) {   // as the window draws it
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
    return [[NSClassFromString(@"CIImage") alloc] initWithBitmapImageRep:rep];
}

/* The link in the code in a picture, as a phone's camera reads it. nil: none to read. */
static NSString *phone_read(CIImage *picture) {
    CIDetector *reader = [NSClassFromString(@"CIDetector") detectorOfType:@"CIDetectorTypeQRCode" context:nil options:nil];
    return ((CIQRCodeFeature *)[reader featuresInImage:picture].firstObject).messageString;
}

/* All of the card shows on its page, and still does when AppKit gives the page the system's scroll bar again, as it does
   with every scroll view when a mouse comes or goes. */
static inline void phone_in_view(NSView *card) {
    NSScrollView *page = card.enclosingScrollView;
    for (int again = 0; page && again < 2; again++, page.scrollerStyle = NSScrollerStyleLegacy) {
        if (NSContainsRect(card.visibleRect, card.bounds)) continue;
        fprintf(stderr, "%s of the card's %s shows: its page shows %s of %s, scroll bar style %ld (the system's: %ld), %s\n",
                NSStringFromRect(card.visibleRect).UTF8String, NSStringFromRect(card.bounds).UTF8String,
                NSStringFromRect(page.contentView.bounds).UTF8String, NSStringFromRect(((NSView *)page.documentView).frame).UTF8String,
                (long)page.scrollerStyle, (long)NSScroller.preferredScrollerStyle, again ? "after a change of style" : "at first");
        abort();
    }
}
