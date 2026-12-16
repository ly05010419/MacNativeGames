/* Command memory (bytes) the Switch 2's NVN driver writes per recording call. Nintendo's engine adds up what
   nvnCommandBufferGetCommandMemoryUsed reports to size each model's resource heap, within the budget of the game's
   resource size table, and that table was made with this driver: Breath of the Wild's Nintendo Switch 2 Edition gives
   Model/Obj_TreeBroadleaf_A 0x24000 bytes less than the Switch edition. With the Switch driver's sizes the model's heap
   ran out and the game read a null pointer as it loaded the world (2026-12-16).
   Measured, not derived: the driver inside that game's own sdk module (SDK 20.5.22, NVN 231) was called for each entry
   below on a command buffer with ample memory, and the advance of its write pointer read. A bind in the compute stage, a
   dispatch, a descriptor pool and a called recording take control memory only.
   Not here, left at this host's record size: BindProgram (the driver copies the words prepared in the program object, so
   the size is each program's), SetRenderTargets, the sync, event and texture copy calls. */
#pragma once
#include <stddef.h>
enum { NVN2_STAGE_COMPUTE = 5 };
static inline size_t nvn2_vattr(int n) { return 8 + 4 * (((size_t)n + 1) & ~(size_t)1); }                      /* 1-2: 16, 3-4: 24 ... 16: 72 */
static inline size_t nvn2_vstream(int n) { return n > 0 ? 16 + 4 * (((size_t)n + 1) & ~(size_t)1) : 16; }       /* 1-2: 24, 3-4: 32 ... 16: 80 */
static inline size_t nvn2_vbuf(int n) { return n > 0 ? 8 + 16 * (size_t)n : 0; }
static inline size_t nvn2_ubo(int st) { return st == NVN2_STAGE_COMPUTE ? 0 : 20; }
static inline size_t nvn2_ubo_of(int st, int i) { return st == NVN2_STAGE_COMPUTE ? 0 : i ? 8 : 16; }           /* BindUniformBuffers: 8 + 8n, the i-th one's part */
static inline size_t nvn2_ssbo(int st) { return st == NVN2_STAGE_COMPUTE ? 0 : 20; }
static inline size_t nvn2_ssbo_of(int st, int i) { return st == NVN2_STAGE_COMPUTE ? 0 : i ? 16 : 24; }         /* BindStorageBuffers: 8 + 16n */
static inline size_t nvn2_handles(int st, int n) { return st == NVN2_STAGE_COMPUTE ? 0 : 12 + 8 * (size_t)n; }   /* BindTextures, BindImages, the separate ones */
static inline size_t nvn2_handle(int st) { return st == NVN2_STAGE_COMPUTE ? 0 : 16; }                           /* BindTexture, BindSeparateTexture, BindSeparateSampler */
static inline size_t nvn2_image(int st) { return st == NVN2_STAGE_COMPUTE ? 0 : 20; }
static inline size_t nvn2_draw_base_vertex(int bv) { return bv ? 72 : 48; }
static inline size_t nvn2_draw_elements_instanced(int bv, int bi) { return bv || bi ? 48 : 44; }
static inline size_t nvn2_draw_arrays_instanced(int bi) { return bi ? 28 : 24; }
/* blend, color, channel mask, multisample, polygon, depth-stencil, with the state's defaults (colour and polygon reach 20 and 28 with others) */
static inline size_t nvn2_state(int kind) { static const unsigned char b[] = {40, 12, 20, 80, 24, 8}; return kind >= 0 && kind < 6 ? b[kind] : 0; }
static inline size_t nvn2_stencil(int face) { return face == 3 ? 8 : 4; }
static inline size_t nvn2_barrier(int bits) { return bits & 0x240 ? 28 : 24; }
static inline size_t nvn2_update_uniform(size_t n) { return 32 + ((n + 3) & ~(size_t)3); }
static inline size_t nvn2_push_graphics(size_t n) { return 8 + ((n + 3) & ~(size_t)3); }
enum {
    NVN2_DRAW_ARRAYS = 16, NVN2_DRAW_ARRAYS_INDIRECT = 20, NVN2_DRAW_ELEMENTS = 24, NVN2_DRAW_ELEMENTS_INDIRECT = 36,
    NVN2_DRAW_MESH_TASKS = 12, NVN2_DRAW_MESH_TASKS_INDIRECT = 16, NVN2_VIEWPORT = 36, NVN2_SCISSOR = 12, NVN2_DEPTH_RANGE = 28,
    NVN2_DEPTH_CLAMP = 8, NVN2_POLYGON_OFFSET = 24, NVN2_RASTER_DISCARD = 4, NVN2_RENDER_ENABLE = 4, NVN2_RENDER_ENABLE_COND = 16,
    NVN2_BLEND_COLOR = 20, NVN2_CLEAR_COLOR = 56, NVN2_CLEAR_BUFFER = 72, NVN2_COPY_BUFFER = 44, NVN2_REPORT_COUNTER = 32,
    NVN2_RESET_COUNTER = 4,
};
