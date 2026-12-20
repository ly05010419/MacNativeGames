#pragma once
#include "input_prompts.h"

/* ---- the live button prompts (runtime/input_prompts.m): the device used last decides the icons ---- */
#define GAMEPAD_GAME_PROMPTS 1
static inline void gamepad_game_layout(const uint16_t map[CONTROLLER_BUTTONS]) { runtime_prompt_controller(map); }
static inline void gamepad_game_mouse_mode(int on) { runtime_prompt_mouse_mode(on); }
static inline void gamepad_game_mouse_moved(void) {
#ifndef GAME_OOT
    runtime_prompt_note_input(PROMPT_KEYBOARD);
#endif
}
/* A controller's state in one refresh: a prompt change only when it really moved. Activity is kept per controller, so a
   second pad's resting stick does not keep looking like a fresh movement against the first pad's. type: the player's
   pick (the settings panel), which decides how the face buttons map, so it decides the labels too. */
static inline void gamepad_game_pad_input(GCController *controller, uint64_t physical, const float axes[4], int type) {
    typedef struct { uint64_t buttons; float axes[4]; } PromptActivity;
    static NSMapTable<GCController *, NSMutableData *> *promptActivity;
    if (!promptActivity) promptActivity = [NSMapTable weakToStrongObjectsMapTable];
    NSMutableData *history = [promptActivity objectForKey:controller];
#ifdef GAME_OOT
    /* Show the first connected pad even before its first press. With two
       connected, the most recent deliberate input decides. */
    int firstPad = !history && !promptActivity.count;
#endif
    if (!history) {
        history = [NSMutableData dataWithLength:sizeof(PromptActivity)];
        [promptActivity setObject:history forKey:controller];
    }
    PromptActivity *previous = history.mutableBytes;
    int meaningful = prompt_activity_changed(previous->buttons, physical, previous->axes, axes);
#ifdef GAME_OOT
    meaningful |= firstPad;
    for (int i = 0; i < 4; i++)
        if (fabsf(previous->axes[i]) <= .3f && fabsf(axes[i]) > .3f) meaningful = 1;
#endif
    previous->buttons = physical;
    memcpy(previous->axes, axes, sizeof previous->axes);
    if (!meaningful) return;
    if (type == GAMEPAD_TYPE_AUTO) type = gamepad_type_detect(controller.productCategory.UTF8String, controller.vendorName.UTF8String);
    runtime_prompt_note_input(type == GAMEPAD_TYPE_PLAYSTATION ? PROMPT_PLAYSTATION : type == GAMEPAD_TYPE_XBOX ? PROMPT_XBOX : PROMPT_SWITCH);
}
static inline void gamepad_game_hid_input(uint64_t buttons, const float axes[4]) {   /* the generic HID pads are Switch-style */
    static struct { uint64_t buttons; float axes[4]; } previous;
    if (prompt_activity_changed(previous.buttons, buttons, previous.axes, axes)) runtime_prompt_note_input(PROMPT_SWITCH);
    previous.buttons = buttons;
    memcpy(previous.axes, axes, sizeof previous.axes);
}
static inline void gamepad_game_dsu_input(int active) { if (active) runtime_prompt_note_input(PROMPT_SWITCH); }
