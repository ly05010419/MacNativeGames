#!/usr/bin/env python3
"""S2a: the service surface. The numbers in docs/reference/service-surface.md are read out of the game
and the host, so these check that the host still says what the document claims it says. The ones that
read the game's modules need HWDE_MAIN's extraction, so they take the ExeFS from HWDE_EXEFS and skip
without it; the ones that read the host's own sources run anywhere.
"""
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from support import GAME, Case

HOST = GAME / 'runtime/host'
DOC = GAME / 'docs/reference/service-surface.md'
EXEFS = os.environ.get('HWDE_EXEFS')
needs_game = unittest.skipUnless(
    EXEFS and (Path(EXEFS) / 'main').is_file() and importlib.util.find_spec('lz4'),
    'needs HWDE_EXEFS pointing at the extracted ExeFS, and lz4 (games/totk/requirements.txt)')
# A separate guard: the readings of the game's layout need the DECOMPRESSED image and capstone, not the
# ExeFS and lz4. Keeping the two apart is what lets the host-side tests run in the ordinary suite.
needs_image = unittest.skipUnless(
    os.environ.get('HWDE_MAIN') and Path(os.environ.get('HWDE_MAIN', '/')).is_file()
    and importlib.util.find_spec('capstone'),
    'needs HWDE_MAIN pointing at the decompressed main image, and capstone')


