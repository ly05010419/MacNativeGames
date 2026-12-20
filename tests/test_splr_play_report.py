"""Splatoon uses SDK 21's nested play reports even on an offline console."""
import pathlib
import subprocess
import sys
import tempfile
import unittest

RUNTIME = pathlib.Path(__file__).resolve().parents[1] / 'games/totk/runtime'
PROBE = r'''
#include "runtime.h"
#include <assert.h>
#include <stdlib.h>

void *runtime_symbol(const char *name) { (void)name; return NULL; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_core_away(void) { return 0; }
void runtime_core_back(int *away) {}
void hle_bind_system_event(void *event, int autoclear) {}
void hle_signal_system_event(void *event) {}
_Noreturn void runtime_fail(const char *message) { abort(); }

int main(void) {
    const char *local[] = {
        "_ZN2nn5prepo10PlayReportC1Ev", "_ZN2nn5prepo10PlayReport9SetBufferEPvm",
        "_ZN2nn5prepo10PlayReport3AddEPKcRKNS0_5ArrayE", "_ZN2nn5prepo5ArrayC1Ev",
        "_ZN2nn5prepo5Array9SetBufferEPvm", "_ZN2nn5prepo10PlayReportD1Ev"
    };
    for (size_t i = 0; i < sizeof local / sizeof *local; ++i) {
#ifdef GAME_SPLR
        assert(!runtime_offline_override(local[i]));
#else
        assert(runtime_offline_override(local[i]));
#endif
    }
    assert(!runtime_offline_override("_ZN2nn5prepo10PlayReport3AddEPKcRKNS0_6StructE"));
    assert(runtime_applet_override("_ZN2nn5prepo10PlayReport4SaveEv"));
    assert(runtime_applet_override("_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE"));
    assert(runtime_applet_override("_ZN2nn5prepo28RequestImmediateTransmissionEv"));
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'uses macOS host APIs')
class SplatoonPlayReport(unittest.TestCase):
    def test_encoding_and_transmission(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / 'probe'
            for game in ('GAME_SPLR', 'GAME_DKB'):
                with self.subTest(game=game):
                    subprocess.run([
                        'xcrun', 'clang', '-std=c11', '-DGAME_NS2=1', '-D' + game,
                        '-I' + str(RUNTIME), str(RUNTIME / 'offline_host.c'),
                        str(RUNTIME / 'applet_host.c'), '-x', 'c', '-', '-o', str(exe),
                    ], input=PROBE, text=True, check=True)
                    subprocess.run([str(exe)], check=True, timeout=10)
