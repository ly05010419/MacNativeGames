/* At least one physics step a frame: Tears of the Kingdom 1.0.0, 1.2.1, 1.4.3 and the Switch 2 Edition, and Ocarina of
   Time.

   Each frame the game gives its physics world a number of solver steps, trunc(count * ratio + 0.001). The count is 8 in
   both games' worlds (read there); the ratio is the frame's length over 1/30 s (Ocarina of Time: 1/60 s).
   On the console the ratio is 1 or 1/2 and more, and the result never 0. With the measured frame step (patch_realtime,
   patch_oot_timestep) a frame shorter than 4.16 ms (2.08 ms) gives 0.

   With 0 steps the solver's loop does not run at all (Switch 2 Edition main+0x13502ec: steps < 1 leaves), and it is that
   loop's last pass that empties the world's three tables of contacts and joints (main+0x1350bd0). Their heads stay for
   the next frame, which links its own entries behind them and then reads blocks that were given back meanwhile: a crash
   in the solver, or a write into whatever holds that memory by then. Of the players' crash reports in the solver that
   hold the parameters of the step before, 18 of 22 show it with 0 steps, 3.67 to 4.16 ms long (2026-12-21). In the game
   itself, 1.4.3 without this: the step pinned to 3.9 ms for a second and let go again ("framestep") counted 0 at
   main+0x14ca98 and ended there, three sessions of three.

   No lower limit for the measured frame instead: the 1/120 s one there was ran the game fast above 120 fps (2338bb05,
   ce7f0b3e). One step of the frame's real length is what the game does between 120 and 240 fps anyway.

   The veneer is called in place of the conversion, "fcvtzs w1, s0", at both places that count the steps, and gives the
   same number, or 1 for 0. The game's next call follows within three instructions that read neither the link register
   nor the flags; each program's patch checks those words before it writes. tests/test_physics_steps.py runs them. */
#pragma once
#include <stdint.h>

static const uint32_t physics_steps_code[4] = {
    0x1e380001,   /* fcvtzs w1, s0: the game's own conversion */
    0x7100043f,   /* cmp w1, #1 */
    0x1a9fc421,   /* csinc w1, w1, wzr, gt: 1 unless it is more */
    0xd65f03c0,   /* ret */
};
#define PHYSICS_STEPS_BL 0x80000000u   /* a B's word with this bit is the BL to the same place */
