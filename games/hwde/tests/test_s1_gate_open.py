#!/usr/bin/env python3
"""The negative tests for opening the ABI gate: what must keep it shut, and that the generated
assertions are really in the build. Nothing here needs the cartridge or a host build."""
import json
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

from support import GAME, PinCase

import abi_gate                      # noqa: E402  (support put scripts/ on the path)

HLE_NVN = GAME / 'runtime/gfx/nvn/hle_nvn.c'
GENERATED = 'nvn_abi_assert.h'

def compile_probe(directory, header, struct_size):
    source = directory / 'probe.c'
    source.write_text(f'typedef struct {{ char bytes[{struct_size}]; }} probe_t;\n'
                      f'#include "{header.name}"\n')
    return subprocess.run(['cc', '-fsyntax-only', '-I', str(header.parent), str(source)],
                          capture_output=True, text=True)


class GateOpening(PinCase):
    """The negative tests for opening the ABI gate: what must keep it shut, and that the generated assertions are really in the build."""

    def test_an_unconfirmed_api_keeps_the_gate_shut_even_with_every_size_confirmed(self):
        """The hole this test exists for: sizes alone must not open the gate. The host reports an NVN API
        version and games create no device on a mismatch, so an unread API is as blocking as an unread size."""
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.313', 'status': 'UNCONFIRMED: the host default, not measured'}
        self.write_pins(data)
        assert abi_gate.check() == 1
        out = self.printed()
        assert 'GATE CLOSED' in out
        assert 'the NVN API this game requires' in out

    def test_an_api_declared_unread_without_its_evidence_keeps_it_shut(self):
        """'The game never reads it' is a measurement like any other: without the evidence it is a claim."""
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': None, 'status': 'not_queried', 'justification': None}
        self.write_pins(data)
        assert abi_gate.check() == 1
        assert 'nothing records how that was established' in self.printed()

    def test_a_device_api_in_the_profile_contradicting_not_queried_keeps_it_shut(self):
        """If the profile pins a version while the pins say the game never reads one, one of them is wrong."""
        self.write_pins(self.all_confirmed(self.read_pins()))
        profile = self.tmp / 'game.tsv'
        profile.write_text('title_id\t0100AE00096EA000\ndevice_api\t53.313\n')
        real = abi_gate.profile_keys
        self.patch(abi_gate, "profile_keys", lambda path=None: real(profile))
        assert abi_gate.check() == 1
        assert 'never reads' in self.printed()

    def test_a_type_marked_never_created_still_needs_its_evidence(self):
        data = self.all_confirmed(self.read_pins())
        data['types']['NVNevent'] = {'header_size': 64, 'host_structs': ['ev_t'], 'game_size': None,
                                     'status': 'not_created', 'justification': None}
        self.write_pins(data)
        assert abi_gate.check() == 1
        assert 'nothing records how that was established' in self.printed()

    def test_a_type_marked_never_created_may_not_also_pin_a_size(self):
        data = self.all_confirmed(self.read_pins())
        data['types']['NVNevent'] = {'header_size': 64, 'host_structs': ['ev_t'], 'game_size': 64,
                                     'status': 'not_created', 'justification': 'test fixture'}
        self.write_pins(data)
        assert abi_gate.check() == 1
        assert 'one of the two is wrong' in self.printed()

    def test_the_real_pins_tell_the_gate_what_to_do(self):
        """Not "the gate must be open": whether it opens is the pins' business, and two types are back to
        pending. What must hold is that the gate agrees with them and names what is missing."""
        unsettled = [n for n, pin in self.load('nvn-abi.json')['types'].items()
                     if pin['status'] not in ('confirmed', 'not_created', 'no_host_storage')]
        self.assertEqual(abi_gate.check(), 1 if unsettled else 0)
        out = self.printed()
        if unsettled:
            self.assertIn('GATE CLOSED', out)
            for name in unsettled:
                self.assertIn(name, out, f'the gate does not say {name} is unsettled')
                self.assertIn('not_established', str(self.load('nvn-abi.json')['types'][name].keys()))
        else:
            self.assertIn('GATE OPEN', out)

    def test_a_confirmed_api_without_device_api_in_the_profile_keeps_it_shut(self):
        """Confirming the API on paper is not enough: unless game.tsv sets device_api, the host falls back to
        its own default for SDK 10 and older, which is not this game's value."""
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.999', 'status': 'confirmed'}
        self.write_pins(data)
        assert 'device_api' not in abi_gate.profile_keys()
        assert abi_gate.check() == 1
        assert 'sets no device_api' in self.printed()

    def test_a_device_api_that_disagrees_with_the_confirmed_api_keeps_it_shut(self):
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.313', 'status': 'confirmed'}
        self.write_pins(data)
        profile = self.tmp / 'game.tsv'
        profile.write_text('title_id\t0100AE00096EA000\ndevice_api\t55.15\n')
        real = abi_gate.profile_keys                 # bound before patching, or the lambda calls itself
        assert real(profile)['device_api'] == '55.15'                       # the reader, on a real file
        self.patch(abi_gate, "profile_keys", lambda path=None: real(profile))
        assert abi_gate.check() == 1
        assert 'device_api is 55.15' in self.printed()

    def test_everything_confirmed_and_agreeing_opens_it(self):
        """The positive control: the gate must be able to open, or the negatives above prove nothing."""
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.313', 'status': 'confirmed'}
        self.write_pins(data)
        self.patch(abi_gate, "profile_keys", lambda path=None: {'device_api': '53.313'})
        assert abi_gate.check() == 0
        assert 'GATE OPEN' in self.printed()


    # --------------------------------------------------------- a size needs its justification

    def test_a_confirmed_size_without_a_justification_keeps_the_gate_shut(self):
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.313', 'status': 'confirmed'}
        data['types']['NVNdevice']['justification'] = None
        self.write_pins(data)
        self.patch(abi_gate, "profile_keys", lambda path=None: {'device_api': '53.313'})
        assert abi_gate.check() == 1
        assert 'nothing records what justifies it' in self.printed()

    def test_a_game_size_under_the_headers_is_a_note_and_the_build_carries_the_smaller_number(self):
        """A game whose NVN really is tighter than the host's nvn.h is legitimate: what the host may write is
        the size of its OWN structure, which the generated assertion checks against the game's number. The gate
        says so and keeps going; it is the compile that refuses an overflow, not this comparison."""
        data = self.all_confirmed(self.read_pins())
        data['types']['NVNdevice']['game_size'] = data['types']['NVNdevice']['header_size'] - 0x10
        path = self.write_pins(data)
        assert abi_gate.check() == 0
        out = self.printed()
        assert 'under the header' in out and 'GATE OPEN' in out
        header = self.tmp / 'nvn_abi_assert.h'
        abi_gate.emit_header(header, path)
        assert f'<= {data["types"]["NVNdevice"]["header_size"] - 0x10:#x}, "dev_t_' in header.read_text()


    # --------------------------------------------------------- the assertions are in the build

    def test_hle_nvn_includes_the_generated_header(self):
        text = HLE_NVN.read_text()
        assert f'#include "{GENERATED}"' in text
        position = text.index(f'#include "{GENERATED}"')
        assert position > text.rindex('FITS('), 'the include must come after every FITS pair is in scope'

    def test_a_missing_include_keeps_the_gate_shut(self):
        """If the include is dropped, the generated assertions leave the build and the Python gate must say so
        instead of opening."""
        stripped = self.tmp / 'hle_nvn.c'
        stripped.write_text(HLE_NVN.read_text().replace(f'#include "{GENERATED}"', '// removed by the test'))
        self.patch(abi_gate, "HLE_NVN", stripped)
        data = self.all_confirmed(self.read_pins())
        data['required_api'] = {'value': '53.313', 'status': 'confirmed'}
        self.write_pins(data)
        self.patch(abi_gate, "profile_keys", lambda path=None: {'device_api': '53.313'})
        assert abi_gate.check() == 1
        assert 'does not include' in self.printed()

    def test_the_build_regenerates_the_header_when_it_stages(self):
        """A stale header would assert against sizes that are no longer the confirmed ones."""
        text = (GAME / 'scripts/build_hwde.py').read_text()
        assert '--emit-header' in text
        assert "dm/gfx/nvn/nvn_abi_assert.h" in text


    # --------------------------------------------------------- growing a structure must fail the compile

    @unittest.skipUnless(shutil.which('cc'), 'no C compiler')
    def test_a_structure_over_the_confirmed_size_fails_to_compile(self):
        """The whole point of generating the header: once a size is confirmed, a host structure that outgrows
        the game's object must stop the build, not the review."""
        data = {'required_api': {'value': '53.313', 'status': 'confirmed'},
                'types': {'NVNprobe': {'header_size': 0x40, 'host_structs': ['probe_t'],
                                       'game_size': 0x20, 'status': 'confirmed',
                                       'justification': 'test fixture'}}}
        path = self.write_pins(data)
        header = self.tmp / 'nvn_abi_assert.h'
        abi_gate.emit_header(header, path, pairs=[('probe_t', 'NVNprobe', 'fixture')])
        assert '_Static_assert' in header.read_text()

        fits = compile_probe(self.tmp, header, 0x20)
        assert fits.returncode == 0, f'a structure of exactly the confirmed size must compile:\n{fits.stderr}'

        too_big = compile_probe(self.tmp, header, 0x21)
        assert too_big.returncode != 0, 'a structure over the confirmed size must fail the compile'
        assert 'probe_t' in too_big.stderr

    @unittest.skipUnless(shutil.which('cc'), 'no C compiler')
    def test_an_unconfirmed_type_gets_no_assertion(self):
        """An unconfirmed type must carry no assertion at all: asserting against the host's own header would
        look like a check while proving nothing about this game."""
        data = {'required_api': {'value': '53.313', 'status': 'confirmed'},
                'types': {'NVNprobe': {'header_size': 0x40, 'host_structs': ['probe_t'],
                                       'game_size': None, 'status': 'unknown', 'justification': None}}}
        path = self.write_pins(data)
        header = self.tmp / 'nvn_abi_assert.h'
        abi_gate.emit_header(header, path, pairs=[('probe_t', 'NVNprobe', 'fixture')])
        assert '_Static_assert' not in header.read_text()
        assert 'NVNprobe' in header.read_text()          # named as still unconfirmed
        assert compile_probe(self.tmp, header, 0x400).returncode == 0


    # --------------------------------------------------------- the pins say how to confirm a size

    def test_the_pins_say_no_canary_goes_into_the_games_memory(self):
        data = json.loads((GAME / 'assets/nvn-abi.json').read_text())
        how = data['how_to_confirm']
        assert 'Static analysis' in how and 'this game is never run' in how
        assert 'Never write a canary into a real NVN object' in how
        assert 'synthetic' in how
        assert 'rounding' in how
        for name, entry in data['types'].items():
            assert 'justification' in entry, name

    def test_the_gate_docstring_does_not_promise_a_safe_canary_at_sizeof(self):
        text = (GAME / 'scripts/abi_gate.py').read_text()
        assert 'is then proven to lie inside the object' not in text
        assert 'guard pages or guard words OUTSIDE' in text


if __name__ == '__main__':
    unittest.main()
