"""A new device cache folder (a new translation chain or context) takes over this device's pipeline archive and collected
list from the last one (user 2026-11-16: "12 做").

The launchers name the cache rt-<chain>[-<context>], so each new chain began with an empty folder: the device's own
pipeline archive (on this Mac 1,001 pipelines in 311 files, 634 MB) and its pso_collected.tsv were left behind and every
pipeline met in play was compiled again. The archive is good across chains (Metal checks each pipeline's functions,
8c09c8e3); the translations stay per folder. This compiles totk_rt_carry_over out of totk_rt_carry.h and runs it on
folders it makes.

2026-12-13 (user: "着色器库编译缓存 管理 如此混乱吗？"): Ocarina of Time's Metal 4 archive (pipelines-mtl4) was not
carried, so its new folder of 11-25 started an empty one, and the archives a folder no longer carries stayed where they
were: no code reads another folder's archive (totk_rt_siblings is for variant indexes), and on this Mac two old Ocarina of
Time folders kept 3.4 GB and 3.7 GB of Metal 4 archives (25,114 and 25,110 keys) beside a current one of 8 MB. Now both
archive folders come along, and a folder's archive older than the one this folder has goes (totk_rt_drop_stale_archives);
one newer stays: another copy of the game wrote it last and reads it at its next start."""
from pathlib import Path
import os
import subprocess
import tempfile
import time
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'

PROGRAM = r'''#import <Foundation/Foundation.h>
%s
int main(int argc, char **argv) { @autoreleasepool {
    for (NSString *from in totk_rt_carry_over(@(argv[1]))) printf("moved %%s\n", from.UTF8String);
    uint64_t bytes = 0;
    for (NSString *gone in totk_rt_drop_stale_archives(@(argv[1]), &bytes)) printf("dropped %%s\n", gone.UTF8String);
    printf("bytes %%llu\n", (unsigned long long)bytes);
    return 0;
} }
'''


SIBLINGS = r'''#import <Foundation/Foundation.h>
%s
int main(int argc, char **argv) { @autoreleasepool {
    for (NSString *p in totk_rt_siblings(@(argv[1]))) printf("%%s\n", p.UTF8String);
    return 0;
} }
'''


