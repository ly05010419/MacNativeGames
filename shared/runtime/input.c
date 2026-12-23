#if defined(GAME_LM3)
#include <math.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
/* Native keyboard and macOS gamepad backed full-key controller. State ABI follows libnx HID. */
#if defined(GAME_MVDK) || defined(GAME_WONDER)
#include <TargetConditionals.h>
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV)
#elif defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
#include <TargetConditionals.h>
#else
#if defined(GAME_ALC)
#include <TargetConditionals.h>
#endif
#endif
#endif
#include "runtime.h"
#include "exit_reason.h"   /* mng_close_because: the close command names itself */
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_XC3)
#include "game_version.h"   /* GAME_XC3: this port's extra hid functions below */
#endif
#endif
#include "autoload.h"
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#include "world_survey.h"
#elif defined(GAME_LM3)
#include "world_survey.h"
#include "keyboard_map.h"
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
#include "world_survey.h"
#elif defined(GAME_XC3)
#include "world_survey.h"
#include "keyboard_map.h"
#elif defined(GAME_PSV)
#else
#include "world_survey.h"
#if defined(GAME_ALC) || defined(GAME_EOW)
#include "keyboard_map.h"
#elif defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
#include "keyboard_map.h"
#elif defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include "keyboard_map.h"
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include "keyboard_map.h"
#endif
#endif
#endif
#endif
#endif
#endif
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
#else
#if defined(GAME_PLA)
#include <time.h>
#endif
#endif
#include <stdatomic.h>
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI)
#elif defined(GAME_WONDER)
#include <sys/stat.h>
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
#elif defined(GAME_XC3)
#include <sys/stat.h>
#elif defined(GAME_PSV)
#include <mach/mach.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#else
#if defined(GAME_ALC)
#include <sys/stat.h>
#elif defined(GAME_EOW) || defined(GAME_XCX)
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#include <sys/stat.h>
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
#include <sys/stat.h>
#endif
#endif
#endif
#endif
#endif
#endif
typedef struct{int64_t sampling;uint64_t buttons;int32_t lx,ly,rx,ry;uint32_t attributes,pad;} NpadState;
_Static_assert(sizeof(NpadState)==40,"Npad full-key ABI");
static pthread_mutex_t inputLock=PTHREAD_MUTEX_INITIALIZER;
static unsigned char keys[128];static uint64_t pending;
#if defined(GAME_MVDK)
static uint32_t styles=1;static bool enabled,allowed=true,allowed2;static int holdType;   /* allowed2: the game lists controller No. 2 (id 1) */
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#elif defined(GAME_LM3)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). It is also the player's default layout (keyboard_map.h keymap_default). */
#elif defined(GAME_ORI) || defined(GAME_WONDER)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#elif defined(GAME_TOMODACHI)
extern unsigned runtime_title_map_key(unsigned) __attribute__((weak_import));
extern uint64_t runtime_title_map_buttons(uint64_t) __attribute__((weak_import));
extern int runtime_title_input_blocked(void) __attribute__((weak_import));
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#elif defined(GAME_XC3)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). */
#else
#if defined(GAME_ALC)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). */
#elif defined(GAME_EOW)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). It is also the player's default layout (keyboard_map.h keymap_default). */
#elif defined(GAME_XCX)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#else
#if defined(GAME_ACNH)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). */
#elif defined(GAME_KIRBY)
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static uint32_t styles=1;static bool enabled;static int holdType;
static unsigned allowed=3,disconnected;    /* one bit per supported full-key player, bit 0 also covers handheld */
static int players=1;
static int64_t sample;static uint64_t padSeen[2];
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static uint32_t styles=1;static bool enabled;static int holdType;
static unsigned allowed=3,disconnected;    /* one bit per supported full-key player, bit 0 also covers handheld */
static int players=1;
static int64_t sample;static uint64_t padSeen[2];
/* Scripted and auto-load presses (runtime_input_key_synthetic: TOTK_INPUT_SCRIPT, TOTK_INPUT_FILE, autoload.c) keep this
   fixed layout, whatever the player's, so test scripts mean the same keys on every Mac: J A, K / Space B, I X, U Y, Q / E
   L / R, Option / Shift ZL / ZR, Return +, Tab / Esc -, F T H G the d-pad, Z / C the stick presses; W A S D and the arrow
   keys the sticks (pad_states). */
#else
static uint32_t styles=1;static bool enabled,allowed=true;static int holdType;
static int64_t sample;static uint64_t padSeen;
/* F/T/H/G map the D-pad left/up/right/down, keeping both analog-stick mappings independent. */
#endif
#endif
#endif
#endif
#endif
#endif
static uint64_t button(unsigned code){switch(code){case 38:return 1;case 40:case 49:return 2;case 34:return 4;case 32:return 8;case 6:return 16;case 8:return 32;case 12:return 64;case 14:return 128;case 58:return 256;case 56:return 512;case 36:return 1024;case 48:case 53:return 2048;case 3:return 4096;case 17:return 8192;case 4:return 16384;case 5:return 32768;default:return 0;}}
#if defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
/* Real user input (a window key, a controller button, a stick pushed past half) stops TOTK_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (TOTK_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#elif defined(GAME_LM3)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held);pending|=out.buttons&~heldOut.buttons;heldOut=out;}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
/* Real user input (a window key, a controller button, a stick pushed past half) stops TOTK_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (TOTK_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT)
/* Real user input (a window key, a controller button, a stick pushed past half) stops TOTK_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (TOTK_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#elif defined(GAME_XC3)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* The Switch buttons the held keys drive, for runtime_keyboard_buttons, which takes no lock (the mouse ticks under the
   gamepad's lock, which is taken inside inputLock): the script keys' fixed layout and the player's (after PR #1210). */
static _Atomic uint64_t heldButtons;
static void held_buttons_locked(void){uint64_t b=heldOut.buttons;for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);atomic_store(&heldButtons,b);}
uint64_t runtime_keyboard_buttons(void){return atomic_load(&heldButtons);}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held,runtime_mouse_enabled());pending|=out.buttons&~heldOut.buttons;heldOut=out;held_buttons_locked();}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
/* Real user input (a window key, a controller button, a stick pushed past half) stops TOTK_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (TOTK_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#elif defined(GAME_PSV)
/* Real user input (a window key, a controller button, a stick pushed past half) stops PSV_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (PSV_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#else
#if defined(GAME_ALC)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* The Switch buttons the held keys drive, for runtime_keyboard_buttons, which takes no lock (the mouse ticks under the
   gamepad's lock, which is taken inside inputLock): the script keys' fixed layout and the player's (after PR #1210). */
static _Atomic uint64_t heldButtons;
static void held_buttons_locked(void){uint64_t b=heldOut.buttons;for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);atomic_store(&heldButtons,b);}
uint64_t runtime_keyboard_buttons(void){return atomic_load(&heldButtons);}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held,runtime_mouse_enabled());pending|=out.buttons&~heldOut.buttons;heldOut=out;held_buttons_locked();}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
#elif defined(GAME_EOW)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held);pending|=out.buttons&~heldOut.buttons;heldOut=out;}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
#elif defined(GAME_XCX)
#else
#if defined(GAME_ACNH)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held);pending|=out.buttons&~heldOut.buttons;heldOut=out;}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
#elif defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* The Switch buttons the held keys drive, for runtime_keyboard_buttons, which takes no lock (the mouse ticks under the
   gamepad's lock, which is taken inside inputLock): the script keys' fixed layout and the player's (after PR #1210). */
static _Atomic uint64_t heldButtons;
static void held_buttons_locked(void){uint64_t b=heldOut.buttons;for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);atomic_store(&heldButtons,b);}
uint64_t runtime_keyboard_buttons(void){return atomic_load(&heldButtons);}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held,runtime_mouse_enabled());pending|=out.buttons&~heldOut.buttons;heldOut=out;held_buttons_locked();}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* The player's keys and mouse buttons go through their layout (keyboard_map.h, keyboard.txt next to controls.txt, the
   settings panel's key bindings). held: inputs down (keys 0-127, mouse buttons 128-132); heldOut what they drive. */
static KeyMap keyMap;static int keyMapLoaded;
static unsigned char held[KEYMAP_INPUTS];static KeyMapOutput heldOut;
static void keymap_load_locked(void){
 if(keyMapLoaded)return;keyMapLoaded=1;keymap_default(&keyMap);
 char text[8192];if(!runtime_setting_word("keyboard.txt",text,sizeof text)){fprintf(stderr,"[totk-input] keyboard layout: default\n");return;}
 const char *error=NULL;int line=keymap_parse(text,&keyMap,&error);
 if(line)fprintf(stderr,"[totk-input] keyboard.txt line %d: %s; using the default keyboard layout\n",line,error);
 else fprintf(stderr,"[totk-input] keyboard layout: keyboard.txt\n");
}
/* The Switch buttons the held keys drive, for runtime_keyboard_buttons, which takes no lock (the mouse ticks under the
   gamepad's lock, which is taken inside inputLock): the script keys' fixed layout and the player's (after PR #1210). */
static _Atomic uint64_t heldButtons;
static void held_buttons_locked(void){uint64_t b=heldOut.buttons;for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);atomic_store(&heldButtons,b);}
uint64_t runtime_keyboard_buttons(void){return atomic_load(&heldButtons);}
/* inputLock held: what the held inputs drive now; a press shorter than one game read is latched in pending. */
static void held_changed_locked(void){keymap_load_locked();KeyMapOutput out=keymap_apply(&keyMap,held,runtime_mouse_enabled());pending|=out.buttons&~heldOut.buttons;heldOut=out;held_buttons_locked();}
void runtime_keymap_get(KeyMap *out){pthread_mutex_lock(&inputLock);keymap_load_locked();*out=keyMap;pthread_mutex_unlock(&inputLock);}
/* The settings panel's key bindings: in force at once and saved (keyboard.txt); reset: the default, the file removed. */
void runtime_keymap_set(const KeyMap *map){
 char text[8192];int n=keymap_format(map,text,sizeof text);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=*map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(n>0)runtime_setting_save("keyboard.txt",text,"keyboard layout");
}
void runtime_keymap_reset(void){
 KeyMap map;keymap_default(&map);
 pthread_mutex_lock(&inputLock);keyMapLoaded=1;keyMap=map;held_changed_locked();pthread_mutex_unlock(&inputLock);
 runtime_setting_remove("keyboard.txt");fprintf(stderr,"[totk-input] keyboard layout: default (reset)\n");
}
#endif
#endif
#endif
#endif
/* Real user input (a window key, a controller button, a stick pushed past half) stops TOTK_AUTOLOAD and is logged at most
   once a minute. In an agent's test session (TOTK_SLOT_OWNER other than user) the line says the user is playing it: its
   save is a copy, its scripted measurement is void, and its script must not close the game under the user
   (2026-10-15: the user played 12 minutes in a test window and the script closed it at its time limit). */
#endif
#endif
static void user_input(const char *what){
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
 runtime_survey_cancel_user();
#else
#if defined(GAME_PSV)
#else
 runtime_survey_cancel_user();
#endif
#endif
 runtime_autoload_user_input();
 static _Atomic uint64_t last;uint64_t now=runtime_now_ns(),prev=atomic_load(&last);
 if(prev&&now-prev<60000000000ull)return;if(!atomic_compare_exchange_strong(&last,&prev,now))return;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
 const char *owner=getenv("TOTK_SLOT_OWNER");bool agent=owner&&*owner&&strcmp(owner,"user");
#else
#if defined(GAME_PSV)
 const char *owner=getenv("PSV_SLOT_OWNER");bool agent=owner&&*owner&&strcmp(owner,"user");
#else
 const char *owner=getenv("TOTK_SLOT_OWNER");bool agent=owner&&*owner&&strcmp(owner,"user");
#endif
#endif
 fprintf(stderr,"[input] user input (%s)%s%s\n",what,agent?": the user is playing this test session of ":"",agent?owner:"");
}
#if defined(GAME_MVDK)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Key 6 (key code 22) cycles the controller type: auto -> Xbox ->
   PlayStation -> Switch (runtime_gamepad_type_cycle, gamepad.m). Key 7 (key code 26) turns mouse mode on / off
   (runtime_mouse_toggle, gamepad.m; the window holds the pointer: frontend.m). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21, KEY_PAD_TYPE_CYCLE = 22, KEY_TAA_TOGGLE = 23, KEY_MOUSE_TOGGLE = 26 };   /* 21: key 4, 16:9 -> fit to the window -> 21:9 (aspect_patch.h); 22: key 6; 23: key 5, MetalFX temporal anti-aliasing (totk_taa.m) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();
 if(press&&code==KEY_TAA_TOGGLE){extern void taa_toggle(void);taa_toggle();}
 if(press&&code==KEY_PAD_TYPE_CYCLE)runtime_gamepad_type_cycle();
 if(press&&code==KEY_MOUSE_TOGGLE)runtime_mouse_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_LM3)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-4 (MetalFX frame interpolation, the 2K picture modes, ultrawide) are no shortcuts any more: none
   of them did anything in this game (game_patches.c answered "unavailable"), and the panel replaces the reminder box. */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
/* The screenshot action (keyboard_map.h KEYMAP_SCREENSHOT, P by default; as games/totk, user 2026-11-11): a press of one of
   its inputs takes the capture button's picture (gamepad.m runtime_capture_press -> screenshot.h). Its inputs drive nothing
   in the game (keymap_apply). */
static int screenshot_input_locked(int input){return keymap_action_of(&keyMap,input,NULL)==KEYMAP_SCREENSHOT;}
static void screenshot_input(int input){
 const char *name=keymap_input_name(input);fprintf(stderr,"[totk-input] screenshot: %s\n",name?name:"?");
 if(runtime_capture_press)runtime_capture_press();
}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();int shot=press&&screenshot_input_locked((int)code);pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(shot)screenshot_input((int)code);
}
/* A mouse button over the game window (frontend.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);int press=down&&!held[KEYMAP_MOUSE_FIRST+button];held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();
 int shot=press&&screenshot_input_locked(KEYMAP_MOUSE_FIRST+button);pthread_mutex_unlock(&inputLock);
 if(shot)screenshot_input(KEYMAP_MOUSE_FIRST+button);
}
extern void runtime_front_control_test(const char *) __attribute__((weak_import));
/* Cheats (cheats.c): the buttons held now (keyboard, mouse and controller), in the npad bit order. */
uint64_t runtime_input_buttons(void){uint64_t b=0;pthread_mutex_lock(&inputLock);for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);b|=heldOut.buttons;pthread_mutex_unlock(&inputLock);
 return b|runtime_gamepad_held();}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_ORI)
/* Exact modifier matching and one action per press, shared by live and diagnostic input.
   Consumed shortcut keys never enter the emulated controller. */
enum { KEY_INTERP_TOGGLE=19, KEY_OUTPUT_MODE_CYCLE=20, KEY_ASPECT_TOGGLE=21 };
extern int runtime_controls_handle_key(unsigned,unsigned) __attribute__((weak_import));
extern int runtime_controls_active(void) __attribute__((weak_import));
extern void runtime_front_control_test(const char *) __attribute__((weak_import));
static unsigned char pressedKeys[128],shortcutHeld[128];
static void input_key_modifiers(unsigned code,int down,unsigned modifiers){
 if(code>=128)return;
 pthread_mutex_lock(&inputLock);
 int press=down&&!pressedKeys[code],held=shortcutHeld[code];pressedKeys[code]=(unsigned char)!!down;
 if(!down)shortcutHeld[code]=0;
 pthread_mutex_unlock(&inputLock);
 if(held)return;
 if(press&&runtime_controls_handle_key&&runtime_controls_handle_key(code,modifiers)){
  pthread_mutex_lock(&inputLock);shortcutHeld[code]=1;pthread_mutex_unlock(&inputLock);return;
 }
 pthread_mutex_lock(&inputLock);if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(!runtime_controls_active||!runtime_controls_active()){
  if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
  if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *,int);dm_gfx_set_flag("mfx_interp",-1);}
  if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
  if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();
 }
}
void runtime_input_key_synthetic(unsigned code,int down){input_key_modifiers(code,down,0);}
void runtime_input_key_modifiers(unsigned code,int down,unsigned modifiers){if(down&&code<128)user_input("keyboard");input_key_modifiers(code,down,modifiers);}
void runtime_input_key(unsigned code,int down){runtime_input_key_modifiers(code,down,0);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(pressedKeys,0,sizeof(pressedKeys));memset(shortcutHeld,0,sizeof(shortcutHeld));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
/* Cheats (cheats.c): the buttons held now (keyboard and controller), in the npad bit order. */
uint64_t runtime_input_buttons(void){uint64_t b=0;pthread_mutex_lock(&inputLock);for(unsigned i=0;i<128;i++)if(keys[i])b|=button(i);pthread_mutex_unlock(&inputLock);
 return b|runtime_gamepad_held();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_TOMODACHI)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 (Mac key code 18) toggles the MetalFX spatial upscaler. Key 2 (key code 19) cycles MetalFX frame
   interpolation: off -> 30+30 -> half the refresh rate -> uncapped. Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off. Key 4 (key code 21) hides or shows the FPS, shader-count and system-load boxes
   together. Key 5 (key code 22) toggles the shortcut reminder. Held-key repeats do not toggle. */
enum { KEY_MFX_TOGGLE = 18, KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_OVERLAY_TOGGLE = 21 };
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;if(runtime_title_map_key)code=runtime_title_map_key(code);if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_MFX_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_upscale",-1);}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_OVERLAY_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("overlays",-1);}
}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_WONDER)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m: overlay, frame interpolation, picture, aspect
   ratio, edge smoothing, controller type, mouse); held-key repeats do not toggle it. Keys 2-7 are no shortcuts any more
   (user 2026-10-25: the panel replaces them). */
enum { KEY_SETTINGS = 18 };
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#else
#if defined(GAME_OT0)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21 };   /* 21: key 4, ultrawide on / off (aspect_patch.h) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_XC3)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-7 are no shortcuts any more (user 2026-10-25: the panel replaces them). */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;held_buttons_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
}
/* A mouse button in mouse mode (runtime/gamepad.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();pthread_mutex_unlock(&inputLock);
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;held_buttons_locked();pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_PSV)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 opens and closes the settings panel (runtime/settings_panel.h). the earlier port's keys 2-4 (frame interpolation, 2K modes, ultrawide) are off
   in this port: interpolated frames are shown without the game's crop, so XC3's 1280x720 cutscenes, drawn in the corner
   of a 1920x1080 picture, came out in the top-left corner over old frames (seen in play, PR #1309); 2K modes and ultrawide
   have nothing behind them for this game (game_patches.c). */
/* Key 0 marks a glitch the player sees: the game frame two frames on as glitch-<time>.png, with frame interpolation on also
   the next interpolated frame as glitch-<time>-interp.png, a Metal capture of that frame
   as glitch-<time>.gputrace (only when the game started with MTL_CAPTURE_ENABLED=1; read it with gpudebug or Xcode), and
   a [glitch] line in the log. Files go to PSV_GLITCH_DIR, else logs/ in the work folder (make boot), else
   ~/Library/Logs/MacNativeGames (the app). */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void dm_gfx_gpucapture_next(const char *path);
