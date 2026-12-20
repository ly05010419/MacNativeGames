"""Every port's runtime_romfs_entry_type finds a folder asked with one trailing '/' (Wwise asks
GetEntryType("rom:/.../GeneratedSoundBanks/Switch/") and loads no bank when it is not found), while a file asked that way
is never reported as a folder. The port's own rom_path and runtime_romfs_entry_type are compiled against a synthetic index of two
names; no game files or keys. Most ports link shared/runtime/romfs.c, so each is read as that game compiles it
(game_build.game_view)."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))

from game_build import game_define, game_view  # noqa: E402

PRELUDE = r'''
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ROMFS_PATH_H"
#define NOT_FOUND 0x202u
#define INVALID 0xe402u
static char mount_name[32] = "rom";
static char rom_mount_names[32][32] = {"rom"};
static _Atomic unsigned rom_mount_count = 1;
static const char *names[] = {"Audio/Banks/Switch/Init.bnk", "UI/layout.bin"};  /* sorted, as the index is */
static const uint64_t file_count = sizeof names / sizeof names[0];
typedef struct { uint64_t name; } Entry;
static Entry entry(uint64_t i) { Entry e = {i}; return e; }
static const char *entry_name(Entry e) { return names[e.name]; }
static uint64_t lower(const char *name) { uint64_t i = 0; while (i < file_count && strcmp(names[i], name) < 0) i++; return i; }
static uint64_t file_index(const char *p) { for (uint64_t i = 0; i < file_count; i++) if (!strcmp(names[i], p)) return i; return UINT64_MAX; }
static int folder_exists(const char *dir) { for (uint64_t i = 0; i < file_count; i++) if (!strncmp(names[i], dir, strlen(dir))) return 1; return 0; }
static void runtime_fs_init(void) {}
int runtime_romfs_owns(const char *path) { return path && !strncmp(path, "rom:", 4); }
'''

# games/totk keeps the mounted names in a table of its own (romfs_mounts.h)
MOUNTS = r'''
#include <pthread.h>
#include "ROMFS_MOUNTS_H"
static RomfsMounts rom_mounts;
static pthread_rwlock_t rom_mounts_lock = PTHREAD_RWLOCK_INITIALIZER;
__attribute__((constructor)) static void mount(void) { romfs_mounts_add(&rom_mounts, "rom"); }
'''

MAIN = r'''
static int check(const char *path, unsigned want_status, int want_type) {
    int type = -1;
    unsigned status = runtime_romfs_entry_type(&type, path);
    if (status != want_status || (!want_status && type != want_type)) {
        fprintf(stderr, "%s: status 0x%x type %d, expected 0x%x type %d\n", path, status, type, want_status, want_type);
        return 1;
    }
    return 0;
}
int main(void) {
    (void)lower; (void)entry; (void)entry_name; (void)file_index; (void)folder_exists; (void)runtime_fs_init;
    int failed = 0;
    failed |= check("rom:/Audio/Banks/Switch", 0, 0);
    failed |= check("rom:/Audio/Banks/Switch/", 0, 0);
    failed |= check("rom:/Audio/", 0, 0);
    failed |= check("rom:/UI/layout.bin", 0, 1);
    {   /* a file asked as a folder is never a folder: not found, or (Dread, which normalizes as Horizon does) the file */
        int type = -1;
        unsigned status = runtime_romfs_entry_type(&type, "rom:/UI/layout.bin/");
        if (!status && type != 1) { fprintf(stderr, "rom:/UI/layout.bin/: reported as a folder\n"); failed = 1; }
    }
    failed |= check("rom:/Absent", NOT_FOUND, 0);
    failed |= check("rom:/Absent/", NOT_FOUND, 0);
    if (!failed) puts("pass: entry type");
    return failed;
}
'''


def function(source, signature):
    """The text of one top-level function: from its signature to the first line that is a lone '}'."""
    match = re.search(r'^' + re.escape(signature) + r'.*?^}\n', source, re.M | re.S)
    return match.group(0) if match else None


def ports():
    return sorted(p for p in ROOT.glob('games/*/runtime/romfs.c')
                  if 'unsigned runtime_romfs_entry_type(' in p.read_text(errors='replace'))


class RomfsEntryTypeFolder(unittest.TestCase):
    def test_every_port_finds_a_folder_asked_with_a_trailing_slash(self):
        compiler = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not compiler:
            self.skipTest('A C compiler is required for the native entry type regression')
        found = ports()
        self.assertGreater(len(found), 20)
        with tempfile.TemporaryDirectory() as directory:
            for romfs in found:
                game = romfs.parent.parent.name
                with self.subTest(game=game):
                    text = game_view(game, romfs)
                    rom_path = function(text, 'static const char *rom_path(const char *path) {')
                    entry_type = function(text, 'unsigned runtime_romfs_entry_type(int *out,const char *path) {')
                    self.assertIsNotNone(rom_path, 'rom_path')
                    self.assertIsNotNone(entry_type, 'runtime_romfs_entry_type')
                    source = Path(directory) / f'{game}.c'
                    mounts = romfs.parent / 'romfs_mounts.h'
                    table = MOUNTS.replace('ROMFS_MOUNTS_H', str(mounts)) if mounts.is_file() else ''
                    source.write_text(PRELUDE.replace('ROMFS_PATH_H', str(romfs.parent / 'romfs_path.h')) + table
                                      + rom_path + entry_type + MAIN)
                    executable = Path(directory) / game
                    build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wno-unused-function',
                                            '-Wno-unused-variable', *game_define(game), str(source), '-o', str(executable)],
                                           capture_output=True, text=True, timeout=60)
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                    result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
