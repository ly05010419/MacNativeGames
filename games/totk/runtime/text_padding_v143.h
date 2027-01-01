/* 1.4.3 main: who owns which bytes of the runtime's 1056-byte veneer block. Every veneer the 1.4.3 patches write there
   takes its offset from this table, and the checks below stop the build when two of them overlap or one runs past it.

   Where the block is (2026-12-04, the 金手指 page): at the top of the rewritten image's patch-area tail, below the VR head
   look's 64 bytes at the very top (PAD_V143_BASE). Before, it was main's own text padding (main+0x2bb9c00 to the read-only
   data at main+0x2bba000) -- the code cave Switch cheat authors use too: "Inf. Health", "Inf. Equipment Durability",
   "Inf. Food Buff Timer" and "Add 60 Seconds To Mission Timer" of the 1.4.3 cheat file write main+0x2bb9fcc..0x2bb9fec,
   which was the fade veneer, so the cheat engine had to refuse them. The retail padding is now left as the game ships it,
   for the cheats; the tail is ours (main's stubs fill it from the bottom, PAD_V143_TAIL_USED bytes), and the iOS export
   carries it with the patch area (loader.c). Earlier history: Before 2026-11-10 each patch kept its own number in a
   comment; the button prompt cache (PR #1940) took +896, inside the Vert+ stubs (+320 to +928), so a VR run, the only
   one that writes the Vert+ stubs, stopped at start ("aspect patch: text padding for Vert+ in use"). A new veneer gets a
   row here, and the block grows by 16 when it is full. Free: +1028 to +1032. */
#pragma once

enum {
    PAD_V143_FRAME_STEP = 0,     PAD_V143_FRAME_STEP_LEN = 16,     /* real-time frame step (patch_realtime) */
    PAD_V143_OUTPUT = 16,        PAD_V143_OUTPUT_LEN = 28,         /* output resolution (patch_output_res) */
    PAD_V143_ASPECT = 48,        PAD_V143_ASPECT_LEN = 4 * 32,     /* ultrawide: 4 sites x ASPECT_STUB */
    PAD_V143_CLOTH = 176,        PAD_V143_CLOTH_LEN = 19 * 4,      /* cloth / hair clock (patch_secondary_animation) */
    PAD_V143_BOUNCE = 256,       PAD_V143_BOUNCE_LEN = 20,         /* trampoline bounce (patch_slowmo_bounce) */
    PAD_V143_PROMPT = 288,       PAD_V143_PROMPT_LEN = 16,         /* button prompt cache (prompt_cache_install) */
    PAD_V143_STEPS = 304,        PAD_V143_STEPS_LEN = 16,          /* at least one physics step a frame (patch_physics_steps) */
    PAD_V143_VERT = 320,         PAD_V143_VERT_LEN = 2 * 304,      /* Vert+: 2 cameras x ASPECT_VSTUB (VR head look) */
    PAD_V143_FADE = 928,         PAD_V143_FADE_LEN = 80,           /* LOD fade increment (patch_fade_increment) */
    PAD_V143_ANIM = 1008,        PAD_V143_ANIM_LEN = 20,           /* a model without animation slots (patch_no_anim_slots) */
    PAD_V143_SHAPE = 1032,       PAD_V143_SHAPE_LEN = 24,          /* a shape without a shader program (patch_incomplete_model) */
    PAD_V143_SIZE = 1056,                                          /* the block */
    PAD_V143_VR_TOP = 64,                                          /* the VR head look's veneers above it (game_patches_v143.c) */
    PAD_V143_AUTO_ATTACH = 544,                                    /* arrow auto-attach veneer, after camera (128) + effects (404) */
    PAD_V143_AUTO_ATTACH_LEN = 288,                                /* auto_attach.c veneer[] (Mac only; skipped on TOTK_EXPORT_IOS) */
    PAD_V143_TAIL_USED = PAD_V143_AUTO_ATTACH + PAD_V143_AUTO_ATTACH_LEN, /* main's stubs from the tail's bottom: camera, effects, auto-attach */
};
/* The block's offset in main: the patch-area tail's top (the loader's data page starts at page_up(file_size)), below VR. */
#define PAD_V143_BASE(m) (((((m)->file_size + 0x3fff) & ~0x3fffULL) - PAD_V143_VR_TOP - PAD_V143_SIZE))
/* main's own tail stubs end below the block on this image (they and the block both check it). */
#define PAD_V143_TAIL_FITS(m) ((((m)->file_size + 15) & ~15ULL) + PAD_V143_TAIL_USED <= PAD_V143_BASE(m))

_Static_assert(PAD_V143_FRAME_STEP + PAD_V143_FRAME_STEP_LEN <= PAD_V143_OUTPUT, "1.4.3 padding: frame step overlaps");
_Static_assert(PAD_V143_OUTPUT + PAD_V143_OUTPUT_LEN <= PAD_V143_ASPECT, "1.4.3 padding: output overlaps");
_Static_assert(PAD_V143_ASPECT + PAD_V143_ASPECT_LEN <= PAD_V143_CLOTH, "1.4.3 padding: aspect overlaps");
_Static_assert(PAD_V143_CLOTH + PAD_V143_CLOTH_LEN <= PAD_V143_BOUNCE, "1.4.3 padding: cloth overlaps");
_Static_assert(PAD_V143_BOUNCE + PAD_V143_BOUNCE_LEN <= PAD_V143_PROMPT, "1.4.3 padding: bounce overlaps");
_Static_assert(PAD_V143_PROMPT + PAD_V143_PROMPT_LEN <= PAD_V143_STEPS, "1.4.3 padding: prompt cache overlaps");
_Static_assert(PAD_V143_STEPS + PAD_V143_STEPS_LEN <= PAD_V143_VERT, "1.4.3 padding: physics steps overlap");
_Static_assert(PAD_V143_VERT + PAD_V143_VERT_LEN <= PAD_V143_FADE, "1.4.3 padding: Vert+ overlaps");
_Static_assert(PAD_V143_FADE + PAD_V143_FADE_LEN <= PAD_V143_ANIM, "1.4.3 padding: fade overlaps");
_Static_assert(PAD_V143_ANIM + PAD_V143_ANIM_LEN <= PAD_V143_SHAPE, "1.4.3 padding: animation slots overlap");
_Static_assert(PAD_V143_SHAPE + PAD_V143_SHAPE_LEN <= PAD_V143_SIZE, "1.4.3 padding: shapes run past the padding");
_Static_assert(PAD_V143_SIZE % 16 == 0 && PAD_V143_VR_TOP % 16 == 0, "1.4.3 padding: the block stays 16-byte aligned");
_Static_assert(PAD_V143_AUTO_ATTACH % 16 == 0 && PAD_V143_AUTO_ATTACH_LEN % 16 == 0, "1.4.3 padding: auto-attach stays 16-byte aligned");
_Static_assert(PAD_V143_PROMPT % 8 == 0, "1.4.3 padding: the prompt veneer's address literal must be 8-byte aligned");