static void glitch_mark(void){
 char dir[900],png[1000],trace[1000],stamp[32];const char *d=getenv("PSV_GLITCH_DIR"),*home=getenv("HOME");
 if(d&&*d)snprintf(dir,sizeof dir,"%s",d);else if(!access("logs",W_OK))snprintf(dir,sizeof dir,"logs");
 else snprintf(dir,sizeof dir,"%s/Library/Logs/MacNativeGames",home?home:"/tmp");
 struct timespec ts;clock_gettime(CLOCK_REALTIME,&ts);time_t now=ts.tv_sec;size_t sl=strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",localtime(&now));
 snprintf(stamp+sl,sizeof stamp-sl,"-%03ld",ts.tv_nsec/1000000);   // milliseconds: two presses within one second kept only one file
 snprintf(png,sizeof png,"%s/glitch-%s.png",dir,stamp);snprintf(trace,sizeof trace,"%s/glitch-%s.gputrace",dir,stamp);
 fprintf(stderr,"[glitch] key 0: %s t=%.3f\n",png,runtime_now_ns()/1e9);   dm_gfx_shot_at(2,png);   // t: the clock of the PSV_FS_TIMING read windows
 {extern void dm_gfx_ishot_next(const char *path);char ip[1000];snprintf(ip,sizeof ip,"%s/glitch-%s-interp.png",dir,stamp);dm_gfx_ishot_next(ip);}
 if(getenv("MTL_CAPTURE_ENABLED"))dm_gfx_gpucapture_next(trace);}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18)runtime_settings_toggle();
 if(press&&code==29)glitch_mark();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[psv] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (PSV_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* PSV_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("PSV_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_PLA)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21, KEY_REALTIME_TOGGLE = 23 };   /* 23: key 5, experimental 60 fps track on / off (game_patches.c) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();
 if(press&&code==KEY_REALTIME_TOGGLE){extern void runtime_frame_step_toggle(void);runtime_frame_step_toggle();}}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Key 6 (key code 22) cycles the controller type: auto -> Xbox ->
   PlayStation -> Switch (runtime_gamepad_type_cycle, gamepad.m). Key 7 (key code 26) turns mouse mode on / off
   (runtime_mouse_toggle, gamepad.m; the window holds the pointer: frontend.m). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21, KEY_PAD_TYPE_CYCLE = 22, KEY_TAA_TOGGLE = 23, KEY_MOUSE_TOGGLE = 26 };   /* 21: key 4, 16:9 -> fit to the window -> 21:9 (aspect_patch.h); 22: key 6; 23: key 5, MetalFX temporal anti-aliasing (totk_taa.m) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();
 if(press&&code==KEY_TAA_TOGGLE){extern void taa_toggle(void);taa_toggle();}
 if(press&&code==KEY_PAD_TYPE_CYCLE)runtime_gamepad_type_cycle();
 if(press&&code==KEY_MOUSE_TOGGLE)runtime_mouse_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#else
#if defined(GAME_ALC)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). The number keys are this port's shortcuts, from either path, held-key repeats do not fire them:
   1 cycles the HUD (all lines / FPS only / off), 2 cycles MetalFX frame interpolation (off -> 30+30 -> half the refresh
   rate -> every frame), 3 turns the MetalFX output upscale on and off, 4 is reserved (TotK's aspect key; this game has
   no aspect patch). TotK's in-game settings panel is not ported, so key 1 does the HUD rather than opening it. */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY, KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21 };
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;held_buttons_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();
}
/* A mouse button in mouse mode (runtime/gamepad.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();pthread_mutex_unlock(&inputLock);
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;held_buttons_locked();pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#elif defined(GAME_EOW)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-4 (MetalFX frame interpolation, the 2K picture modes, ultrawide) are no shortcuts any more: none
   of them did anything in this game (game_patches.c answered "unavailable"), and the panel replaces the reminder box. */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
/* The screenshot action (keyboard_map.h KEYMAP_SCREENSHOT, P by default; as games/totk, user 2026-11-11): a press of one of
   its inputs takes the capture button's picture (gamepad.m runtime_capture_press -> screenshot.h). Its inputs drive nothing
   in the game (keymap_apply). */
static int screenshot_input_locked(int input){return keymap_action_of(&keyMap,input,NULL)==KEYMAP_SCREENSHOT;}
static void screenshot_input(int input){
 const char *name=keymap_input_name(input);fprintf(stderr,"[totk-input] screenshot: %s\n",name?name:"?");
 if(runtime_capture_press)runtime_capture_press();
}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();int shot=press&&screenshot_input_locked((int)code);pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(shot)screenshot_input((int)code);
}
/* A mouse button over the game window (frontend.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);int press=down&&!held[KEYMAP_MOUSE_FIRST+button];held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();
 int shot=press&&screenshot_input_locked(KEYMAP_MOUSE_FIRST+button);pthread_mutex_unlock(&inputLock);
 if(shot)screenshot_input(KEYMAP_MOUSE_FIRST+button);
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#elif defined(GAME_XCX)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21 };   /* 21: key 4, ultrawide on / off (aspect_patch.h) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#else
#if defined(GAME_ACNH)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-4 are no shortcuts any more (reported in play, PR #1305: the panel replaces them, as in games/totk). */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
/* The screenshot action (keyboard_map.h KEYMAP_SCREENSHOT, P by default; as games/totk, user 2026-11-11): a press of one of
   its inputs takes the capture button's picture (gamepad.m runtime_capture_press -> screenshot.h). Its inputs drive nothing
   in the game (keymap_apply). */
static int screenshot_input_locked(int input){return keymap_action_of(&keyMap,input,NULL)==KEYMAP_SCREENSHOT;}
static void screenshot_input(int input){
 const char *name=keymap_input_name(input);fprintf(stderr,"[totk-input] screenshot: %s\n",name?name:"?");
 if(runtime_capture_press)runtime_capture_press();
}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();int shot=press&&screenshot_input_locked((int)code);pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(shot)screenshot_input((int)code);
}
/* A mouse button over the game window (frontend.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);int press=down&&!held[KEYMAP_MOUSE_FIRST+button];held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();
 int shot=press&&screenshot_input_locked(KEYMAP_MOUSE_FIRST+button);pthread_mutex_unlock(&inputLock);
 if(shot)screenshot_input(KEYMAP_MOUSE_FIRST+button);
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#elif defined(GAME_KIRBY)
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21 };   /* 21: key 4, ultrawide on / off (aspect_patch.h) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-7 are no shortcuts any more (games/totk, user 2026-10-25: the panel replaces them). */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
/* The screenshot action (keyboard_map.h KEYMAP_SCREENSHOT, P by default; games/totk, user 2026-11-11): a press of one of its
   inputs takes the capture button's picture (gamepad.m runtime_capture_press -> screenshot.h). Its inputs drive nothing in
   the game (keymap_apply). */
static int screenshot_input_locked(int input){return keymap_action_of(&keyMap,input,NULL)==KEYMAP_SCREENSHOT;}
static void screenshot_input(int input){
 const char *name=keymap_input_name(input);fprintf(stderr,"[totk-input] screenshot: %s\n",name?name:"?");
 if(runtime_capture_press)runtime_capture_press();
}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;held_buttons_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();int shot=press&&screenshot_input_locked((int)code);pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(shot)screenshot_input((int)code);
}
/* A mouse button in mouse mode (runtime/gamepad.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);int press=down&&!held[KEYMAP_MOUSE_FIRST+button];held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();
 int shot=press&&screenshot_input_locked(KEYMAP_MOUSE_FIRST+button);pthread_mutex_unlock(&inputLock);
 if(shot)screenshot_input(KEYMAP_MOUSE_FIRST+button);
}
/* Both window focus loss and DisconnectNpad release held inputs and short presses. In 2P the
   guest can disconnect just one Npad, so leave the other player's latches and sticks intact. */
static void clear_input_locked(int player){
 if(player!=1){memset(keys,0,sizeof keys);memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;held_buttons_locked();}
 if(player<0){memset(padSeen,0,sizeof padSeen);runtime_gamepad_clear();}
 else{padSeen[player]=0;runtime_gamepad_clear_player(player);}
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);clear_input_locked(-1);pthread_mutex_unlock(&inputLock);}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Keys from the window are the user's (their layout); scripted and auto-load presses use the synthetic entry (the fixed
   layout above). Key 1 (Mac key code 18) opens and closes the settings panel (frontend.m) from either; held-key repeats do
   not toggle it. Keys 2-7 are no shortcuts any more (games/totk, user 2026-10-25: the panel replaces them). */
enum { KEY_SETTINGS = KEYMAP_SETTINGS_KEY };
/* The screenshot action (keyboard_map.h KEYMAP_SCREENSHOT, P by default; games/totk, user 2026-11-11): a press of one of its
   inputs takes the capture button's picture (gamepad.m runtime_capture_press -> screenshot.h). Its inputs drive nothing in
   the game (keymap_apply). */
static int screenshot_input_locked(int input){return keymap_action_of(&keyMap,input,NULL)==KEYMAP_SCREENSHOT;}
static void screenshot_input(int input){
 const char *name=keymap_input_name(input);fprintf(stderr,"[totk-input] screenshot: %s\n",name?name:"?");
 if(runtime_capture_press)runtime_capture_press();
}
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;held_buttons_locked();pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();}
void runtime_input_key(unsigned code,int down){
 if(code>=128)return;if(down)user_input("keyboard");
 pthread_mutex_lock(&inputLock);int press=down&&!held[code];held[code]=(unsigned char)!!down;held_changed_locked();int shot=press&&screenshot_input_locked((int)code);pthread_mutex_unlock(&inputLock);
 if(press&&code==KEY_SETTINGS)runtime_settings_toggle();
 if(shot)screenshot_input((int)code);
}
/* A mouse button in mouse mode (runtime/gamepad.m: 0 left, 1 right, 2 middle, 3 and 4 the side buttons). */
void runtime_input_mouse(int button,int down){
 if(button<0||button>=KEYMAP_MOUSE_BUTTONS)return;if(down)user_input("mouse");
 pthread_mutex_lock(&inputLock);int press=down&&!held[KEYMAP_MOUSE_FIRST+button];held[KEYMAP_MOUSE_FIRST+button]=(unsigned char)!!down;held_changed_locked();
 int shot=press&&screenshot_input_locked(KEYMAP_MOUSE_FIRST+button);pthread_mutex_unlock(&inputLock);
 if(shot)screenshot_input(KEYMAP_MOUSE_FIRST+button);
}
/* Both window focus loss and DisconnectNpad release held inputs and short presses. In 2P the
   guest can disconnect just one Npad, so leave the other player's latches and sticks intact. */
static void clear_input_locked(int player){
 if(player!=1){memset(keys,0,sizeof keys);memset(held,0,sizeof held);heldOut=(KeyMapOutput){0};pending=0;held_buttons_locked();}
 if(player<0){memset(padSeen,0,sizeof padSeen);runtime_gamepad_clear();}
 else{padSeen[player]=0;runtime_gamepad_clear_player(player);}
}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);clear_input_locked(-1);pthread_mutex_unlock(&inputLock);}
#else
/* Keys from the window are the user's; scripted and auto-load presses use the synthetic entry.
   Key 1 toggles the shortcut reminder in frontend.m. Key 2 (Mac key code 19) cycles MetalFX frame interpolation:
   off -> 30+30 -> half the refresh rate -> uncapped (totk_mfx.m). Key 3 (key code 20) cycles 2K modes:
   MetalFX 2K -> native 2K -> off (runtime_output_mode_cycle). Held-key repeats do not cycle. */
enum { KEY_INTERP_TOGGLE = 19, KEY_OUTPUT_MODE_CYCLE = 20, KEY_ASPECT_TOGGLE = 21 };   /* 21: key 4, ultrawide on / off (aspect_patch.h) */
void runtime_input_key_synthetic(unsigned code,int down){if(code>=128)return;pthread_mutex_lock(&inputLock);int press=down&&!keys[code];if(down&&!keys[code])pending|=button(code);keys[code]=(unsigned char)!!down;pthread_mutex_unlock(&inputLock);
 if(press&&code==18){extern void runtime_shortcut_help_toggle(void);runtime_shortcut_help_toggle();}
 if(press&&code==KEY_INTERP_TOGGLE){extern void dm_gfx_set_flag(const char *name,int v);dm_gfx_set_flag("mfx_interp",-1);}
 if(press&&code==KEY_OUTPUT_MODE_CYCLE)runtime_output_mode_cycle();
 if(press&&code==KEY_ASPECT_TOGGLE)runtime_aspect_toggle();}
void runtime_input_key(unsigned code,int down){if(down&&code<128)user_input("keyboard");runtime_input_key_synthetic(code,down);}
void runtime_input_clear(void){pthread_mutex_lock(&inputLock);memset(keys,0,sizeof(keys));pending=0;pthread_mutex_unlock(&inputLock);runtime_gamepad_clear();}
#endif
#endif
#endif
#endif
static void initialize(void){pthread_mutex_lock(&inputLock);enabled=true;pthread_mutex_unlock(&inputLock);fprintf(stderr,"[totk] native keyboard controller initialized\n");}
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* The keyboard and all docked pads share ID 0 until the game selects two players. Handheld always uses ID 0x20. */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* The keyboard and all docked pads share ID 0 until the game selects two players. Handheld always uses ID 0x20. */
#else
/* Docked: one full-key controller as player 1 (id 0, style bit 0). Handheld (TOTK_OPERATION_MODE=handheld, the iPhone):
   the same input is the handheld controller (id 0x20, style bit 1, joy-cons attached) and player 1 is not connected;
   the game reads only the handheld controller in that mode. */
#endif
#endif
#endif
#endif
/* TOTK_INPUT_LOG=1: one line per new (state kind, controller id, style set) the game reads (which pad the game uses). */
static void input_log(const char *what,uint32_t id){static int on=-1;static uint64_t seen[64];static unsigned n;if(on<0)on=getenv("TOTK_INPUT_LOG")!=NULL;if(!on)return;
#endif
#endif
 uint64_t k=(uint64_t)(uintptr_t)what<<32^id^(uint64_t)styles<<48;for(unsigned i=0;i<n;i++)if(seen[i]==k)return;if(n<64)seen[n++]=k;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#elif defined(GAME_PSV)
 fprintf(stderr,"[psv-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, allowed mask %#x)\n",what,id,styles,allowed);}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, allowed mask %#x)\n",what,id,styles,allowed);}
#else
 fprintf(stderr,"[totk-input] game reads %s for controller %#x (supported styles %#x, ids allowed %d)\n",what,id,styles,allowed);}
#endif
#endif
#endif
#endif
#endif
#endif
static uint32_t pad_id(void){return runtime_handheld_mode()?0x20u:0u;}
#if defined(GAME_MVDK)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=allowed2=false;for(uint64_t i=0;i<n;i++){if(ids[i]==pad_id())allowed=true;if(ids[i]==1)allowed2=true;}pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
/* Controller No. 2 (id 1, full key): the second Mac controller (gamepad.m), while the game lists that id. */
static bool player2_on(void){return enabled&&allowed2&&runtime_gamepad_player2_connected();}
static void player2_state(NpadState *state){RuntimeGamepadState pad;runtime_gamepad_read_player2(&pad);state->attributes=1;state->buttons=pad.buttons;state->lx=pad.lx;state->ly=pad.ly;state->rx=pad.rx;state->ry=pad.ry;}
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;if(*id==1&&pad_id()!=1)v=player2_on()?(styles&1u):0;pthread_mutex_unlock(&inputLock);return v;}
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id())allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id())allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#elif defined(GAME_PSV)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("PSV_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[psv-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id())allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id())allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#else
#if defined(GAME_ACNH)
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:(1u|4u|8u|16u);}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id()||ids[i]==0||ids[i]==0x20)allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){
    if(!id)runtime_fail("controller id pointer");
    input_log("style set",*id);
    pthread_mutex_lock(&inputLock);
    uint32_t v = 0;
    if(enabled && allowed && (*id == pad_id() || *id == 0 || *id == 0x20)){
        if (runtime_handheld_mode()) v = 2u;
        else if (styles & 4u) v = 4u;
        else v = 1u;
    }
    pthread_mutex_unlock(&inputLock);
    return v;
}
#elif defined(GAME_KIRBY)
/* Kirby: one controller of one kind. With the pad reported under several styles and under both ids 0 and 0x20 the game
   switched between them while playing (button prompts flashing, the car twitching, the world advancing ~2 frames in 7). */
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
static bool pad_id_ok(uint32_t id){return id==pad_id();}
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id()||ids[i]==0||ids[i]==0x20)allowed=true;pthread_mutex_unlock(&inputLock);}
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
static uint32_t style(const uint32_t *id){
    if(!id)runtime_fail("controller id pointer");
    input_log("style set",*id);
    pthread_mutex_lock(&inputLock);
    uint32_t v = 0;
    if(enabled && allowed && pad_id_ok(*id)) v = pad_style();
    pthread_mutex_unlock(&inputLock);
    return v;
}
#else
static uint32_t pad_style(void){return runtime_handheld_mode()?2u:1u;}
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static int pad_player(uint32_t id){if(id==pad_id())return 0;if(id==1&&!runtime_handheld_mode())return 1;return -1;}
static bool pad_active(int p){return p>=0&&(allowed&~disconnected&(1u<<p))&&(p==0||runtime_gamepad_second_connected());}
static void reconnect_pads(void){   /* inputLock held: discard presses accumulated while logically disconnected */
 for(int p=0;p<players;p++)if(disconnected&allowed&(1u<<p))clear_input_locked(players==1?-1:p);
 disconnected&=~allowed;
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static int pad_player(uint32_t id){if(id==pad_id())return 0;if(id==1&&!runtime_handheld_mode())return 1;return -1;}
static bool pad_active(int p){return p>=0&&(allowed&~disconnected&(1u<<p))&&(p==0||runtime_gamepad_second_connected());}
static void reconnect_pads(void){   /* inputLock held: discard presses accumulated while logically disconnected */
 for(int p=0;p<players;p++)if(disconnected&allowed&(1u<<p))clear_input_locked(players==1?-1:p);
 disconnected&=~allowed;
}
#endif
#endif
static void supported_ids(const uint32_t *ids,uint64_t n){if(n>10||(!ids&&n))runtime_fail("invalid controller ids");
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}
 pthread_mutex_lock(&inputLock);allowed=0;
 for(uint64_t i=0;i<n;i++){int p=pad_player(ids[i]);if(p>=0)allowed|=1u<<p;}
 reconnect_pads();
 if(players==2&&!(allowed&2))players=runtime_gamepad_set_players(1);
 pthread_mutex_unlock(&inputLock);}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}
 pthread_mutex_lock(&inputLock);allowed=0;
 for(uint64_t i=0;i<n;i++){int p=pad_player(ids[i]);if(p>=0)allowed|=1u<<p;}
 reconnect_pads();
 if(players==2&&!(allowed&2))players=runtime_gamepad_set_players(1);
 pthread_mutex_unlock(&inputLock);}
#else
 if(getenv("TOTK_INPUT_LOG")){char b[128];size_t o=0;for(uint64_t i=0;i<n&&o<100;i++)o+=(size_t)snprintf(b+o,sizeof b-o," %#x",ids[i]);b[o]=0;fprintf(stderr,"[totk-input] game supports controller ids:%s\n",b);}pthread_mutex_lock(&inputLock);allowed=false;for(uint64_t i=0;i<n;i++)if(ids[i]==pad_id())allowed=true;pthread_mutex_unlock(&inputLock);}
#endif
#endif
static void supported_styles(uint32_t value){pthread_mutex_lock(&inputLock);styles=value;pthread_mutex_unlock(&inputLock);}
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&pad_active(pad_player(*id))?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&pad_active(pad_player(*id))?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#else
static uint32_t style(const uint32_t *id){if(!id)runtime_fail("controller id pointer");input_log("style set",*id);pthread_mutex_lock(&inputLock);uint32_t v=enabled&&allowed&&*id==pad_id()?(styles&pad_style()):0;pthread_mutex_unlock(&inputLock);return v;}
#endif
#endif
#endif
#endif
#endif
#endif
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style);
static int full_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,1);}
static int handheld_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,2);}
#if defined(GAME_MVDK)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(*id==1&&pad_id()!=1){if(want_style==1&&(styles&1)&&player2_on())player2_state(&state);}else if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_LM3)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_ORI) || defined(GAME_WONDER)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_TOMODACHI)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=runtime_title_map_buttons?runtime_title_map_buttons(pad.buttons):pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_XC3)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_PLA)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){
 {static unsigned ncall[4]; static uint64_t t0; static unsigned lastb[4];
  int slot = want_style < 4 ? (int)want_style : 3;
  if(!t0)t0=runtime_now_ns(); ncall[slot]++;
  uint64_t now=runtime_now_ns();
  if(now-t0>2000000000ull&&getenv("PLA_INPUT_TRACE")){
   fprintf(stderr,"[totk-input] pad_states/s: full=%u handheld=%u | enabled=%d allowed=%d styles=%#x pad_id=%#x want=%u lastbtn=%#llx\n",
     ncall[1],ncall[2],(int)enabled,(int)allowed,styles,pad_id(),want_style,(unsigned long long)lastb[slot]);
   ncall[1]=ncall[2]=0;t0=now;} }
 if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&(*id==pad_id()||*id==0x20u||*id==0u)&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#else
