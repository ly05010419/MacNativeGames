"""The texture and sampler tables (g_treg, g_sreg and the two beside it) never move.

They were reallocated as a game registered more textures, under g_rmu; code on another thread that read them without the
lock then read the freed block: hdr_capture on 2026-11-06 (that reader got the lock), and the wide screen's UI check in a
player's Breath of the Wild (uw_ui_squeeze, report 506, 2026-12-17: the table's first page was gone). The addresses are
now reserved once (table_reserve); this holds in every copy of the graphics layer. The reserve itself is compiled out of
the real file: it starts zeroed, its last slot can be written, and only touched pages take memory."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
COPIES = [ROOT / p / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m' for p in ('games/totk', 'games/fefw', 'shared')]
TABLES = ('g_treg', 'g_sreg', 'g_sreg_ok', 'g_sview', 'g_srid')


class Tables(unittest.TestCase):
    def test_no_copy_moves_a_table(self):
        for path in COPIES:
            text = path.read_text()
            layers = text.count('static treg_t *g_treg;')
            self.assertGreater(layers, 0, path)
            for table in TABLES:
                self.assertNotRegex(text, rf'\b{table} = (re|m|c)alloc\(', f'{path.relative_to(ROOT)}: {table}')
                self.assertEqual(len(re.findall(rf'\b{table} = table_reserve\(', text)), layers, f'{path.relative_to(ROOT)}: {table}')

    def test_the_reserve(self):
        reserve = re.search(r'static void \*table_reserve\(size_t bytes\) \{.*?\n\}\n', COPIES[0].read_text(), re.S).group(0)
        for path in COPIES:
            self.assertEqual(path.read_text().count(reserve), path.read_text().count('static treg_t *g_treg;'), path)
        source = ('#include <stdio.h>\n#include <stdlib.h>\n#include <sys/mman.h>\n#include <mach/mach.h>\n'
                  '#define MDIE(...) do { fprintf(stderr, __VA_ARGS__); exit(9); } while (0)\n' + reserve + r'''
static unsigned long long used(void) {
    task_vm_info_data_t i; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n); return i.phys_footprint;
}
int main(void) {
    enum { SLOTS = 1 << 20, SLOT = 512 };
    unsigned long long before = used();
    char *t = table_reserve((size_t)SLOTS * SLOT);
    if (t[0] || t[(size_t)SLOTS * SLOT - 1]) return 2;
    t[0] = 1; t[(size_t)SLOTS * SLOT - 1] = 1;
    return used() - before > (4u << 20) ? 3 : 0;
}
''')
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'r.c').write_text(source)
            subprocess.run(['xcrun', 'clang', '-Wall', '-Werror', str(Path(folder) / 'r.c'), '-o', str(Path(folder) / 'r')], check=True)
            self.assertEqual(subprocess.run([str(Path(folder) / 'r')]).returncode, 0)


if __name__ == '__main__':
    unittest.main()
