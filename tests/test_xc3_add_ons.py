"""Xenoblade Chronicles 3 reads its add-on content through the app's links.

The app carries each add-on in a signed bundle of its own (games/xc3/build.py step_app, tools/port_app/game_data.py), and
extracted/aoc/<index> is a link to the folder in it. The game's own file code (shared/runtime/fs_host.c, built for this game)
lists, mounts, reads and closes them here by the calls the game makes, once from a folder and once through such a link."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

from test_file_handles import GENERATED, build, compiler, includes, run, runtimes

PROGRAM = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *runtime_fs_host_override(const char *name);
int runtime_aoc_list(int *out, int offset, int count);
_Noreturn void runtime_fail(const char *message) { fprintf(stderr, "FAIL: the game was stopped: %s\n", message); exit(1); }
void dm_guest_write_prepare(void *addr, size_t n) { (void)addr; (void)n; }
int runtime_core_away(void) { return 1; }
void runtime_core_back(int *away) { (void)away; }
void runtime_autoload_save_file_opened(const char *path) { (void)path; }
void runtime_fs_log(const char *what, const char *path) { (void)what; (void)path; }
int runtime_romfs_owns(const char *path) { (void)path; return 0; }
int runtime_romfs_handle(uint64_t h) { (void)h; return 0; }

#define CHECK(ok) do { if (!(ok)) { fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #ok); return 1; } } while (0)
typedef struct { char name[769]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; int64_t size; } Listed;

int main(void) {
    unsigned (*mount)(const char *, int, void *, uint64_t) = runtime_fs_host_override("_ZN2nn2fs17MountAddOnContentEPKciPvm");
    unsigned (*open_file)(uint64_t *, const char *, int) = runtime_fs_host_override("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
    unsigned (*file_size)(int64_t *, uint64_t) = runtime_fs_host_override("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE");
    unsigned (*read_file)(uint64_t *, uint64_t, int64_t, void *, uint64_t) = runtime_fs_host_override("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
    void (*close_file)(uint64_t) = runtime_fs_host_override("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
    unsigned (*open_directory)(uint64_t *, const char *, int) = runtime_fs_host_override("_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci");
    unsigned (*read_directory)(int64_t *, Listed *, uint64_t, int64_t) = runtime_fs_host_override("_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl");
    void (*close_directory)(uint64_t) = runtime_fs_host_override("_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE");
    int packs[8] = {0};
    CHECK(runtime_aoc_list(packs, 0, 8) == 2 && packs[0] == 1 && packs[1] == 4);
    CHECK(mount("aoc2", 2, NULL, 0) != 0);   /* not the player's */
    CHECK(mount("aoc4", 4, NULL, 0) == 0);
    uint64_t handle = 0, got = 0; int64_t size = 0, entries = 0; char text[32] = {0};
    CHECK(open_file(&handle, "aoc4:/movie/dlc.ard", 1) == 0);
    CHECK(file_size(&size, handle) == 0 && size == 11);
    CHECK(read_file(&got, handle, 0, text, sizeof text) == 0 && got == 11 && !strcmp(text, "the archive"));
    close_file(handle);
    CHECK(open_file(&handle, "aoc4:/movie/dlc.ard", 3) != 0);   /* read-only */
    static Listed listed[4];
    CHECK(open_directory(&handle, "aoc4:/", 3) == 0);
    CHECK(read_directory(&entries, listed, handle, 4) == 0 && entries == 1 && !strcmp(listed[0].name, "movie") && !listed[0].type);
    close_directory(handle);
    puts("pass");
    return 0;
}
"""


@unittest.skipUnless(compiler(), 'A C compiler is required')
class ThroughTheLink(unittest.TestCase):
    def test_the_game_reads_its_add_ons_from_a_folder_and_through_the_app_s_link(self):
        game_folder, defines = next((folder, defines) for name, folder, defines in runtimes() if name == 'xc3')
        self.assertIn('-DXC3_GAME_V221', defines)   # the version that has add-ons
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory).resolve()
            (tmp / 'generated').mkdir()
            for header, text in GENERATED.items():
                (tmp / 'generated' / header).write_text(text)
            source = tmp / 'add_ons.c'
            source.write_text(PROGRAM)
            program, problem = build(tmp, 'test', [(source, []), (game_folder / 'runtime/fs_host.c', [])],
                                     [*defines, *includes(game_folder), f'-I{tmp / "generated"}'])
            self.assertTrue(program, problem)
            for linked in (False, True):
                with self.subTest(linked=linked):
                    game = tmp / f'game-{linked}'
                    for index in (1, 4):
                        place = game / f'extracted/aoc/{index}'
                        folder = tmp / f'Helpers/aoc{index}.bundle/Contents/Resources/addon' if linked else place
                        (folder / 'romfs/movie').mkdir(parents=True)
                        (folder / 'romfs/movie/dlc.ard').write_text('the archive')
                        (folder / 'index.json').write_text('{}')
                        if linked:
                            place.parent.mkdir(parents=True, exist_ok=True)
                            place.symlink_to(os.path.relpath(folder, place.parent))
                    profile = tmp / f'profile-{linked}'
                    profile.mkdir()
                    ran = run([program], cwd=game, env={**os.environ, 'TOTK_PROFILE_DIR': str(profile)},
                              stdin=subprocess.DEVNULL, timeout=60)
                    self.assertEqual((ran.returncode, ran.stdout.strip()), (0, 'pass'), ran.stderr[-2000:])


if __name__ == '__main__':
    unittest.main()