#if defined(GAME_ALC) || defined(GAME_EOW)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_XCX)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#else
#if defined(GAME_ACNH)
static int joy_dual_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,4);}
static int joy_left_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,8);}
static int joy_right_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,16);}
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":want_style==4?"joy-dual state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};bool id_match=(!id||*id==pad_id()||*id==0||*id==0x20);if(enabled&&allowed&&id_match&&((want_style&pad_style())!=0)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#elif defined(GAME_KIRBY)
static int joy_dual_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,4);}
static int joy_left_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,8);}
static int joy_right_states(NpadState *out,int max,const uint32_t *id){return pad_states(out,max,id,16);}
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":want_style==4?"joy-dual state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};bool id_match=(!id||pad_id_ok(*id));if(enabled&&allowed&&id_match&&((want_style&pad_style())!=0)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};int player=pad_player(*id);if(enabled&&pad_active(player)&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;
 if(player==0){
  for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
  state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
  if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 }
 RuntimeGamepadState pad;runtime_gamepad_read_player(player,&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen[player]||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen[player]=pad.buttons;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};int player=pad_player(*id);if(enabled&&pad_active(player)&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;
 if(player==0){
  for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=heldOut.buttons|pending;pending=0;
  state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
  if(heldOut.lx)state.lx=heldOut.lx;if(heldOut.ly)state.ly=heldOut.ly;if(heldOut.rx)state.rx=heldOut.rx;if(heldOut.ry)state.ry=heldOut.ry;
 }
 RuntimeGamepadState pad;runtime_gamepad_read_player(player,&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen[player]||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen[player]=pad.buttons;
#else
static int pad_states(NpadState *out,int max,const uint32_t *id,uint32_t want_style){if(max<=0)return 0;if(id)input_log(want_style==2?"handheld state":"full-key state",*id);if(!out||!id)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);NpadState state={.sampling=++sample};if(enabled&&allowed&&*id==pad_id()&&want_style==pad_style()&&(styles&want_style)){
 state.attributes=1;for(unsigned i=0;i<128;i++)if(keys[i])state.buttons|=button(i);state.buttons|=pending;pending=0;
 state.lx=32767*((int)keys[2]-(int)keys[0]);state.ly=32767*((int)keys[13]-(int)keys[1]);state.rx=32767*((int)keys[124]-(int)keys[123]);state.ry=32767*((int)keys[126]-(int)keys[125]);
 RuntimeGamepadState pad;runtime_gamepad_read(&pad);state.buttons|=pad.buttons;
 if(pad.buttons&~padSeen||abs(pad.lx)>16384||abs(pad.ly)>16384||abs(pad.rx)>16384||abs(pad.ry)>16384)user_input("controller");padSeen=pad.buttons;
#endif
#endif
#endif
#endif
#endif
#endif
 if(abs(pad.lx)>abs(state.lx))state.lx=pad.lx;if(abs(pad.ly)>abs(state.ly))state.ly=pad.ly;
 if(abs(pad.rx)>abs(state.rx))state.rx=pad.rx;if(abs(pad.ry)>abs(state.ry))state.ry=pad.ry;
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_WONDER)
 }*out=state;pthread_mutex_unlock(&inputLock);return 1;}
#elif defined(GAME_TOMODACHI)
 }if(runtime_title_input_blocked&&runtime_title_input_blocked()){state.buttons=0;state.lx=state.ly=state.rx=state.ry=0;}
 if(getenv("TOMODACHI_INPUT_TRACE")){static uint64_t prev;if(state.buttons!=prev){fprintf(stderr,"[tomodachi-input] guest pad id=%#x buttons=%#llx connected=%u\n",*id,(unsigned long long)state.buttons,state.attributes);prev=state.buttons;}}
 *out=state;pthread_mutex_unlock(&inputLock);return 1;}
#else
#if defined(GAME_OT0) || defined(GAME_PSV) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 }*out=state;pthread_mutex_unlock(&inputLock);return 1;}
#elif defined(GAME_PLA)
 }*out=state;{static unsigned lastb2[4];int sl=want_style<4?(int)want_style:3;lastb2[sl]=state.buttons;}pthread_mutex_unlock(&inputLock);return 1;}
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
 }*out=state;pthread_mutex_unlock(&inputLock);return 1;}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 /* NpadButton stick directions (bits 16-23: L left/up/right/down, then R), which the Switch sets from the analog sticks
    past half deflection; Odyssey's camera tutorial left Mario lying with the analog values alone (2026-10-22). */
 const int t=16384;
 state.buttons|=(uint64_t)(state.lx<-t)<<16|(uint64_t)(state.ly>t)<<17|(uint64_t)(state.lx>t)<<18|(uint64_t)(state.ly<-t)<<19|
                (uint64_t)(state.rx<-t)<<20|(uint64_t)(state.ry>t)<<21|(uint64_t)(state.rx>t)<<22|(uint64_t)(state.ry<-t)<<23;
 }*out=state;pthread_mutex_unlock(&inputLock);
 if(getenv("TOTK_INPUT_TRACE")){
  static uint64_t previous;static int32_t sticks[4];
  int changed=state.lx!=sticks[0]||state.ly!=sticks[1]||state.rx!=sticks[2]||state.ry!=sticks[3];
  if(state.buttons!=previous||changed)fprintf(stderr,"[totk-input] guest controller %#x style %#x buttons %#llx L %d,%d R %d,%d sample %lld\n",*id,want_style,(unsigned long long)state.buttons,state.lx,state.ly,state.rx,state.ry,(long long)state.sampling);
  previous=state.buttons;sticks[0]=state.lx;sticks[1]=state.ly;sticks[2]=state.rx;sticks[3]=state.ry;
 }
 return 1;}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
 /* NpadButton stick directions (bits 16-23: L left/up/right/down, then R), which the Switch sets from the analog sticks
    past half deflection; Odyssey's camera tutorial left Mario lying with the analog values alone (2026-10-22). */
 const int t=16384;
 state.buttons|=(uint64_t)(state.lx<-t)<<16|(uint64_t)(state.ly>t)<<17|(uint64_t)(state.lx>t)<<18|(uint64_t)(state.ly<-t)<<19|
                (uint64_t)(state.rx<-t)<<20|(uint64_t)(state.ry>t)<<21|(uint64_t)(state.rx>t)<<22|(uint64_t)(state.ry<-t)<<23;
 }*out=state;
 if(player>=0&&want_style==pad_style()&&getenv("TOTK_INPUT_TRACE")){
  static NpadState previous[2];
  NpadState *last=&previous[player];
  if(state.buttons!=last->buttons||state.lx!=last->lx||state.ly!=last->ly||state.rx!=last->rx||state.ry!=last->ry)fprintf(stderr,"[totk-input] guest controller %#x style %#x buttons %#llx L %d,%d R %d,%d sample %lld\n",*id,want_style,(unsigned long long)state.buttons,state.lx,state.ly,state.rx,state.ry,(long long)state.sampling);
  *last=state;
 }
 pthread_mutex_unlock(&inputLock);return 1;}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
 /* NpadButton stick directions (bits 16-23: L left/up/right/down, then R), which the Switch sets from the analog sticks
    past half deflection; Odyssey's camera tutorial left Mario lying with the analog values alone (2026-10-22). */
 const int t=16384;
 state.buttons|=(uint64_t)(state.lx<-t)<<16|(uint64_t)(state.ly>t)<<17|(uint64_t)(state.lx>t)<<18|(uint64_t)(state.ly<-t)<<19|
                (uint64_t)(state.rx<-t)<<20|(uint64_t)(state.ry>t)<<21|(uint64_t)(state.rx>t)<<22|(uint64_t)(state.ry<-t)<<23;
 }*out=state;
 if(player>=0&&want_style==pad_style()&&getenv("TOTK_INPUT_TRACE")){
  static NpadState previous[2];
  NpadState *last=&previous[player];
  if(state.buttons!=last->buttons||state.lx!=last->lx||state.ly!=last->ly||state.rx!=last->rx||state.ry!=last->ry)fprintf(stderr,"[totk-input] guest controller %#x style %#x buttons %#llx L %d,%d R %d,%d sample %lld\n",*id,want_style,(unsigned long long)state.buttons,state.lx,state.ly,state.rx,state.ry,(long long)state.sampling);
  *last=state;
 }
 pthread_mutex_unlock(&inputLock);return 1;}
#else
 }*out=state;pthread_mutex_unlock(&inputLock);return 1;}
#endif
#endif
#endif
#endif
#endif
#endif
static int disconnected_states(NpadState *out,int max,const uint32_t *id){if(id)input_log("joy-con state",*id);if(max<=0)return 0;if(!out)runtime_fail("controller output pointer");pthread_mutex_lock(&inputLock);*out=(NpadState){.sampling=++sample};pthread_mutex_unlock(&inputLock);return 1;}
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
static void hold_type(int type){if(type<0||type>1)runtime_fail("invalid joy hold type");holdType=type;(void)holdType;}
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#else
#if defined(GAME_OT0)
static void hold_type(int type){if(type<0||type>1)runtime_fail("invalid joy hold type");holdType=type;}
static int get_hold_type(void){return holdType;}
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
static void hold_type(int type){if(type<0||type>1)runtime_fail("invalid joy hold type");holdType=type;(void)holdType;}
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#elif defined(GAME_PSV)
static void hold_type(int type){if(type<0||type>1)runtime_fail("invalid joy hold type");holdType=type;}
static int get_hold_type(void){return holdType;}
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode the earlier port disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#else
static void hold_type(int type){if(type<0||type>1)runtime_fail("invalid joy hold type");holdType=type;(void)holdType;}
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static int get_hold_type(void) { return holdType; }
static void strap_guide(void) {}
static void controller_support_default(void *arg) { if (arg) memset(arg, 0, 0xec); }
static void set_explain_text(void *a, const char *b, const uint32_t *c) { (void)a; (void)b; (void)c; }
static int get_joy_assignment(const uint32_t *id) { (void)id; return 0; }
static uint32_t set_joy_single(const uint32_t *id, int dev) { (void)id; (void)dev; return 0; }
static uint32_t get_supported_styles(void) { return 0x1f; }
static uint32_t swap_npad(const uint32_t *a, const uint32_t *b) { (void)a; (void)b; return 0; }
static void start_lr(void) {}
static void stop_lr(void) {}
static uint32_t get_six_axis_handles(uint32_t *handles, int count, const uint32_t *id, uint32_t style) {
    (void)id; (void)style;
    if (handles && count > 0) {
        for (int i = 0; i < count; i++) handles[i] = 1 + i;
    }
    return 0;
}
static uint32_t get_vibration_device_handles(uint32_t *handles, int count, const uint32_t *id, uint32_t style) {
    (void)id; (void)style;
    if (handles && count > 0) {
        for (int i = 0; i < count; i++) handles[i] = 1 + i;
    }
    return 0;
}
static uint32_t start_six_axis(const void *h) { (void)h; return 0; }
static uint32_t stop_six_axis(const void *h) { (void)h; return 0; }
static void get_six_axis_state(void *out, const void *h) { if (out) memset(out, 0, 0x60); (void)h; }
static bool is_six_axis_at_rest(const void *h) { (void)h; return true; }
static void get_quaternion(const void *self, float *q) { (void)self; if (q) { q[0]=0; q[1]=0; q[2]=0; q[3]=1.0f; } }
static uint32_t init_vibration(const void *h) { (void)h; return 0; }
static uint32_t send_vibration(const void *h, const void *v) { (void)h; (void)v; return 0; }
static uint32_t parse_vibration_file(void *info, void *ctx, const void *data, size_t size) { (void)info; (void)ctx; (void)data; (void)size; return 0; }
static uint32_t retrieve_vibration(void *val, int pos, void *ctx) { if (val) memset(val, 0, 16); (void)pos; (void)ctx; return 0; }
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static void disconnect(const uint32_t *id){
 if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);
 pthread_mutex_lock(&inputLock);
 int p=pad_player(*id);
 if(p<0||p>=players){pthread_mutex_unlock(&inputLock);return;}
 disconnected|=1u<<p;
 clear_input_locked(players==1?-1:p);pthread_mutex_unlock(&inputLock);
}
#else
#if defined(GAME_AOCX)
/* Age of Calamity reads the hold type back (nn::hid::GetNpadJoyHoldType, which the SDK asks the hid service for). */
static int get_hold_type(void){return holdType;}
static void disconnect(const uint32_t *id){
 if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);
 pthread_mutex_lock(&inputLock);
 int p=pad_player(*id);
 if(p<0||p>=players){pthread_mutex_unlock(&inputLock);return;}
 disconnected|=1u<<p;
 clear_input_locked(players==1?-1:p);pthread_mutex_unlock(&inputLock);
}
#elif defined(GAME_P5R) || defined(GAME_W3)
static void disconnect(const uint32_t *id){
 if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);
 pthread_mutex_lock(&inputLock);
 int p=pad_player(*id);
 if(p<0||p>=players){pthread_mutex_unlock(&inputLock);return;}
 disconnected|=1u<<p;
 clear_input_locked(players==1?-1:p);pthread_mutex_unlock(&inputLock);
}
#else
static void disconnect(const uint32_t *id){if(!id)runtime_fail("disconnect id");input_log("disconnect",*id);if(*id==pad_id()){   /* only the pad in use: in handheld mode TOTK disconnects player 1 */pthread_mutex_lock(&inputLock);allowed=false;pthread_mutex_unlock(&inputLock);runtime_input_clear();}}
#endif
#endif
#endif
#endif
#endif
#endif
/* Mouse and keyboard devices: the Mac keyboard drives the full-key controller, so the game sees no mouse
   (not connected) and a keyboard with no keys, avoiding duplicated input. Layouts follow the SDK (0x28 / 0x30 bytes). */
typedef struct{int64_t sampling;int32_t x,y,dx,dy,wx,wy;uint32_t buttons,attributes;} MouseState;
typedef struct{int64_t sampling;uint32_t modifiers,attributes;uint64_t keys[4];} KeyboardState;
_Static_assert(sizeof(MouseState)==40&&sizeof(KeyboardState)==48,"mouse/keyboard ABI");
static bool mouseReady,keyboardReady;
static void initialize_mouse(void){pthread_mutex_lock(&inputLock);mouseReady=true;pthread_mutex_unlock(&inputLock);}
static void initialize_keyboard(void){pthread_mutex_lock(&inputLock);keyboardReady=true;pthread_mutex_unlock(&inputLock);}
static int mouse_states(MouseState *out,int max){if(max<=0)return 0;if(!out)runtime_fail("mouse output pointer");pthread_mutex_lock(&inputLock);if(!mouseReady)runtime_fail("mouse used before InitializeMouse");*out=(MouseState){.sampling=++sample};pthread_mutex_unlock(&inputLock);return 1;}
static void keyboard_state(KeyboardState *out){if(!out)runtime_fail("keyboard output pointer");pthread_mutex_lock(&inputLock);if(!keyboardReady)runtime_fail("keyboard used before InitializeKeyboard");*out=(KeyboardState){.sampling=++sample};pthread_mutex_unlock(&inputLock);}
#if defined(GAME_MVDK)
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode. The controllers
   are already assigned here, so it returns at once: one player, or two while a second controller is player 2, player 1
   on the controller in use (ControllerSupportResultInfo: int8 player count, 3 bytes padding, uint32 selected id). */
#elif defined(GAME_LM3) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#else
#if defined(GAME_OT0) || defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#elif defined(GAME_PSV)
/* Controller support applet (the Switch's "connect controllers" screen). the earlier port opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#else
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* Common prefix of nn::hid::ControllerSupportArg. Single mode overrides the min/max range. */
typedef struct{int8_t min,max;uint8_t takeOver,leftJustify,permitJoyDual,singleMode;} ControllerSupportArgs;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Common prefix of nn::hid::ControllerSupportArg. Single mode overrides the min/max range. */
typedef struct{int8_t min,max;uint8_t takeOver,leftJustify,permitJoyDual,singleMode;} ControllerSupportArgs;
#else
/* Controller support applet (the Switch's "connect controllers" screen). TOTK opens it in handheld mode; there is
   exactly one controller here, so it returns at once: one player, on the controller in use (ControllerSupportResultInfo:
   int8 player count, 3 bytes padding, uint32 selected id). */
#endif
#endif
#endif
#endif
#endif
#endif
typedef struct{int8_t players;uint8_t pad[3];uint32_t selected;} ControllerSupportResult;
_Static_assert(sizeof(ControllerSupportResult)==8,"controller support result ABI");
#if defined(GAME_MVDK)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;pthread_mutex_lock(&inputLock);int8_t players=player2_on()?2:1;pthread_mutex_unlock(&inputLock);if(out)*out=(ControllerSupportResult){.players=players,.selected=pad_id()};
 fprintf(stderr,"[totk] controller support applet: %d player%s, player 1 on controller %#x\n",players,players>1?"s":"",pad_id());
 return 0;
}
/* Joy-Con assignment (single / dual, L+R pairing): the host's one controller is a full controller, never a split Joy-Con
   pair, so the modes have nothing to change and every assignment reads dual (NpadJoyAssignmentMode_Dual = 0). */
static void lr_assignment(void){}
static void joy_single(const uint32_t *id){(void)id;}
static int joy_assignment(const uint32_t *id){(void)id;return 0;}
static void swap_assignment(const uint32_t *a,const uint32_t *b){(void)a;(void)b;}
static unsigned char vibration_permitted(void){return 1;}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). The console's own seven-axis sensor (Labo VR) is absent on a Mac: it starts and
   stops without states. Gyroscope zero-drift mode and the dual Joy-Con assignment change nothing for the host controller.
   The one-argument controller applet returns at once, as the two-argument one does (one player). */
