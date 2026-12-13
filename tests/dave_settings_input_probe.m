/* Exercise real DAVE event routing and input state without a window, game or saved settings. */
#include "../games/dave/runtime/input.c"
#include "../games/dave/runtime/frontend.m"

void runtime_survey_cancel_user(void) {}
void runtime_autoload_user_input(void) {}
uint64_t runtime_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
void runtime_gamepad_clear(void) {}
uint64_t runtime_gamepad_held(void) { return 0; }
void runtime_gamepad_read(RuntimeGamepadState *out) { memset(out, 0, sizeof *out); }

static NSEvent *key_event(NSEventType type) {
    return [NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:0 timestamp:0
                       windowNumber:0 context:nil characters:@"j" charactersIgnoringModifiers:@"j"
                          isARepeat:NO keyCode:38];
}
#define CHECK(test, message) do { if (!(test)) { fprintf(stderr, "%s\n", message); return 1; } } while (0)

int main(void) {
    @autoreleasepool {
        /* Use NSView's inherited initializer; no settings controls, preferences, window or GPU are created. */
        daveSettingsPanel = [[DaveSettingsPanel alloc] initWithFrame:NSZeroRect];
        TOTKInputView *view = [[TOTKInputView alloc] initWithFrame:NSZeroRect];
        controlsLoaded = YES;
        daveSettingsPanel.hidden = NO;
        [view keyDown:key_event(NSEventTypeKeyDown)];
        CHECK(pressedKeys[38] && shortcutHeld[38] && !keys[38], "settings must consume J down");
        [view keyUp:key_event(NSEventTypeKeyUp)];
        CHECK(!pressedKeys[38] && !shortcutHeld[38], "settings must forward J up to the input state machine");
        [daveSettingsPanel closePanel:nil];
        [view keyDown:key_event(NSEventTypeKeyDown)];
        CHECK(keys[38] && (runtime_input_buttons() & 1), "the first game J press after settings must work");
        [view keyUp:key_event(NSEventTypeKeyUp)];
        CHECK(!keys[38], "game J release must clear the button");

        runtime_input_clear();
        daveSettingsPanel.hidden = NO;
        [view keyDown:key_event(NSEventTypeKeyDown)];
        /* A settings subcontrol may consume the release before it reaches TOTKInputView. */
        [daveSettingsPanel closePanel:nil];
        CHECK(!pressedKeys[38] && !shortcutHeld[38] && !pending, "closing settings must clear residual input");
        [view keyDown:key_event(NSEventTypeKeyDown)];
        CHECK(keys[38], "J must work after a subcontrol consumed its release");
        [view keyUp:key_event(NSEventTypeKeyUp)];
    }
    return 0;
}
