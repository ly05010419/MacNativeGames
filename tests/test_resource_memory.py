"""The resource memory of Tears of the Kingdom 1.4.3 with mods (games/totk/runtime/resource_memory.h): a big mod used up the
1,076 MiB the game has for loaded resources, and the game answered with a blood moon every two minutes. The constant in the
code and the application pool grow together; one without the other takes the memory from the game's main heap."""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT/'games/totk/runtime'


class ResourceMemory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.program = Path(cls.folder.name)/'resource_memory'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(RUNTIME), '-o', str(cls.program),
                        str(ROOT/'tests/test_resource_memory.c')], check=True)
        cls.mods = Path(cls.folder.name)/'mods'
        cls.mods.mkdir()
        (cls.mods/'manifest.tsv').write_text('')
        cls.empty = Path(cls.folder.name)/'empty'
        cls.empty.mkdir()

    def run_with(self, **env):
        clean = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
        out = subprocess.run([str(self.program)], env={**clean, **{k: str(v) for k, v in env.items()}},
                             capture_output=True, text=True, check=True).stdout.split()
        return int(out[0]), int(out[1], 16), int(out[2], 16)

    def constant(self, word, rd=2):
        """What `mov w<rd>, #imm16, lsl #16` loads."""
        self.assertEqual(word & 0xffe0001f, 0x52a00000 | rd, f'{word:08x} is another instruction')
        return (word >> 5 & 0xffff) << 16

    def test_the_games_own_size_without_mods(self):
        for env in ({}, {'TOTK_ROMFS_MODS': ''}, {'TOTK_ROMFS_MODS': 0}, {'TOTK_ROMFS_MODS': self.empty}):
            extra, word, tk2 = self.run_with(**env)
            self.assertEqual((extra, self.constant(word, 2), self.constant(tk2, 4)), (0, 0x43400000, 0x43400000), env)

    def test_more_with_mods(self):
        extra, word, tk2 = self.run_with(TOTK_ROMFS_MODS=self.mods)
        self.assertEqual(extra, 1024)
        self.assertEqual(self.constant(word, 2), 0x43400000 + (1024 << 20))
        self.assertEqual(self.constant(tk2, 4), 0x43400000 + (1024 << 20))

    def test_not_in_the_ios_export_nor_with_a_pool_of_the_players(self):
        for name in ('TOTK_EXPORT_IOS', 'TOTK_APP_POOL'):
            self.assertEqual(self.run_with(TOTK_ROMFS_MODS=self.mods, TOTK_RESOURCE_EXTRA_MB=128, **{name: '1'})[0], 0, name)

    def test_the_switch(self):
        for asked, given in ((0, 0), (128, 128), (129, 128), (-5, 0), (99999, 3008)):
            extra, word, tk2 = self.run_with(TOTK_ROMFS_MODS=self.mods, TOTK_RESOURCE_EXTRA_MB=asked)
            want = 0x43400000 + (given << 20)
            self.assertEqual((extra, self.constant(word, 2), self.constant(tk2, 4)), (given, want, want))

    def test_the_constant_and_the_pool_grow_together(self):
        patches, tk2_patches, services = (
            (RUNTIME/'game_patches_v143.c').read_text(),
            (RUNTIME/'tk2_patches.h').read_text(),
            (RUNTIME/'services.c').read_text(),
        )
        body = patches[patches.index('void runtime_game_patches('):]
        self.assertIn('patch_resource_memory(m);', body[:body.index('\n}')])
        self.assertRegex(patches, r'\{\s*0xca5a08\s*,\s*0x52a86802')
        tk2_body = tk2_patches[tk2_patches.index('static void tk2_patches('):]
        self.assertIn('patch_resource_memory(m);', tk2_body[:tk2_body.index('\n}')])
        self.assertRegex(tk2_patches, r'\{\s*0xca7140\s*,\s*RESOURCE_MEMORY_ORIGINAL_TK2')
        self.assertRegex(tk2_patches, r'\{\s*0xca714c\s*,\s*0x94000033')
        self.assertRegex(tk2_patches, r'\{\s*0xca724c\s*,\s*0xaa0403f3')
        pool = re.search(r'static uint64_t app_pool\(void\)\{.*?return v;\}', services, re.S)[0]
        self.assertIn('RESOURCE_EXTRA', pool)
        self.assertRegex(
            services,
            r'#if defined\(TOTK_GAME_V143\) \|\| defined\(GAME_TOTK2\)[^\n]*\n#include "resource_memory\.h"[^\n]*\n#define RESOURCE_EXTRA resource_memory_extra\(\)',
        )


if __name__ == '__main__':
    unittest.main()
