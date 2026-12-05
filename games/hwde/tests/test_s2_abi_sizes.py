#!/usr/bin/env python3
"""S2: the sizes that opened the gate. The compile tests need no cartridge; the ones that read the game
need the decompressed main image, so they are skipped unless HWDE_MAIN points at it:

    runtime/tools/nso.py <extract>/ExeFS/main /tmp/main.bin
    HWDE_MAIN=/tmp/main.bin pytest games/hwde/tests/test_s2_abi_sizes.py
"""
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from support import GAME, Case

NVN = GAME / 'runtime/gfx/nvn'
PINS = json.loads((GAME / 'assets/nvn-abi.json').read_text())
MAIN = os.environ.get('HWDE_MAIN')
HAVE_CAPSTONE = importlib.util.find_spec('capstone') is not None
needs_main = unittest.skipUnless(
    MAIN and Path(MAIN).is_file() and HAVE_CAPSTONE,
    'needs HWDE_MAIN pointing at the decompressed main image, and capstone '
    '(games/totk/requirements.txt) in this interpreter')
needs_cc = unittest.skipUnless(shutil.which('cc'), 'no C compiler')


def assertion_tu(directory, header_text):
    """The same translation unit the build makes: nvn_obj.h, the two structures hle_nvn.c declares
    itself, then the generated assertions — which is where a host structure too big for the game's
    object has to fail, since that is the only place both are in scope."""
    extra = [line.split('FITS')[0].rstrip()
             for line in (NVN / 'hle_nvn.c').read_text().splitlines() if 'FITS(buf' in line]
    assert len(extra) == 2, 'hle_nvn.c no longer declares buf_builder_t and buf_t'
    (directory / 'nvn_abi_assert.h').write_text(header_text)
    source = directory / 'check.c'
    source.write_text('#include "nvn_obj.h"\n' + '\n'.join(extra) +
                      '\n#include "nvn_abi_assert.h"\n')
    return subprocess.run(['cc', '-fsyntax-only', '-I', str(NVN), '-I', str(NVN / 'include'), str(source)],
                          capture_output=True, text=True)


# ---------------------------------------------------------------- the sizes hold, and they bite


def host_sizes(tmp_path):
    """{host structure: sizeof}, compiled from the host's own headers. This is the number that actually
    matters: what the host writes into the game's object is the size of ITS structure, not the reserved
    size in its nvn.h, and the pins have to cover it."""
    extra = [line.split('FITS')[0].rstrip()
             for line in (NVN / 'hle_nvn.c').read_text().splitlines() if 'FITS(buf' in line]
    pairs = sorted({(h, n) for n, p in PINS['types'].items() for h in p['host_structs']})
    source = tmp_path / 'sizes.c'
    source.write_text('#include <stdio.h>\n#include "nvn_obj.h"\n' + '\n'.join(extra) + '\nint main(void){\n'
                      + ''.join(f'  printf("{h} %zu\\n", sizeof({h}));\n' for h, _ in pairs)
                      + '  return 0;}\n')
    binary = tmp_path / 'sizes'
    build = subprocess.run(['cc', '-I', str(NVN), '-I', str(NVN / 'include'), '-o', str(binary),
                            str(source)], capture_output=True, text=True)
    assert build.returncode == 0, build.stderr
    out = subprocess.run([str(binary)], capture_output=True, text=True).stdout
    return {line.split()[0]: int(line.split()[1]) for line in out.splitlines()}



