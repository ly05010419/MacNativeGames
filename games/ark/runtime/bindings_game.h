/* Tears of the Kingdom, Breath of the Wild (GAME_BOTW), Donkey Kong Bananza and Pokemon Pokopia: what the settings panel's key bindings drawings (bindings_diagram.h, shared/) write and how they colour it:
   the kind of each action (moving and camera, combat, actions, menus: DIAGRAM_* there), the few words on a key, the
   legend's words, the mouse's title and what moving it does, and the right stick's callout. Included by bindings_diagram.h
   after the kinds and their colours. */
#pragma once

static int diagram_kind(int action) {
 if(action<0)return DIAGRAM_NONE;
 if(action==KEYMAP_SCREENSHOT)return DIAGRAM_SYSTEM;
 if(action>=KEYMAP_MOVE_UP)return DIAGRAM_MOVE;
#ifdef GAME_ARK
 if(action==KEYMAP_ZR||action==KEYMAP_ZL||action==KEYMAP_R||action==KEYMAP_Y)return DIAGRAM_COMBAT;
 if(action==KEYMAP_B||action==KEYMAP_PLUS||action==KEYMAP_MINUS||(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN))return DIAGRAM_MENU;
#else
 if(action==KEYMAP_Y||action==KEYMAP_ZR||action==KEYMAP_ZL)return DIAGRAM_COMBAT;
 if(action==KEYMAP_PLUS||action==KEYMAP_MINUS||(action>=KEYMAP_DLEFT&&action<=KEYMAP_DDOWN))return DIAGRAM_MENU;
#endif
 return DIAGRAM_ACTION;
}
/* The few words written on a key (a line break where two do not fit). */
static NSString *diagram_action_short(int action) {
#ifdef GAME_ARK
 switch(action){
  case KEYMAP_A:return settings_text("跳跃\n确认","Jump\nConfirm");
  case KEYMAP_B:return settings_text("背包\n返回","Bag\nCancel");
  case KEYMAP_X:return settings_text("交互\n采集","Use\nHarvest");
  case KEYMAP_Y:return settings_text("装弹","Reload");
  case KEYMAP_ZR:return settings_text("攻击","Attack");
  case KEYMAP_ZL:return settings_text("瞄准","Aim");
  case KEYMAP_L:return settings_text("L组合","L Mod");
  case KEYMAP_R:return settings_text("副攻击","Alt Fire");
  case KEYMAP_LSTICK:return settings_text("冲刺","Sprint");
  case KEYMAP_RSTICK:return settings_text("蹲/趴","Crouch");
  case KEYMAP_PLUS:return settings_text("暂停","Pause");
  case KEYMAP_MINUS:return settings_text("地图","Map");
  case KEYMAP_DLEFT:return settings_text("十字 ←","D-pad ←");
  case KEYMAP_DUP:return settings_text("十字 ↑","D-pad ↑");
  case KEYMAP_DRIGHT:return settings_text("十字 →","D-pad →");
  case KEYMAP_DDOWN:return settings_text("十字 ↓","D-pad ↓");
  case KEYMAP_MOVE_UP:return settings_text("前进","Forward");
  case KEYMAP_MOVE_DOWN:return settings_text("后退","Back");
  case KEYMAP_MOVE_LEFT:return settings_text("左移","Left");
  case KEYMAP_MOVE_RIGHT:return settings_text("右移","Right");
  case KEYMAP_CAMERA_UP:return settings_text("视角 ↑","Cam ↑");
  case KEYMAP_CAMERA_DOWN:return settings_text("视角 ↓","Cam ↓");
  case KEYMAP_CAMERA_LEFT:return settings_text("视角 ←","Cam ←");
  case KEYMAP_CAMERA_RIGHT:return settings_text("视角 →","Cam →");
  case KEYMAP_SCREENSHOT:return settings_text("截图","Screen\nshot");
 }
 return @"";
#else
 switch(action){
  case KEYMAP_A:return settings_text("确认","Confirm");
  case KEYMAP_B:return settings_text("冲刺\n取消","Sprint\nCancel");
  case KEYMAP_X:return settings_text("跳跃","Jump");
  case KEYMAP_Y:return settings_text("攻击","Attack");
  case KEYMAP_ZR:return settings_text("弓","Bow");
  case KEYMAP_ZL:return settings_text("锁定","Lock on");
#ifdef GAME_BOTW
  case KEYMAP_L:return settings_text("希卡石","Rune");
#else
  case KEYMAP_L:return settings_text("能力","Ability");
#endif
  case KEYMAP_R:return settings_text("投掷","Throw");
  case KEYMAP_LSTICK:return settings_text("蹲下","Crouch");
  case KEYMAP_RSTICK:return settings_text("主视角","Look");
  case KEYMAP_PLUS:return settings_text("菜单","Menu");
  case KEYMAP_MINUS:return settings_text("地图","Map");
  case KEYMAP_DLEFT:return settings_text("十字 ←","D-pad ←");
  case KEYMAP_DUP:return settings_text("十字 ↑","D-pad ↑");
  case KEYMAP_DRIGHT:return settings_text("十字 →","D-pad →");
  case KEYMAP_DDOWN:return settings_text("十字 ↓","D-pad ↓");
  case KEYMAP_MOVE_UP:return settings_text("前进","Forward");
  case KEYMAP_MOVE_DOWN:return settings_text("后退","Back");
  case KEYMAP_MOVE_LEFT:return settings_text("左移","Left");
  case KEYMAP_MOVE_RIGHT:return settings_text("右移","Right");
  case KEYMAP_CAMERA_UP:return settings_text("视角 ↑","Cam ↑");
  case KEYMAP_CAMERA_DOWN:return settings_text("视角 ↓","Cam ↓");
  case KEYMAP_CAMERA_LEFT:return settings_text("视角 ←","Cam ←");
  case KEYMAP_CAMERA_RIGHT:return settings_text("视角 →","Cam →");
  case KEYMAP_SCREENSHOT:return settings_text("截图","Screen\nshot");
 }
 return @"";
#endif
}
/* The legend's words for the four kinds of action (the panel's and the unused inputs' are the same in every game). */
static NSString *diagram_kind_name(int kind) {
 switch(kind){
  case DIAGRAM_MOVE:return settings_text("移动和视角","Moving & camera");
  case DIAGRAM_COMBAT:return settings_text("战斗","Combat");
  case DIAGRAM_ACTION:return settings_text("动作","Actions");
  case DIAGRAM_MENU:return settings_text("菜单和十字键","Menus & d-pad");
 }
 return @"";
}
/* The mouse drawing's title: whether mouse mode (runtime/gamepad.m, the Input page) is on. */
static NSString *diagram_mouse_title(void) {
 return runtime_mouse_enabled()?settings_text("鼠标","Mouse"):settings_text("鼠标（鼠标操作未开）","Mouse (mouse mode is off)");
}
#define DIAGRAM_MOUSE_MOVE KEYMAP_CAMERA_UP   /* moving the mouse turns the camera (mouse mode) */
/* The right stick's callout on the controller drawing. */
static NSString *diagram_right_stick_text(void) { return settings_text("视角","Camera"); }
