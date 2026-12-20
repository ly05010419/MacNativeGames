"""The host's two nv::*GraphicsMemoryInfo entry points: that the loader picks them, and what they write.

Hyrule Warriors: Definitive Edition's first boot died on a null read inside sdk+0x24a500, the internal helper that
sdk's own nv::GetGraphicsMemoryInfo calls. runtime/gfx_bridge.c now answers both readers. These tests check the three
things that can be checked without the game running:

  * the loader prefers a host override to a module's own definition, so an entry for a symbol sdk defines does fire
    (this is the claim an earlier version of the log got wrong by asserting the call was inlined and unhookable);
  * both symbols have an entry, since main calls them one after the other and answering one alone moves the fault;
  * the implementation writes exactly the 32 bytes of nv::MemoryInfo and nothing outside them -- compiled and run
    here, not read.

The write test compiles runtime/gfx_bridge.c's body for these two hooks out of the file itself, so it cannot drift
from the shipped code without this test changing with it.
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

HERE = Path(__file__).resolve().parents[1]
GET = '_ZN2nv21GetGraphicsMemoryInfoEPNS_10MemoryInfoE'
DUMP = '_ZN2nv22DumpGraphicsMemoryInfoEv'


class TheLoaderPicksTheHost(unittest.TestCase):
    def test_an_override_beats_a_module_definition(self):
        """loader.c consults runtime_override before any module's own definition, so a hook on an exported symbol fires.

        Both symbols are defined in sdk. If the module's definition won, the entries would be dead code and the host
        would have to intercept somewhere else.
        """
        loader = game_text((HERE / 'runtime/loader.c'))
        override = loader.index('p=runtime_override(')
        module_own = loader.index('p=symbol_bind(')   # a module's definition, by rtld's rule (shared/runtime/symbol_bind.h)
        self.assertLess(override, module_own,
                        'runtime_override must be consulted before a module\'s own definition')

    def test_runtime_override_reaches_the_graphics_table(self):
        self.assertIn('runtime_gfx_override(name)', game_text((HERE / 'runtime/services.c')))
        self.assertIn('getsectiondata(&_mh_execute_header,"__DATA","totkgfx"',
                      game_text((HERE / 'runtime/gfx_bridge.c')))

    def test_both_readers_have_an_entry(self):
        """main calls them at +0x2abf3c and +0x2abf40; answering one alone moves the fault to the other."""
        bridge = game_text((HERE / 'runtime/gfx_bridge.c'))
        for mangled in (GET, DUMP):
            self.assertIn(f'static const GfxEntry', bridge)
            self.assertRegex(bridge, r'GfxEntry \w+=\{"' + re.escape(mangled) + r'",')

    def test_the_zeros_are_stated_as_unavailable_not_as_device_memory(self):
        """The audit's condition on keeping a 32-byte zero answer: it must say the figures are not available."""
        bridge = game_text((HERE / 'runtime/gfx_bridge.c'))
        why = re.search(r'GfxEntry \w+=\{"' + re.escape(GET) + r'",\w+,"([^"]*)"', bridge)
        self.assertIsNotNone(why, 'the Get entry must carry a reason')
        self.assertIn('unavailable', why.group(1))
        self.assertNotIn('device memory"', why.group(1))