static uint32_t seven_axis_init(void *work,unsigned long size){(void)work;(void)size;fprintf(stderr,"[botw] seven-axis sensor: not present\n");return 0;}
static uint32_t seven_axis_ok(void){return 0;}
static void seven_axis_reset(void){}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void zero_drift_mode(const void *handle,const int *mode){(void)handle;(void)mode;}
static void joy_dual(const uint32_t *id){(void)id;}
static uint32_t show_controller_support_v1(const void *arg){return show_controller_support(NULL,arg);}
#endif
#elif defined(GAME_LM3)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* SDK 7.3.2 (Luigi's Mansion 3): single-sample npad reads, the touch screen, controller colours and the public
   vibration / six-axis entry points (TOTK's SDK only calls their nn::hid::detail forms). */
static void full_state(NpadState *out,const uint32_t *id){pad_states(out,1,id,1);}
static void handheld_state(NpadState *out,const uint32_t *id){pad_states(out,1,id,2);}
static void joycon_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static uint32_t supported_style_set(void){pthread_mutex_lock(&inputLock);uint32_t v=styles;pthread_mutex_unlock(&inputLock);return v;}
static void assignment_single(const uint32_t *id){(void)id;}
/* No touch screen on a Mac window: always zero touches (TouchScreenState<1>: sampling, count, reserved, one 40-byte touch). */
typedef struct{int64_t sampling;int32_t count,reserved;uint8_t touch[40];} TouchScreenState1;
_Static_assert(sizeof(TouchScreenState1)==56,"touch screen ABI");
static void touch_initialize(void){}
static void touch_state(TouchScreenState1 *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);*out=(TouchScreenState1){.sampling=++sample};pthread_mutex_unlock(&inputLock);}
typedef struct{uint32_t main,sub;} NpadColor;
static uint32_t pad_color(NpadColor *out,const uint32_t *id){if(!out||!id)return 0x2c6ca;*out=(NpadColor){0xff323232u,0xffffffffu};return 0;}
static uint32_t pad_colors(NpadColor *left,NpadColor *right,const uint32_t *id){if(!left||!right||!id)return 0x2c6ca;*left=*right=(NpadColor){0xff323232u,0xffffffffu};return 0;}
static uint32_t controller_support_plain(const void *arg){return show_controller_support(NULL,arg);}
/* With TOTK_RUMBLE / TOTK_GYRO off the game gets no handles; should it still call these, they do nothing. */
static void feedback_none(void){}
static void six_state_none(void *out,const void *handle){(void)handle;if(out)memset(out,0,0x60);}
static void vib_info_none(uint32_t *out,const void *handle){(void)handle;if(out)out[0]=out[1]=0;}
static unsigned char six_at_rest(const void *handle){(void)handle;return 1;}
static void *public_feedback(const char *name){
 static const struct{const char *name,*detail;void *off;} map[]={
  {"_ZN2nn3hid25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE","_ZN2nn3hid6detail25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE",feedback_none},
  {"_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE","_ZN2nn3hid6detail18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE",feedback_none},
  {"_ZN2nn3hid22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE","_ZN2nn3hid6detail22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE",vib_info_none},
  {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE",feedback_none},
  {"_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE",feedback_none},
  {"_ZN2nn3hid21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE",six_state_none}};
 for(unsigned i=0;i<sizeof(map)/sizeof(*map);i++)if(!strcmp(name,map[i].name)){void *on=runtime_hid_feedback_override(map[i].detail);return on?on:map[i].off;}
 return NULL;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#elif defined(GAME_ORI)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* SDK 7.3.2 (Luigi's Mansion 3): single-sample npad reads, the touch screen, controller colours and the public
   vibration / six-axis entry points (TOTK's SDK only calls their nn::hid::detail forms). */
static void full_state(NpadState *out,const uint32_t *id){pad_states(out,1,id,1);}
static void handheld_state(NpadState *out,const uint32_t *id){pad_states(out,1,id,2);}
static void joycon_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static uint32_t supported_style_set(void){pthread_mutex_lock(&inputLock);uint32_t v=styles;pthread_mutex_unlock(&inputLock);return v;}
static void assignment_single(const uint32_t *id){(void)id;}
/* No touch screen on a Mac window: always zero touches (TouchScreenState<1>: sampling, count, reserved, one 40-byte touch). */
typedef struct{int64_t sampling;int32_t count,reserved;uint8_t touch[40];} TouchScreenState1;
_Static_assert(sizeof(TouchScreenState1)==56,"touch screen ABI");
static void touch_initialize(void){}
static void touch_state(TouchScreenState1 *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);*out=(TouchScreenState1){.sampling=++sample};pthread_mutex_unlock(&inputLock);}
typedef struct{uint32_t main,sub;} NpadColor;
static uint32_t pad_color(NpadColor *out,const uint32_t *id){if(!out||!id)return 0x2c6ca;*out=(NpadColor){0xff323232u,0xffffffffu};return 0;}
static uint32_t pad_colors(NpadColor *left,NpadColor *right,const uint32_t *id){if(!left||!right||!id)return 0x2c6ca;*left=*right=(NpadColor){0xff323232u,0xffffffffu};return 0;}
static uint32_t controller_support_plain(const void *arg){return show_controller_support(NULL,arg);}
/* With TOTK_RUMBLE / TOTK_GYRO off the game gets no handles; should it still call these, they do nothing. */
static void feedback_none(void){}
static void six_state_none(void *out,const void *handle){(void)handle;if(out)memset(out,0,0x60);}
static void vib_info_none(uint32_t *out,const void *handle){(void)handle;if(out)out[0]=out[1]=0;}
static unsigned char six_at_rest(const void *handle){(void)handle;return 1;}
static void *public_feedback(const char *name){
 static const struct{const char *name,*detail;void *off;} map[]={
  {"_ZN2nn3hid25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE","_ZN2nn3hid6detail25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE",feedback_none},
  {"_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE","_ZN2nn3hid6detail18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE",feedback_none},
  {"_ZN2nn3hid22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE","_ZN2nn3hid6detail22GetVibrationDeviceInfoEPNS0_19VibrationDeviceInfoERKNS0_21VibrationDeviceHandleE",vib_info_none},
  {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE",feedback_none},
  {"_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE",feedback_none},
  {"_ZN2nn3hid21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE","_ZN2nn3hid6detail21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE",six_state_none}};
 for(unsigned i=0;i<sizeof(map)/sizeof(*map);i++)if(!strcmp(name,map[i].name)){void *on=runtime_hid_feedback_override(map[i].detail);return on?on:map[i].off;}
 return NULL;
}
/* Controller settings Ori and the Blind Forest makes at start (Ryujinx answers them with stubs), as on a console with one
   Pro Controller: the setters are kept, the getters return them or the system default, assignment changes and the
   controller applets do nothing, the style-set update event never fires, and there are no touch gestures. */
static int handheldMode,commMode;
static void handheld_mode(int mode){handheldMode=mode;}
static int get_handheld_mode(void){return handheldMode;}
static void comm_mode(int mode){commMode=mode;}
static int get_comm_mode(void){return commMode;}
static int get_hold_type(void){return holdType;}
static void npad_noop(void){}
static int joy_assignment(const uint32_t *id){(void)id;return 0;}   /* Dual */
static void bind_style_event(const uint32_t *id,void *event,int clear){(void)id;if(!event)runtime_fail("style set event");hle_bind_system_event(event,clear);}
static int gesture_states(void *out,int max){(void)out;(void)max;return 0;}
static bool fusion_enabled(const uint32_t *h){(void)h;return true;}
static void fusion_parameters(float *power,float *range,const uint32_t *h){(void)h;if(power)*power=0.03f;if(range)*range=0.4f;}   /* system defaults */
static int zero_drift_mode(const uint32_t *h){(void)h;return 1;}   /* Standard */
static bool no_firmware_update(const uint32_t *h){(void)h;return false;}
static uint32_t applet_done(void){return 0;}
static void *controller_settings(const char *name){
 static const struct{const char *name;void *fn;} entries[]={
 {"_ZN2nn3hid29SetNpadHandheldActivationModeENS0_26NpadHandheldActivationModeE",handheld_mode},{"_ZN2nn3hid29GetNpadHandheldActivationModeEv",get_handheld_mode},
 {"_ZN2nn3hid24SetNpadCommunicationModeENS0_21NpadCommunicationModeE",comm_mode},{"_ZN2nn3hid24GetNpadCommunicationModeEv",get_comm_mode},
 {"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},{"_ZN2nn3hid20GetNpadJoyAssignmentERKj",joy_assignment},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",npad_noop},{"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",npad_noop},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleEPjRKjNS0_17NpadJoyDeviceTypeE",npad_noop},{"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",npad_noop},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",npad_noop},{"_ZN2nn3hid21StartLrAssignmentModeEv",npad_noop},{"_ZN2nn3hid20StopLrAssignmentModeEv",npad_noop},
 {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE",bind_style_event},
 {"_ZN2nn3hid17InitializeGestureEv",npad_noop},{"_ZN2nn3hid16GetGestureStatesEPNS0_12GestureStateEi",gesture_states},
 {"_ZN2nn3hid25EnableSixAxisSensorFusionERKNS0_19SixAxisSensorHandleEb",npad_noop},{"_ZN2nn3hid28IsSixAxisSensorFusionEnabledERKNS0_19SixAxisSensorHandleE",fusion_enabled},
 {"_ZN2nn3hid32SetSixAxisSensorFusionParametersERKNS0_19SixAxisSensorHandleEff",npad_noop},
 {"_ZN2nn3hid32GetSixAxisSensorFusionParametersEPfS1_RKNS0_19SixAxisSensorHandleE",fusion_parameters},
 {"_ZN2nn3hid34ResetSixAxisSensorFusionParametersERKNS0_19SixAxisSensorHandleE",npad_noop},
 {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE",npad_noop},
 {"_ZN2nn3hid25GetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleE",zero_drift_mode},
 {"_ZN2nn3hid41IsFirmwareUpdateAvailableForSixAxisSensorERKNS0_19SixAxisSensorHandleE",no_firmware_update},
 {"_ZN2nn3hid24ShowControllerStrapGuideEv",applet_done},{"_ZN2nn3hid28ShowControllerFirmwareUpdateERKNS0_27ControllerFirmwareUpdateArgE",applet_done}};
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#elif defined(GAME_TOMODACHI)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#elif defined(GAME_WONDER)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Joy-Con assignment (single / dual, L+R pairing): the host's one controller is a full controller, never a split Joy-Con
   pair, so the modes have nothing to change and every assignment reads dual (NpadJoyAssignmentMode_Dual = 0). */
static void lr_assignment(void){}
static void joy_single(const uint32_t *id){(void)id;}
static int joy_assignment(const uint32_t *id){(void)id;return 0;}
static void swap_assignment(const uint32_t *a,const uint32_t *b){(void)a;(void)b;}
static unsigned char vibration_permitted(void){return 1;}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). The console's own seven-axis sensor (Labo VR) is absent on a Mac: it starts and
   stops without states. Gyroscope zero-drift mode and the dual Joy-Con assignment change nothing for the host controller.
   The one-argument controller applet returns at once, as the two-argument one does (one player). */
static uint32_t seven_axis_init(void *work,unsigned long size){(void)work;(void)size;fprintf(stderr,"[botw] seven-axis sensor: not present\n");return 0;}
static uint32_t seven_axis_ok(void){return 0;}
static void seven_axis_reset(void){}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void zero_drift_mode(const void *handle,const int *mode){(void)handle;(void)mode;}
static void joy_dual(const uint32_t *id){(void)id;}
static uint32_t show_controller_support_v1(const void *arg){return show_controller_support(NULL,arg);}
#endif
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Bayonetta 3 reads one state at a time (GetNpadState), has a touch screen (no touches here: the Mac has none), and sets
   the handheld activation mode. */
static void full_state(NpadState *out,const uint32_t *id){full_states(out,1,id);}
static void handheld_state(NpadState *out,const uint32_t *id){handheld_states(out,1,id);}
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static void mouse_state(MouseState *out){mouse_states(out,1);}
static void handheld_activation(int mode){(void)mode;}
static void initialize_touch(void){}
/* TouchScreenState<N>: {int64 sampling, int32 count, int32 reserved, TouchState[N] of 0x28 bytes}; count 0. */
static void touch_states_1(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+1*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static void touch_states_16(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+16*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static uint32_t show_controller_support_arg(const void *arg){return show_controller_support(NULL,arg);}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#elif defined(GAME_XC3)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). The console's own seven-axis sensor (Labo VR) is absent on a Mac: it starts and
   stops without states. Gyroscope zero-drift mode and the dual Joy-Con assignment change nothing for the host controller.
   The one-argument controller applet returns at once, as the two-argument one does (one player). */
static uint32_t seven_axis_init(void *work,unsigned long size){(void)work;(void)size;fprintf(stderr,"[botw] seven-axis sensor: not present\n");return 0;}
static uint32_t seven_axis_ok(void){return 0;}
static void seven_axis_reset(void){}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void zero_drift_mode(const void *handle,const int *mode){(void)handle;(void)mode;}
static void joy_dual(const uint32_t *id){(void)id;}
static uint32_t show_controller_support_v1(const void *arg){return show_controller_support(NULL,arg);}
#endif
#ifdef GAME_XC3
/* Bayonetta 3 / Octopath Traveler 0 / Xenoblade Chronicles 3 (kept from this port's earlier input.c when TotK's newer one
   was copied in): one state at a time (GetNpadState), a touch screen with no touches (the Mac has none), the handheld
   activation mode, the Joy-Con hold type read back, and the one-argument controller applet. */
static int get_hold_type(void){return holdType;}
static void full_state(NpadState *out,const uint32_t *id){full_states(out,1,id);}
static void handheld_state(NpadState *out,const uint32_t *id){handheld_states(out,1,id);}
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static void mouse_state(MouseState *out){mouse_states(out,1);}
static void handheld_activation(int mode){(void)mode;}
static void initialize_touch(void){}
/* TouchScreenState<N>: {int64 sampling, int32 count, int32 reserved, TouchState[N] of 0x28 bytes}; count 0. */
static void touch_states_1(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+1*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static void touch_states_16(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+16*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
/* GetTouchScreenStates<16>(states, count): the newest state first, as the hid ring returns them; with no touch screen
   there is one state of no touches. Returns how many states were written. */
static int touch_history_16(uint8_t *out,int count){if(count<=0)return 0;touch_states_16(out);return 1;}
static uint32_t show_controller_support_arg(const void *arg){return show_controller_support(NULL,arg);}
#endif
#elif defined(GAME_PSV)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[psv] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Bayonetta 3 reads one state at a time (GetNpadState), has a touch screen (no touches here: the Mac has none), and sets
   the handheld activation mode. */
static void full_state(NpadState *out,const uint32_t *id){full_states(out,1,id);}
static void handheld_state(NpadState *out,const uint32_t *id){handheld_states(out,1,id);}
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static void mouse_state(MouseState *out){mouse_states(out,1);}
static void handheld_activation(int mode){(void)mode;}
static void initialize_touch(void){}
/* TouchScreenState<N>: {int64 sampling, int32 count, int32 reserved, TouchState[N] of 0x28 bytes}; count 0. */
static void touch_states_1(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+1*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static void touch_states_16(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+16*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
/* GetTouchScreenStates<16>(states, count) (Xenoblade Chronicles 3): the newest state first, as the hid ring returns them;
   with no touch screen there is one state of no touches. Returns how many states were written. */
static int touch_history_16(uint8_t *out,int count){if(count<=0)return 0;touch_states_16(out);return 1;}
static uint32_t show_controller_support_arg(const void *arg){return show_controller_support(NULL,arg);}
/* Npad assignment and style events (Pokémon Violet). There is one full-key controller, always assigned as a dual pair:
   the style set never changes, so its update event is signalled once at bind (the game reads the style it has) and
   assignment requests change nothing. Colours are a neutral grey pair; the player LEDs follow the Switch patterns. */
static void style_event(const uint32_t *id,void *event,int clear){if(!id||!event)runtime_fail("style set event arguments");hle_bind_system_event(event,clear==1);hle_signal_system_event(event);}
static uint32_t get_supported_styles(void){pthread_mutex_lock(&inputLock);uint32_t v=styles;pthread_mutex_unlock(&inputLock);return v;}
static int communicationMode;
static void set_communication_mode(int mode){communicationMode=mode;}
static int get_communication_mode(void){return communicationMode;}
static int get_handheld_activation(void){return 0;}   /* Dual */
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy assignment id");}
static void joy_single(const uint32_t *id){joy_dual(id);}
static void joy_single_device(const uint32_t *id,int device){(void)device;joy_dual(id);}
static bool joy_single_out(uint32_t *out,const uint32_t *id,int device){(void)out;(void)device;joy_dual(id);return false;}
static int joy_assignment(const uint32_t *id){joy_dual(id);return 0;}   /* NpadJoyAssignmentMode_Dual */
static uint32_t merge_joys(const uint32_t *a,const uint32_t *b){if(!a||!b)runtime_fail("merge joy ids");return 0;}
static void swap_assignment(const uint32_t *a,const uint32_t *b){if(!a||!b)runtime_fail("swap joy ids");}
static void lr_assignment(void){}
static uint8_t player_led(const uint32_t *id){static const uint8_t pattern[8]={1,3,7,15,9,5,13,6};if(!id)runtime_fail("player led id");return *id<8?pattern[*id]:0;}
typedef struct{uint32_t main,sub;} NpadColor;
static uint32_t controller_color(NpadColor *out,const uint32_t *id){if(!out||!id)runtime_fail("controller colour arguments");*out=(NpadColor){0xff828282,0xff0f0f0f};return 0;}
static uint32_t controller_colors(NpadColor *left,NpadColor *right,const uint32_t *id){uint32_t r=controller_color(left,id);if(!right)runtime_fail("controller colour arguments");*right=*left;return r;}
static uint32_t strap_guide(void){return 0;}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless PSV_RUMBLE=1 / PSV_GYRO=1). */
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). The console's own seven-axis sensor (Labo VR) is absent on a Mac: it starts and
   stops without states. Gyroscope zero-drift mode and the dual Joy-Con assignment change nothing for the host controller.
   The one-argument controller applet returns at once, as the two-argument one does (one player). */
static uint32_t seven_axis_init(void *work,unsigned long size){(void)work;(void)size;fprintf(stderr,"[botw] seven-axis sensor: not present\n");return 0;}
static uint32_t seven_axis_ok(void){return 0;}
static void seven_axis_reset(void){}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void zero_drift_mode(const void *handle,const int *mode){(void)handle;(void)mode;}
static void joy_dual(const uint32_t *id){(void)id;}
static uint32_t show_controller_support_v1(const void *arg){return show_controller_support(NULL,arg);}
/* Super Mario Odyssey 1.4.1 initializes the development debug pad and the touch screen and reads them every frame. A Mac
   has neither: DebugPadState {int64 sampling, attributes, buttons, right stick, left stick} (32 bytes) reads "not
   connected", and TouchScreenState<N> {int64 sampling, int32 count, int32 reserved, TouchState[N] of 0x28} has no touches
   (as games/by3). */
static void initialize_debug_pad(void){fprintf(stderr,"[smo] debug pad: not present\n");}
static void debug_pad_state(uint8_t *out){if(!out)runtime_fail("debug pad output pointer");pthread_mutex_lock(&inputLock);memset(out,0,32);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static void initialize_touch(void){fprintf(stderr,"[smo] touch screen: no touches on a Mac\n");}
static void touch_states_1(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+1*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
/* Super Smash Bros. Ultimate 13.0.2 (SDK 8.2.1) reads one state at a time (GetNpadState) and asks for things the earlier
   games did not: the player LED pattern, the controller colours, the Joy-Con assignment, a 16-touch screen state, the
   GameCube controller and its rumble motor. The host has one controller (full key, or handheld on the iPhone); the
   GameCube state reads "not connected" (NpadGcState: the full-key layout plus two analog triggers, 48 bytes). */
typedef struct{NpadState s;uint32_t trigger_l,trigger_r;} NpadGcState;
_Static_assert(sizeof(NpadState)==40&&sizeof(NpadGcState)==48,"npad state ABI");
static void full_state(NpadState *out,const uint32_t *id){if(!full_states(out,1,id))*out=(NpadState){0};}
static void handheld_state(NpadState *out,const uint32_t *id){if(!handheld_states(out,1,id))*out=(NpadState){0};}
static void joy_state(NpadState *out,const uint32_t *id){if(!disconnected_states(out,1,id))*out=(NpadState){0};}
static void gc_state(NpadGcState *out,const uint32_t *id){if(!out)runtime_fail("controller output pointer");memset(out,0,sizeof *out);if(id)input_log("gamecube state",*id);
 pthread_mutex_lock(&inputLock);out->s.sampling=++sample;pthread_mutex_unlock(&inputLock);}
/* LED pattern of players 1..8 as the console lights them (bit 0 = the first LED); other ids have none. */
static uint32_t player_led(const uint32_t *id){static const uint8_t led[8]={0x1,0x3,0x7,0xf,0x9,0x5,0xd,0x6};return id&&*id<8?led[*id]:0;}
static void touch_states_16(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+16*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static int joy_assignment(const uint32_t *id){(void)id;return 0;}   /* NpadJoyAssignmentMode_Dual */
static void joy_single(const uint32_t *id){(void)id;}
static void joy_single_type(const uint32_t *id,int type){(void)id;(void)type;}
static void swap_assignment(const uint32_t *a,const uint32_t *b){(void)a;(void)b;}
static void lr_assignment(void){}
/* NpadControllerColor {main, sub} (RGBA): a dark grey Pro Controller for the one pad; Joy-Con colours the same pair. */
typedef struct{uint32_t main,sub;} NpadColor;
static uint32_t pad_color(NpadColor *out,const uint32_t *id){(void)id;if(out)*out=(NpadColor){0xff2d2d2du,0xffe6e6e6u};return 0;}
static uint32_t pad_colors(NpadColor *left,NpadColor *right,const uint32_t *id){pad_color(left,id);return pad_color(right,id);}
/* GameCube rumble (eccentric rotating mass): no GameCube controller is ever connected, so the motor stays stopped. */
static void gc_erm_send(const void *handle,const int *command){(void)handle;(void)command;}
static void gc_erm_actual(int *out,const void *handle){(void)handle;if(out)*out=0;}   /* VibrationGcErmCommand_Stop */
static unsigned char six_axis_at_rest(const void *handle){(void)handle;return 1;}
#else
#if defined(GAME_ALC)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#ifdef GAME_BOTW
/* SDK 7 (Breath of the Wild 1.6.0, botw.md). The console's own seven-axis sensor (Labo VR) is absent on a Mac: it starts and
   stops without states. Gyroscope zero-drift mode and the dual Joy-Con assignment change nothing for the host controller.
   The one-argument controller applet returns at once, as the two-argument one does (one player). */
static uint32_t seven_axis_init(void *work,unsigned long size){(void)work;(void)size;fprintf(stderr,"[botw] seven-axis sensor: not present\n");return 0;}
static uint32_t seven_axis_ok(void){return 0;}
static void seven_axis_reset(void){}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void zero_drift_mode(const void *handle,const int *mode){(void)handle;(void)mode;}
static void joy_dual(const uint32_t *id){(void)id;}
static uint32_t show_controller_support_v1(const void *arg){return show_controller_support(NULL,arg);}
#endif
/* Astral Chain reads one state at a time (GetNpadState) and has a touch screen (no touches here: the Mac has none). */
#elif defined(GAME_EOW) || defined(GAME_XCX)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
}
/* Bayonetta 3 reads one state at a time (GetNpadState), has a touch screen (no touches here: the Mac has none), and sets
   the handheld activation mode. */
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
static uint32_t show_controller_support(ControllerSupportResult *out,const ControllerSupportArgs *arg){
 pthread_mutex_lock(&inputLock);
 /* Odyssey asks for 2..2 on entry. An optional range alone must not split two pads at startup. */
 bool two=arg&&!arg->singleMode&&arg->max>=2&&(arg->min>=2||players==2)&&!runtime_handheld_mode()&&(allowed&3)==3;
 reconnect_pads();
 players=runtime_gamepad_set_players(two?2:1);
 if(out)*out=(ControllerSupportResult){.players=(int8_t)players,.selected=pad_id()};
 if(getenv("TOTK_INPUT_LOG"))fprintf(stderr,"[odyssey-input] controller support: min %d max %d single %d -> %d player(s)\n",
                                     arg?arg->min:0,arg?arg->max:0,arg?arg->singleMode:0,players);
 /* The SDK returns this HID applet result when controller selection is cancelled. A successful
    2..2 request with only one pad would make the game immediately reopen the applet. */
 uint32_t result=arg&&!arg->singleMode&&players<arg->min?0x183ccau:0;
 pthread_mutex_unlock(&inputLock);
 return result;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
static uint32_t show_controller_support(ControllerSupportResult *out,const ControllerSupportArgs *arg){
 pthread_mutex_lock(&inputLock);
 /* Odyssey asks for 2..2 on entry. An optional range alone must not split two pads at startup. */
 bool two=arg&&!arg->singleMode&&arg->max>=2&&(arg->min>=2||players==2)&&!runtime_handheld_mode()&&(allowed&3)==3;
 reconnect_pads();
 players=runtime_gamepad_set_players(two?2:1);
 if(out)*out=(ControllerSupportResult){.players=(int8_t)players,.selected=pad_id()};
 if(getenv("TOTK_INPUT_LOG"))fprintf(stderr,"[odyssey-input] controller support: min %d max %d single %d -> %d player(s)\n",
                                     arg?arg->min:0,arg?arg->max:0,arg?arg->singleMode:0,players);
 /* The SDK returns this HID applet result when controller selection is cancelled. A successful
    2..2 request with only one pad would make the game immediately reopen the applet. */
 uint32_t result=arg&&!arg->singleMode&&players<arg->min?0x183ccau:0;
 pthread_mutex_unlock(&inputLock);
 return result;
#else
static uint32_t show_controller_support(ControllerSupportResult *out,const void *arg){
 (void)arg;if(out)*out=(ControllerSupportResult){.players=1,.selected=pad_id()};
 static int once;if(!once++)fprintf(stderr,"[totk] controller support applet: one player on controller %#x\n",pad_id());
 return 0;
#endif
#endif
#endif
}
/* Bayonetta 3 reads one state at a time (GetNpadState), has a touch screen (no touches here: the Mac has none), and sets
   the handheld activation mode. */
#endif
static void full_state(NpadState *out,const uint32_t *id){full_states(out,1,id);}
static void handheld_state(NpadState *out,const uint32_t *id){handheld_states(out,1,id);}
#if defined(GAME_ALC) || defined(GAME_EOW) || defined(GAME_XCX)
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
#else
#if defined(GAME_ACNH)
__attribute__((unused)) static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static void joy_dual_state(NpadState *out,const uint32_t *id){joy_dual_states(out,1,id);}
static void joy_left_state(NpadState *out,const uint32_t *id){joy_left_states(out,1,id);}
static void joy_right_state(NpadState *out,const uint32_t *id){joy_right_states(out,1,id);}
#elif defined(GAME_KIRBY)
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
static void joy_dual_state(NpadState *out,const uint32_t *id){joy_dual_states(out,1,id);}
static void joy_left_state(NpadState *out,const uint32_t *id){joy_left_states(out,1,id);}
static void joy_right_state(NpadState *out,const uint32_t *id){joy_right_states(out,1,id);}
#else
static void disconnected_state(NpadState *out,const uint32_t *id){disconnected_states(out,1,id);}
#endif
#endif
static void mouse_state(MouseState *out){mouse_states(out,1);}
#if defined(GAME_JAMBOREE)
static int activation_mode;
static void handheld_activation(int mode){activation_mode=mode;}
#else
static void handheld_activation(int mode){(void)mode;}
#endif
static void initialize_touch(void){}
/* TouchScreenState<N>: {int64 sampling, int32 count, int32 reserved, TouchState[N] of 0x28 bytes}; count 0. */
static void touch_states_1(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+1*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
static void touch_states_16(uint8_t *out){if(!out)runtime_fail("touch output pointer");pthread_mutex_lock(&inputLock);memset(out,0,16+16*0x28);int64_t n=++sample;memcpy(out,&n,8);pthread_mutex_unlock(&inputLock);}
#if defined(GAME_ALC) || defined(GAME_EOW)
#elif defined(GAME_XCX)
/* Mac has no touchscreen: one current sample with zero contacts, no fabricated
   history. The plural SDK entry returns the number of state records written. */
static int touch_history_16(uint8_t *out,int max){if(max<=0)return 0;touch_states_16(out);return 1;}
#else
#if defined(GAME_ACNH)
static int touch_states_16_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_16(out);return 1;}
static int touch_states_1_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_1(out);return 1;}
#endif
#endif
static uint32_t show_controller_support_arg(const void *arg){return show_controller_support(NULL,arg);}
#if defined(GAME_ALC)
#elif defined(GAME_EOW)
/* Echoes of Wisdom waits for style-set changes on an event and reads the hold type back. The one controller is there
   from the start, so the event is signalled once when bound; the game then reads the style set as usual. Joy-Con
   assignment (dual / swap) has no meaning for the Mac's single controller. */
void hle_signal_system_event(void *event);
static void bind_style_event(const uint32_t *id,void *event,int clear_mode){
 if(!id||!event||clear_mode<0||clear_mode>1)runtime_fail("style set event arguments");
 input_log("style set event",*id);hle_bind_system_event(event,clear_mode);hle_signal_system_event(event);
}
static int get_hold_type(void){pthread_mutex_lock(&inputLock);int v=holdType;pthread_mutex_unlock(&inputLock);return v;}
static void assignment_dual(const uint32_t *id){if(!id)runtime_fail("controller id pointer");}
static void swap_assignment(const uint32_t *a,const uint32_t *b){if(!a||!b)runtime_fail("controller id pointer");}
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#elif defined(GAME_XCX)
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#else
#if defined(GAME_ACNH)
/* Odyssey initializes the console's separate seven-axis sensor during boot. A
   Mac has no corresponding console sensor; report no samples while retaining
   normal controller motion through the six-axis path in hid_feedback.c. */
static uint32_t seven_axis_init(void *work,size_t size){
 if(!work||size<0x80000)runtime_fail("seven-axis sensor work buffer");
 fprintf(stderr,"[odyssey] console seven-axis sensor unavailable; controller motion remains separate\n");
 return 0;
}
/* Success, not void: VR Start (22 October) checks StartSevenSixAxisSensor's nn::Result and aborts on nonzero
   (main+0x7b255c); a void handler left whatever was in w0. Callers of the void SDK functions ignore w0. */
static uint32_t seven_axis_noop(void){return 0;}
static bool seven_axis_at_rest(void){return true;}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void initialize_debug_pad(void){fprintf(stderr,"[odyssey] debug pad unavailable; normal controller remains active\n");}
static void debug_pad_state(void *out){if(!out)runtime_fail("debug pad state output");memset(out,0,0x20);}
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy-dual controller id");}
/* Pairing two single Joy-Con as one (the game's controller settings): there is one virtual controller here; nothing to merge
   (2026-10-29: the SDK version goes to the hid service, which this host does not run). */
static uint32_t merge_single_joy(const uint32_t *a,const uint32_t *b){(void)a;(void)b;return 0;}
typedef struct{uint32_t main,sub;} NpadColor;
static uint32_t pad_color(NpadColor *out,const uint32_t *id){if(!out||!id)return 0x2c6ca;*out=(NpadColor){0xff323232u,0xffffffffu};return 0;}
static uint32_t pad_colors(NpadColor *left,NpadColor *right,const uint32_t *id){if(!left||!right||!id)return 0x2c6ca;*left=*right=(NpadColor){0xff323232u,0xffffffffu};return 0;}
#elif defined(GAME_KIRBY)
/* Odyssey initializes the console's separate seven-axis sensor during boot. A
   Mac has no corresponding console sensor; report no samples while retaining
   normal controller motion through the six-axis path in hid_feedback.c. */
static uint32_t seven_axis_init(void *work,size_t size){
 if(!work||size<0x80000)runtime_fail("seven-axis sensor work buffer");
 fprintf(stderr,"[odyssey] console seven-axis sensor unavailable; controller motion remains separate\n");
 return 0;
}
/* Success, not void: VR Start (22 October) checks StartSevenSixAxisSensor's nn::Result and aborts on nonzero
   (main+0x7b255c); a void handler left whatever was in w0. Callers of the void SDK functions ignore w0. */
static uint32_t seven_axis_noop(void){return 0;}
static bool seven_axis_at_rest(void){return true;}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void initialize_debug_pad(void){fprintf(stderr,"[odyssey] debug pad unavailable; normal controller remains active\n");}
static void debug_pad_state(void *out){if(!out)runtime_fail("debug pad state output");memset(out,0,0x20);}
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy-dual controller id");}
#else
#if defined(GAME_ODYSSEY)
/* Odyssey initializes the console's separate seven-axis sensor during boot. A
   Mac has no corresponding console sensor; report no samples while retaining
   normal controller motion through the six-axis path in hid_feedback.c. */
static uint32_t seven_axis_init(void *work,size_t size){
 if(!work||size<0x80000)runtime_fail("seven-axis sensor work buffer");
 fprintf(stderr,"[odyssey] console seven-axis sensor unavailable; controller motion remains separate\n");
 return 0;
}
/* Success, not void: VR Start (22 October) checks StartSevenSixAxisSensor's nn::Result and aborts on nonzero
   (main+0x7b255c); a void handler left whatever was in w0. Callers of the void SDK functions ignore w0. */
static uint32_t seven_axis_noop(void){return 0;}
static bool seven_axis_at_rest(void){return true;}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void initialize_debug_pad(void){fprintf(stderr,"[odyssey] debug pad unavailable; normal controller remains active\n");}
static void debug_pad_state(void *out){if(!out)runtime_fail("debug pad state output");memset(out,0,0x20);}
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy-dual controller id");}
/* Odyssey tries to pair IDs 0 and 1 on its way back to single-player. The host exposes FullKey
   controllers, never a left/right Joy-Con pair. The SDK accepts HID result 601 for this case. */
static uint32_t merge_single_joy(const uint32_t *first,const uint32_t *second){
 if(!first||!second)runtime_fail("Joy-Con merge id");
 if(getenv("TOTK_INPUT_LOG"))fprintf(stderr,"[odyssey-input] Joy-Con merge %#x/%#x: full-key pads stay separate\n",*first,*second);
 return (601u<<9)|202u;
}
#elif defined(GAME_MK8DX)
/* Mario Kart 8 Deluxe (SDK 4.4) reads up to 16 touches at a time (GetTouchScreenStates): no touches, as games/acnh answers;
   and the Joy-Con assignment of its multiplayer menus: the host's pads are full-key controllers, always "dual" (0), and
   a request to split one into single Joy-Cons, or to swap two seats, has nothing to change. */
static int touch_states_16_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_16(out);return 1;}
static int touch_states_1_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_1(out);return 1;}
static int get_joy_assignment(const uint32_t *id){if(!id)runtime_fail("joy assignment id");return 0;}
static void set_joy_single(const uint32_t *id){if(!id)runtime_fail("joy single id");input_log("joy single",*id);}
static void set_joy_single_device(const uint32_t *id,int device){(void)device;set_joy_single(id);}
static void swap_npad(const uint32_t *a,const uint32_t *b){if(!a||!b)runtime_fail("swap npad ids");}
/* Odyssey initializes the console's separate seven-axis sensor during boot. A
   Mac has no corresponding console sensor; report no samples while retaining
   normal controller motion through the six-axis path in hid_feedback.c. */
static uint32_t seven_axis_init(void *work,size_t size){
 if(!work||size<0x80000)runtime_fail("seven-axis sensor work buffer");
 fprintf(stderr,"[odyssey] console seven-axis sensor unavailable; controller motion remains separate\n");
 return 0;
}
/* Success, not void: VR Start (22 October) checks StartSevenSixAxisSensor's nn::Result and aborts on nonzero
   (main+0x7b255c); a void handler left whatever was in w0. Callers of the void SDK functions ignore w0. */
static uint32_t seven_axis_noop(void){return 0;}
static bool seven_axis_at_rest(void){return true;}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void initialize_debug_pad(void){fprintf(stderr,"[odyssey] debug pad unavailable; normal controller remains active\n");}
static void debug_pad_state(void *out){if(!out)runtime_fail("debug pad state output");memset(out,0,0x20);}
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy-dual controller id");}
/* Odyssey tries to pair IDs 0 and 1 on its way back to single-player. The host exposes FullKey
   controllers, never a left/right Joy-Con pair. The SDK accepts HID result 601 for this case. */
static uint32_t merge_single_joy(const uint32_t *first,const uint32_t *second){
 if(!first||!second)runtime_fail("Joy-Con merge id");
 if(getenv("TOTK_INPUT_LOG"))fprintf(stderr,"[odyssey-input] Joy-Con merge %#x/%#x: full-key pads stay separate\n",*first,*second);
 return (601u<<9)|202u;
}
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* Mario Kart 8 Deluxe (SDK 4.4) reads up to 16 touches at a time (GetTouchScreenStates): no touches, as games/acnh answers;
   and the Joy-Con assignment of its multiplayer menus: the host's pads are full-key controllers, always "dual" (0), and
   a request to split one into single Joy-Cons, or to swap two seats, has nothing to change. */
static int touch_states_16_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_16(out);return 1;}
static int touch_states_1_n(uint8_t *out,int count){if(!out||count<=0)return 0;touch_states_1(out);return 1;}
static int get_joy_assignment(const uint32_t *id){if(!id)runtime_fail("joy assignment id");return 0;}
static void set_joy_single(const uint32_t *id){if(!id)runtime_fail("joy single id");input_log("joy single",*id);}
static void set_joy_single_device(const uint32_t *id,int device){(void)device;set_joy_single(id);}
static void swap_npad(const uint32_t *a,const uint32_t *b){if(!a||!b)runtime_fail("swap npad ids");}
/* Odyssey initializes the console's separate seven-axis sensor during boot. A
   Mac has no corresponding console sensor; report no samples while retaining
   normal controller motion through the six-axis path in hid_feedback.c. */
static uint32_t seven_axis_init(void *work,size_t size){
 if(!work||size<0x80000)runtime_fail("seven-axis sensor work buffer");
 fprintf(stderr,"[odyssey] console seven-axis sensor unavailable; controller motion remains separate\n");
 return 0;
}
/* Success, not void: VR Start (22 October) checks StartSevenSixAxisSensor's nn::Result and aborts on nonzero
   (main+0x7b255c); a void handler left whatever was in w0. Callers of the void SDK functions ignore w0. */
static uint32_t seven_axis_noop(void){return 0;}
static bool seven_axis_at_rest(void){return true;}
static int seven_axis_states(void *out,int count){(void)out;(void)count;return 0;}
static void initialize_debug_pad(void){fprintf(stderr,"[odyssey] debug pad unavailable; normal controller remains active\n");}
static void debug_pad_state(void *out){if(!out)runtime_fail("debug pad state output");memset(out,0,0x20);}
static void joy_dual(const uint32_t *id){if(!id)runtime_fail("joy-dual controller id");}
/* Odyssey tries to pair IDs 0 and 1 on its way back to single-player. The host exposes FullKey
   controllers, never a left/right Joy-Con pair. The SDK accepts HID result 601 for this case. */
static uint32_t merge_single_joy(const uint32_t *first,const uint32_t *second){
 if(!first||!second)runtime_fail("Joy-Con merge id");
 if(getenv("TOTK_INPUT_LOG"))fprintf(stderr,"[odyssey-input] Joy-Con merge %#x/%#x: full-key pads stay separate\n",*first,*second);
 return (601u<<9)|202u;
}
#endif
#endif
#endif
/* Vibration devices and the six-axis sensor: runtime/hid_feedback.c (none unless TOTK_RUMBLE=1 / TOTK_GYRO=1). */
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
#else
#if defined(GAME_W3)
/* The Witcher 3 waits for style-set changes on an event (as games/eow): the one controller is there from the start, so
   the event is signalled once when bound; the game then reads the style set as usual. */
void hle_bind_system_event(void *event,int clear_mode);void hle_signal_system_event(void *event);
static void bind_style_event(const uint32_t *id,void *event,int clear_mode){
 if(!id||!event||clear_mode<0||clear_mode>1)runtime_fail("style set event arguments");
 input_log("style set event",*id);hle_bind_system_event(event,clear_mode);hle_signal_system_event(event);
}
static int get_hold_type(void){pthread_mutex_lock(&inputLock);int v=holdType;pthread_mutex_unlock(&inputLock);return v;}
/* Touch gestures (The Witcher 3 initializes them; the Mac has no touch screen): none, as games/ori answers. */
static void initialize_gesture(void){}
static int gesture_states(void *out,int max){(void)out;(void)max;return 0;}
#endif
#endif
#endif
#endif
#endif
#if defined(GAME_JAMBOREE)
#include "jamboree_pad.h"
#endif
#endif
void *runtime_input_override(const char *name){
#if defined(GAME_DAVE)   /* Dave the Diver (#2545): Ori plus these lines */
 void *runtime_dave_hid_override(const char *);
 void *dave=runtime_dave_hid_override(name);if(dave)return dave;
#endif
#if defined(GAME_ORI)
 void *settings=controller_settings(name);if(settings)return settings;
#endif
 void *feedback=runtime_hid_feedback_override(name);if(feedback)return feedback;
#if defined(GAME_LM3) || defined(GAME_ORI)
 void *lm3=public_feedback(name);if(lm3)return lm3;
#endif
 static const struct{const char *name;void *fn;} entries[]={
#if defined(GAME_JAMBOREE)
 {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE",bind_style_event},
 {"_ZN2nn8irsensor17GetIrCameraHandleERKj",jamboree_ir_handle},
 {"_ZN2nn8irsensor10InitializeERKNS0_14IrCameraHandleE",jamboree_ir_inactive},
 {"_ZN2nn8irsensor8FinalizeERKNS0_14IrCameraHandleE",jamboree_ir_inactive},
 {"_ZN2nn8irsensor17GetIrCameraStatusERKNS0_14IrCameraHandleE",jamboree_ir_status},
 {"_ZN2nn3hid24ShowControllerStrapGuideEv",jamboree_strap_guide},
 {"_ZN2nn3hid29GetNpadHandheldActivationModeEv",jamboree_activation},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj",jamboree_colors},
#endif
 {"_ZN2nn3hid14InitializeNpadEv",initialize},{"_ZN2nn3hid22SetSupportedNpadIdTypeEPKjm",supported_ids},{"_ZN2nn3hid24SetSupportedNpadStyleSetENS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE",supported_styles},
 {"_ZN2nn3hid15GetNpadStyleSetERKj",style},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj",full_states},
#if defined(GAME_LM3) || defined(GAME_MVDK) || defined(GAME_ORI) || defined(GAME_TOMODACHI) || defined(GAME_WONDER)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
#if defined(GAME_OT0) || defined(GAME_PSV)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#elif defined(GAME_PLA) || defined(GAME_SSBU) || defined(GAME_TMNT) || defined(GAME_XC3)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
#if defined(GAME_ALC) || defined(GAME_XCX)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#elif defined(GAME_EOW)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},
 {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE",bind_style_event},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",assignment_dual},{"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_assignment},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",joy_dual_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",joy_left_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",joy_right_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
 {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj",disconnected_states},
 {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj",disconnected_states},{"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj",handheld_states},
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
#if defined(GAME_AOCX)
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#else
 {"_ZN2nn3hid18SetNpadJoyHoldTypeENS0_15NpadJoyHoldTypeE",hold_type},{"_ZN2nn3hid14DisconnectNpadERKj",disconnect},
#endif
#endif
#endif
#endif
#endif
#endif
 {"_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20ControllerSupportArgE",show_controller_support},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
 {"_ZN2nn3hid21StartLrAssignmentModeEv",lr_assignment},{"_ZN2nn3hid20StopLrAssignmentModeEv",lr_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",joy_single},{"_ZN2nn3hid20GetNpadJoyAssignmentERKj",joy_assignment},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_assignment},{"_ZN2nn3hid20IsVibrationPermittedEv",vibration_permitted},
#endif
 {"_ZN2nn3hid15InitializeMouseEv",initialize_mouse},{"_ZN2nn3hid18InitializeKeyboardEv",initialize_keyboard},
#if defined(GAME_MVDK) || defined(GAME_WONDER)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}
#ifdef GAME_BOTW
 ,{"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},{"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_ok},{"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_reset},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE",zero_drift_mode},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_v1}
#endif
 };
#elif defined(GAME_LM3) || defined(GAME_ORI)
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",joycon_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",joycon_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",joycon_state},{"_ZN2nn3hid24GetSupportedNpadStyleSetEv",supported_style_set},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",assignment_single},{"_ZN2nn3hid21InitializeTouchScreenEv",touch_initialize},
 {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_state},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorERKj",pad_color},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj",pad_colors},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",controller_support_plain},
 {"_ZN2nn3hid21IsSixAxisSensorAtRestERKNS0_19SixAxisSensorHandleE",six_at_rest},
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}};
#elif defined(GAME_TOMODACHI)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}};
#else
#if defined(GAME_OT0) || defined(GAME_PLA)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
 {"_ZN2nn3hid29SetNpadHandheldActivationModeENS0_26NpadHandheldActivationModeE",handheld_activation},{"_ZN2nn3hid21InitializeTouchScreenEv",initialize_touch},
 {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_1},{"_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_16},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}};
#elif defined(GAME_XC3)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}
#ifdef GAME_BOTW
 ,{"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},{"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_ok},{"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_reset},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE",zero_drift_mode},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_v1}
#endif
#ifdef GAME_XC3
 ,{"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
 {"_ZN2nn3hid29SetNpadHandheldActivationModeENS0_26NpadHandheldActivationModeE",handheld_activation},{"_ZN2nn3hid21InitializeTouchScreenEv",initialize_touch},
 {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_1},{"_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_16},
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_history_16},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}
#endif
 };
#elif defined(GAME_PSV)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
 {"_ZN2nn3hid29SetNpadHandheldActivationModeENS0_26NpadHandheldActivationModeE",handheld_activation},{"_ZN2nn3hid21InitializeTouchScreenEv",initialize_touch},
 {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_1},{"_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_16},
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_history_16},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE",style_event},
 {"_ZN2nn3hid24GetSupportedNpadStyleSetEv",get_supported_styles},{"_ZN2nn3hid24GetNpadCommunicationModeEv",get_communication_mode},
 {"_ZN2nn3hid24SetNpadCommunicationModeENS0_21NpadCommunicationModeE",set_communication_mode},{"_ZN2nn3hid29GetNpadHandheldActivationModeEv",get_handheld_activation},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},{"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",joy_single},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",joy_single_device},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleEPjRKjNS0_17NpadJoyDeviceTypeE",joy_single_out},{"_ZN2nn3hid20GetNpadJoyAssignmentERKj",joy_assignment},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_joys},{"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_assignment},
 {"_ZN2nn3hid21StartLrAssignmentModeEv",lr_assignment},{"_ZN2nn3hid20StopLrAssignmentModeEv",lr_assignment},{"_ZN2nn3hid19GetPlayerLedPatternERKj",player_led},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorERKj",controller_color},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj",controller_colors},{"_ZN2nn3hid24ShowControllerStrapGuideEv",strap_guide}};
#elif defined(GAME_SSBU) || defined(GAME_TMNT)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}
 ,{"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},{"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_ok},{"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_reset},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE",zero_drift_mode},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_v1},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},{"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid21InitializeTouchScreenEv",initialize_touch},{"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_1}
 ,{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",joy_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",joy_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",joy_state},{"_ZN2nn3hid12GetNpadStateEPNS0_11NpadGcStateERKj",gc_state},
 {"_ZN2nn3hid19GetPlayerLedPatternERKj",player_led},{"_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_16},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",joy_assignment},{"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",joy_single},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",joy_single_type},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_assignment},{"_ZN2nn3hid21StartLrAssignmentModeEv",lr_assignment},{"_ZN2nn3hid20StopLrAssignmentModeEv",lr_assignment},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorERKj",pad_color},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj",pad_colors},
 {"_ZN2nn3hid25SendVibrationGcErmCommandERKNS0_21VibrationDeviceHandleERKNS0_21VibrationGcErmCommandE",gc_erm_send},
 {"_ZN2nn3hid30GetActualVibrationGcErmCommandEPNS0_21VibrationGcErmCommandERKNS0_21VibrationDeviceHandleE",gc_erm_actual},
 {"_ZN2nn3hid21IsSixAxisSensorAtRestERKNS0_19SixAxisSensorHandleE",six_axis_at_rest}
 };
#else
#if defined(GAME_ALC)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state}
 ,{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
#elif defined(GAME_EOW) || defined(GAME_XCX)
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
#else
 {"_ZN2nn3hid14GetMouseStatesEPNS0_10MouseStateEi",mouse_states},{"_ZN2nn3hid16GetKeyboardStateEPNS0_13KeyboardStateE",keyboard_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj",full_state},{"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj",handheld_state},
#if defined(GAME_ACNH) || defined(GAME_KIRBY)
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",joy_dual_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",joy_left_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",joy_right_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
#else
 {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj",disconnected_state},{"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj",disconnected_state},
 {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj",disconnected_state},{"_ZN2nn3hid13GetMouseStateEPNS0_10MouseStateE",mouse_state},
#endif
#endif
 {"_ZN2nn3hid29SetNpadHandheldActivationModeENS0_26NpadHandheldActivationModeE",handheld_activation},{"_ZN2nn3hid21InitializeTouchScreenEv",initialize_touch},
 {"_ZN2nn3hid19GetTouchScreenStateILm1EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_1},{"_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE",touch_states_16},
#if defined(GAME_ALC)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}
#ifdef GAME_BOTW
 ,{"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},{"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_ok},{"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_ok},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_reset},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid25SetGyroscopeZeroDriftModeERKNS0_19SixAxisSensorHandleERKNS0_22GyroscopeZeroDriftModeE",zero_drift_mode},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_v1}
#endif
 };
#elif defined(GAME_EOW)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}};
#elif defined(GAME_XCX)
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_history_16},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}};
#else
#if defined(GAME_ACNH)
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_16_n},{"_ZN2nn3hid20GetTouchScreenStatesILm1EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_1_n},
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid17GetDebugPadStatesEPNS0_13DebugPadStateEi",seven_axis_states},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_single_joy},
 {"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},
 {"_ZN2nn3hid24ShowControllerStrapGuideEv",strap_guide},
 {"_ZN2nn3hid20ControllerSupportArg10SetDefaultEv",controller_support_default},
 {"_ZN2nn3hid14SetExplainTextEPNS0_20ControllerSupportArgEPKcRKj",set_explain_text},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",get_joy_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",set_joy_single},
 {"_ZN2nn3hid24GetSupportedNpadStyleSetEv",get_supported_styles},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_npad},
 {"_ZN2nn3hid21StartLrAssignmentModeEv",start_lr},
 {"_ZN2nn3hid20StopLrAssignmentModeEv",stop_lr},
 {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE",start_six_axis},
 {"_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE",stop_six_axis},
 {"_ZN2nn3hid21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE",get_six_axis_state},
 {"_ZN2nn3hid21IsSixAxisSensorAtRestERKNS0_19SixAxisSensorHandleE",is_six_axis_at_rest},
 {"_ZNK2nn3hid18SixAxisSensorState13GetQuaternionEPNS_4util4neon12Vector4fTypeE",get_quaternion},
 {"_ZN2nn3hid25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE",init_vibration},
 {"_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE",send_vibration},
 {"_ZN2nn3hid18ParseVibrationFileEPNS0_17VibrationFileInfoEPNS0_26VibrationFileParserContextEPKvm",parse_vibration_file},
 {"_ZN2nn3hid22RetrieveVibrationValueEPNS0_14VibrationValueEiPNS0_26VibrationFileParserContextE",retrieve_vibration},
 {"_ZN2nn3hid23GetSixAxisSensorHandlesEPNS0_19SixAxisSensorHandleEiRKjNS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE",get_six_axis_handles},
 {"_ZN2nn3hid25GetVibrationDeviceHandlesEPNS0_21VibrationDeviceHandleEiRKjNS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE",get_vibration_device_handles},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorERKj",pad_color},
 {"_ZN2nn3hid22GetNpadControllerColorEPNS0_19NpadControllerColorES2_RKj",pad_colors}};
#elif defined(GAME_KIRBY)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid17GetDebugPadStatesEPNS0_13DebugPadStateEi",seven_axis_states},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},
 {"_ZN2nn3hid24ShowControllerStrapGuideEv",strap_guide},
 {"_ZN2nn3hid20ControllerSupportArg10SetDefaultEv",controller_support_default},
 {"_ZN2nn3hid14SetExplainTextEPNS0_20ControllerSupportArgEPKcRKj",set_explain_text},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",get_joy_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",set_joy_single},
 {"_ZN2nn3hid24GetSupportedNpadStyleSetEv",get_supported_styles},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_npad},
 {"_ZN2nn3hid21StartLrAssignmentModeEv",start_lr},
 {"_ZN2nn3hid20StopLrAssignmentModeEv",stop_lr},
 {"_ZN2nn3hid18StartSixAxisSensorERKNS0_19SixAxisSensorHandleE",start_six_axis},
 {"_ZN2nn3hid17StopSixAxisSensorERKNS0_19SixAxisSensorHandleE",stop_six_axis},
 {"_ZN2nn3hid21GetSixAxisSensorStateEPNS0_18SixAxisSensorStateERKNS0_19SixAxisSensorHandleE",get_six_axis_state},
 {"_ZN2nn3hid21IsSixAxisSensorAtRestERKNS0_19SixAxisSensorHandleE",is_six_axis_at_rest},
 {"_ZNK2nn3hid18SixAxisSensorState13GetQuaternionEPNS_4util4neon12Vector4fTypeE",get_quaternion},
 {"_ZN2nn3hid25InitializeVibrationDeviceERKNS0_21VibrationDeviceHandleE",init_vibration},
 {"_ZN2nn3hid18SendVibrationValueERKNS0_21VibrationDeviceHandleERKNS0_14VibrationValueE",send_vibration},
 {"_ZN2nn3hid18ParseVibrationFileEPNS0_17VibrationFileInfoEPNS0_26VibrationFileParserContextEPKvm",parse_vibration_file},
 {"_ZN2nn3hid22RetrieveVibrationValueEPNS0_14VibrationValueEiPNS0_26VibrationFileParserContextE",retrieve_vibration},
 {"_ZN2nn3hid23GetSixAxisSensorHandlesEPNS0_19SixAxisSensorHandleEiRKjNS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE",get_six_axis_handles},
 {"_ZN2nn3hid25GetVibrationDeviceHandlesEPNS0_21VibrationDeviceHandleEiRKjNS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE",get_vibration_device_handles}};
