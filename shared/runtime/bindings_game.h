#if defined(GAME_LM3)
/* Luigi's Mansion 3 (from games/eow's, the same Switch-button layout): what the settings panel's key bindings drawings (bindings_diagram.h, shared/) write and how they colour it:
   the kind of each action (moving and camera, combat, actions, menus: DIAGRAM_* there), the few words on a key, the
   legend's words, the mouse's title and what moving it does, and the right stick's callout. Included by bindings_diagram.h
   after the kinds and their colours. */
#else
#if defined(GAME_EOW)
/* Echoes of Wisdom: what the settings panel's key bindings drawings (bindings_diagram.h, shared/) write and how they colour it:
   the kind of each action (moving and camera, combat, actions, menus: DIAGRAM_* there), the few words on a key, the
   legend's words, the mouse's title and what moving it does, and the right stick's callout. Included by bindings_diagram.h
   after the kinds and their colours. */
#else
#if defined(GAME_ACNH)
/* Animal Crossing: New Horizons: what the settings panel's key bindings drawings (bindings_diagram.h, shared/) write and how they colour it:
   the kind of each action (moving and camera, combat, actions, menus: DIAGRAM_* there), the few words on a key, the
   legend's words, the mouse's title and what moving it does, and the right stick's callout. Included by bindings_diagram.h
   after the kinds and their colours. */
#else
/* Super Mario Odyssey: what the settings panel's key bindings drawings (bindings_diagram.h, shared/) write and how they colour it:
   the kind of each action (moving and camera, combat, actions, menus: DIAGRAM_* there), the few words on a key, the
   legend's words, the mouse's title and what moving it does, and the right stick's callout. Included by bindings_diagram.h
   after the kinds and their colours. */
#endif
#endif
#endif
#pragma once

