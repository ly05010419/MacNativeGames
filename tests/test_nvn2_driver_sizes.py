"""The command memory a Switch 2 game measures must be the Switch 2 driver's (nvn2_driver_sizes.h).

Breath of the Wild's Nintendo Switch 2 Edition sizes each model's heap from nvnCommandBufferGetCommandMemoryUsed within the
budget of its own size table. With the Switch driver's sizes the heap of Model/Obj_TreeBroadleaf_A ran out and the game read
a null pointer while loading the world (2026-12-16). MEASURED is what the driver in that game's sdk module wrote when each
call was made natively; the header's formulas must give exactly that."""
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
NVN = REPO / 'games/totk/third_party/d2r_gfx/gfx/nvn'

MEASURED = {
    'nvn2_vattr(0)': 8, 'nvn2_vattr(1)': 16, 'nvn2_vattr(2)': 16, 'nvn2_vattr(3)': 24, 'nvn2_vattr(7)': 40, 'nvn2_vattr(16)': 72,
    'nvn2_vstream(0)': 16, 'nvn2_vstream(1)': 24, 'nvn2_vstream(2)': 24, 'nvn2_vstream(3)': 32, 'nvn2_vstream(16)': 80,
    'nvn2_vbuf(0)': 0, 'nvn2_vbuf(1)': 24, 'nvn2_vbuf(2)': 40, 'nvn2_vbuf(5)': 88,
    'nvn2_ubo(0)': 20, 'nvn2_ubo(4)': 20, 'nvn2_ubo(5)': 0,
    'nvn2_ubo_of(1, 0)': 16, 'nvn2_ubo_of(1, 0) + nvn2_ubo_of(1, 1) + nvn2_ubo_of(1, 2)': 32, 'nvn2_ubo_of(5, 0)': 0,
    'nvn2_ssbo(0)': 20, 'nvn2_ssbo(5)': 0, 'nvn2_ssbo_of(1, 0)': 24, 'nvn2_ssbo_of(1, 0) + nvn2_ssbo_of(1, 1)': 40,
    'nvn2_handle(0)': 16, 'nvn2_handle(5)': 0, 'nvn2_image(0)': 20, 'nvn2_image(5)': 0,
    'nvn2_handles(1, 1)': 20, 'nvn2_handles(1, 4)': 44, 'nvn2_handles(1, 16)': 140, 'nvn2_handles(5, 4)': 0,
    'nvn2_draw_base_vertex(0)': 48, 'nvn2_draw_base_vertex(5)': 72, 'nvn2_draw_arrays_instanced(0)': 24, 'nvn2_draw_arrays_instanced(1)': 28,
    'nvn2_draw_elements_instanced(0, 0)': 44, 'nvn2_draw_elements_instanced(5, 0)': 48, 'nvn2_draw_elements_instanced(0, 3)': 48,
    'nvn2_state(0)': 40, 'nvn2_state(1)': 12, 'nvn2_state(2)': 20, 'nvn2_state(3)': 80, 'nvn2_state(4)': 24, 'nvn2_state(5)': 8, 'nvn2_state(6)': 0,
    'nvn2_stencil(1)': 4, 'nvn2_stencil(2)': 4, 'nvn2_stencil(3)': 8,
    'nvn2_barrier(0x1)': 24, 'nvn2_barrier(0x40)': 28, 'nvn2_barrier(0x200)': 28, 'nvn2_barrier(0x400)': 24,
    'nvn2_update_uniform(16)': 48, 'nvn2_push_graphics(4)': 12, 'nvn2_push_graphics(64)': 72,
    'NVN2_DRAW_ARRAYS': 16, 'NVN2_DRAW_ELEMENTS': 24, 'NVN2_DRAW_ARRAYS_INDIRECT': 20, 'NVN2_DRAW_ELEMENTS_INDIRECT': 36,
    'NVN2_DRAW_MESH_TASKS': 12, 'NVN2_DRAW_MESH_TASKS_INDIRECT': 16, 'NVN2_VIEWPORT': 36, 'NVN2_SCISSOR': 12,
    'NVN2_DEPTH_RANGE': 28, 'NVN2_DEPTH_CLAMP': 8, 'NVN2_POLYGON_OFFSET': 24, 'NVN2_RASTER_DISCARD': 4, 'NVN2_RENDER_ENABLE': 4,
    'NVN2_RENDER_ENABLE_COND': 16, 'NVN2_BLEND_COLOR': 20, 'NVN2_CLEAR_COLOR': 56, 'NVN2_CLEAR_BUFFER': 72, 'NVN2_COPY_BUFFER': 44,
    'NVN2_REPORT_COUNTER': 32, 'NVN2_RESET_COUNTER': 4,
}

# The Switch driver's size of each call that has one, unchanged for every Switch game.
NVN1 = ('HW_SIZE(68, ', 'HW_SIZE(4 * (16 + (size_t)n), ', 'HW_SIZE(24 * (size_t)n, ', 'HW_SIZE(16 + 4 * (size_t)n, ',
        'HW_SIZE(48, NVN2_DRAW_ELEMENTS)', 'HW_SIZE(44, nvn2_draw_base_vertex(bv))', 'HW_SIZE(40, NVN2_DRAW_ARRAYS_INDIRECT)',
        'HW_SIZE(48, NVN2_DRAW_ELEMENTS_INDIRECT)', 'HW_SIZE(44, nvn2_draw_elements_instanced(bv, bi))')


class DriverSizes(unittest.TestCase):
    def test_the_header_gives_what_the_driver_wrote(self):
        lines = '\n'.join(f'    printf("%zu\\n", (size_t)({call}));' for call in MEASURED)
        with tempfile.TemporaryDirectory() as tmp:
            source, program = Path(tmp) / 'sizes.c', Path(tmp) / 'sizes'
            source.write_text(f'#include <stdio.h>\n#include "nvn2_driver_sizes.h"\nint main(void) {{\n{lines}\n}}\n')
            subprocess.run(['xcrun', 'clang', '-Wall', '-Werror', '-Wno-unused-function', f'-I{NVN}', '-o', program, source], check=True)
            got = subprocess.run([program], check=True, capture_output=True, text=True).stdout.split()
        self.assertEqual(dict(zip(MEASURED, map(int, got))), MEASURED)

    def test_only_a_switch_2_game_counts_them(self):
        text = (NVN / 'hle_nvn.c').read_text()
        self.assertEqual(text.count('#include "nvn2_driver_sizes.h"'), 1)
        self.assertIn('#ifdef GAME_NS2\n#include "nvn2_driver_sizes.h"\n', text)
        self.assertIn('#define HW_SIZE(nvn1, nvn2) (nvn1)\n#define HW2(c, bytes) ((void)0)', text)
        for call in NVN1:
            self.assertIn(call, text)


if __name__ == '__main__':
    unittest.main()