class CarryOver(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.cache = self.base / 'shader-cache'
        source = self.base / 'carry.m'
        source.write_text(PROGRAM % (NVN / 'totk_rt_carry.h').read_text())
        self.exe = self.base / 'carry'
        built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-framework', 'Foundation', str(source), '-o', str(self.exe)],
                               capture_output=True, text=True)
        self.assertEqual(built.returncode, 0, built.stderr)

    def tearDown(self):
        self.temp.cleanup()

    def folder(self, name, files=None, collected=None, age=0, m4=None):
        d = self.cache / name
        d.mkdir(parents=True)
        (d / 'old-translation_b.metal').write_text('kept per folder')
        for sub, names in (('pipelines', files), ('pipelines-mtl4', m4)):
            if names is None:
                continue
            (d / sub).mkdir()
            for f in names:
                (d / sub / f).write_text(name)
            os.utime(d / sub, (time.time() - age, time.time() - age))
        if collected is not None:
            (d / 'pso_collected.tsv').write_text(collected)
            os.utime(d / 'pso_collected.tsv', (time.time() - age, time.time() - age))
        return d

    def run_both(self, d):
        """(moved, dropped, bytes dropped)"""
        lines = subprocess.run([str(self.exe), str(d)], capture_output=True, text=True, check=True).stdout.splitlines()
        moved = [l.split(' ', 1)[1] for l in lines if l.startswith('moved ')]
        dropped = [l.split(' ', 1)[1] for l in lines if l.startswith('dropped ')]
        return moved, dropped, int(next(l for l in lines if l.startswith('bytes ')).split()[1])

    def run_carry(self, d):
        return self.run_both(d)[0]

    def test_the_newest_archive_and_list_come_to_the_new_folder(self):
        self.folder('rt-v27-aaa', ['a.metalarchive'], 'R\told\n', age=3000)
        self.folder('rt-v28-bbb', ['b.metalarchive', 'b.keys'], 'R\tnewer\n', age=100)
        new = self.cache / 'rt-v29-ccc'; new.mkdir()
        moved = self.run_carry(new)
        self.assertEqual(len(moved), 2, moved)
        self.assertEqual(sorted(p.name for p in (new / 'pipelines').iterdir()), ['b.keys', 'b.metalarchive'])
        self.assertEqual((new / 'pso_collected.tsv').read_text(), 'R\tnewer\n')
        self.assertFalse((self.cache / 'rt-v28-bbb/pipelines').exists())        # moved, not copied
        self.assertFalse((self.cache / 'rt-v27-aaa/pipelines').exists())        # an older one is never read again: gone
        self.assertTrue((self.cache / 'rt-v27-aaa/old-translation_b.metal').exists())   # translations stay per folder
        self.assertTrue((self.cache / 'rt-v28-bbb/old-translation_b.metal').exists())
        self.assertFalse((new / 'old-translation_b.metal').exists())
        self.assertEqual(self.run_carry(new), [])                                # once only

    def test_the_played_list_comes_too(self):
        """Without it the first start after a new chain made in play what the player had already played (2027-01-01)."""
        old = self.folder('rt-v28-bbb', ['b.metalarchive'], age=100)
        (old / 'pso_played.tsv').write_text('R\tplayed\n')
        new = self.cache / 'rt-v30-ccc'; new.mkdir()
        self.assertEqual([Path(m).name for m in self.run_carry(new)], ['pipelines', 'pso_played.tsv'])
        self.assertEqual((new / 'pso_played.tsv').read_text(), 'R\tplayed\n')

    def test_a_folder_with_its_own_archive_keeps_it(self):
        self.folder('rt-v28-bbb', ['b.metalarchive'], 'R\tnewer\n', age=100)
        new = self.folder('rt-v29-ccc', ['own.metalarchive'])
        moved, dropped, size = self.run_both(new)
        self.assertEqual([Path(m).name for m in moved], ['pso_collected.tsv'])
        self.assertEqual([p.name for p in (new / 'pipelines').iterdir()], ['own.metalarchive'])
        # the older folder's archive is never read: it goes, with its bytes counted
        self.assertEqual(dropped, [str(self.cache / 'rt-v28-bbb/pipelines')])
        self.assertEqual(size, len('rt-v28-bbb'))
        self.assertTrue((self.cache / 'rt-v28-bbb/old-translation_b.metal').exists())

    def test_the_metal4_archive_comes_along_and_old_ones_go(self):
        # 2026-12-13, Ocarina of Time: the new folder of 11-25 began an empty pipelines-mtl4 and two old ones kept 7.1 GB
        self.folder('rt-v28-old-retired-fc53f9da008e-1', m4=['a-2000.mtl4a', 'a-2000.keys'], age=3000)
        self.folder('rt-v28-old', m4=['b-2000.mtl4a', 'b-2000.keys'], age=1000)
        new = self.cache / 'rt-v28-new'; new.mkdir()
        moved, dropped, size = self.run_both(new)
        self.assertEqual([Path(m).parent.name for m in moved], ['rt-v28-old'])
        self.assertEqual(sorted(p.name for p in (new / 'pipelines-mtl4').iterdir()), ['b-2000.keys', 'b-2000.mtl4a'])
        self.assertEqual(dropped, [str(self.cache / 'rt-v28-old-retired-fc53f9da008e-1/pipelines-mtl4')])
        self.assertEqual(size, 2 * len('rt-v28-old-retired-fc53f9da008e-1'))
        self.assertEqual(self.run_both(new), ([], [], 0))                       # once only

    def test_a_newer_archive_of_another_copy_stays(self):
        # another copy of the game played last and wrote its own: it reads it at its next start, so it is not ours
        self.folder('rt-v27-aaa', ['a.metalarchive'], age=0)
        new = self.folder('rt-v29-ccc', ['own.metalarchive'], age=500)
        moved, dropped, size = self.run_both(new)
        self.assertEqual((dropped, size), ([], 0))
        self.assertTrue((self.cache / 'rt-v27-aaa/pipelines/a.metalarchive').exists())
        self.assertEqual([p.name for p in (new / 'pipelines').iterdir()], ['own.metalarchive'])

    def test_a_packaging_cache_takes_nothing(self):
        self.folder('rt-v28-bbb', ['b.metalarchive'], 'R\tx\n', age=100)
        other = self.cache / 'archive'; (other / 'pipelines').mkdir(parents=True)
        self.assertEqual(self.run_both(other), ([], [], 0))
        self.assertTrue((self.cache / 'rt-v28-bbb/pipelines/b.metalarchive').exists())

    def test_the_other_folders_are_listed_newest_first(self):
        # 2026-11-16: a carried list names the variants of the folder it came from; their deps stay in that folder
        for name, age in (('rt-v28-old', 3000), ('rt-v29-ccc-retired-unrecorded-1', 100)):
            d = self.folder(name)
            os.utime(d, (time.time() - age, time.time() - age))
        (self.cache / 'rt-file').write_text('not a folder')
        (self.cache / 'other').mkdir(parents=True)
        new = self.cache / 'rt-v29-ccc'; new.mkdir()
        source = self.base / 'siblings.m'
        source.write_text(SIBLINGS % (NVN / 'totk_rt_carry.h').read_text())
        exe = self.base / 'siblings'
        built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-framework', 'Foundation', str(source), '-o', str(exe)],
                               capture_output=True, text=True)
        self.assertEqual(built.returncode, 0, built.stderr)
        listed = subprocess.run([str(exe), str(new)], capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual([Path(p).name for p in listed], ['rt-v29-ccc-retired-unrecorded-1', 'rt-v28-old'])
        other = subprocess.run([str(exe), str(self.cache / 'other')], capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(other, [])

    def test_the_runtime_calls_it_for_its_folder(self):
        rt = (NVN / 'totk_shader_rt.m').read_text()
        self.assertIn('#include "totk_rt_carry.h"', rt)
        self.assertIn('totk_rt_carry_over(g_dir)', rt)
        self.assertIn('totk_rt_drop_stale_archives(g_dir, ', rt)


if __name__ == '__main__':
    unittest.main()
