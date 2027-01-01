#pragma once
#import <UIKit/UIKit.h>

#ifdef GAME_OOT
/* Lightweight in-game quick panel for Ocarina of Time on iOS:
   ocarina song playback, live 3D render scale, performance HUD overlay, and session frame-rate toggle. */
@interface OOTInGamePanel : UIView
@property(nonatomic, readonly) BOOL isOpen;
- (instancetype)initWithFrame:(CGRect)frame
                  onVisibility:(void (^)(BOOL open))onVisibility
                 onFrameChange:(void (^)(void))onFrameChange;
- (void)toggle;
- (void)openPanel;
- (void)closePanel;
@end
#endif