#else
#if defined(GAME_ODYSSEY)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_single_joy}};
#elif defined(GAME_MK8DX)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_single_joy},
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_16_n},{"_ZN2nn3hid20GetTouchScreenStatesILm1EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_1_n},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",get_joy_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",set_joy_single},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",set_joy_single_device},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_npad}};
#else
#if defined(GAME_AOCX) || defined(GAME_P5R)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_single_joy},
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_16_n},{"_ZN2nn3hid20GetTouchScreenStatesILm1EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_1_n},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",get_joy_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",set_joy_single},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",set_joy_single_device},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_npad}};
#elif defined(GAME_W3)
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg},
 {"_ZN2nn3hid28InitializeSevenSixAxisSensorEPvm",seven_axis_init},
 {"_ZN2nn3hid26FinalizeSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid23StartSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid22StopSevenSixAxisSensorEv",seven_axis_noop},
 {"_ZN2nn3hid32ResetSevenSixAxisSensorTimestampEv",seven_axis_noop},
 {"_ZN2nn3hid26IsSevenSixAxisSensorAtRestEv",seven_axis_at_rest},
 {"_ZN2nn3hid27GetSevenSixAxisSensorStatesEPNS0_23SevenSixAxisSensorStateEi",seven_axis_states},
 {"_ZN2nn3hid18InitializeDebugPadEv",initialize_debug_pad},
 {"_ZN2nn3hid16GetDebugPadStateEPNS0_13DebugPadStateE",debug_pad_state},
 {"_ZN2nn3hid28SetNpadJoyAssignmentModeDualERKj",joy_dual},
 {"_ZN2nn3hid23MergeSingleJoyAsDualJoyERKjS2_",merge_single_joy},
 {"_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_16_n},{"_ZN2nn3hid20GetTouchScreenStatesILm1EEEiPNS0_16TouchScreenStateIXT_EEEi",touch_states_1_n},
 {"_ZN2nn3hid20GetNpadJoyAssignmentERKj",get_joy_assignment},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKj",set_joy_single},
 {"_ZN2nn3hid30SetNpadJoyAssignmentModeSingleERKjNS0_17NpadJoyDeviceTypeE",set_joy_single_device},
 {"_ZN2nn3hid18SwapNpadAssignmentERKjS2_",swap_npad},
 {"_ZN2nn3hid27BindNpadStyleSetUpdateEventERKjPNS_2os15SystemEventTypeENS3_14EventClearModeE",bind_style_event},{"_ZN2nn3hid18GetNpadJoyHoldTypeEv",get_hold_type},
 {"_ZN2nn3hid17InitializeGestureEv",initialize_gesture},{"_ZN2nn3hid16GetGestureStatesEPNS0_12GestureStateEi",gesture_states}};
