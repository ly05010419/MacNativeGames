"""A start that ends over the player's own files says so on the screen, and the reason names the file (2026-12-22).

One player started Breath of the Wild 20 times in five minutes with a mods folder that no longer matched its manifest
(crash reports 1080-1099), another one Tears of the Kingdom twice (1137, 1138): the app opened and was gone after 0.4 s,
and the reason, "RomFS overlay file missing or wrong size", was only in the log and named no file.
shared/runtime/start_notice.h is the check of every romfs.c now, and shows macOS's own notice after the reason is written.

Built with every game's own romfs.c, as tests/test_image_steady.py does; no notice reaches the screen here (the call is
replaced, and TOTK_SLOT_OWNER is the player's only inside the test program)."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_file_handles as handles   # noqa: E402  (the list of runtimes and the build with stubs)

ROOT = handles.ROOT
SHA4 = '03ac674216f3e15c761ee1a5e255f067953623c8b388b4459e13f978d7c846f4'   # of test_start_notice.c's "1234"
SHA_B = '88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589'   # and of its "abcd"
SOURCES = ('games/*/runtime/*.c', 'shared/runtime/*.c')
# what a romfs.c asks the rest of the runtime for here; weak, as some games' romfs.c has the texture pack itself
STUBS = '''#include <stdint.h>
#define STUB __attribute__((weak))
STUB void runtime_boot_progress(const char *stage, uint64_t done, uint64_t total) { (void)stage; (void)done; (void)total; }
STUB uint64_t runtime_now_ns(void) { return 1000000000ull; }
STUB int runtime_texture_pack_active(void) { return 0; }
STUB uint64_t runtime_output_res_extra_bytes(void) { return 0; }
STUB int runtime_output_res(unsigned *w, unsigned *h) { *w = 1920; *h = 1080; return 0; }
'''


def check(job):
    name, game_folder, defines = job
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        generated, data = folder / 'generated', folder / 'data'
        generated.mkdir()
        data.mkdir()
        for header, text in handles.GENERATED.items():
            (generated / header).write_text(text)
        (folder / 'stubs.c').write_text(STUBS)
        flags = [*defines, *handles.includes(game_folder), f'-I{generated}']
        source = game_folder / 'runtime/romfs.c'
        text = handles.run([handles.compiler(), '-E', *flags, source]).stdout
        prefix = re.search(r'getenv\("(\w+)_ROMFS_PATCHES"\)', text)
        if not prefix:
            return f'{name}: no overlay found in romfs.c'
        line = ''.join(f'{file}\\t4\\t{SHA4}\\t{SHA4}\\n' for file in ('One.bin', 'Two.bin'))
        extra = [f'-DHANDLE_SOURCE="{source}"', f'-DTEST_LINES="{line}"', f'-DTEST_PREFIX="{prefix.group(1)}"', f'-DTEST_SHA4="{SHA4}"',
                 f'-DTEST_LINE_B="One.bin\\t4\\t{SHA_B}\\t{SHA4}\\n"',
                 *(['-DTEST_SHA_VARIABLE=1'] if 'romfs_image_sha256' in text else []),
                 *([] if f'"{prefix.group(1)}_ROMFS_MODS"' in text else ['-DTEST_NO_MODS=1'])]
        exe, problem = handles.build(folder, 'test', [(ROOT / 'tests/test_start_notice.c', extra), (folder / 'stubs.c', [])],
                                     flags, ['-framework', 'CoreFoundation'])
        if not exe:
            return f'{name}: {problem}'
        ran = handles.run([exe, data], timeout=60)
        if ran.returncode or 'pass:' not in ran.stdout:
            return f'{name}: exit {ran.returncode}: {(ran.stdout + ran.stderr)[-2000:]}'
    return ''


@unittest.skipUnless(sys.platform == 'darwin' and handles.compiler(), "needs a Mac's compiler and CoreFoundation")
class StartNotice(unittest.TestCase):
    def test_every_games_mods_folder(self):
        jobs = handles.runtimes()
        self.assertGreater(len(jobs), 30)
        with ThreadPoolExecutor(max_workers=4) as pool:
            problems = [p for p in pool.map(check, jobs) if p]
        self.assertEqual(problems, [], '\n\n'.join(problems))


class Sources(unittest.TestCase):
    def files(self):
        for pattern in SOURCES:
            for path in sorted(ROOT.glob(pattern)):
                if not path.is_symlink():
                    yield path, path.read_text(encoding='utf-8')

    def test_no_overlay_check_of_its_own(self):
        """Every overlay_load checks a file through overlay_file_check, whose reason names it."""
        loads = checks = 0
        for path, text in self.files():
            self.assertFalse('"RomFS overlay file missing or wrong size"' in text, f'{path}: overlay_file_check names the file')
            loads += len(re.findall(r'^static void overlay_load\(', text, re.M))
            checks += text.count('overlay_file_check(')
        self.assertGreaterEqual(loads, 16)
        self.assertEqual(loads, checks)

    def test_the_notice_covers_the_mods_and_ends_with_them(self):
        """start_notice_mods(folder) right before the mods load, start_notice_off() at the end of overlay_init."""
        seen = 0
        for path, text in self.files():
            for init in re.findall(r'^static void overlay_init\(void\) \{\n(.*?)^\}', text, re.M | re.S):
                if '_ROMFS_MODS"' not in init:
                    continue
                seen += 1
                self.assertTrue(re.search(r'start_notice_mods\(mods\);overlay_load\(mods,0(,1)?\);\}', init), path)
                self.assertTrue(init.rstrip().endswith('start_notice_off();'), path)
        self.assertGreaterEqual(seen, 15)


if __name__ == '__main__':
    unittest.main()
