#pragma once
#include <stdint.h>

// Input and connection callbacks run on the main queue. Rumble may come from any thread.
typedef struct { uint64_t buttons; int32_t axes[4]; int capture, home, gl, gr; } Switch2ProInput;
// Host shortcut bits in the upper half of the physical input mask, outside the game and mouse maps.
enum { SWITCH2_PRO_GL = 32, SWITCH2_PRO_GR };
void switch2_pro_start(void (*refresh)(void), int (*focused)(void));
int switch2_pro_read(Switch2ProInput *input);
int switch2_pro_enabled(void);
int switch2_pro_connected(void);
unsigned switch2_pro_interval_ms(void);
void switch2_pro_motion(const float acc[3], const float gyro[3], uint64_t ns);
void switch2_pro_rumble(unsigned side, float al, float fl, float ah, float fh);
