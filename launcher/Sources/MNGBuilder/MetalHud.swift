import Foundation

/// Apple's Metal HUD stays off in the Launcher's own window, whatever the player's Mac shows over every program (`defaults
/// write -g MetalForceHudEnabled`, MTL_HUD_ENABLED=1). Every few frames the HUD asks on the main thread for the window of
/// the view that drew, and calls through nil when that view has just been taken out of one, as a cover's is when the
/// player turns to the next game (libMTLHud of macOS 27.2.1 and 27.3; the Launcher ended with a jump to address 0:
/// website crash reports 1447, 1509 and 1513, after 20 seconds, 2 h 41 min and 30 min). MTL_HUD_ENABLED=0 before the
/// first use of Metal is what the HUD heeds; a layer's developerHUDProperties and MetalHudEnabled in Info.plist are not.
/// A game keeps the HUD: macOS starts it (NSWorkspace), so it does not get the Launcher's environment.
enum MetalHud {
    static func stayOff() { setenv("MTL_HUD_ENABLED", "0", 1) }
}