#else
 {"_ZN2nn3hid21ShowControllerSupportERKNS0_20ControllerSupportArgE",show_controller_support_arg}};
#endif
#endif
#endif
#endif
#endif
#endif
 for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)if(!strcmp(name,entries[i].name))return entries[i].fn;return NULL;
#if defined(GAME_MVDK)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
#ifdef GAME_BOTW
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
#endif
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_LM3)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, capture, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), panelshot <page 0-3> <path> (the settings panel), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "capture", 7) && (!line[7] || line[7] == '\n' || line[7] == '\r')) {   /* "capture": the capture button once (screenshot.h; screenshot sharing tests) */
            if (runtime_capture_press) runtime_capture_press();
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (sscanf(line, "panelshot %u %n", &code, &used) == 1 && used && code <= 3 && line[used]) {   /* "panelshot <page 0-3> <path>": the settings panel as a PNG */
            line[strcspn(line, "\r\n")] = 0; extern void runtime_settings_shot(int page, const char *path); runtime_settings_shot((int)code, line + used);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strncmp(line, "fscan ", 6)) {   /* "fscan <float> [<new>]": the heap's floats equal to it (heap offsets logged), set to <new> if given */
            float want = 0, to = 0; int nv = sscanf(line + 6, "%f %f", &want, &to); if (nv < 1) runtime_fail("fscan <float> [<new>]");
            uint64_t base[3], size[3]; runtime_guest_regions(base, size); unsigned hits = 0;
            for (uint64_t o = 0; o + 4 <= size[0]; o += 4) {
                if (!(o & 0x3fff)) {   /* only pages that are mapped and readable */
                    mach_vm_address_t a = base[0] + o; mach_vm_size_t rs = 0; vm_region_basic_info_data_64_t ri; mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t obj;
                    if (mach_vm_region(mach_task_self(), &a, &rs, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&ri, &cnt, &obj) != KERN_SUCCESS || a >= base[0] + size[0]) break;
                    if (a > base[0] + o) { o = a - base[0] - 4; continue; }
                    if (!(ri.protection & VM_PROT_READ)) { o = a + rs - base[0] - 4; continue; }
                }
                float v; memcpy(&v, (void *)(uintptr_t)(base[0] + o), 4);
                if (want < 0) {   /* "fscan -1": projection matrices: m00, four zeros, m11 = 16:9 x m00 */
                    if (!(v > 0.2f && v < 5) || (o & 0x3fff) > 0x3fff - 24) continue;
                    float m[6]; memcpy(m, (void *)(uintptr_t)(base[0] + o), 24);
                    if (m[1] || m[2] || m[3] || m[4] || fabsf(m[5] / m[0] - 1.7777778f) > 0.003f) continue;
                    if (hits < 400) fprintf(stderr, "[fscan] proj +%#llx m00 %g m11 %g\n", (unsigned long long)o, m[0], m[5]);
                    hits++; continue;
                }
                if (fabsf(v - want) < 0.0005f) { if (hits < 400) fprintf(stderr, "[fscan] +%#llx\n", (unsigned long long)o); if (nv == 2) memcpy((void *)(uintptr_t)(base[0] + o), &to, 4); hits++; } }
            fprintf(stderr, "[fscan] %u hit(s) of %g%s\n", hits, want, nv == 2 ? " (set)" : "");
        } else if (!strncmp(line, "mscan ", 6)) {   /* "mscan <hex start> <hex end> <float> [<new>]": the same in main's image */
            unsigned long long a, b; float want, to = 0; int nv = sscanf(line + 6, "%llx %llx %f %f", &a, &b, &want, &to);
            if (nv < 3) runtime_fail("mscan <hex start> <hex end> <float> [<new>]");
            uint8_t *mb = runtime_module_base("main"); unsigned hits = 0;
            for (unsigned long long o = a & ~3ull; o + 4 <= b; o += 4) { float v; memcpy(&v, mb + o, 4);
                if (fabsf(v - want) < 0.002f) { if (hits < 200) fprintf(stderr, "[mscan] main+%#llx %g\n", o, v); if (nv == 4) memcpy(mb + o, &to, 4); hits++; } }
            fprintf(stderr, "[mscan] %u hit(s)\n", hits);
        } else if (!strncmp(line, "fdump ", 6)) {   /* "fdump <hex heap offset> <words>": words as hex and float */
            unsigned long long o; unsigned n; if (sscanf(line + 6, "%llx %u", &o, &n) != 2 || n > 1024) runtime_fail("fdump <hex heap offset> <words>");
            uint64_t base[3], size[3]; runtime_guest_regions(base, size); if (o + 4ull * n > size[0]) runtime_fail("fdump: outside the heap");
            for (unsigned i = 0; i < n; i++) { uint32_t w; float f; memcpy(&w, (void *)(uintptr_t)(base[0] + o + 4 * i), 4); memcpy(&f, &w, 4);
                fprintf(stderr, "[fdump] +%#llx %08x %g\n", o + 4 * i, w, f); }
        } else if (!strncmp(line, "fset ", 5)) {   /* "fset <heap offset> <float>" */
            unsigned long long o; float to; if (sscanf(line + 5, "%llx %f", &o, &to) != 2) runtime_fail("fset <hex heap offset> <float>");
            uint64_t base[3], size[3]; runtime_guest_regions(base, size); if (o + 4 > size[0]) runtime_fail("fset: outside the heap");
            memcpy((void *)(uintptr_t)(base[0] + o), &to, 4); fprintf(stderr, "[fscan] set +%#llx = %g\n", o, to);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strncmp(line,"control ",8)) { if(runtime_front_control_test)runtime_front_control_test(line+8);
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_ORI)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strncmp(line,"control ",8)) { if(runtime_front_control_test)runtime_front_control_test(line+8);
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_TOMODACHI)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_WONDER)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), mscan ... (memory scan and write watch, runtime/mem_scan.h), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
/* "mscan ...": memory scan and write watch (runtime/mem_scan.h, in services.c); this default answers in the probes that
   link input.c alone, which have no game memory. */