static int diagram_kind(int action) {
 if(action<0)return DIAGRAM_NONE;
 if(action==KEYMAP_SCREENSHOT)return DIAGRAM_SYSTEM;
 if(action>=KEYMAP_MOVE_UP)return DIAGRAM_MOVE;
#if defined(GAME_LM3)
 if(action==KEYMAP_L||action==KEYMAP_R||action==KEYMAP_ZL||action==KEYMAP_ZR)return DIAGRAM_COMBAT;   /* the shoulder buttons */
 if(action==KEYMAP_PLUS||action==KEYMAP_MINUS||(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN))return DIAGRAM_MENU;
#else
#if defined(GAME_EOW)
 if(action==KEYMAP_L||action==KEYMAP_R||action==KEYMAP_ZL||action==KEYMAP_ZR)return DIAGRAM_COMBAT;   /* the shoulder buttons */
 if(action==KEYMAP_PLUS||action==KEYMAP_MINUS||(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN))return DIAGRAM_MENU;
#else
#if defined(GAME_ACNH)
 if(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN)return DIAGRAM_COMBAT;   /* Animal Crossing: the tools */
 if(action==KEYMAP_PLUS||action==KEYMAP_MINUS||action==KEYMAP_ZL||action==KEYMAP_ZR)return DIAGRAM_MENU;
#else
 if(action==KEYMAP_Y||action==KEYMAP_ZR||action==KEYMAP_ZL)return DIAGRAM_COMBAT;
 if(action==KEYMAP_PLUS||action==KEYMAP_MINUS||(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN))return DIAGRAM_MENU;
#endif
#endif
#endif
 return DIAGRAM_ACTION;
}
/* The few words written on a key (a line break where two do not fit). */
static NSString *diagram_action_short(int action) {
 switch(action){
#if defined(GAME_LM3)
  case KEYMAP_A:return @"A";
  case KEYMAP_B:return @"B";
  case KEYMAP_X:return @"X";
  case KEYMAP_Y:return @"Y";
  case KEYMAP_ZR:return @"ZR";
  case KEYMAP_ZL:return @"ZL";
#else
#if defined(GAME_EOW)
  case KEYMAP_A:return @"A";
  case KEYMAP_B:return @"B";
  case KEYMAP_X:return @"X";
  case KEYMAP_Y:return @"Y";
  case KEYMAP_ZR:return @"ZR";
  case KEYMAP_ZL:return @"ZL";
#else
#if defined(GAME_ACNH)
  case KEYMAP_A:return settings_text("确认\n使用","Use\nTalk");
  case KEYMAP_B:return settings_text("跑步\n取消","Run\nCancel");
  case KEYMAP_X:return settings_text("口袋","Pockets");
  case KEYMAP_Y:return settings_text("捡起","Pick up");
  case KEYMAP_ZR:return settings_text("表情","React");
  case KEYMAP_ZL:return settings_text("狸端","Phone");
#else
  case KEYMAP_A:return settings_text("跳跃\n确认","Jump\nConfirm");
  case KEYMAP_B:return settings_text("跳跃\n取消","Jump\nCancel");
  case KEYMAP_X:case KEYMAP_Y:return settings_text("投帽","Throw cap");
  case KEYMAP_ZR:case KEYMAP_ZL:return settings_text("蹲下","Crouch");
#endif
#endif
#endif
  case KEYMAP_L:return @"L";
  case KEYMAP_R:return @"R";
#if defined(GAME_LM3)
  case KEYMAP_LSTICK:return @"L3";
  case KEYMAP_RSTICK:return @"R3";
  case KEYMAP_PLUS:return @"+";
  case KEYMAP_MINUS:return @"−";
#else
#if defined(GAME_EOW)
  case KEYMAP_LSTICK:return @"L3";
  case KEYMAP_RSTICK:return @"R3";
  case KEYMAP_PLUS:return @"+";
  case KEYMAP_MINUS:return @"−";
#else
#if defined(GAME_ACNH)
  case KEYMAP_LSTICK:return @"L3";
  case KEYMAP_RSTICK:return @"R3";
  case KEYMAP_PLUS:return @"+";
  case KEYMAP_MINUS:return @"−";
#else
  case KEYMAP_LSTICK:return settings_text("左杆按下","L3");
  case KEYMAP_RSTICK:return settings_text("右杆按下","R3");
  case KEYMAP_PLUS:return settings_text("菜单","Menu");
  case KEYMAP_MINUS:return settings_text("地图","Map");
#endif
#endif
#endif
  case KEYMAP_DLEFT:return settings_text("十字 ←","D-pad ←");
#if defined(GAME_LM3)
  case KEYMAP_DUP:return settings_text("十字 ↑","D-pad ↑");
#else
#if defined(GAME_EOW)
  case KEYMAP_DUP:return settings_text("十字 ↑","D-pad ↑");
#else
#if defined(GAME_ACNH)
  case KEYMAP_DUP:return settings_text("工具环","Tool ring");
#else
  case KEYMAP_DUP:return settings_text("十字 ↑","D-pad ↑");
#endif
#endif
#endif
  case KEYMAP_DRIGHT:return settings_text("十字 →","D-pad →");
#if defined(GAME_LM3)
  case KEYMAP_DDOWN:return settings_text("十字 ↓","D-pad ↓");
#else
#if defined(GAME_EOW)
  case KEYMAP_DDOWN:return settings_text("十字 ↓","D-pad ↓");
#else
#if defined(GAME_ACNH)
  case KEYMAP_DDOWN:return settings_text("收工具","Put away");
#else
  case KEYMAP_DDOWN:return settings_text("十字 ↓","D-pad ↓");
#endif
#endif
#endif
  case KEYMAP_MOVE_UP:return settings_text("前进","Forward");
  case KEYMAP_MOVE_DOWN:return settings_text("后退","Back");
  case KEYMAP_MOVE_LEFT:return settings_text("左移","Left");
  case KEYMAP_MOVE_RIGHT:return settings_text("右移","Right");
#if defined(GAME_LM3)
  case KEYMAP_CAMERA_UP:return settings_text("右摇杆 ↑","RS ↑");
  case KEYMAP_CAMERA_DOWN:return settings_text("右摇杆 ↓","RS ↓");
  case KEYMAP_CAMERA_LEFT:return settings_text("右摇杆 ←","RS ←");
  case KEYMAP_CAMERA_RIGHT:return settings_text("右摇杆 →","RS →");
#else
#if defined(GAME_EOW)
  case KEYMAP_CAMERA_UP:return settings_text("右摇杆 ↑","RS ↑");
  case KEYMAP_CAMERA_DOWN:return settings_text("右摇杆 ↓","RS ↓");
  case KEYMAP_CAMERA_LEFT:return settings_text("右摇杆 ←","RS ←");
  case KEYMAP_CAMERA_RIGHT:return settings_text("右摇杆 →","RS →");
#else
  case KEYMAP_CAMERA_UP:return settings_text("视角 ↑","Cam ↑");
  case KEYMAP_CAMERA_DOWN:return settings_text("视角 ↓","Cam ↓");
  case KEYMAP_CAMERA_LEFT:return settings_text("视角 ←","Cam ←");
  case KEYMAP_CAMERA_RIGHT:return settings_text("视角 →","Cam →");
#endif
#endif
  case KEYMAP_SCREENSHOT:return settings_text("截图","Screen\nshot");
 }
 return @"";
}
/* The legend's words for the four kinds of action (the panel's and the unused inputs' are the same in every game). */
static NSString *diagram_kind_name(int kind) {
 switch(kind){
#if defined(GAME_LM3)
  case DIAGRAM_MOVE:return settings_text("摇杆","Sticks");
  case DIAGRAM_COMBAT:return settings_text("肩键","Shoulder buttons");
  case DIAGRAM_ACTION:return settings_text("A B X Y 和摇杆按下","A B X Y, stick presses");
  case DIAGRAM_MENU:return settings_text("+ − 和十字键","+ − & d-pad");
#else
#if defined(GAME_EOW)
  case DIAGRAM_MOVE:return settings_text("摇杆","Sticks");
  case DIAGRAM_COMBAT:return settings_text("肩键","Shoulder buttons");
  case DIAGRAM_ACTION:return settings_text("A B X Y 和摇杆按下","A B X Y, stick presses");
  case DIAGRAM_MENU:return settings_text("+ − 和十字键","+ − & d-pad");
#else
  case DIAGRAM_MOVE:return settings_text("移动和视角","Moving & camera");
#if defined(GAME_ACNH)
  case DIAGRAM_COMBAT:return settings_text("工具（十字键）","Tools (d-pad)");
#else
  case DIAGRAM_COMBAT:return settings_text("战斗","Combat");
#endif
  case DIAGRAM_ACTION:return settings_text("动作","Actions");
#if defined(GAME_ACNH)
  case DIAGRAM_MENU:return settings_text("菜单和狸端","Menus & NookPhone");
#else
  case DIAGRAM_MENU:return settings_text("菜单和十字键","Menus & d-pad");
#endif
#endif
#endif
 }
 return @"";
}
#if defined(GAME_LM3)
/* The mouse drawing's title: this game has no mouse mode; its buttons click as the keyboard layout says. */
static NSString *diagram_mouse_title(void) { return settings_text("鼠标","Mouse"); }
#define DIAGRAM_MOUSE_MOVE (-1)   /* moving the mouse does nothing in this game */
/* The right stick's callout on the controller drawing: the stick itself, as this game's uses are not named
   (README.md "Keys"). */