class ServiceSurface(Case):
    """What S2a measured, and the claims it makes about the host's own code."""

    def finding(self, symbol, var):
        """The tool's finding for one pointer parameter of one hook, read from the host's sources alone.

        hooks_for() takes the set of symbols to look at, so handing it the one symbol under test needs no
        extraction and no game. Whether THIS GAME imports these symbols is a separate question, and
        test_the_classifier_examples_are_hooks_this_game_reaches is where it is asked.
        """
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        rows = service_surface.hooks_for({symbol}, service_surface.host_sources())
        self.assertTrue(rows, f'{symbol} is not a hook in the host sources any more')
        for f in rows[0][4]:
            if f['var'] == var:
                return f
        self.fail(f'{symbol} has no parameter {var}: {[f["var"] for f in rows[0][4]]}')

    # ---------------------------------------------- the claims about the host, checkable without the game

    def test_the_host_system_service_file_is_still_the_sdk16_one(self):
        """The document's point turns on this file being what it says it is."""
        text = (HOST / 'hle_sdk16.c').read_text()
        self.assertIn('used by games on newer SDKs (16.x)', text)
        self.assertIn('hle_sdk16.c', DOC.read_text())

    def test_the_host_branches_on_the_sdk_version_in_two_files_only(self):
        """S2a's conclusion is that the SDK exposure is narrow, so this pins how narrow: two files outside
        loader.c (which defines dm_sdk_major) and main.c (which logs it). A third file appearing means the
        measurement has to be redone, not that the test is wrong."""
        files = set()
        for path in list(HOST.glob('*.c')) + list((HOST / '../gfx').glob('*.c')) \
                + list((HOST / '../gfx/nvn').glob('*.c')):
            text = path.read_text(encoding='utf-8', errors='replace')
            if re.search(r'dm_sdk_major\s*\(|DM_SDK_OLD\s*\(', text):
                files.add(path.name)
        branching = files - {'loader.c', 'main.c'}
        self.assertEqual({'hle_sdk16.c', 'hle_nvn.c'}, branching, f'the SDK branches moved: {sorted(files)}')

    def test_the_three_sdk_dependent_behaviours_are_the_ones_written_down(self):
        """Two files, three behaviours: the shared font, the NVN API version, and the floor the host puts
        under the GPU code version it reports. The document names all three, because only the first is a
        service and the other two belong to other stories."""
        nvn = (HOST / '../gfx/nvn/hle_nvn.c').read_text()
        doc = DOC.read_text()
        self.assertIn('skip = DM_SDK_OLD(m) || !dec ? 8 : 0', (HOST / 'hle_sdk16.c').read_text())
        self.assertIn('DM_SDK_OLD(m) ? 53 : g_devinfo[0]', nvn)
        self.assertIn('m >= 13 ? 16 : m >= 8 ? 15 : 0', nvn)
        for claim in ('the shared font', 'the NVN API', 'the GPU code version'):
            self.assertIn(claim, doc, f'the document does not name {claim}')

    def test_the_shared_font_branch_is_the_one_the_document_quotes(self):
        text = (HOST / 'hle_sdk16.c').read_text()
        self.assertIn('skip = DM_SDK_OLD(m) || !dec ? 8 : 0', text)
        self.assertIn('ScalableFontEngineHelper6Decode', text)
        self.assertIn('skip = DM_SDK_OLD(m) || !dec ? 8 : 0', DOC.read_text())

    def test_sdk_old_still_means_sdk_10_and_older(self):
        """This game is SDK 3.5.1, so the document's "it takes the skip = 8 branch" depends on it."""
        dm_h = (HOST / 'dm.h').read_text()
        self.assertIn('#define DM_SDK_OLD(major) ((major) > 0 && (major) <= 10)', dm_h)

    def test_the_document_says_what_it_does_not_establish(self):
        doc = DOC.read_text()
        self.assertIn('What this does not establish', doc)
        self.assertIn('are different claims', doc)
        self.assertIn('The ABI gate stays shut', doc)

    # ---------------------------------------------- the measurement itself, against the game

    @needs_game
    def test_every_import_is_answered_by_something(self):
        """The one finding that would be a real hole: an import with no hook, no passthrough, and no
        module of the game's own defining it."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        sources = service_surface.host_sources()
        imports, exports = service_surface.game_symbols(EXEFS)
        hooks = {row[0] for row in service_surface.hooks_for(imports, sources)}
        sys.path.insert(0, str(GAME / 'runtime/tools'))
        import nso_syms
        answered = nso_syms.host_hooks(str(HOST))
        provided = set().union(*exports.values())
        nowhere = sorted(s for s in imports if s not in hooks and s not in answered and s not in provided)
        self.assertEqual(sorted(service_surface.LINKER), nowhere,
                         'something this game imports resolves nowhere, or a linker symbol stopped being '
                         'the only one that does')

    @needs_game
    def test_the_counts_in_the_document_are_the_counts_the_tool_reads(self):
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        sources = service_surface.host_sources()
        imports, exports = service_surface.game_symbols(EXEFS)
        hooks = service_surface.hooks_for(imports, sources)
        doc = DOC.read_text()
        self.assertIn(f'`main` imports {len(imports)} symbols', doc)
        self.assertIn(f'| {len(hooks)} | a written host hook', doc)
        with_pointer = [row for row in hooks if row[4]]
        # 81 and 126 until 2026-12-05, 82 and 127 since: story S3 took over SDK 3's
        # movie::Decoder(type, format) constructor, which takes no pointer parameter of its own but
        # is the 104th hook. Moving these is a declared act, like every other hand-written count here.
        self.assertIn('82 take at least', doc)       # the line wraps in the document
        self.assertEqual(82, len(with_pointer), 'the pointer-taking count moved')
        self.assertEqual(127, sum(len(row[4]) for row in hooks), 'the parameter count moved')
        self.assertIn('127 pointer parameters', doc)
        nfp = [row for row in hooks if row[1] == 'hle_sdk16.c' and '2nn3nfp' in row[0]]
        self.assertIn(f'**{len(nfp)} of them `nn::nfp`**', doc)


    # ------------------------------- the classifier is a candidate search, and these two prove why

    def test_a_hook_that_only_reads_a_pointer_is_not_reported_as_writing_it(self):
        """ShowControllerSupport reads the structure behind its const int8_t * at arg[1] and writes nothing
        through it. An earlier version of the tool called a reader a writer because it matched any access
        through the pointer, which is how the 27-writer list stopped being trustworthy.

        AppendAudioOutBuffer was this test's example until the buffer's description moved into the host's
        table. It is now an example of the THIRD signal instead -- a pointer handed to a helper -- and that
        is asserted here too, because the document's bullet says both things."""
        finding = self.finding('_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20'
                               'ControllerSupportArgE', 'arg')
        self.assertFalse(finding['write'], 'a read through arg is being reported as a write again')
        self.assertTrue(finding['read'], 'the read through arg is not being seen at all')
        append = self.finding('_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE', 'b')
        self.assertFalse(append['write'], 'Append writes the game\'s buffer again')
        self.assertFalse(append['read'], 'Append reads the game\'s buffer again')
        self.assertIn('ab_get', append['helper'], 'Append no longer resolves the buffer through the table')
        doc = DOC.read_text()
        self.assertIn('`ShowControllerSupport` only ever **reads**', doc)
        self.assertIn('only hands the pointer to `ab_get`', doc)

    def test_a_hook_that_writes_only_through_a_helper_names_the_helper(self):
        """OpenDefaultAudioOut writes nothing in its own body; au_info, two calls down, writes four
        uint32 at offset 0 of the game's AudioOut. The tool has to hand that chain over to be followed,
        not swallow it."""
        finding = self.finding('_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE', 'g')
        self.assertFalse(finding['write'], 'the write is in the helper, not here')
        self.assertIn('au_open_at', finding['helper'], 'the helper chain is not reported')
        audio = (HOST / 'hle_audio.c').read_text()
        self.assertIn('static void au_info(void *g, int ch, int state) { uint32_t *f = g; f[0] = RATE;', audio,
                      'au_info changed: the reviewed table says it writes four uint32 at offset 0')
        body = audio[audio.index('static Result au_open_at('):]
        body = body[:body.index('\n}')]
        self.assertIn('au_info(', body, 'au_open_at no longer reaches au_info: the table\'s chain is stale')
        self.assertIn('*(const uint16_t *)(param + 4)', body,
                      'the host no longer reads the channel count at +4: the table says it does')

    def test_const_pointers_are_reported_as_candidates_too(self):
        """A const structure read at the wrong offsets is as wrong as a written one, so the tool must not
        drop them and the document must not call them safe."""
        finding = self.finding('_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE',
                               'param')
        self.assertIn('const', finding['type'])
        doc = DOC.read_text()
        self.assertNotIn('no layout to get wrong', doc)
        self.assertIn('is not safe by being `const`', doc)

    def test_every_finding_row_carries_a_room_and_a_fields_verdict(self):
        """The findings table's rule: one verdict for the room and one for the fields, on every row, and
        never a bare claim. Collapsing the two is what turned a distance into a `sizeof` twice."""
        doc = DOC.read_text()
        rows = [l for l in doc.splitlines()
                if l.startswith('| `') and ' | ' in l and 'host layout' not in l
                and l.count('|') >= 5 and ('matches' in l or 'inconclusive' in l or 'overlaps' in l
                                           or 'not established' in l or 'only reads' in l)]
        self.assertGreaterEqual(len(rows), 13, 'the findings table shrank')
        words = ('no liveness', 'matches', 'overlaps', 'inconclusive', 'not established',
                 'only reads it', 'cannot be read', '—')
        for row in rows:
            cells = [c.strip() for c in row.strip('|').split('|')]
            self.assertGreaterEqual(len(cells), 4, row[:60])
            for cell in cells[1:3]:
                self.assertTrue(any(w in cell for w in words),
                                f'a verdict cell says something else: {cell!r} in {row[:50]}')
            self.assertRegex(row, r'`0x[0-9a-f]+`|stride|call site|untouched|another granularity',
                             f'a row carries no reading at all: {row[:60]}')

    def test_the_host_table_no_longer_carries_a_game_side_column(self):
        """Two tables saying different things about one row is how the audio buffer read as measured in
        one place and pending in another."""
        doc = DOC.read_text()
        self.assertIn("This table is the host's side only", doc)
        host_rows = [l for l in doc.splitlines() if l.startswith('| `nn::')]
        self.assertGreaterEqual(len(host_rows), 13)
        for row in host_rows:
            self.assertNotIn('not established', row, f'the host table claims a game-side finding: {row[:50]}')
            self.assertNotIn('measured', row, f'the host table claims a game-side finding: {row[:50]}')

    def test_the_three_measurements_still_describe_the_host(self):
        """The measurements are against the host's layout as it is now. If the host changes one of these
        three, the agreement has to be re-read rather than inherited."""
        fs = (HOST / 'hle_fs.c').read_text()
        self.assertIn('typedef struct { char name[0x301]; uint8_t pad0[3]; int8_t type; uint8_t pad1[3]; '
                      'int64_t size; } DirectoryEntry;', fs,
                      'DirectoryEntry moved: the measured offsets 0x304 / 0x308 have to be re-read')
        self.assertIn('enum { ENT_DIR = 0, ENT_FILE = 1 }', fs,
                      'the game compares type against 0 for a directory; that enum is the other half')
        hid = (HOST / 'hle_hid.c').read_text()
        self.assertIn('uint32_t *h', hid, 'the vibration handles are no longer taken as uint32_t *')
        audio = (HOST / 'hle_audio.c').read_text()
        self.assertNotIn('gbuf', audio,
                         'the host declares the game\'s AudioOutBuffer layout again: the 0x18 it used to '
                         'write into the game\'s 0x28 is back, and the third row has to be re-measured')
        self.assertIn('// AudioOutBuffer is different: the host writes and reads NOTHING inside it.', audio,
                      'the file no longer says which of the three structures the host stays out of')

    def test_the_document_does_not_turn_a_distance_into_a_sizeof(self):
        """What the frame shows for DirectoryEntry is that nothing else lies below entry+0x310, which is
        the safety condition, and that two fields match. Calling that a sizeof is the step that put the
        audio buffer in the table as measured when it was not."""
        doc = DOC.read_text()
        self.assertIn('Neither is a proof of `sizeof`', doc)
        self.assertIn('settled by reading the game harder', doc)   # the line wraps
        self.assertIn("This table is the host's side only", doc)
        self.assertNotIn('consecutive members of one type are exactly', doc)


    @needs_game
    def test_the_classifier_examples_are_hooks_this_game_reaches(self):
        """The three tests above read the host alone, which is what makes them run in the ordinary suite.
        This is the half that needs the game: those hooks are this game's, so the examples are not
        hypothetical."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        imports, _ = service_surface.game_symbols(EXEFS)
        for symbol in ('_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE',
                       '_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE',
                       '_ZN2nn3hid21ShowControllerSupportEPNS0_27ControllerSupportResultInfoERKNS0_20Contro'
                       'llerSupportArgE'):
            self.assertIn(symbol, imports, 'the example is not an import of this game')

    def test_the_controller_applet_row_is_the_code(self):
        """The row the first version of this table left out: an input structure read at a fixed index, and
        an output of exactly 8 bytes rather than something open-ended."""
        hid = (HOST / 'hle_hid.c').read_text()
        body = hid[hid.index('h_hid_ShowCtrl'):]
        body = body[:body.index('\n}')]
        self.assertIn('arg[1] > 0 && count > arg[1]', body, 'the applet no longer reads arg[1]')
        self.assertIn('info[0] = count; info[1] = (int32_t)connected_id();', body,
                      'the applet writes something else now: the row says two int32_t')
        doc = DOC.read_text()
        self.assertIn('`nn::hid::ControllerSupportArg`', doc, 'the input structure is missing from the table')
        self.assertIn('reads `arg[1]`', doc)
        self.assertIn('`8` written', doc, 'the output is written down as open-ended again')

    def test_the_deferred_read_is_of_the_hosts_own_memory_now(self):
        """The row that used to carry the deferred read: the host kept the game's buffer and read it on the
        audio thread, where no scan of a hook's body can see it. That is why it was removed rather than
        measured. What pull reads now is the host's own queue entry, which carries the description as it was
        at the Append -- so the real-time thread consults no table, takes no lock and touches nothing of the
        game's. If the snapshot goes away, this is what says so."""
        audio = (HOST / 'hle_audio.c').read_text()
        pull = audio[audio.index('static void pull(aout *a'):]
        pull = pull[:pull.index('\n}')]
        self.assertIn('const qent *b = &a->q[qh & (QMAX - 1)];', pull,
                      'pull no longer reads the host\'s own queue entry')
        self.assertIn('a->rel[rw & (RELMAX - 1)] = b->key;', pull,
                      'the released queue no longer carries the game\'s own pointer as the identity')
        append = audio[audio.index('"append a buffer to play'):]
        append = append[:append.index('\n}')]
        self.assertIn('if (!ab_get(b, &e))', append, 'Append no longer takes the snapshot out of the table')
        self.assertIn('au_append(a, b, e.ptr, e.size)', append, 'Append no longer queues the snapshot')
        self.assertNotIn('g_ab_mu', pull, 'the real-time callback takes the table\'s lock')
        self.assertNotIn('ab_get', pull, 'the real-time callback consults the table')
        doc = DOC.read_text()
        self.assertIn('**used to be** read on another thread after the hook', doc)
        self.assertIn('snapshots the description into the host\'s own queue entry', doc)

    def test_nothing_of_the_host_lives_inside_the_game_s_audio_buffer(self):
        """The claim the row now rests on, read out of the host: the four hooks the mangled symbols name,
        and the four functions the pointer travels through afterwards, carry it and nothing else."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        self.assertEqual([], service_surface.buffer_access(), 'the host reaches into the game\'s buffer')
        audio = (HOST / 'hle_audio.c').read_text()
        self.assertNotIn('gbuf', audio, 'the host declares the game\'s buffer layout again')
        self.assertIn('typedef struct { const void *key; void *ptr; uint64_t cap, size; } abuf;', audio,
                      'the side table\'s entry changed shape')
        self.assertIn('typedef struct { void *key; void *ptr; uint64_t size; } qent;', audio,
                      'the queue entry no longer carries a snapshot beside the identity')
        self.assertIn('_Static_assert(2u * ABUF_CEILING < (size_t)-1 / sizeof(abuf),', audio,
                      'nothing rules out the table\'s allocation size overflowing')
        refuse = audio[audio.index('static int ab_no_room('):]
        refuse = refuse[:refuse.index('\n}')]
        self.assertIn('atomic_flag said = ATOMIC_FLAG_INIT', refuse, 'the refusal notice is not once-only')
        self.assertNotIn('die(', refuse, 'a refused buffer kills the game again')
        setter = audio[audio.index('static int ab_set('):]
        setter = setter[:setter.index('\n}')]
        self.assertIn('(abuf){k, p, cap, size}', setter,
                      'the entry is no longer published in one assignment under the lock')
        self.assertIn('!ab_grow()) ab_no_room(', setter,
                      'a failed allocation no longer goes to the one refusal path')

    def test_an_access_put_back_fails_the_buffer_check(self):
        """The negative control. Putting an access back must be caught even though there is no type name
        and no FITS pair to look at, and it goes into a COPY of the file in a temporary directory, never
        into this checkout: a test that edits a tracked source and restores it afterwards leaves the tree
        mutated if it is interrupted, and can be read by a build or another session while it is."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_surface
        source = HOST / 'hle_audio.c'
        original = source.read_text()
        anchor = ('HLE_FORCE("_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm", "buffer '
                  'description; kept in the host\'s table, nothing written in the game\'s struct", void, '
                  'h_au_SetBuf, void *b, void *p, uint64_t cap, uint64_t size) {\n    ab_set(b, p, cap, '
                  'size);\n}')
        self.assertIn(anchor, original, 'the hook this test injects into moved')
        with tempfile.TemporaryDirectory() as tmp:
            copy = Path(tmp) / 'hle_audio.c'
            copy.write_text(original)
            self.assertEqual([], service_surface.buffer_access(copy), 'the copy is not clean to start with')
            for put_back in ('*(int *)b = 0;', 'int x = *(const int *)b; (void)x;', 'memset(b, 0, 4);',
                             'char c = ((const char *)b)[0]; (void)c;',
                             'uint64_t z = ((const uint64_t *)b)[2]; (void)z;'):
                copy.write_text(original.replace(anchor, anchor[:-1] + '    ' + put_back + '\n}'))
                hits = service_surface.buffer_access(copy)
                self.assertEqual(1, len(hits), f'not caught: {put_back}')
                self.assertIn(put_back, hits[0][1])
            # and one laundered one function further on, into the table lookup that holds the key
            getter = 'static int ab_get(const void *k, abuf *out) {'
            copy.write_text(original.replace(getter, getter + ' { char c = ((const char *)k)[0]; (void)c; }'))
            self.assertEqual(1, len(service_surface.buffer_access(copy)), 'an access inside ab_get is missed')
            # fails closed: deleting what is being checked must not read as a clean result
            copy.write_text(original.replace('_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOut'
                                             'EPNS0_14AudioOutBufferE', 'GONE'))
            hits = service_surface.buffer_access(copy)
            self.assertEqual(1, len(hits), 'a hook that went missing reads as clean')
            self.assertIn('not found at all', hits[0][1])
        self.assertEqual(original, source.read_text(), 'the checkout was written to')
        self.assertEqual([], service_surface.buffer_access())

    def test_the_tool_says_the_declared_type_does_not_tell_you(self):
        """How ControllerSupportArg was missed: it arrives as const int8_t *, and the candidate list was
        filtered by declared type."""
        doc = (GAME / 'scripts/service_surface.py').read_text().split('"""')[1]
        self.assertIn('the declared type does not say whether a parameter is a structure', doc)
        self.assertIn('a deferred, off-thread access cannot be seen here', doc.lower())


    @unittest.skipUnless(os.environ.get('HWDE_MAIN') and Path(os.environ.get('HWDE_MAIN', '/')).is_file()
                         and importlib.util.find_spec('capstone'),
                         'needs HWDE_MAIN pointing at the decompressed main image, and capstone')
    def test_the_three_measurements_re_read_out_of_the_game(self):
        """The measurements are not prose: service_layout.py reads all three again from main and exits
        non-zero if any of them stops matching what the document says."""
        run = subprocess.run([sys.executable, str(GAME / 'scripts/service_layout.py'),
                              os.environ['HWDE_MAIN']], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('entry at sp+0x10, max = 1', run.stdout)
        self.assertIn('nearest other access +0x310', run.stdout)
        self.assertIn('walked with stride 0x4', run.stdout)
        self.assertIn('spaced 0x28 apart', run.stdout)
        self.assertIn('the size is NOT established, and nothing the host does needs it', run.stdout)
        self.assertIn('the host carries the pointer and nothing else', run.stdout)
        for name, verdict in (('DirectoryEntry', 'matches'),
                              ('VibrationDeviceHandle', 'matches'),
                              ('AudioOutBuffer', 'no_host_storage')):
            self.assertRegex(run.stdout, rf'{name}\s+{verdict}\s+as the document says')

    def test_the_re_reader_says_why_it_bounds_the_body_the_way_it_does(self):
        """Three times in this epic a two-step prologue made a callee-saved slot look like a neighbour.
        The rule is in the code now, so it is not rediscovered a fourth time."""
        text = (GAME / 'scripts/service_layout.py').read_text()
        self.assertIn('saves the callee-saved', text)
        self.assertIn('Both look', text)
        self.assertIn('A `mov x0, x21` is followed back', text)


    # --------------------------------- the verifier must fail closed: four missing-evidence controls

    def layout_module(self):
        sys.path.insert(0, str(GAME / 'scripts'))
        import importlib
        import service_layout
        return importlib.reload(service_layout)

    def quiet(self, fn, image):
        import contextlib
        import io
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            verdict = fn(image)
        return verdict, buffer.getvalue()

    @needs_image
    def test_no_call_site_found_is_inconclusive_not_agreement(self):
        """The bug this guards: an earlier verifier returned True when it found no call sites at all, so
        a reading that had stopped working looked like a reading that passed."""
        sl = self.layout_module()
        image = sl.Image(os.environ['HWDE_MAIN'])
        sl.callers = lambda img, target: []
        for reading in (sl.read_directory, sl.vibration_handles, sl.audio_out_buffers):
            verdict, out = self.quiet(reading, image)
            self.assertEqual('inconclusive', verdict, f'{reading.__name__}: {out}')
            self.assertIn('no call site found', out)

    @needs_image
    def test_no_walk_found_is_inconclusive(self):
        """The vibration stride is the whole evidence there; not finding it must not pass."""
        sl = self.layout_module()
        image = sl.Image(os.environ['HWDE_MAIN'])
        sl.Image.disasm = lambda self, addr, count: []
        verdict, out = self.quiet(sl.vibration_handles, image)
        self.assertEqual('inconclusive', verdict, out)
        self.assertIn('no walk found at any call site', out)

    @needs_image
    def test_an_unknown_count_is_inconclusive(self):
        """max = 1 is what keeps the host from striding ents[n++]; if it cannot be read, nothing holds."""
        sl = self.layout_module()
        image = sl.Image(os.environ['HWDE_MAIN'])
        real = sl.argument
        sl.argument = lambda img, call, reg, back=48: (None if reg in ('w3', 'w1')
                                                      else real(img, call, reg, back))
        for reading, word in ((sl.read_directory, 'max is not a known immediate'),
                              (sl.vibration_handles, 'count is not a known immediate')):
            verdict, out = self.quiet(reading, image)
            self.assertEqual('inconclusive', verdict, out)
            self.assertIn(word, out)

    @needs_image
    def test_a_field_read_at_the_wrong_width_is_not_evidence(self):
        """Finding an access at the right offset is not enough: the host writes one byte of type and
        eight of size, so the game has to be seen reading those widths. It is reported as missing
        evidence and not as a contradiction — a narrower access is the host's field at another
        granularity, and a wider one can belong to another tenant of the slot."""
        sl = self.layout_module()
        image = sl.Image(os.environ['HWDE_MAIN'])
        sl.DIRENT_FIELDS = ((0x304, ('ldrh',), 'type, one byte'),) + sl.DIRENT_FIELDS[1:]
        verdict, out = self.quiet(sl.read_directory, image)
        self.assertEqual('inconclusive', verdict, out)
        self.assertIn('read as ldrb, not ldrh', out)
        self.assertIn('so nothing is matched', out)

    @needs_image
    def test_the_normal_reading_still_matches(self):
        """The positive control beside the four negatives, or they prove nothing. 'matches', not
        'agrees': no reading here ties an access to the structure's lifetime."""
        sl = self.layout_module()
        image = sl.Image(os.environ['HWDE_MAIN'])
        self.assertEqual('matches', self.quiet(sl.read_directory, image)[0])
        self.assertEqual('matches', self.quiet(sl.vibration_handles, image)[0])
        # 'no_host_storage' since E-AUDIO-1: the buffer's description lives in a table of the host's own
        # and nothing is written inside the game's object, so there is no size to establish. It said
        # 'inconclusive' until then, and this line went on saying so for a day because every test in this
        # class needs HWDE_MAIN and nobody had pointed it at the extraction (2026-11-29).
        self.assertEqual('no_host_storage', self.quiet(sl.audio_out_buffers, image)[0])
        self.assertNotIn('agrees', self.quiet(sl.read_directory, image)[1])


    # --------------------------------- the table-driven survey of the rest

    def fields_module(self):
        sys.path.insert(0, str(GAME / 'scripts'))
        import importlib
        import service_fields
        return importlib.reload(service_fields)

    @needs_image
    def test_the_survey_reproduces_the_verdicts_in_the_document(self):
        """Every row of the table, re-read from main. The two findings stay apart: a room that is big
        enough says nothing about the fields, and fields that agree say nothing about the size."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        # The room verdict is 'no liveness' wherever a number was found: the distance is not a bound in
        # either direction, so it neither licenses the host's write nor refutes it. The fields verdict
        # carries the count and says 'matches', because a match is not a confirmation.
        want = {'NpadState': ('no liveness', 'matches 6/7'), 'Uid': ('no liveness', 'matches 1/2'),
                'ControllerSupportResultInfo': ('no liveness', 'matches 2/2'),
                'ControllerSupportArg': ('not applicable', 'matches 2/2'),
                'AudioOutParameter': ('no liveness', 'matches 1/2'),
                'CalendarTime': ('no liveness', 'matches 1/6'),
                'CalendarAdditionalInfo': ('no liveness', 'overlaps 0/4'),
                'AudioOut': ('no liveness', 'overlaps 0/4'),
                'NfpDeviceHandle': ('no liveness', 'overlaps 0/1'),
                # nothing is found above the structure at all for these two: a tail-called site where
                # no access lies above it. The fields match exactly all the same.
                'PosixTime': ('inconclusive', 'matches 1/1'),
                'UserHandle': ('inconclusive', 'overlaps 0/3')}
        self.assertEqual(len(want), len(sf.STRUCTS), 'a row was added or dropped from the table')
        for spec in sf.STRUCTS:
            with self.subTest(structure=spec['name']):
                room, fields, lines = sf.read_struct(image, spec)
                self.assertEqual(want[spec['name']], (room, fields), '\n'.join(lines))

    @needs_image
    def test_a_different_width_is_not_counted_as_a_disagreement(self):
        """The game reads the two sticks with one ldp and writes the two player bytes with one 32-bit
        store. An earlier version called both a contradiction; a granularity is not a layout."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        npad = next(s for s in sf.STRUCTS if s['name'] == 'NpadState')
        _room, fields, lines = sf.read_struct(image, npad)
        text = '\n'.join(lines)
        self.assertEqual('matches 6/7', fields, text)
        self.assertIn('ldp w9, w8, [sp, #0x20]', text)
        self.assertIn('exactly 4 bytes', text, 'the paired stick read is not accepted as exact')

    @needs_image
    def test_the_fields_finding_never_claims_to_refute_a_layout(self):
        """It can confirm an offset and not deny one. This game's frame stores two bytes at the
        NpadState slot + 4, inside the host's eight-byte sampling number (`strh w8, [sp, #0x14]`,
        0x3cd020); an earlier rule called an access starting inside a field a contradiction, and it is
        either a narrower access or another tenant of the slot. So 'contradicts' is not a verdict this
        finding can reach — and the ROOM finding, which can, is the one that refutes."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        for spec in sf.STRUCTS:
            with self.subTest(structure=spec['name']):
                _room, fields, _lines = sf.read_struct(image, spec)
                self.assertRegex(fields, r'^(matches \d+/\d+|overlaps 0/\d+|inconclusive)$')
        npad = dict(next(s for s in sf.STRUCTS if s['name'] == 'NpadState'))
        npad['fields'] = ((0x10, 16, sf.WORD, 'a field the host does not have'),)
        _room, fields, _lines = sf.read_struct(image, npad)
        self.assertNotEqual('contradicts', fields)

    @needs_image
    def test_a_room_under_what_the_host_writes_still_does_not_refute(self):
        """It used to. The access taken for the neighbour can be a tenant of the slot that is already
        dead when the structure exists, in which case the real space is LARGER, not smaller — so a
        distance under the host's write refutes nothing either, and stays 'no liveness'."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        uid = dict(next(s for s in sf.STRUCTS if s['name'] == 'Uid'))
        uid['host_writes'] = 0x400
        room, _fields, lines = sf.read_struct(image, uid)
        self.assertEqual('no liveness', room, '\n'.join(lines))
        self.assertIn('is under the 0x400 the host writes', '\n'.join(lines))
        self.assertIn('can be a dead tenant of the same slot', '\n'.join(lines))

    @needs_image
    def test_contradicts_needs_liveness_and_nothing_supplies_it(self):
        """The branch that refutes is kept and is unreachable: liveness() returns False for every row.
        Hand it a liveness oracle and the same reading does refute, which is what makes the branch a
        named hole rather than dead code."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        uid = dict(next(s for s in sf.STRUCTS if s['name'] == 'Uid'))
        uid['host_writes'] = 0x400
        for spec in sf.STRUCTS:                                   # nothing reaches it as it stands
            self.assertFalse(sf.liveness(spec, 0, 0))
            self.assertNotEqual('contradicts', sf.read_struct(image, spec)[0])
        try:
            sf.liveness = lambda spec, call, room: True
            room, _fields, lines = sf.read_struct(image, uid)
            self.assertEqual('contradicts', room, '\n'.join(lines))
            self.assertIn('the access is live while the structure is', '\n'.join(lines))
        finally:
            self.fields_module()                                  # reload, so no other test inherits it

    @needs_image
    def test_a_match_on_the_wrong_side_of_the_call_cannot_be_the_host_s_bytes(self):
        """Uid is the worked example: its one exact match is `str xzr, [sp]` at 0x3ce2ec, BEFORE the
        GetUserId call at 0x3ce34c. The game is zeroing the slot, so that access cannot be a read of what
        the host wrote — and a row can be 'matches 1/2' with nothing usable in it."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        uid = next(s for s in sf.STRUCTS if s['name'] == 'Uid')
        _room, fields, lines = sf.read_struct(image, uid)
        text = '\n'.join(lines)
        self.assertEqual('matches 1/2', fields, text)
        self.assertIn('str xzr, [sp]  at 0x3ce2ec (before the call)', text)
        self.assertIn('wrong side of the call, so they cannot be the host\'s bytes: first word, 8', text)
        for spec in sf.STRUCTS:                 # every row declares which side its accesses must be on
            self.assertIn(spec['direction'], ('in', 'out'), spec['name'])

    @needs_image
    def test_a_field_access_inside_an_eight_byte_field_is_not_the_neighbour(self):
        """The bug that made a 0x28 structure look like four bytes of room: an access at field+4 of an
        eight-byte field is inside the structure, not the next local above it."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        npad = next(s for s in sf.STRUCTS if s['name'] == 'NpadState')
        room, _fields, lines = sf.read_struct(image, npad)
        self.assertEqual('no liveness', room, '\n'.join(lines))
        text = '\n'.join(lines)
        self.assertNotIn('nearest other access +0x4,', text,
                         'an access inside an eight-byte field is the neighbour again')

    @needs_image
    def test_the_fields_verdict_names_what_matched_and_what_did_not(self):
        """A verdict covers the fields it names, not the structure. One exact two-byte year used to print
        'agrees' for the whole of CalendarTime, which reads as a layout confirmed and is not one. So the
        count travels with the word, the word is 'matches' and not 'agrees', and the three groups are
        spelled out and DISJOINT."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        cal = next(s for s in sf.STRUCTS if s['name'] == 'CalendarTime')
        _room, fields, lines = sf.read_struct(image, cal)
        text = '\n'.join(lines)
        self.assertEqual('matches 1/6', fields, text)
        self.assertIn('fields matched exactly (1/6), NONE CONFIRMED', text)
        self.assertIn('liveness is not established: year, 2', text)
        self.assertIn('fields never touched: month, 1; day, 1; minute, 1; second, 1', text)
        self.assertIn('fields seen only at another granularity: hour, 1', text)
        for spec in sf.STRUCTS:                     # the three groups partition the host's fields
            with self.subTest(structure=spec['name']):
                _r, verdict, out = sf.read_struct(image, spec)
                groups = {}
                for line in out:
                    if not line.startswith('  fields '):
                        continue
                    for label in ('matched exactly', 'another granularity', 'never touched'):
                        if label in line:
                            body = line.split(': ', 1)[1]
                            groups[label] = [] if body == 'none' else body.split('; ')
                named = sum(len(v) for v in groups.values())
                self.assertEqual(len(spec['fields']), named,
                                 f'{spec["name"]}: {named} fields named of {len(spec["fields"])}')
                flat = [f for v in groups.values() for f in v]
                self.assertEqual(len(flat), len(set(flat)), f'{spec["name"]}: a field in two groups')
                matched = len(groups['matched exactly'])
                self.assertEqual(f'{matched}/{len(spec["fields"])}' if matched else '0',
                                 verdict.split()[-1] if matched else '0',
                                 f'{spec["name"]}: the verdict and the matched group disagree')

    @needs_image
    def test_no_room_reading_claims_or_refutes_anything(self):
        """The distance is not a bound in either direction: the host's field extents are excluded from
        the neighbour search (limit 1), the scope is one function for a member (limit 2), and the scan
        has no notion of lifetime (limit 3), which can make the number too small as easily as too large.
        So neither 'agrees' nor 'contradicts' is reachable, and every row that found a number says
        'no liveness'."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        for spec in sf.STRUCTS:
            with self.subTest(structure=spec['name']):
                room, _fields, lines = sf.read_struct(image, spec)
                self.assertIn(room, ('no liveness', 'inconclusive', 'not applicable'),
                              '\n'.join(lines))
                text = '\n'.join(lines)
                self.assertNotIn('upper bound', text)
                self.assertNotIn('room at most', text)
                if room == 'no liveness':
                    self.assertIn("nothing ties that access to the structure's lifetime", text)
                    self.assertIn('neither licenses the write nor refutes it', text)

    def test_the_three_limits_on_a_room_are_written_down(self):
        """Each of them cost a wrong number once, so each is named where someone would look: the tool's
        own docstring and the document's findings section. Limit 3 is the one that took the refutation
        away as well, so the document has to say that too."""
        doc = ' '.join(DOC.read_text().split())         # the sentences are wrapped in the document
        head = (GAME / 'scripts/service_fields.py').read_text().split('"""')[1]
        self.assertIn('Three limits on every room number', doc)
        for mark in ("presupposes the host's layout", 'the scope is **one function**',
                     'no notion of lifetime', '0x3cd020', 'observed limit, not a licence',
                     'breaks the bound in both directions', 'unreachable on purpose',
                     '**Nothing in this section is confirmed.**'):
            self.assertIn(mark, doc, f'the document does not state: {mark}')
        for mark in ('NOT A BOUND IN\n          EITHER DIRECTION', 'NO NOTION OF LIFETIME',
                     'A MATCH IS NOT A CONFIRMATION', 'UNREACHABLE on purpose',
                     'LIVENESS is the evidence'):
            self.assertIn(mark, head, f'the tool does not state: {mark}')
        for gone in ("so the host's words are its own", 'does not refute `0x', 'agrees `0x',
                     'room at most', 'are confirmed |'):
            self.assertNotIn(gone, doc, f'a retired claim is still in the document: {gone}')

    @needs_image
    def test_the_field_counts_in_the_document_match_the_survey(self):
        """The document counts the surface by field, which is the honest unit. Re-counted from the tool,
        plus DirectoryEntry's two from the bespoke reader — and the matches that fall on the wrong side
        of their call, which cannot be the host's bytes at all."""
        sf = self.fields_module()
        image = sf.Image(os.environ['HWDE_MAIN'])
        total = {'matched exactly': 0, 'another granularity': 0, 'never touched': 0}
        fields, wrong_side = 0, 0
        for spec in sf.STRUCTS:
            fields += len(spec['fields'])
            _r, _v, out = sf.read_struct(image, spec)
            for line in out:
                if line.startswith('  of those'):
                    body = line.split(': ', 1)[1]
                    wrong_side += 0 if body == 'none' else len(body.split('; '))
                if not line.startswith('  fields '):
                    continue
                for label in total:
                    if label in line:
                        body = line.split(': ', 1)[1]
                        total[label] += 0 if body == 'none' else len(body.split('; '))
        import service_layout as sl
        total['matched exactly'] += len(sl.DIRENT_FIELDS)       # both after their call, both matches
        fields += len(sl.DIRENT_FIELDS)
        doc = ' '.join(DOC.read_text().split())
        self.assertIn(f'**{fields} host fields: {total["matched exactly"]} matched exactly, '
                      f'{total["another granularity"]} seen only at another granularity, '
                      f'{total["never touched"]} never touched**', doc,
                      f"the document's counts are not {fields} / {total}")
        self.assertIn(f'**{wrong_side} falls on the wrong side of its call**', doc,
                      f'the document does not say that {wrong_side} match(es) are unusable')
        self.assertIn('**0 are confirmed**', doc)
        self.assertIn('**only live neighbour**', doc,
                      'the one row with a live neighbour is worth naming: the same call writes both')

    def test_the_survey_says_a_width_difference_is_not_a_disagreement(self):
        doc = (GAME / 'scripts/service_fields.py').read_text().split('"""')[1]
        self.assertIn('A DIFFERENT WIDTH IS NOT A DISAGREEMENT', doc)
        self.assertIn('CANNOT REFUTE a layout — nor, by', doc)
        self.assertIn('the room lost that power to limit 3, and the fields never had it', doc)
        self.assertIn('never merges them', doc)


if __name__ == '__main__':
    unittest.main()


class TailCallsAndClusters(Case):
    """Two things story S2a got wrong about its own method, both kept here so they are not repeated."""

    @needs_image
    def test_a_tail_called_import_is_found(self):
        """nn::account::OpenPreselectedUser is reached by `b` to its stub, not `bl`. Counting only `bl`
        reported it as never called and lost the only reading of the UserHandle slot."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_layout as sl
        image = sl.Image(os.environ['HWDE_MAIN'])
        stub = image.plt['_ZN2nn7account19OpenPreselectedUserEPNS0_10UserHandleE']
        self.assertEqual([], sl.callers(image, stub, tail=False), 'it has a plain bl caller now')
        self.assertEqual([0x3cebc4], sl.callers(image, stub), 'the tail call is not found any more')
        self.assertEqual(('offset', 'x19', 0x50, 'x0'), sl.argument(image, 0x3cebc4, 'x0'),
                         'the handle is no longer the member at +0x50')

    @needs_image
    def test_one_text_cluster_is_not_one_class(self):
        """The heuristic the pools' room rested on, refuted in this binary: 0x5cad5c uses +0x3b0 as an
        AudioOutBuffer and 0x5cb630 uses +0x3b0 and +0x3f0 as MultiWaitHolders 0x40 apart, and the two
        are called from different places."""
        sys.path.insert(0, str(GAME / 'scripts'))
        import service_layout as sl
        image = sl.Image(os.environ['HWDE_MAIN'])
        buffer_site = sl.argument(image, 0x5cadf8, 'x0')
        self.assertEqual(0x3b0, buffer_site[2], 'the first AudioOutBuffer moved')
        holders = [sl.argument(image, call, 'x0')[2] for call in (0x5cb784, 0x5cb790)]
        self.assertEqual([0x3f0, 0x3b0], holders, 'the MultiWaitHolders moved')
        self.assertEqual(0x40, holders[0] - holders[1], 'they are no longer 0x40 apart')
        self.assertNotEqual(sl.callers(image, 0x5cad5c), sl.callers(image, 0x5cb630),
                            'the two functions are called from the same place after all')

    def test_the_refutation_is_written_where_it_matters(self):
        """In the document for the audio buffer, and in the pins for the two pools, whose room rests on
        the same heuristic."""
        doc = DOC.read_text()
        self.assertIn('why the cluster heuristic is finished', doc)
        self.assertIn('MultiWaitHolderType', doc)
        pins = json.loads((GAME / 'assets/nvn-abi.json').read_text())
        for name in ('NVNtexturePool', 'NVNsamplerPool'):
            pin = pins['types'][name]
            # The route that was taken removes the need for a size; it does not make the refutation stale.
            # The accessor-set route is still the one that WOULD measure it, and it is still the one S2a
            # weakened, so the warning has to stay on it where somebody would come back to it.
            self.assertEqual('no_host_storage', pin['status'])
            route = next(s for s in pin['how_to_measure_the_size_if_ever_needed']
                         if 'complete accessor set' in s)
            self.assertIn('refuted the heuristic', route)
            self.assertIn('MultiWaitHolderType', route)