__attribute__((weak)) int runtime_mem_scan_command(const char *line) { (void)line; return 0; }
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) {
            if (ferror(f)) runtime_fail("diagnostic input read");
            clearerr(f); usleep(100000);
            /* A file replaced instead of appended to (devicectl device copy to an iPhone's Documents writes a new file, so
               this stream would stay on the old one and never see another line): open the new one. The writer copies the
               whole command list again, so it is read on from where the old one ended; a shorter file is a new list, read
               from its start. */
            struct stat now, held; FILE *n;
            if (!stat((const char *)arg, &now) && !fstat(fileno(f), &held) && now.st_ino != held.st_ino && (n = fopen((const char *)arg, "r"))) {
                long at = ftell(f); fclose(f); f = n;
                if (at > 0 && now.st_size >= at) fseek(f, at, SEEK_SET);
            }
            continue;
        }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
#ifdef GAME_BOTW
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
#endif
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strncmp(line, "mscan ", 6) && runtime_mem_scan_command(line + 6)) {   /* results in memscan.txt */
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#else
#if defined(GAME_OT0)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_XC3)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes go through the fixed script layout (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), mscan ... (memory scan and write watch, runtime/mem_scan.h), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
/* "mscan ...": memory scan and write watch (runtime/mem_scan.h, in services.c); this default answers in the probes that
   link input.c alone, which have no game memory. */
__attribute__((weak)) int runtime_mem_scan_command(const char *line) { (void)line; return 0; }
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) {
            if (ferror(f)) runtime_fail("diagnostic input read");
            clearerr(f); usleep(100000);
            /* A file replaced instead of appended to (devicectl device copy to an iPhone's Documents writes a new file, so
               this stream would stay on the old one and never see another line): open the new one. The writer copies the
               whole command list again, so it is read on from where the old one ended; a shorter file is a new list, read
               from its start. */
            struct stat now, held; FILE *n;
            if (!stat((const char *)arg, &now) && !fstat(fileno(f), &held) && now.st_ino != held.st_ino && (n = fopen((const char *)arg, "r"))) {
                long at = ftell(f); fclose(f); f = n;
                if (at > 0 && now.st_size >= at) fseek(f, at, SEEK_SET);
            }
            continue;
        }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
#ifdef GAME_BOTW
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
#endif
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strncmp(line, "mscan ", 6) && runtime_mem_scan_command(line + 6)) {   /* results in memscan.txt */
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_PSV)
}

/* PSV_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[psv-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("PSV_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open PSV_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[psv-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[psv-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[psv-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "fpslock %u %n", &code, &used) == 1 && used && !line[used]) {   /* diagnostic: the frame lock without the panel */
            extern void nvn_fps_lock_set(int fps); nvn_fps_lock_set((int)code); fprintf(stderr, "[psv-input] file: frame lock %u\n", code);
        } else if (!strncmp(line, "find ", 5)) {
            /* Diagnostic: "find <hex value>" lists the 8-byte words in main's data and bss that hold that value (main+0x...). */
            uint64_t v = strtoull(line + 5, NULL, 16); uint8_t *mb = runtime_module_base("main"); int hits = 0;
            uint64_t lo = 0x4383000, hi = 0x48d4000;   /* Violet 4.0.0 main: DATA_OFF to the end of the image */
            for (uint64_t o = lo; mb && o + 8 <= hi && hits < 32; o += 8) { uint64_t q = 0; vm_size_t got = 0;
                if (vm_read_overwrite(mach_task_self(), (vm_address_t)(mb + o), 8, (vm_address_t)&q, &got) == KERN_SUCCESS && q == v) { fprintf(stderr, "[psv-input] find %#llx at main+%#llx\n", (unsigned long long)v, (unsigned long long)o); hits++; } }
            fprintf(stderr, "[psv-input] find %#llx: %d hits\n", (unsigned long long)v, hits);
        } else if (!strncmp(line, "findf ", 6)) {
            /* Diagnostic (2026-11-02): "findf <x> <y> <z> [<tolerance>]" lists readable and writable memory holding three
               consecutive floats within the tolerance (default 0.01) of x, y, z: a camera or an object position on the heap. */
            float x = 0, y = 0, z = 0, tol = 0.01f; int n = sscanf(line + 6, "%f %f %f %f", &x, &y, &z, &tol);
            if (n >= 3) { unsigned hits = 0; vm_address_t ra = 0; vm_size_t rs = 0; natural_t depth = 0;
                for (;;) { struct vm_region_submap_info_64 info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
                    if (vm_region_recurse_64(mach_task_self(), &ra, &rs, &depth, (vm_region_recurse_info_t)&info, &cnt) != KERN_SUCCESS) break;
                    if (info.is_submap) { depth++; continue; }
                    if ((info.protection & 3) == 3 && rs < ((vm_size_t)4 << 30)) {
                        const float *f = (const float *)ra; size_t nf = rs / 4;
                        for (size_t i = 0; i + 2 < nf && hits < 40; i++)
                            if (fabsf(f[i] - x) < tol && fabsf(f[i + 1] - y) < tol && fabsf(f[i + 2] - z) < tol) { fprintf(stderr, "[psv-input] findf %#llx\n", (unsigned long long)(ra + i * 4)); hits++; }
                    }
                    ra += rs; }
                fprintf(stderr, "[psv-input] findf %g %g %g: %u hits\n", x, y, z, hits); }
        } else if (!strncmp(line, "findd ", 6) || !strncmp(line, "poke4 ", 6)) {
            /* Diagnostic (2026-11-02): "findd <value>" lists writable memory holding that 4-byte value (first 200 hits),
               "poke4 <addr> <value>" writes 4 bytes. Floats as their bit pattern (1/30 = 0x3d088889). */
            uint64_t a1 = 0, a2 = 0; char *e1 = NULL; a1 = strtoull(line + 6, &e1, 0); if (e1) a2 = strtoull(e1, NULL, 0);
            if (line[1] == 'o') { uint32_t v = (uint32_t)a2;
                int ok = vm_write(mach_task_self(), (vm_address_t)a1, (vm_offset_t)&v, 4) == KERN_SUCCESS;
                fprintf(stderr, "[psv-input] poke4 %#llx = %#x %s\n", (unsigned long long)a1, v, ok ? "ok" : "FAILED");
            } else { unsigned hits = 0; vm_address_t ra = 0; vm_size_t rs = 0; natural_t depth = 0; uint32_t want = (uint32_t)a1;
                for (;;) { struct vm_region_submap_info_64 info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
                    if (vm_region_recurse_64(mach_task_self(), &ra, &rs, &depth, (vm_region_recurse_info_t)&info, &cnt) != KERN_SUCCESS) break;
                    if (info.is_submap) { depth++; continue; }
                    if ((info.protection & 3) == 3 && rs < ((vm_size_t)4 << 30) && ra >= 0x9000000000ull) {
                        const uint32_t *q = (const uint32_t *)ra; size_t nq = rs / 4;
                        for (size_t i = 0; i < nq && hits < 200; i++) if (q[i] == want) { fprintf(stderr, "[psv-input] findd %#llx\n", (unsigned long long)(ra + i * 4)); hits++; }
                    }
                    ra += rs; }
                fprintf(stderr, "[psv-input] findd %#x: %u hits\n", want, hits); }
        } else if (!strncmp(line, "findq ", 6) || !strncmp(line, "poke8 ", 6)) {
            /* Diagnostic (2026-11-02): "findq <value> [<next>]" lists writable memory holding that 8-byte value (first 60 hits;
               with <next>, only where the following 8 bytes hold it: a pair such as a width and a height);
               "poke8 <addr> <value>" writes 8 bytes. Values in hex (0x...) or decimal. */
            uint64_t a1 = 0, a2 = 0; char *e1 = NULL; a1 = strtoull(line + 6, &e1, 0); if (e1) a2 = strtoull(e1, NULL, 0);
            if (line[1] == 'o') {
                int ok = vm_write(mach_task_self(), (vm_address_t)a1, (vm_offset_t)&a2, 8) == KERN_SUCCESS;
                fprintf(stderr, "[psv-input] poke8 %#llx = %#llx %s\n", (unsigned long long)a1, (unsigned long long)a2, ok ? "ok" : "FAILED");
            } else { unsigned hits = 0; vm_address_t ra = 0; vm_size_t rs = 0; natural_t depth = 0;
                for (;;) { struct vm_region_submap_info_64 info; mach_msg_type_number_t cnt = VM_REGION_SUBMAP_INFO_COUNT_64;
                    if (vm_region_recurse_64(mach_task_self(), &ra, &rs, &depth, (vm_region_recurse_info_t)&info, &cnt) != KERN_SUCCESS) break;
                    if (info.is_submap) { depth++; continue; }
                    if ((info.protection & 3) == 3 && rs < ((vm_size_t)4 << 30)) {
                        const uint64_t *q = (const uint64_t *)ra; size_t nq = rs / 8;
                        for (size_t i = 0; i < nq && hits < 400; i++) if (q[i] == a1 && (!a2 || (i + 1 < nq && q[i + 1] == a2))) { fprintf(stderr, "[psv-input] findq %#llx\n", (unsigned long long)(ra + i * 8)); hits++; }
                    }
                    ra += rs; }
                fprintf(stderr, "[psv-input] findq %#llx: %u hits\n", (unsigned long long)a1, hits); }
        } else if (!strncmp(line, "watch ", 6)) {
            /* Diagnostic (2026-11-04): "watch <addr> [<len>]" arms the write watch (gfx_bridge.c, as PSV_WATCH_ADDR) while the
               game runs, so an address found with findq in this session can be watched in the same session. */
            char *e = NULL; uint64_t a = strtoull(line + 6, &e, 16), n = e ? strtoull(e, NULL, 0) : 0;
            extern void runtime_watch_set(uintptr_t addr, size_t len); runtime_watch_set((uintptr_t)a, n ? (size_t)n : 16);
        } else if (!strncmp(line, "peek ", 5) || !strncmp(line, "poke1 ", 6)) {
            /* Diagnostic (2026-10-31): "peek <addr> [<off> ...] <words>" reads guest memory: <addr> is main+0x<hex> or 0x<hex>;
               every <off> after it dereferences the pointer there and adds the offset. "poke1 <addr> <value>" writes one byte.
               Reads go through vm_read, so a bad address is reported, not a crash. */
            char *tok[16]; int nt = 0; for (char *s = strtok(line + (line[1] == 'e' ? 5 : 6), " \t\r\n"); s && nt < 16; s = strtok(NULL, " \t\r\n")) tok[nt++] = s;
            uint64_t a = 0; int ok = nt >= 2;
            if (ok) { if (!strncmp(tok[0], "main+", 5)) { uint8_t *mb = runtime_module_base("main"); a = (uint64_t)(uintptr_t)mb + strtoull(tok[0] + 5, NULL, 16); } else a = strtoull(tok[0], NULL, 16); }
            if (ok && line[1] == 'o') {
                uint8_t v = (uint8_t)strtoul(tok[1], NULL, 0);
                ok = vm_write(mach_task_self(), (vm_address_t)a, (vm_offset_t)&v, 1) == KERN_SUCCESS;
                fprintf(stderr, "[psv-input] poke1 %#llx = %u %s\n", (unsigned long long)a, v, ok ? "ok" : "FAILED");
            } else if (ok) {
                for (int i = 1; i < nt - 1 && ok; i++) { uint64_t p = 0; vm_size_t got = 0;
                    ok = vm_read_overwrite(mach_task_self(), (vm_address_t)a, 8, (vm_address_t)&p, &got) == KERN_SUCCESS && got == 8; a = p + strtoull(tok[i], NULL, 16); }
                unsigned words = (unsigned)strtoul(tok[nt - 1], NULL, 0); if (words > 32) words = 32;
                uint64_t w[32] = {0}; vm_size_t got = 0;
                if (ok) ok = vm_read_overwrite(mach_task_self(), (vm_address_t)a, words * 8, (vm_address_t)w, &got) == KERN_SUCCESS;
                fprintf(stderr, "[psv-input] peek %#llx:%s", (unsigned long long)a, ok ? "" : " unreadable");
                for (unsigned i = 0; ok && i < words; i++) fprintf(stderr, " %016llx", (unsigned long long)w[i]);
                fprintf(stderr, "\n");
            }
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "ishot ", 6) && line[6]) {   /* "ishot <path>": the next interpolated frame (frame interpolation on) */
            line[strcspn(line, "\r\n")] = 0; extern void dm_gfx_ishot_next(const char *path); dm_gfx_ishot_next(line + 6);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* PSV_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("PSV_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_PLA)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), scenecap [<path>] (record scene packages), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
#if SCENECAP_HOOKS
        } else if (!strncmp(line, "scenecap", 8) && (line[8] == 0 || line[8] == ' ' || line[8] == '\n' || line[8] == '\r')) {
            /* "scenecap [<path>] [<frames>]": record the next rendered frames as one .nvs scene package (tools/scenecap) */
            extern void dm_gfx_scenecap_next(const char *path);
            extern void dm_gfx_scenecap_record(const char *path, unsigned frames);
            line[strcspn(line, "\r\n")] = 0;
            const char *sc_arg = line + 8;          /* "scenecap" is 8 characters: skip it, then one or more spaces */
            while (*sc_arg == ' ') sc_arg++;
            if (!*sc_arg) {
                dm_gfx_scenecap_next(NULL);
            } else {
                char sc_target[1024];
                snprintf(sc_target, sizeof sc_target, "%s", sc_arg);
                char *sc_sp = strrchr(sc_target, ' ');
                char *sc_end = NULL;
                long sc_frames = (sc_sp && sc_sp[1]) ? strtol(sc_sp + 1, &sc_end, 10) : 0;
                if (sc_sp && sc_sp[1] && sc_end && !*sc_end && sc_frames > 0) {
                    *sc_sp = 0;
                    dm_gfx_scenecap_record(sc_target, (unsigned)sc_frames);
                } else {
                    dm_gfx_scenecap_next(sc_target);
                }
            }
#endif
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
/* F9 in the game window: record the next rendered frames as one .nvs scene package (tools/scenecap), with no terminal
   and no input script. Writes to $TMPDIR (or /tmp); set SCENECAP_DIR to choose another directory. */
#if SCENECAP_HOOKS
void runtime_scenecap_hotkey(void) {
    extern void dm_gfx_scenecap_next(const char *path);
    char path[1024];
    const char *dir = getenv("SCENECAP_DIR");
    if (!dir || !*dir) dir = "/tmp";
    time_t now = time(NULL); struct tm tmv; localtime_r(&now, &tmv);
    snprintf(path, sizeof path, "%s/scenecap-%04d%02d%02d-%02d%02d%02d.nvs", dir,
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    dm_gfx_scenecap_next(path);
    fprintf(stderr, "[scenecap] 快捷键抓帧：%s（下一帧写出；SCENECAP_DIR 可改目录）\n", path);
}
/* F10 in the game window: record a run of frames as one .nvs package (default 60 frames ~ 1 s at 60 fps;
   SCENECAP_RECORD_FRAMES overrides). Same path rules as the F9 hotkey above. */
void runtime_scenecap_record(unsigned nframes) {
    extern void dm_gfx_scenecap_record(const char *path, unsigned frames);
    char path[1024];
    const char *dir = getenv("SCENECAP_DIR");
    if (!dir || !*dir) dir = "/tmp";
    if (!nframes) {
        const char *e = getenv("SCENECAP_RECORD_FRAMES");
        long n = (e && *e) ? strtol(e, NULL, 10) : 0;
        nframes = n > 0 ? (unsigned)n : 60;
    }
    time_t now = time(NULL); struct tm tmv; localtime_r(&now, &tmv);
    snprintf(path, sizeof path, "%s/scenecap-%04d%02d%02d-%02d%02d%02d.nvs", dir,
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    dm_gfx_scenecap_record(path, nframes);
    fprintf(stderr, "[scenecap] 快捷键录制 %u 帧：%s（抓满后写出；SCENECAP_DIR / SCENECAP_RECORD_FRAMES 可改）\n",
            nframes, path);
}
#endif
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_SSBU)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    const char *skip = getenv("TOTK_INPUT_SKIP");   /* relaunch.c: what was in the file before a restart is not run again */
    if (skip && *skip) {
        if (fseek(f, atoll(skip), SEEK_SET)) runtime_fail("TOTK_INPUT_SKIP beyond the command file");
        fprintf(stderr, "[totk-input] file: restarted, commands from byte %s on\n", skip);
    }
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "label", 5) && (line[5] == ' ' || line[5] == '\n' || !line[5])) {   /* "label <text>": shown in the window title (which variant runs) */
            line[strcspn(line, "\r\n")] = 0; const char *t = line[5] ? line + 6 : "";
            extern void runtime_window_label(const char *text); runtime_window_label(t);
            fprintf(stderr, "[label] %s\n", t);
        } else if (!strncmp(line, "setenv ", 7) || !strncmp(line, "unsetenv ", 9)) {
            /* "setenv <NAME> <value>" / "unsetenv <NAME>": switch a diagnostic that reads its environment variable each time
               (DM_NVN_TEXPNG, DM_NVN_TEXDUMP_ALPHA ...) while the game runs, so one run can try several settings */
            line[strcspn(line, "\r\n")] = 0; int set = line[0] == 's'; char name[64] = "", value[960] = "";
            if (sscanf(line + (set ? 7 : 9), "%63s %959[^\n]", name, value) < (set ? 2 : 1)) runtime_fail("diagnostic setenv needs <NAME> <value>, unsetenv <NAME>");
            if (set) setenv(name, value, 1); else unsetenv(name);
            fprintf(stderr, "[totk-input] file: %s %s%s%s\n", set ? "setenv" : "unsetenv", name, set ? " = " : "", set ? value : "");
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_TMNT)
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
}
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    const char *skip = getenv("TOTK_INPUT_SKIP");   /* relaunch.c: what was in the file before a restart is not run again */
    if (skip && *skip) {
        if (fseek(f, atoll(skip), SEEK_SET)) runtime_fail("TOTK_INPUT_SKIP beyond the command file");
        fprintf(stderr, "[totk-input] file: restarted, commands from byte %s on\n", skip);
    }
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!strcmp(name, "tmnt_fps")) { extern void tmnt_frame_rate_set(int); tmnt_frame_rate_set(v); }
            else if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "label", 5) && (line[5] == ' ' || line[5] == '\n' || !line[5])) {   /* "label <text>": shown in the window title (which variant runs) */
            line[strcspn(line, "\r\n")] = 0; const char *t = line[5] ? line + 6 : "";
            extern void runtime_window_label(const char *text); runtime_window_label(t);
            fprintf(stderr, "[label] %s\n", t);
        } else if (!strncmp(line, "setenv ", 7) || !strncmp(line, "unsetenv ", 9)) {
            /* "setenv <NAME> <value>" / "unsetenv <NAME>": switch a diagnostic that reads its environment variable each time
               (DM_NVN_TEXPNG, DM_NVN_TEXDUMP_ALPHA ...) while the game runs, so one run can try several settings */
            line[strcspn(line, "\r\n")] = 0; int set = line[0] == 's'; char name[64] = "", value[960] = "";
            if (sscanf(line + (set ? 7 : 9), "%63s %959[^\n]", name, value) < (set ? 2 : 1)) runtime_fail("diagnostic setenv needs <NAME> <value>, unsetenv <NAME>");
            if (set) setenv(name, value, 1); else unsetenv(name);
            fprintf(stderr, "[totk-input] file: %s %s%s%s\n", set ? "setenv" : "unsetenv", name, set ? " = " : "", set ? value : "");
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#else
}