static NSString *diagram_right_stick_text(void) { return settings_text("右摇杆方向","Directions"); }
#else
#if defined(GAME_EOW)
/* The mouse drawing's title: this game has no mouse mode; its buttons click as the keyboard layout says. */
static NSString *diagram_mouse_title(void) { return settings_text("鼠标","Mouse"); }
#define DIAGRAM_MOUSE_MOVE (-1)   /* moving the mouse does nothing in this game */
/* The right stick's callout on the controller drawing: the stick itself, as this game's uses are not named
   (README.md "Keys"). */
static NSString *diagram_right_stick_text(void) { return settings_text("右摇杆方向","Directions"); }
#else
#if defined(GAME_ACNH)
/* The mouse drawing's title: this game has no mouse mode; its buttons click as the keyboard layout says. */
static NSString *diagram_mouse_title(void) { return settings_text("鼠标","Mouse"); }
#define DIAGRAM_MOUSE_MOVE (-1)   /* moving the mouse does nothing in this game */
#else
/* The mouse drawing's title: whether mouse mode (runtime/gamepad.m, the Input page) is on. */
static NSString *diagram_mouse_title(void) {
 return runtime_mouse_enabled()?settings_text("鼠标","Mouse"):settings_text("鼠标（鼠标操作未开）","Mouse (mouse mode is off)");
}
#define DIAGRAM_MOUSE_MOVE KEYMAP_CAMERA_UP   /* moving the mouse turns the camera (mouse mode) */
#endif
/* The right stick's callout on the controller drawing. */
static NSString *diagram_right_stick_text(void) { return settings_text("视角","Camera"); }
#endif
#endif
