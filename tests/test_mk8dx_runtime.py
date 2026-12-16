"""Mario Kart 8 Deluxe 4.0.1's Mac menu, Chinese language codes (#2538) and offline Friends calls."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import GAMES, game_define, game_text

GAME = GAMES / 'mk8dx'
RUNTIME = GAME / 'runtime'

# Link the port's actual language selector and override table. No guest or IPC server runs in the probe.
PROBE = r'''
#include "runtime.h"
#include "ipc.h"
#include <stdio.h>
#include <stdlib.h>

void runtime_ipc_register(const char *name, IpcHandler h, IpcOpen o, void (*close)(void *)) {}
const void *ipc_arg(const IpcRequest *r, uint32_t off, uint32_t n) { abort(); }
void *ipc_guest(uint64_t a, uint64_t n) { abort(); }
void ipc_out(IpcResponse *r, const void *p, uint32_t n) { abort(); }
_Noreturn void ipc_unimplemented(const IpcSession *s, const IpcRequest *r) { abort(); }
_Noreturn void runtime_fail(const char *message) { abort(); }

int main(int argc, char **argv) {
    if (argc == 1) {
        uint64_t code = runtime_desired_language();
        printf("%.8s", (char *)&code);
    } else {
        uint32_t (*answer)(void) = runtime_by3_override(argv[1]);
        if (!answer) return 1;
        printf("%u", answer());
    }
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'needs CoreFoundation')
class KartRuntime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.exe = Path(tmp.name) / 'kart'
        subprocess.run(['xcrun', 'clang', *game_define('mk8dx'), '-std=c11', '-O2', '-Wl,-dead_strip',
                        '-I', RUNTIME, '-I', GAME / 'third_party/d2r_gfx/gfx/nvn/include',
                        RUNTIME / 'services.c', RUNTIME / 'system_services.c', '-x', 'c', '-',
                        '-framework', 'CoreFoundation', '-o', cls.exe], input=PROBE, text=True, check=True)

    def test_locale(self):
        env = os.environ.copy()
        env.pop('TOTK_LANG', None)
        for tag, want in [('zh-Hans-CN', 'zh-Hans'), ('zh-Hant', 'zh-Hant'), ('zh-HK', 'zh-Hant'),
                          ('zh-Hans-HK', 'zh-Hans'), ('zh_TW', 'zh-Hant'), ('ja-JP', 'ja'), ('en-US', 'en-US')]:
            with self.subTest(tag=tag):
                env['TOTK_LOCALE'] = tag
                self.assertEqual(subprocess.check_output([self.exe], env=env, text=True), want)

    def test_explicit_language_overrides_locale(self):
        for code, want in [('zh-CN', 'zh-Hans'), ('zh-TW', 'zh-Hant'), ('zh-Hans', 'zh-Hans'),
                           ('zh-Hant', 'zh-Hant'), ('en-US', 'en-US')]:
            with self.subTest(code=code):
                env = dict(os.environ, TOTK_LOCALE='ja-JP', TOTK_LANG=code)
                self.assertEqual(subprocess.check_output([self.exe], env=env, text=True), want)

    def test_friends_offline(self):
        for name in ('12UserPresence6CommitEv', '28DeclareOpenOnlinePlaySessionERKNS_7account3UidE',
                     '29DeclareCloseOnlinePlaySessionERKNS_7account3UidE'):
            with self.subTest(name=name):
                result = subprocess.check_output([self.exe, '_ZN2nn7friends' + name], text=True)
                self.assertEqual(int(result), 121 | (6 << 9))

    def test_settings_menu(self):
        text = game_text(RUNTIME / 'frontend.m')
        self.assertIn('@selector(openSettings:),@",",NSEventModifierFlagCommand,menuTarget', text)
        self.assertRegex(text, r'openSettings:\(id\)\w+\s*\{[^}]*settings_show\(1\)')