#if defined(GAME_ALC)
/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes go through the fixed script layout (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
#elif defined(GAME_EOW)
/* This game's own TOTK_INPUT_FILE commands; the shared runtime/input_file.h (below) runs the rest: gpucapture
   <path>.gputrace (a Metal capture of the next frame), panelshot <page 0-3> <path> (the settings panel). 1: it was one. */
static int input_game_command(char *line) {
    unsigned code; int used = 0;
    if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
        char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
    } else if (sscanf(line, "panelshot %u %n", &code, &used) == 1 && used && code <= 3 && line[used]) {   /* "panelshot <page 0-3> <path>": the settings panel as a PNG */
        line[strcspn(line, "\r\n")] = 0; extern void runtime_settings_shot(int page, const char *path); runtime_settings_shot((int)code, line + used);
    } else return 0;
    return 1;
#elif defined(GAME_XCX)
/* Real exported override, guest layout, return count and write bounds. */
void runtime_touch_probe(void){
 int (*read)(uint8_t *,int)=runtime_input_override("_ZN2nn3hid20GetTouchScreenStatesILm16EEEiPNS0_16TouchScreenStateIXT_EEEi");
 if(!read||read(NULL,0)||read(NULL,-1))runtime_fail("touch probe empty capacity");
 enum{STATE=16+16*0x28};uint8_t bytes[8+2*STATE+8];memset(bytes,0xa5,sizeof bytes);
 if(read(bytes+8,2)!=1)runtime_fail("touch probe state count");
 int64_t first=0;memcpy(&first,bytes+8,8);if(first<=0)runtime_fail("touch probe sample number");
 for(unsigned i=0;i<sizeof bytes;i++){
  uint8_t expected=i>=16&&i<8+STATE?0:0xa5;
  if(i>=8&&i<16)continue;
  if(bytes[i]!=expected)runtime_fail("touch probe ABI or write boundary");
 }
 if(read(bytes+8,1)!=1)runtime_fail("touch probe next sample count");
 int64_t next=0;memcpy(&next,bytes+8,8);if(next<=first)runtime_fail("touch probe monotonic sample");
 puts("{\"status\":\"pass\",\"scope\":\"XCX touch states override; zero contacts, monotonic samples, bounded writes and zero capacity\"}");
}

/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
#else
#if defined(GAME_ACNH)
/* This game's own TOTK_INPUT_FILE commands; the shared runtime/input_file.h (below) runs the rest: gpucapture
   <path>.gputrace (a Metal capture of the next frame), panelshot <page 0-3> <path> (the settings panel), fps <30|60> (the
   next launch's frame rate, as the panel's row). 1: it was one. */
static int input_game_command(char *line) {
    unsigned code; int used = 0;
    if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
        char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
    } else if (sscanf(line, "panelshot %u %n", &code, &used) == 1 && used && code <= 3 && line[used]) {   /* "panelshot <page 0-3> <path>": the settings panel as a PNG */
        line[strcspn(line, "\r\n")] = 0; extern void runtime_settings_shot(int page, const char *path); runtime_settings_shot((int)code, line + used);
    } else if (!strncmp(line, "window ", 7)) {   /* "window <w> <h>": the window's content in pixels, as a drag (frontend.m) */
        unsigned w = 0, h = 0;
        if (sscanf(line + 7, "%u %u", &w, &h) == 2) runtime_front_resize_px(w, h); else fprintf(stderr, "[acnh] window: needs <w> <h>\n");
    } else if (!strncmp(line, "canvas ", 7)) {   /* "canvas <w> <h> [msg]": the canvas while running (game_patches.c), msg also pushes the operation mode message */
        unsigned w = 0, h = 0; char word[8] = ""; int n = sscanf(line + 7, "%u %u %7s", &w, &h, word);
        if (n < 2 || !runtime_acnh_canvas_set(w, h, n == 3 && !strcmp(word, "msg"))) fprintf(stderr, "[acnh] canvas %ux%u: refused\n", w, h);
    } else if (sscanf(line, "fps %u %n", &code, &used) == 1 && used && !line[used] && (code == 30 || code == 60)) {
        /* Same persisted next-launch choice as the panel; no live code/data mutation. */
        if (!runtime_frame_rate_choose((int)code)) fprintf(stderr,"[acnh-fps] requested mode unavailable or locked\n");
    } else return 0;
    return 1;
#elif defined(GAME_KIRBY)
/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* This game's own TOTK_INPUT_FILE commands; the shared runtime/input_file.h (below) runs the rest: gpucapture
   <path>.gputrace (a Metal capture of the next frame). 1: it was one. */
static int input_game_command(char *line) {
    if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
        char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
    } else return 0;
    return 1;
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* This game's own TOTK_INPUT_FILE commands; the shared runtime/input_file.h (below) runs the rest: gpucapture
   <path>.gputrace (a Metal capture of the next frame). 1: it was one. */
static int input_game_command(char *line) {
    if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
        char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
    } else return 0;
    return 1;
#else
/* TOTK_INPUT_SCRIPT="sec:keycode:ms,...": press Mac key codes at given seconds after start (diagnostics without a
   picture: does the game react to a button). Key codes are the frontend's (J=38 is A, Return=36 is Plus). */
#include <unistd.h>
static void *input_script(void *arg) {
    const char *p = arg; uint64_t t0 = runtime_now_ns();
    while (p && *p) {
        double at = strtod(p, (char **)&p); if (*p++ != ':') break;
        unsigned code = (unsigned)strtoul(p, (char **)&p, 10); if (*p++ != ':') break;
        unsigned ms = (unsigned)strtoul(p, (char **)&p, 10); if (*p == ',') p++;
        while ((runtime_now_ns() - t0) / 1e9 < at) usleep(10000);
        fprintf(stderr, "[totk-input] script: key %u down for %u ms at %.1f s\n", code, ms, at);
        runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
    }
    return NULL;
#endif
#endif
#endif
#endif
}
#if defined(GAME_ALC)
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), mscan ... (memory scan and write watch, runtime/mem_scan.h), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
/* "mscan ...": memory scan and write watch (runtime/mem_scan.h, in services.c); this default answers in the probes that
   link input.c alone, which have no game memory. */
__attribute__((weak)) int runtime_mem_scan_command(const char *line) { (void)line; return 0; }
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) {
            if (ferror(f)) runtime_fail("diagnostic input read");
            clearerr(f); usleep(100000);
            /* A file replaced instead of appended to (devicectl device copy to an iPhone's Documents writes a new file, so
               this stream would stay on the old one and never see another line): open the new one. The writer copies the
               whole command list again, so it is read on from where the old one ended; a shorter file is a new list, read
               from its start. */
            struct stat now, held; FILE *n;
            if (!stat((const char *)arg, &now) && !fstat(fileno(f), &held) && now.st_ino != held.st_ino && (n = fopen((const char *)arg, "r"))) {
                long at = ftell(f); fclose(f); f = n;
                if (at > 0 && now.st_size >= at) fseek(f, at, SEEK_SET);
            }
            continue;
        }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
#ifdef GAME_BOTW
        } else if (!strncmp(line, "ashot ", 6)) {   /* "ashot <path>": the next game frame, written in the background, its present time logged (botw.md) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic ashot path");
            extern void dm_gfx_ashot(const char *path); dm_gfx_ashot(line + 6);
#endif
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
#if defined(TOTK_GAME_V143) && !TARGET_OS_IPHONE   /* high-frame-rate diagnostics (game_patches_v143.c) */
        } else if (!strncmp(line, "frmwatch ", 9) || !strncmp(line, "frmwatchx ", 10)) {   /* "frmwatch[x] <seconds> [hex offset]": who reads a time value */
            extern void runtime_diag_frm_watch(double secs, unsigned off, int in_x);
            int in_x = line[8] == 'x'; double secs; unsigned off = 0x10;
            if (sscanf(line + 9 + in_x, "%lf %x", &secs, &off) < 1 || secs <= 0 || off > 0x400 || off % 4) runtime_fail("frmwatch[x] <seconds> [hex offset, a multiple of 4]");
            runtime_diag_frm_watch(secs, off, in_x);
        } else if (!strncmp(line, "xpoke ", 6)) {   /* "xpoke <hex offset> <value>": a float into the game's time object */
            extern void runtime_diag_xpoke(unsigned off, float value);
            unsigned off; float value; if (sscanf(line + 6, "%x %f", &off, &value) != 2 || off > 0x400 || off % 4) runtime_fail("xpoke <hex offset, a multiple of 4> <value>");
            runtime_diag_xpoke(off, value);
#endif
        } else if (!strncmp(line, "mscan ", 6) && runtime_mem_scan_command(line + 6)) {   /* results in memscan.txt */
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#elif defined(GAME_EOW)
/* "flag <name> <v>": none of this game's own (rumble and gyro are hid_feedback.c's, the rest the graphics layer's). */
static int input_game_flag(const char *name, int v) { (void)name; (void)v; return 0; }
#include "input_file.h"   /* TOTK_INPUT_SCRIPT and TOTK_INPUT_FILE (shared/runtime) */
#elif defined(GAME_XCX)
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#else
#if defined(GAME_ACNH)
/* "flag <name> <v>": none of this game's own (rumble and gyro are hid_feedback.c's, the rest the graphics layer's). */
static int input_game_flag(const char *name, int v) { (void)name; (void)v; return 0; }
#include "input_file.h"   /* TOTK_INPUT_SCRIPT and TOTK_INPUT_FILE (shared/runtime) */
#elif defined(GAME_KIRBY)
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#else
#if defined(GAME_MK8DX) || defined(GAME_ODYSSEY)
/* "flag <name> <v>": none of this game's own (rumble and gyro are hid_feedback.c's, the rest the graphics layer's). */
static int input_game_flag(const char *name, int v) { (void)name; (void)v; return 0; }
#include "input_file.h"   /* TOTK_INPUT_SCRIPT and TOTK_INPUT_FILE (shared/runtime) */
#else
#if defined(GAME_AOCX) || defined(GAME_P5R) || defined(GAME_W3)
/* "flag <name> <v>": none of this game's own (rumble and gyro are hid_feedback.c's, the rest the graphics layer's). */
static int input_game_flag(const char *name, int v) { (void)name; (void)v; return 0; }
#include "input_file.h"   /* TOTK_INPUT_SCRIPT and TOTK_INPUT_FILE (shared/runtime) */
#else
__attribute__((constructor)) static void input_script_start(void) {
    const char *e = getenv("TOTK_INPUT_SCRIPT"); if (!e) return;
    pthread_t t; pthread_create(&t, NULL, input_script, (void *)e); pthread_detach(t);
}

/* Optional local integration-test command stream. Appending complete lines lets tests inspect each
   actual frame before choosing the next input, instead of guessing load/menu timings. Disabled normally.
   Commands: key <Mac keycode> <milliseconds>, down/up <Mac keycode>, shot <path>, wshot <path>, passdump <frames>, gpucapture <path>.gputrace, querylog <frames>, anomdump,
   kbtest / kbtype <text> / kbenter / kbesc / kbshot <path> (the text entry bar), threads (dump every guest thread's wait), hletrace <0|1|2> (host calls the game makes), framestep <ms> (pin the frame step), close. */
extern void dm_gfx_shot_at(long frames, const char *path);
extern void runtime_front_request_close(void);
static void *input_file(void *arg) {
    FILE *f = fopen((const char *)arg, "r"); if (!f) runtime_fail("cannot open TOTK_INPUT_FILE");
    char line[1200];
    for (;;) {
        if (!fgets(line, sizeof line, f)) { if (ferror(f)) runtime_fail("diagnostic input read"); clearerr(f); usleep(100000); continue; }
        if (runtime_survey_command(line)) continue;
        unsigned code, ms; int used = 0;
        if (sscanf(line, "down %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u down\n",code);runtime_input_key_synthetic(code,1);
        } else if (sscanf(line, "up %u %n", &code, &used) == 1 && used && !line[used] && code < 128) {
            fprintf(stderr,"[totk-input] file: key %u up\n",code);runtime_input_key_synthetic(code,0);
        } else if (sscanf(line, "key %u %u %n", &code, &ms, &used) == 2 && used && !line[used] && code < 128 && ms > 0 && ms <= 5000) {
            fprintf(stderr, "[totk-input] file: key %u for %u ms\n", code, ms);
            runtime_input_key_synthetic(code, 1); usleep(ms * 1000); runtime_input_key_synthetic(code, 0);
        } else if (sscanf(line, "passdump %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code < 16) {
            extern void dm_gfx_passdump_next(long n); dm_gfx_passdump_next((long)code);
        } else if (!strncmp(line, "gpucapture ", 11) && line[11]) {   /* "gpucapture <path>.gputrace": a Metal capture of the next frame (needs MTL_CAPTURE_ENABLED=1) */
            char *e = line + strlen(line); while (e > line + 11 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            extern void dm_gfx_gpucapture_next(const char *path); dm_gfx_gpucapture_next(line + 11);
        } else if (!strncmp(line, "anomdump", 8) && (line[8] == '\n' || line[8] == '\r' || !line[8])) {   /* TOTK_ANOMALY=<dir>: write the per-draw records (with GPU sample counts) of the last frames now */
            extern void dm_gfx_anomdump(void); dm_gfx_anomdump();
        } else if (sscanf(line, "querylog %u %n", &code, &used) == 1 && used && !line[used] && code > 0 && code <= 600) {
            extern void dm_gfx_querylog_next(long n); dm_gfx_querylog_next((long)code);   /* occlusion query results of the next n frames */
        } else if (!strncmp(line, "flag ", 5)) {
            /* "flag <name> <0|1>": switch a graphics behaviour while the game runs (A/B without restarting); rumble / gyro mute and unmute those */
            char name[64]; int v; if (sscanf(line + 5, "%63s %d", name, &v) != 2) runtime_fail("diagnostic flag needs <name> <0|1>");
            extern void dm_gfx_set_flag(const char *name, int v); if (!runtime_hid_feedback_flag(name, v)) dm_gfx_set_flag(name, v);
        } else if (!strncmp(line, "texdump ", 8)) {
            extern void dm_gfx_texdump_next(const char *path);
            line[strcspn(line, "\r\n")] = 0; if (!line[8] || !strstr(line + 8, "%d")) runtime_fail("diagnostic texdump path needs %d");
            dm_gfx_texdump_next(line + 8);
        } else if (sscanf(line, "shotn %u %n", &code, &used) == 1 && used && code > 0 && code <= 60) {
            /* "shotn <n> <path with %d>": screenshots of n consecutive game frames (frame flicker); %d = 0..n-1 */
            line[strcspn(line, "\r\n")] = 0; const char *fmt = line + used;
            if (!*fmt || !strstr(fmt, "%d") || strchr(strstr(fmt, "%d") + 2, '%')) runtime_fail("diagnostic shotn path needs one %d");
            for (unsigned i = 0; i < code; i++) { char p[1200]; snprintf(p, sizeof p, fmt, (int)i); dm_gfx_shot_at(2 + (long)i, p); }
        } else if (!strncmp(line, "shot ", 5)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[5]) runtime_fail("diagnostic screenshot path");
            dm_gfx_shot_at(2, line + 5);
        } else if (!strncmp(line, "wshot ", 6)) {   /* "wshot <path>": the next shown picture as the window shows it (FPS box and the bottom-left box included) */
            line[strcspn(line, "\r\n")] = 0; if (!line[6]) runtime_fail("diagnostic window screenshot path");
            extern void dm_gfx_window_shot(const char *path); dm_gfx_window_shot(line + 6);
        } else if (!strcmp(line, "kbtest\n")) {   /* text entry bar the way the game names a horse (runtime/swkbd_host.c) */
            runtime_swkbd_selftest();
        } else if (!strncmp(line, "kbtype ", 7)) {   /* "kbtype <text>": typed into the open bar */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("type", line + 7);
        } else if (!strncmp(line, "kbshot ", 7)) {   /* "kbshot <path>": the open bar as a PNG */
            line[strcspn(line, "\r\n")] = 0; runtime_front_text_test("shot", line + 7);
        } else if (!strcmp(line, "kbenter\n") || !strcmp(line, "kbesc\n")) {
            runtime_front_text_test(line[2] == 'e' && line[3] == 'n' ? "enter" : "esc", NULL);
        } else if (sscanf(line, "hletrace %u %n", &code, &used) == 1 && used && !line[used] && code <= 2) {
            runtime_hle_trace_set((int)code);   /* 1 count host calls, 2 also log the first call of each, 0 stop and print the counts */
        } else if (!strncmp(line, "framestep ", 10)) {   /* "framestep <ms>": pin the real-time frame step, 0 = back to real time */
            char *end; double ms = strtod(line + 10, &end); if (end == line + 10 || ms < 0 || ms > 100) runtime_fail("framestep takes milliseconds (0 = real time)");
            runtime_frame_step_pin(ms);
        } else if (!strcmp(line, "threads\n")) {   /* every guest thread's wait state and guest return chain, now (a hang: what is each thread waiting for) */
            runtime_dump_threads();
        } else if (!strcmp(line, "close\n")) { mng_close_because("the input file's close command"); runtime_front_request_close(); break; }
        else runtime_fail("invalid diagnostic input command");
    }
    fclose(f); return NULL;
}
__attribute__((constructor)) static void input_file_start(void) {
    const char *e = getenv("TOTK_INPUT_FILE"); if (!e || !*e) return;
    pthread_t t; if (pthread_create(&t, NULL, input_file, (void *)e)) runtime_fail("diagnostic input thread"); pthread_detach(t);
}
#endif
#endif
#endif
#endif
#endif
#endif