class AbiSizes(Case):
    """S2: the sizes that the gate asks for. The compile tests need no cartridge; the ones that read the game need HWDE_MAIN pointing at the decompressed main image."""

    @needs_cc
    def test_the_generated_assertions_hold_against_the_real_host_structures(self):
        """Every host structure fits the size this game reserves. This is the check the gate delegates to the
        compiler: the Python side only ensures the header is generated and included."""
        result = assertion_tu(self.tmp, (NVN / 'nvn_abi_assert.h').read_text())
        assert result.returncode == 0, result.stderr

    @needs_cc
    def test_every_pinned_size_covers_the_host_structure_that_goes_into_it(self):
        sizes = host_sizes(self.tmp)
        short = []
        for name, pin in PINS['types'].items():
            if pin['status'] != 'confirmed':
                continue
            for host in pin['host_structs']:
                if sizes[host] > pin['game_size']:
                    short.append(f'{host} is {sizes[host]:#x}, {name} reserves {pin["game_size"]:#x}')
        assert not short, short

    @needs_cc
    def test_a_size_under_the_host_structure_fails_the_compile(self):
        """The assertions are not decoration: put the game's size one byte under the host structure that is
        written there and the build stops. Includes the types with no slack at all."""
        sizes = host_sizes(self.tmp)
        text = (NVN / 'nvn_abi_assert.h').read_text()
        for nvn_type in ('NVNtexture', 'NVNwindow', 'NVNqueueBuilder', 'NVNblendState',
                         'NVNdepthStencilState', 'NVNvertexAttribState'):
            with self.subTest(nvn_type=nvn_type):
                pin = PINS['types'][nvn_type]
                self.assertEqual(pin['status'], 'confirmed', nvn_type)
                host = pin['host_structs'][0]
                size = sizes[host]
                line = f'<= {pin["game_size"]:#x}, "{host}'
                assert line in text, f'{nvn_type}: the header does not assert against {host}'
                result = assertion_tu(self.tmp, text.replace(line, f'<= {size - 1:#x}, "{host}'))
                assert result.returncode != 0, f'{nvn_type}: {host} at {size:#x} fitted in {size - 1:#x}'
                assert host in result.stderr


    # ---------------------------------------------------------------- the pins match what the game says

    @needs_main
    def test_the_game_never_reads_the_nvn_api_version(self):
        """The pins say not_queried; this re-reads it out of main rather than trusting the note."""
        result = subprocess.run([sys.executable, str(GAME / 'scripts/abi_report.py'), MAIN, '--api'],
                                capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr
        assert 'item 0 (NVN API major) read: False' in result.stdout
        assert 'item 1 (NVN API minor) read: False' in result.stdout
        assert 'unresolved items: none' in result.stdout
        assert 'pointer copies to memory: none' in result.stdout

    @needs_main
    def test_no_object_the_game_creates_has_less_room_than_the_pins_claim(self):
        """The regression guard on the numbers: the tool walks every creation site again and the report fails
        if any instance it can bound leaves less room than the pinned size."""
        result = subprocess.run([sys.executable, str(GAME / 'scripts/abi_report.py'), MAIN, '--rooms'],
                                capture_output=True, text=True)
        assert result.returncode == 0, result.stdout + result.stderr
        assert 'UNDER THE PINNED SIZE' not in result.stdout
        assert 'types whose pinned size is larger' not in result.stdout

    @needs_main
    def test_the_event_entry_points_are_not_in_the_loaders_name_list(self):
        """Why NVNevent and NVNeventBuilder are marked not_created: the game cannot reach them at all."""
        import nvn_slots
        import abi_report
        image = Path(MAIN).read_bytes()
        slots, _ = nvn_slots.walk(image, abi_report.LOADER, abi_report.TEXT_END)
        assert len(slots) == 461, len(slots)
        event = [n for n in slots if n.startswith(('nvnEvent', 'nvnEventBuilder'))]
        assert not event, f'the loader does fetch event entry points: {event}'
        hooked = set(re.findall(r'\bnvnEvent\w+', (NVN / 'hle_nvn.c').read_text()))
        assert hooked, 'the host no longer implements the event entry points, so the pin needs rewording'
        # Stronger than "not fetched": the names are not in the image, so there is nothing to resolve.
        strings = set(re.findall(rb'nvn[A-Za-z0-9_]{3,60}', image))
        assert not [s for s in strings if s.startswith(b'nvnEvent')], 'main does carry event name strings'
        # And the loader's list is every NVN name there is: those 461 plus nvnBootstrapLoader itself.
        assert {s.decode() for s in strings} == set(slots) | {'nvnBootstrapLoader'}


    # ---------------------------------------------------------------- the report stays honest

    def test_the_report_explains_why_each_kind_of_measurement_is_sound(self):
        doc = (GAME / 'scripts/abi_report.py').read_text().split('"""')[1]
        assert 'Static analysis only' in doc
        assert 'the stride IS the type' in doc
        assert 'can only under-state' in doc
        assert 'scope is part of the result' in doc

    def test_measurements_are_tied_to_the_build_they_were_read_from(self):
        assert PINS['measured_against'].startswith('main 815a2c19d176789688ff33ea875c26c5')


    # ---------------------------------------------------------------- an open gate is not permission to boot

    def test_the_first_boot_was_lifted_by_the_owner_and_not_by_the_gate(self):
        """The gate answers one question — can the host overflow this game's NVN objects — and S2 answered it.
        That was never a go-ahead to boot, and it never became one: the boot was authorised on 2026-11-29 by
        the owner, in words, after the build. This test is what keeps those two apart, by insisting the
        record names who and when and keeps the reason it was held for."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import build_hwde
        run = json.loads((GAME / 'assets/first-boot.json').read_text())['run']
        assert run['authorised'] is True and not build_hwde.first_boot_hold()
        for key in ('authorised_by', 'authorised_on', 'authorised_for'):
            assert run.get(key), f'a lifted boot has to record {key}'
        assert 'SDK 3.5.1' in run['why'], 'the reason it was held must survive the lifting, not be deleted'
        assert 'Held until then' in run['why'], 'the record must say it WAS held, not read as never held'

    def test_each_entry_point_checks_its_own_lock(self):
        """One lock each since 2026-11-29, and each script has to read the one that matches what it does:
        build_hwde.py produces a host and starts nothing, run_hwde.py starts the game. Before that both
        read the boot's lock, so there was no way to get a readable build out of this port without
        authorising the boot too."""
        for name, reader, says in (('build_hwde.py', 'build_hold()', 'building is held'),
                                   ('run_hwde.py', 'first_boot_hold()', 'the first boot is held')):
            text = (GAME / 'scripts' / name).read_text()
            assert reader in text, f'{name} does not check {reader}'
            assert says in text, f'{name} does not say "{says}" when it refuses'
        assert 'first_boot_hold()' not in (GAME / 'scripts/build_hwde.py').read_text().split('def main')[-1], \
            'building must not be gated on the boot\'s lock any more'

    def test_the_bounded_run_records_its_own_shutdown(self):
        """The report can only read what the run wrote. A run stopped at --seconds exits at -SIGTERM, the
        same as one killed from outside, so run_hwde.py has to put the deadline in run.json -- and must
        not leave the report to infer it from elapsed >= limit, which reads a crash in the final second
        as a clean stop and a slow start as a death."""
        text = (GAME / 'scripts/run_hwde.py').read_text()
        assert 'timed_out=stopped is not None' in text and 'stopped_by=stopped' in text, \
            'run_hwde.py must record that the deadline expired, not leave it to be guessed'
        for how in ("stopped='terminate'", "stopped='kill'"):
            assert how in text, f'run_hwde.py does not record {how}'
        report = (GAME / 'scripts/boot_report.py').read_text()
        assert "run.get('timed_out')" in report, 'the report must read the recorded deadline'
        assert 'limit - 0.5' not in report, 'the elapsed-time guess must be gone, not kept as a fallback'

    def test_the_two_locks_are_separate_and_were_lifted_one_at_a_time(self):
        """Lifting one must not lift the other, measured both ways on fixtures, not asserted. And this is
        the record of how the tree got here: on 2026-11-29 the owner authorised BUILDING, the boot's lock
        did not move with it, the build ran, and only then was the boot authorised on its own. That gap is
        the entire reason for having split them, and each lifting carries who and when."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import build_hwde
        assert not build_hwde.build_hold() and not build_hwde.first_boot_hold(), (
            'both were authorised by the owner; if either is held again, this test records which')
        hold = json.loads((GAME / 'assets/first-boot.json').read_text())
        for which in ('build', 'run'):
            for key in ('authorised_by', 'authorised_on'):
                assert hold[which].get(key), f"{which}: a lifted lock has to record {key}, by the file's own rule"
        for lifted, other in (('build', 'run'), ('run', 'build')):
            where = self.tmp / f'only-{lifted}'
            (where / 'assets').mkdir(parents=True)
            (where / 'assets/first-boot.json').write_text(json.dumps({
                lifted: {'authorised': True, 'why': ''},
                other: {'authorised': False, 'why': f'{other} is still held: test fixture'}}))
            self.patch(build_hwde, 'GAME', where)
            reader = {'build': build_hwde.build_hold, 'run': build_hwde.first_boot_hold}
            assert reader[lifted]() == '', f'lifting {lifted} did not lift it'
            assert reader[other]() == f'{other} is still held: test fixture', \
                f'lifting {lifted} lifted {other} as well'

    def test_lifting_the_hold_is_what_the_entry_points_read(self):
        """A positive control: with the hold lifted the check passes, so the refusal is the file's doing and
        not something else failing first."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import build_hwde
        lifted = self.tmp / 'hwde'
        (lifted / 'assets').mkdir(parents=True)
        (lifted / 'assets/first-boot.json').write_text(json.dumps({'authorised': True, 'why': 'test fixture'}))
        self.patch(build_hwde, "GAME", lifted)
        assert build_hwde.first_boot_hold() == '', 'a flat authorisation is read as the lock asked for'

    def test_the_readiness_check_starts_nothing_and_lifts_nothing(self):
        """scripts/boot_report.py --check exists so the first boot is not spent discovering a missing
        path. Two things it must never do: start the host, and treat "every input is in place" as
        permission. Driven on a work folder built out of empty files, so the answer comes from the paths
        and not from a real build."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import boot_report as report
        empty = self.tmp / 'nothing'
        empty.mkdir()
        code = report.check(empty)
        said = self.printed()
        assert code == 1, 'an empty work folder was called ready'
        assert 'MISSING  the built host' in said, said
        assert 'nothing was started' in said
        work = self.tmp / 'work'
        for rel in ('build/tools/dmhost', 'build/shader/cache/x.msl', 'build/font/f.ttf',
                    'build/patched_v65536/main', 'build/extract/v65536/RomFS/a', 'build/extract/v65536/ExeFS/main',
                    f'source/dm/games/{__import__("build_hwde").TITLE}/game.tsv'):
            (work / rel).parent.mkdir(parents=True, exist_ok=True)
            (work / rel).write_bytes(b'')
        before = self.printed()
        assert report.check(work) == 0, self.printed()[len(before):]
        said = self.printed()[len(before):]
        assert 'every input is in place' in said, said
        # Reads the tree's own locks, so this line follows them: both until 2026-11-29, the boot's alone
        # since the owner authorised building. What it must never do is stop naming the one still held.
        assert 'every input is in place' in said and 'Still held' not in said, said
        assert 'nothing was started' in said

    def test_the_report_names_the_ending_and_the_imports_this_host_lacks(self):
        """What the owner reads after the one boot they watch. Three endings and the host's own three
        vocabularies, out of a log written here: a 60-second run's log is not read line by line, and the
        answer this port is waiting for -- which imports the game calls that the donor's host does not
        implement -- is one line per symbol in the middle of it."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import boot_report as report
        def session(name, run, log):
            where = self.tmp / name
            where.mkdir()
            (where / 'run.json').write_text(json.dumps(run))
            (where / 'host.log').write_text(log)
            return where
        log = ('[dm] audio #0 OpenAudioOut (default)\n'
               '[dm] UNIMPL _ZN2nn2fs20MountSaveDataForDebugEv (x0=0x1 x1=0x0 x2=0x0)\n'
               '[dm] UNIMPL _ZN2nn2fs20MountSaveDataForDebugEv (x0=0x2 x1=0x0 x2=0x0)\n'
               '[dm] UNIMPL _ZN2nn3oe17GetPerformanceModeEv (x0=0x0 x1=0x0 x2=0x0)\n'
               '[dm] [RED] watchdog: no progress since second 12, stuck at tick 3 / stage boot\n'
               '[dm] FATAL AudioOut 0x10 was not created by the host\n')
        where = session('aborted', dict(exit=-6, elapsed=12.5, duration_limit=60,
                                       host_sha256='ab' * 32, source_revision='c' * 40), log)
        before = self.printed()
        assert report.read(where) == 1
        said = self.printed()[len(before):]
        assert 'killed by SIGABRT' in said and 'die(), the host gave up' in said, said
        assert 'AudioOut 0x10 was not created by the host' in said
        assert 'imports the game called that this host does not implement: 2' in said, said
        assert '_ZN2nn2fs20MountSaveDataForDebugEv' in said and '_ZN2nn3oe17GetPerformanceModeEv' in said
        assert 'watchdog: no progress' in said
        assert 'ran 12.5 s of the 60 s allowed, 6 log lines' in said, said

        # A bounded run we stop ourselves exits at -SIGTERM, exactly like one killed from outside. The
        # difference is a fact only run_hwde.py holds, so it records it and this reads it. Until
        # 2026-11-29 the report said 'killed by SIGTERM' here -- and the assertion below said that was
        # right -- which turns the ordinary good outcome, it ran the whole minute, into a death.
        where = session('timed-out', dict(exit=-15, elapsed=60.1, duration_limit=60,
                                          timed_out=True, stopped_by='terminate'), '[dm] still alive\n')
        before = self.printed()
        assert report.read(where) == 1
        said = self.printed()[len(before):]
        assert 'reached the 60 s limit and we shut it down' in said, said
        assert 'did not fall over by itself' in said and 'killed by' not in said, said

        where = session('ignored-sigterm', dict(exit=-9, elapsed=65.2, duration_limit=60,
                                                timed_out=True, stopped_by='kill'), '[dm] stuck\n')
        before = self.printed()
        report.read(where)
        assert 'ignored SIGTERM, so SIGKILL' in self.printed()[len(before):]

        # A SUBSYSTEM PUTS ITS OWN TAG BETWEEN '[dm] ' AND THE KEYWORD. nvn_mtl.m's MLOG writes
        # '[dm] [nvn-mtl] ', MDIE writes '[dm] [nvn-mtl] FATAL ', and the nvn / aoc-timing / mem layers
        # carry their tag in the LOG format string. The patterns used to demand the keyword immediately
        # after '[dm] ', so all of that was invisible: boot-3-audren-lock's six '[dm] [nvn-mtl] [RED]
        # shader ... is not in the shader map' lines came back as '[RED] lines: 0', which reads as a
        # clean run (2026-11-30). Every anchor takes the tag now, and prints it.
        log = ('[dm] [nvn-mtl] [RED] shader 8f8eab868b7515ae is not in the shader map\n'
               '[dm] [nvn-mtl] [RED] program has no vertex shader (or it is not mapped)\n'
               '[dm] [nvn] [RED] pool #3 handed back a texture the host never made\n'
               '[dm] [RED] untagged, the way the host used to be read\n'
               '[dm] [nvn-mtl] UNIMPL _ZN4nvn6DeviceD2Ev (x0=0x0 x1=0x0 x2=0x0)\n'
               '[dm] [nvn-mtl] FATAL MDIE: the Metal layer gave up\n')
        where = session('tagged', dict(exit=134, elapsed=3.0, duration_limit=60), log)
        before = self.printed()
        report.read(where)
        said = self.printed()[len(before):]
        assert '[RED] lines: 4' in said, said
        assert 'shader 8f8eab868b7515ae is not in the shader map' in said, said
        assert 'program has no vertex shader' in said, said
        assert 'pool #3 handed back a texture' in said, said
        assert 'untagged, the way the host used to be read' in said, said
        # the tag is shown, so the owner can see which layer spoke
        assert '[nvn-mtl] shader 8f8eab868b7515ae' in said and '[nvn] pool #3' in said, said
        # and a fatal or an unimplemented import from a tagged layer is not lost either
        assert 'FATAL: 1' in said and 'MDIE: the Metal layer gave up' in said, said
        assert 'does not implement: 1' in said and '_ZN4nvn6DeviceD2Ev' in said, said

        # And the other direction, which inferring the deadline from the clock cannot tell apart: a
        # SIGTERM with no deadline recorded came from somewhere else, and is not this run ending well.
        where = session('killed-by-someone', dict(exit=-15, elapsed=60.4, duration_limit=60), '[dm] x\n')
        before = self.printed()
        assert report.read(where) == 1
        said = self.printed()[len(before):]
        assert 'killed by SIGTERM' in said and 'came from outside the run' in said, said

        where = session('clean', dict(exit=0, elapsed=3.2, duration_limit=60), '[dm] bye\n')
        before = self.printed()
        assert report.read(where) == 0
        said = self.printed()[len(before):]
        assert 'exit 0' in said and 'clean' in said, said
        assert 'reached the 60 s limit' not in said, said
        assert 'imports the game called that this host does not implement: 0' in said

        # The host catches its own fatal signals and _exit(128 + sig)s, so a segfault is a POSITIVE exit
        # code with the dump in the log. The first boot came back as a bare 'exit 139' over 'FATAL: 0,
        # UNIMPL: 0, [RED]: 0' -- which reads as nothing having happened, and it was a null dereference
        # in the SDK (2026-11-29). Both anchors are measured here, on that boot's own shape.
        where = session('segv', dict(exit=139, elapsed=0.8, duration_limit=60),
                        '[dm] fs mount rom: → /x/RomFS (read-only)\n'
                        '[dm] CRASH sig=11 addr=0 pc=sdk+0x24a51c lr=sdk+0x246304 sp=0x17001a270\n'
                        '[dm] bt: sdk+0x246304 main+0x2abf40 guest_main+0x1a4\n')
        before = self.printed()
        assert report.read(where) == 1
        said = self.printed()[len(before):]
        assert 'crashed on SIGSEGV and the host dumped itself (exit 139)' in said, said
        assert 'CRASH SIGSEGV: addr=0 pc=sdk+0x24a51c' in said, said
        assert 'bt: sdk+0x246304 main+0x2abf40' in said, said
        # and a signal that arrived before the handler could run is still named, differently
        where = session('killed-outright', dict(exit=-9, elapsed=1.0, duration_limit=60), '[dm] x\n')
        before = self.printed()
        report.read(where)
        assert 'killed by SIGKILL before the host could dump itself' in self.printed()[len(before):]

        broken = self.tmp / 'not-a-run'
        broken.mkdir()
        try:
            report.read(broken)
        except SystemExit as error:
            assert 'not a run of scripts/run_hwde.py' in str(error), str(error)
        else:
            raise AssertionError('a folder with no run.json was read as a run')

    def test_the_reference_table_says_what_the_pins_say(self):
        """The written record is generated from the pins; this is what keeps it from drifting away from them."""
        doc = (GAME / 'docs/reference/nvn-abi.md').read_text()
        assert PINS['measured_against'] in doc
        for name, pin in PINS['types'].items():
            assert f'| `{name}` |' in doc, f'{name} is missing from the table'
            row = next(line for line in doc.splitlines() if line.startswith(f'| `{name}` |'))
            if pin['status'] == 'confirmed':
                assert f'{pin["game_size"]} (`{pin["game_size"]:#x}`)' in row, row
                assert pin['justification'].split(': ', 1)[1] in doc, f'{name}: its reason is not written'
            elif pin['status'] == 'not_created':
                assert 'never created' in row, row
                assert pin['justification'].split(': ', 1)[1] in doc, f'{name}: its reason is not written'
            elif pin['status'] == 'no_host_storage':
                assert 'no host storage' in row, row
                assert pin['justification'].split(': ', 1)[1] in doc, f'{name}: its reason is not written'
                assert pin['not_established'].split(': ', 1)[1] in doc, \
                    f'{name}: the size is still unknown and the document no longer says so'
                for question, decided in pin['decisions'].items():
                    assert decided in doc, f'{name}: what was decided about {question} is not written down'
                assert pin['negative_control'] in doc, f'{name}: the negative control is not written down'
                for step in pin['how_to_measure_the_size_if_ever_needed']:
                    assert step in doc, f'{name}: a route to the size is not written down'
                for step in pin['does_not_settle_it']:
                    assert step in doc, f'{name}: a non-answer is not written down'
            else:
                assert 'not established' in row, row
                assert pin['not_established'].split(': ', 1)[1] in doc, \
                    f'{name}: what is missing is not written down'
                for step in pin['how_to_settle']:
                    assert step in doc, f'{name}: a way out is not written down'
                for step in pin['does_not_settle_it']:
                    assert step in doc, f'{name}: a non-answer is not written down'
        assert PINS['required_api']['justification'] in doc


    # ------------------------------------------------ what will NOT settle the two pending types

    def test_each_pending_type_also_records_what_would_not_settle_it(self):
        """A wrong way out is worth writing down: two of them look like answers and are not. Exercising the
        host's writes against a synthetic object with guards measures how far OUR host writes, which sizeof
        already says; it cannot show how much room the game reserves. And shrinking dpool_t to 8 bytes only
        lowers what has to be shown — those 8 would still have to be available."""
        open_size = [n for n, pin in PINS['types'].items()
                     if pin['status'] in ('unknown', 'no_host_storage')]
        self.assertEqual(['NVNsamplerPool', 'NVNtexturePool'], sorted(open_size),
                         'the two pools are the types whose size was never established')
        for name in open_size:
            pin = PINS['types'][name]
            wrong = pin.get('does_not_settle_it')
            self.assertTrue(wrong, f'{name}: no record of what would not settle it')
            joined = ' '.join(wrong)
            self.assertIn('synthetic', joined, f'{name}: the synthetic stand-in is not listed as a non-answer')
            self.assertIn('dpool_t', joined, f'{name}: shrinking dpool_t is not listed as a non-answer')
            for step in pin.get('how_to_measure_the_size_if_ever_needed', pin['how_to_settle']):
                self.assertNotIn('synthetic', step,
                                 f'{name}: a synthetic stand-in is listed as a way to settle it again')
                self.assertNotIn('8 bytes rather than 24', step, f'{name}: shrinking is back as a way out')

    def test_the_route_that_removed_the_dependency_was_taken_in_full(self):
        """The route that writes nothing into the game's object was only safe if six things were reviewed
        with it. They are decided in the pins; this checks the code is what those decisions say it is, so a
        later edit cannot quietly put back the thing a decision rules out."""
        hle = (NVN / 'hle_nvn.c').read_text()
        mtl = (NVN / 'nvn_mtl.m').read_text()
        obj = (NVN / 'nvn_obj.h').read_text()
        for name, pin in PINS['types'].items():
            if pin['status'] != 'no_host_storage':
                continue
            for question in ('initialisation', 'queries', 'destruction', 'pointer_reuse',
                             'concurrency', 'exhaustion', 'ids'):
                self.assertTrue(pin['decisions'].get(question), f'{name}: {question} is not decided')
        # nothing of the host goes inside the object any more
        self.assertNotIn('dpool_t', hle, 'the structure that was written into the game\'s object is back')
        self.assertNotIn('dpool_t', obj, 'the structure that was written into the game\'s object is back')
        self.assertNotIn('*(dpool_t *)', hle)
        self.assertIn('typedef struct { const void *pool; } p_set_pool;', obj,
                      "the recorded op must keep the game's pointer as an opaque key")
        # the state, and the one entry point per question
        self.assertIn('} dpool_e;', hle, 'the side table entry is gone')
        self.assertIn('enum { NDPOOL = 16 }', hle, 'the table size changed without the decisions changing')
        for shape in ('static dpool_e dpool_get(', 'static int dpool_init(', 'static void dpool_final(',
                      'static int dpool_slot('):
            self.assertIn(shape, hle, f'{shape} is gone')
        # CONCURRENCY: no caller passes the table and its count by value any more, every read locks,
        # and the capacity goes to Metal inside the same lock
        self.assertNotIn('dpool_base(g_tpb, g_ntpb', hle, 'the count is read before the lock again')
        self.assertNotIn('dpool_base(g_spb, g_nspb', hle, 'the count is read before the lock again')
        lock = 'pthread_mutex_lock(&g_dpool_mu)'
        for fn in ('dpool_get', 'dpool_init', 'dpool_final'):
            body = hle[hle.index(f' {fn}('):]
            body = body[:body.index('\n}\n')]
            self.assertIn(lock, body, f'{fn} no longer locks')
        init = hle[hle.index('static int dpool_init('):]
        init = init[:init.index('\n}\n')]
        publish = init.index('mtl_set_tex_pool_n')
        self.assertLess(init.index(lock), publish, 'the capacity is published before the lock is taken')
        self.assertLess(publish, init.rindex('pthread_mutex_unlock(&g_dpool_mu)'),
                        'the capacity is published after the lock is released')
        self.assertIn('static _Atomic int g_tpool_n', mtl, 'the capacity Metal reads is a plain int again')
        self.assertIn('atomic_compare_exchange_weak(&g_tpool_n', mtl, 'the publication is not monotonic')
        self.assertIn('int cap = atomic_load(&g_tpool_n);', mtl, 'the capacity is not read once into a local')
        # EXHAUSTION and IDS: loud refusals, and the ceiling asserted against both tables and the replay
        self.assertIn('die("%s pools exceed %d', init, 'a full table is not refused')
        self.assertIn('is outside 1..%d', init, 'an invalid size is not refused')
        self.assertIn('cannot grow from %d to %d', init, 'a refused growth is not refused loudly')
        slot = hle[hle.index('static int dpool_slot('):]
        self.assertIn('is outside the pool\'s %d entries', slot[:slot.index('\n}\n')],
                      'an ID outside the pool is not refused before the addition')
        self.assertIn('enum { NVN_DPOOL_IDS_MAX = ', obj, 'the ID ceiling is not declared')
        self.assertIn('NVN_DPOOL_IDS_MAX + 0xfffff + 1024 <= INT_MAX', mtl,
                      "the texture ceiling does not cover the replay's 20-bit ID and the table's margin")
        self.assertIn('NVN_DPOOL_IDS_MAX + 0xfff + 256 <= INT_MAX', mtl,
                      "the sampler ceiling does not cover the replay's 12-bit ID and the table's margin")
        self.assertEqual(2, mtl.count('SIZE_MAX / sizeof('),
                         'both tables must assert their allocation size cannot overflow')
        # The post-Finalize notice is reached with the lock already released, so what makes it once must be atomic
        slot_body = slot[:slot.index('\n}\n')]
        self.assertNotIn('static int once_', slot_body,
                         'the once-only notice is a plain int again, raced by two registers')
        self.assertIn('static atomic_flag said_ = ATOMIC_FLAG_INIT;', slot_body,
                      'the once-only notice is not an atomic flag')
        # The harness has to run the paths it is described as running: the four register points and both binds
        dpool_test = (GAME / 'runtime/gfx/tests/t_dpool.c').read_text()
        prot_none = dpool_test[dpool_test.index('static void b_prot_none('):]
        prot_none = prot_none[:prot_none.index('\n}\n')]
        for call in ('tp_reg(tp,', 'tp_reg_img(tp,', 'sp_reg(sp,', 'sp_reg_b(sp,', 'cb_set_tp(&cb, tp)',
                     'cb_set_sp(&cb, sp)', 'CB(&cb)->tex_base', 'CB(&cb)->samp_base'):
            self.assertIn(call, prot_none, f'the inaccessible-object case does not run {call}')
        for fn, what in (('par_init', 'initializers released together'), ('cap_watch', 'a watcher on the capacity'),
                         ('coh_writer', 'a writer that changes a pool'), ('coh_reader', 'a reader of that change')):
            self.assertIn(f'static void *{fn}(void *a)', dpool_test, f'the harness has no {what}')
        coh = dpool_test[dpool_test.index('static void *coh_reader('):]
        self.assertIn('dpool_get(1, &g_tb)', coh[:coh.index('\n}\n')],
                      'the coherence reader does not read the entry that changes')

    def test_an_access_put_back_fails_the_gate(self):
        """The negative control the pins promise. With dpool_t gone there is no FITS pair to catch an access,
        so the gate scans for one: a pointer of either pool type cast, dereferenced, indexed or bulk-written
        inside the function it is a parameter of.

        The access goes into a COPY of the game, never into this checkout: a test that edits a tracked source
        and restores it afterwards leaves the tree mutated if it is interrupted, and can be read by a build or
        another session while it is mutated. The copy carries everything the gate reads, so the gate run inside
        it resolves its own GAME and reports the copy's paths."""
        import abi_gate
        self.assertEqual([], abi_gate.object_access('NVNtexturePool'), 'the tree already reaches into it')
        self.assertEqual([], abi_gate.object_access('NVNsamplerPool'), 'the tree already reaches into it')
        good = 'NVN(nvnTexturePoolFinalize, void, NVNtexturePool *tp) { dpool_final(1, tp); }'
        original = (NVN / 'hle_nvn.c').read_text()
        self.assertIn(good, original)
        with tempfile.TemporaryDirectory() as tmp:
            copy = Path(tmp) / 'hwde'
            (copy / 'scripts').mkdir(parents=True)
            (copy / 'assets').mkdir()
            shutil.copy2(GAME / 'scripts/abi_gate.py', copy / 'scripts/abi_gate.py')
            shutil.copy2(GAME / 'assets/nvn-abi.json', copy / 'assets/nvn-abi.json')
            shutil.copytree(GAME / 'runtime', copy / 'runtime',
                            ignore=shutil.ignore_patterns('*.o', '*.dSYM', 'gen'))
            source = copy / 'runtime/gfx/nvn/hle_nvn.c'
            self.assertEqual(original, source.read_text(), 'the copy is not the file the gate will scan')
            run = subprocess.run([sys.executable, str(copy / 'scripts/abi_gate.py')],
                                 capture_output=True, text=True)
            self.assertEqual(0, run.returncode, f'the copy does not start from an open gate:\n{run.stdout}')
            for put_back in ('*(int *)tp = 0;', 'int x = *(const int *)tp; (void)x;', 'memset(tp, 0, 4);',
                             'char c = ((const char *)tp)[0]; (void)c;'):
                source.write_text(original.replace(good, good[:-1] + put_back + ' }'))
                hits = abi_gate.object_access('NVNtexturePool', copy / 'runtime')
                self.assertEqual(1, len(hits), f'not caught: {put_back}')
                self.assertIn('hle_nvn.c:', hits[0][0], f'the hit does not name the file: {hits[0]}')
                run = subprocess.run([sys.executable, str(copy / 'scripts/abi_gate.py')],
                                     capture_output=True, text=True)
                self.assertEqual(1, run.returncode, f'the gate stayed open with {put_back}')
                self.assertIn('reaches into the object at', run.stdout)
                self.assertIn('GATE CLOSED', run.stdout)
                source.write_text(original)
                self.assertEqual(0, subprocess.run([sys.executable, str(copy / 'scripts/abi_gate.py')],
                                                   capture_output=True, text=True).returncode,
                                 'the copy does not go back to an open gate')
        self.assertEqual(original, (NVN / 'hle_nvn.c').read_text(), 'the checkout was written to')
        self.assertEqual([], abi_gate.object_access('NVNtexturePool'))

    def test_how_to_confirm_does_not_present_our_own_writes_as_a_measurement(self):
        how = PINS['how_to_confirm']
        self.assertIn('settle nothing about the game', how)
        self.assertIn('not how much room the game reserves', how)
        self.assertIn('the distance to the END of a container', how)

    def test_the_gate_says_what_it_opened_on(self):
        """Open is not the same as measured, and the report may not blur the two: the two pools have no size
        and the reason the gate opens anyway is that the host keeps nothing inside them."""
        run = subprocess.run([sys.executable, str(GAME / 'scripts/abi_gate.py')],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout)
        self.assertIn('GATE OPEN', run.stdout)
        self.assertIn('NO HOST STORAGE', run.stdout)
        for name in ('NVNtexturePool', 'NVNsamplerPool'):
            self.assertIn(name, run.stdout.split('NO HOST STORAGE')[1])
        line = run.stdout.split('NO HOST STORAGE')[1].split('\n\n')[0]
        self.assertIn('still unknown', line, 'the report must not present this as a measured size')
        self.assertIn('t_dpool.c', line, 'the report must name what demonstrates it')


if __name__ == '__main__':
    unittest.main()
