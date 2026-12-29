"""The production texture-pack startup choice: default off even with a legacy saved 'on'. No game or GPU."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin', 'Mac runtime source probe')
class TexturePackSettings(unittest.TestCase):
    @classmethod
    def _build_probe(cls, folder, name, defines, source_body):
        source = folder / f'{name}.c'
        source.write_text('''#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "''' + str(ROOT / 'games/totk/runtime/romfs.c') + '''"
static int legacy_reads, path_reads;
int runtime_setting_word(const char *name,char *out,size_t size) {
 if(!strcmp(name,"texture-pack.txt")){legacy_reads++;snprintf(out,size,"on\\n");return 1;}
 if(!strcmp(name,"texture-pack-path.txt")){path_reads++;snprintf(out,size,"/installed-textures\\n");return 1;}
 return 0;
}
_Noreturn void runtime_fail(const char *message){fprintf(stderr,"FAIL: %s\\n",message);exit(2);}
''' + source_body)
        exe = folder / name
        result = subprocess.run(['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                                 '-Wno-deprecated-declarations', *defines,
                                 '-I' + str(ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'),
                                 '-Wl,-dead_strip', '-Wl,-undefined,dynamic_lookup', '-framework', 'CoreFoundation',
                                 str(source), '-o', str(exe)],
                                capture_output=True, text=True, timeout=90)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return exe

    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        folder = Path(cls.temp.name)
        enabled_main = '''int main(int argc,char **argv) {
 (void)argv;
 unsetenv("TOTK_TEXTURE_PACK");unsetenv("TOTK_TEXTURE_PACK_DIR");
 if(argc==1){
  assert(!runtime_texture_pack_choice());assert(!runtime_texture_pack_active());
  assert(!legacy_reads&&!path_reads);
  setenv("TOTK_TEXTURE_PACK","1",1);assert(runtime_texture_pack_choice());
  assert(!runtime_texture_pack_active()); /* this run already chose stock memory and resources */
 }else{
  setenv("TOTK_TEXTURE_PACK","1",1);assert(runtime_texture_pack_active());
  assert(!legacy_reads&&path_reads==1);
  unsetenv("TOTK_TEXTURE_PACK");assert(!runtime_texture_pack_choice());
  assert(runtime_texture_pack_active()); /* explicit choice remains frozen for the run */
 }
 puts("pass: texture pack startup choice");return 0;
}
'''
        disabled_main = '''int main(void) {
 setenv("TOTK_TEXTURE_PACK","1",1);
 assert(!runtime_texture_pack_choice());
 assert(!runtime_texture_pack_active());
 assert(!legacy_reads&&!path_reads);
 puts("pass: texture pack disabled");return 0;
}
'''
        cls.exe = cls._build_probe(folder, 'probe-v143', ['-DTOTK_GAME_V143=1'], enabled_main)
        cls.exe_tk2 = cls._build_probe(folder, 'probe-tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], enabled_main)
        cls.exe_bw2 = cls._build_probe(folder, 'probe-bw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], disabled_main)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def check(self, exe, *args):
        env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
        result = subprocess.run([str(exe), *args], env=env, capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_legacy_on_is_ignored_and_default_stays_off_for_this_run(self):
        self.check(self.exe)

    def test_explicit_opt_in_is_frozen_for_this_run(self):
        self.check(self.exe, 'explicit')

    def test_tk2_legacy_on_is_ignored_and_default_stays_off(self):
        self.check(self.exe_tk2)

    def test_tk2_explicit_opt_in_is_frozen_for_this_run(self):
        self.check(self.exe_tk2, 'explicit')

    def test_other_ns2_games_stay_disabled(self):
        self.check(self.exe_bw2)