class WhatItWrites(unittest.TestCase):
    """Compile the hook out of the shipped file and run it against a guarded buffer."""

    @classmethod
    def setUpClass(cls):
        body = game_text((HERE / 'runtime/gfx_bridge.c'))
        match = re.search(r'#define NV_MEMINFO_FIELDS.*?^static void graphics_memory_info\(void \*out\)\{.*?^\}',
                          body, re.S | re.M)
        if not match:
            raise unittest.SkipTest('graphics_memory_info is no longer shaped as this test extracts it')
        cls.source = match.group(0)

    def run_hook(self):
        """Call the hook on a 32-byte buffer inside a 96-byte canary field; return the bytes and the canaries."""
        program = ('#include <stdint.h>\n#include <stdio.h>\n#include <string.h>\n' + self.source + r'''
int main(void){
 unsigned char field[96];memset(field,0xA5,sizeof field);
 graphics_memory_info(field+32);
 for(int i=0;i<96;i++)printf("%02x",field[i]);
 putchar('\n');
 graphics_memory_info(NULL);          /* must not fault */
 puts("null ok");
 return 0;}
''')
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / 'hook.c', Path(d) / 'hook'
            src.write_text(program)
            made = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address',
                                   '-o', str(exe), str(src)], capture_output=True, text=True)
            if made.returncode:
                self.fail(f'the extracted hook does not compile clean:\n{made.stderr}')
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(0, run.returncode, run.stderr)
        out = run.stdout.split()
        return out[0], out[-2:]

    def test_it_writes_exactly_the_32_bytes_of_nv_memoryinfo(self):
        field, tail = self.run_hook()
        before, buffer, after = field[:64], field[64:128], field[128:]
        self.assertEqual('a5' * 32, before, 'it wrote before the buffer')
        self.assertEqual('a5' * 32, after, 'it wrote past the 32 bytes of nv::MemoryInfo')
        self.assertEqual('00' * 32, buffer, 'all four fields must be reported as zero')
        self.assertEqual(['null', 'ok'], tail, 'a null buffer must be refused, not faulted on')

    def test_the_four_fields_fit_an_int32(self):
        """The SDK sign-extends each field from an int32 (sdk+0x246304..0x246320), so whatever is reported must fit."""
        _, buffer, _ = (lambda f: (f[:64], f[64:128], f[128:]))(self.run_hook()[0])
        for n in range(4):
            value = int.from_bytes(bytes.fromhex(buffer[n * 16:(n + 1) * 16]), 'little', signed=True)
            self.assertGreaterEqual(value, -(1 << 31))
            self.assertLess(value, 1 << 31)


class TheSharedToken(unittest.TestCase):
    """The audit's point on the four shared lines: check the token selects the implementation, not just that it links."""

    def test_game_hwdex_selects_the_offline_services(self):
        source = game_text((HERE.parents[1] / 'shared/runtime/offline_host.c'))
        gate = next(line for line in source.splitlines() if line.startswith('#if defined(GAME_NS2)'))
        self.assertIn('defined(GAME_HWDEX)', gate)
        body = source[source.index(gate):]
        self.assertIn('runtime_offline_override', body,
                      'the gated region must be the one that defines runtime_offline_override')
        self.assertIn('#define GAME_HWDEX 1', game_text((HERE / 'runtime/game_version.h')))

    def test_game_hwdex_registers_the_result_returning_open_preselected_user(self):
        """The account fix: the token must select the variant this SDK's own code returns, not leave the call unanswered.

        SDK 3.5.1's nn::account::OpenPreselectedUser returns a Result in w0 (sdk+0xabed8), so the Result-returning
        host variant is the one that may be registered. Before this, nothing answered the call, sdk's own ran, and it
        aborted on a preselected Uid its account-state block never gets on this host.
        """
        source = (HERE.parents[1] / 'shared/runtime/account.c').read_text()   # the shared file's own gates
        gate = source[source.index('#if defined(GAME_HWDEX)'):]
        entry = gate[:gate.index('#endif')]
        self.assertIn('_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE', entry)
        self.assertIn('open_preselected_result', entry)
        self.assertNotIn(',open_preselected}', entry, 'the aborting void variant would be the wrong convention')
        declared = source[:source.index('static uint32_t open_preselected_result')]
        self.assertIn('defined(GAME_HWDEX)', declared.rsplit('#if', 1)[-1],
                      'the Result-returning variant must be compiled in for this game')

    def test_the_built_host_really_defines_it(self):
        """Not that it links: that the symbol is in the binary this port builds."""
        exe = Path.home() / 'MacNativeGames-work/hwdex/build/hwdex-native'
        if not exe.exists():
            raise unittest.SkipTest('the host is not built here (make runtime)')
        names = subprocess.run(['xcrun', 'nm', '-j', str(exe)], capture_output=True, text=True, check=True).stdout
        self.assertIn('_runtime_offline_override', names.split())


if __name__ == '__main__':
    unittest.main()
