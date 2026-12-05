#!/usr/bin/env python3
"""S1: the pins, the profile and the ABI gate. Nothing here needs a build, and nothing needs the
cartridge except one test that is skipped unless HWDE_EXTRACT names an extracted root."""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from support import GAME, REPO, Case


def load(name):
    return json.loads((GAME / 'assets' / name).read_text())


def donor_pin():
    return json.loads((GAME / 'third_party/aoc-import.json').read_text())


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def undeclared_changes(manifest, root=None, ignore_ours=False):
    """(gone, drifted, unchanged) for HWDE's own copies against the hash each one is pinned by.

    Every entry is pinned by exactly ONE hash, and which one says what the file is:
      sha256       the donor's bytes at the pinned commit. The pin for a copy we have not changed.
      ours_sha256  OUR content, present only on the files COPIES.md declares adapted. Until E-COPIES-1
                   these had no pin of their own and were simply exempted, so inside them an accidental
                   edit was invisible; closing that is the whole of that story.
    A copy that is not the bytes of its own pin is `drifted`. An adapted copy that turns out to be the
    donor's bytes exactly is `unchanged`, because then the manifest and the document both claim a change
    that is not there.

    `root` and `ignore_ours` are arguments for the controls, which is the point: a check nobody has
    watched fail is worth nothing, and that is how a verifier in story S2a once passed with no evidence
    at all. `root` lets a control run the comparison against a COPY of the files in a temporary
    directory, so injecting an edit never writes in this checkout. `ignore_ours=True` compares every
    copy against the donor, which is what this check was before E-COPIES-1 and must bring back exactly
    the declared adaptations.
    """
    root = Path(root) if root else GAME
    gone, drifted, unchanged = [], [], []
    for entry in manifest['files']:
        copy = root / entry['destination']
        ours = None if ignore_ours else entry.get('ours_sha256')
        if not copy.is_file():
            gone.append(entry['destination'])
            continue
        got = digest(copy)
        if got != (ours or entry['sha256']):
            drifted.append(entry['destination'])
        elif ours and got == entry['sha256']:
            unchanged.append(entry['destination'])
    return gone, drifted, unchanged


def ours_pinned(manifest):
    """The destinations the manifest pins by OUR content rather than by the donor's."""
    return {e['destination'] for e in manifest['files'] if 'ours_sha256' in e}


def pins_at_commit(manifest):
    """(gone, wrong) for the manifest's hashes read out of git at the commit it names.

    One `git cat-file --batch` pass: the query is one `<commit>:<path>` per line and the answer is, per
    line, a header, that many bytes, and a newline — or `<name> missing`.
    """
    sources = [e['source'] for e in manifest['files']]
    query = ''.join(f'{manifest["commit"]}:{s}\n' for s in sources).encode()
    batch = subprocess.run(['git', 'cat-file', '--batch'], cwd=REPO, input=query, capture_output=True)
    assert batch.returncode == 0, batch.stderr.decode()[:300]
    raw, at, i = batch.stdout, {}, 0
    for source in sources:
        end = raw.index(b'\n', i)
        header = raw[i:end].decode()
        if header.endswith(' missing'):
            at[source], i = None, end + 1
            continue
        size = int(header.split()[2])
        at[source] = hashlib.sha256(raw[end + 1:end + 1 + size]).hexdigest()
        i = end + 1 + size + 1
    return ([s for s in sources if at[s] is None],
            [e['source'] for e in manifest['files'] if at[e['source']] not in (None, e['sha256'])])


def adapted():
    """The copies this game deliberately changed, read out of COPIES.md's own table.

    The pin records each file's SHA-256 **as the donor has it**, so an adaptation of ours shows up as a
    diff against the pin by design. Taking the list from the document rather than from a constant here is
    the point: adapt a sixth file without writing it down and the corruption check fires on it.
    """
    import re
    text = (GAME / 'third_party/COPIES.md').read_text()
    after = text.split('show up as a diff against the\npin rather than a mismatch in it', 1)
    assert len(after) == 2, 'COPIES.md no longer says which copies were adapted'
    rows = []
    for line in after[1].splitlines():
        if line.startswith('| `'):
            rows.append(re.match(r'\| `([^`]+)`', line).group(1))
        elif rows and not line.startswith('|'):
            break
    assert rows, 'COPIES.md lists no adapted copy'
    return set(rows)


# ---------------------------------------------------------------- the donor pin


def profile_keys():
    out = {}
    for line in (GAME / 'runtime/games/0100AE00096EA000/game.tsv').read_text().splitlines():
        if line.startswith('#') or not line.strip():
            continue
        parts = line.split('\t')
        out[parts[0]] = '\t'.join(parts[1:])
    return out


class S1Pins(Case):
    """S1: the pins, the profile and the ABI gate. Nothing here needs a build, and nothing needs the
cartridge except one test that is skipped unless HWDE_EXTRACT names an extracted root."""

    def test_every_copy_is_the_bytes_of_its_own_pin(self):
        """Every one of the 460 copies is the bytes of the hash it is pinned by: the donor's at the
        pinned commit for the ones we have not changed, and OUR content for the seventeen COPIES.md
        declares adapted. Nothing is exempt any more.

        That is what E-COPIES-1 changed. Before it those fourteen had no pin of their own and were
        simply skipped, so inside them an accidental edit was invisible — protection for 444 copies,
        described as protection for the copy. It costs what the document said it would: a story that
        changes one of the fourteen has to re-pin it, and this test is what says so, by name.

        Until 2026-11-27 even the donor half was missing: the manifest was compared only against the
        donor IN THE TREE, which is a different question with a different answer every time somebody
        else's commit touches games/aoc, and a donor that moved was reported as "pinned donor files
        changed in the tree" — reading like a corrupted copy when it is an update available. The two are
        separate tests now."""
        manifest = donor_pin()
        assert manifest['commit'] and len(manifest['commit']) == 40
        assert manifest['files'], 'the manifest records no file'
        gone, drifted, unchanged = undeclared_changes(manifest)
        assert not gone, f'copied files are missing from games/hwde: {gone[:5]}'
        assert not drifted, (
            f'these copies are not the bytes they are pinned by: {drifted[:5]}. With an ours_sha256 that '
            'is an edit inside an adaptation of ours, and the story that made it has to re-pin the file; '
            'without one it is an undeclared change to the donor\'s bytes, or a wrong pin')
        assert not unchanged, ('these carry an ours_sha256 and are the donor\'s bytes exactly: '
                               f'{unchanged}. The manifest and COPIES.md both claim a change that is '
                               'not there')

    def test_the_manifest_and_the_document_declare_the_same_adaptations(self):
        """Two places say which copies we changed, and they are kept the same here: COPIES.md's table,
        which is what a person reads, and the ours_sha256 fields, which are what the check uses. Adapt a
        fourteenth file and write it down in only one of them and this is what fires."""
        manifest = donor_pin()
        pinned, declared = ours_pinned(manifest), adapted()
        assert pinned == declared, (
            f'pinned by our own content but not in COPIES.md\'s table: {sorted(pinned - declared)}; '
            f'declared adapted but with no pin of ours: {sorted(declared - pinned)}')
        # 13 until 2026-11-29, 15 since. The first build found two per-game adaptations nobody had
        # done: the donor's build_ipa_from_nsp.py, which E0 had already named, and app/launcher.c,
        # which was not in this game at all. The number is written by hand on purpose -- moving it
        # has to be a declared act, not a side effect.
        # 16 until 2026-12-01, 17 since: hle_movie.c, for SDK 3's two-argument movie::Decoder constructor.
        # 19 until 2026-12-03, 20 since: front_settings.h, for the movie's own four fields in DmMacSettings
        # (S9). The movie had to become fields of its own, because folding it into the game's picture or
        # its FPS is the one thing the panel must not do.
        # 23 until 2026-12-04, 26 since (S11): runtime/gfx/tools/dmsh_chain.py, and the two files it generates,
        # runtime/gfx/tools/dmsh_chain.lock and runtime/gfx/nvn/dmsh_chain.h (V moved 37275f7782d0 -> b81744968b78). The chain measured three DLLs
        # beside a generic .NET launcher; the translator is now one program compiled ahead of time, so those
        # DLLs are gone and it measures the program. The donor still loads DLLs, so the edit is ours.
        # 20 until 2026-12-03, 23 since (S11): prebuilt/macos-arm64/SHA256SUMS, prebuilt/macos-arm64/README.md
        # and THIRD_PARTY_NOTICES.md. The extractor stopped being a .NET program the player's Mac has to run,
        # and the binary this repository now compiles itself has to be recorded somewhere a person reads: its
        # digest, its provenance, and what it redistributes. Three donor files, three declared adaptations.
        # 26 until 2026-12-04, 30 since (S12 E2): runtime/host/haptics_apple.m, runtime/host/hle_haptics.c,
        # runtime/host/hle_haptics.h and runtime/host/tests/t_haptics_apple.m. The rumble's failure said only the system's localized sentence,
        # so the log never named the call site, the engine or its age, and a session with no errors could
        # not be told from a session with no requests. Instrumentation only: no conduct changed.
        assert len(declared) == 30, f'the number of adapted copies moved: {len(declared)}'
        # the two counts README.md gives a reader, measured rather than typed
        readme = (GAME / 'README.md').read_text()
        where = {}
        for destination in declared:
            where[destination.split('/')[0]] = where.get(destination.split('/')[0], 0) + 1
        assert sum(where.values()) == len(declared), where
        assert f'**{where["runtime"]} of its files are adapted**' in readme, \
            f'README.md does not say {where["runtime"]} adapted files under runtime/'
        # Counted per top folder rather than as "everything else is scripts/", which stopped being true
        # on 2026-11-29 when the donor's build script became the fourteenth adaptation (2026-11-29).
        assert f'({where["scripts"]} more are under `scripts/`, {where["third_party"]} under ' \
               f'`third_party/nxnative/` and {where["app"]} under `app/`)' in readme, \
            f'README.md does not match {where}'
        for entry in manifest['files']:
            if 'ours_sha256' in entry:
                assert len(entry['ours_sha256']) == 64, entry['destination']
                assert entry['ours_sha256'] != entry['sha256'], (
                    f'{entry["destination"]}: our pin is the donor\'s own hash, so it pins nothing')

    def test_the_pinned_hashes_are_the_donor_at_the_pinned_commit(self):
        """The manifest's 460 hashes are checked against git, not believed. Every other test here takes
        them as the donor's bytes at `commit`; nothing until now read that commit to see whether they
        are. One `git cat-file --batch` pass over the lot, 0.06 s.

        Without this the pin is only internally consistent: a hash typed wrong, or a manifest built from
        a different revision than the one it names, would pass everything and quietly make 'the donor at
        the pinned commit' mean nothing.
        """
        manifest = donor_pin()
        gone, wrong = pins_at_commit(manifest)
        assert not gone, f'the pinned commit does not carry these files: {gone[:5]}'
        assert not wrong, (f'these pins are not the donor\'s bytes at {manifest["commit"][:12]}: '
                           f'{wrong[:5]}. The manifest names a revision its hashes did not come from')

    def test_the_integrity_check_fires_when_it_should(self):
        """The positive control's negatives, in four parts. Compared against the DONOR instead, exactly
        the fourteen adaptations come back, which proves the comparison runs and is also the measure of
        what the old exemption hid. Then each of the fourteen is reded on its own twice: once by
        doctoring its pin, and once by a real one-byte edit to a COPY of the file, so the check is shown
        to read the file's current bytes and not merely to compare two strings. Last, an ours_sha256 that
        is the donor's own hash has to come back as a claimed change that is not there."""
        manifest = donor_pin()
        # held before anything below runs, so "the checkout was written to" at the end is measured and
        # not assumed. Read inside the test, not at module scope: the root suite's bridge imports this
        # module out of a PARTIAL copy of the game, where COPIES.md is not there to read
        was = {d: digest(GAME / d) for d in sorted(adapted())}
        _gone, drifted, _unchanged = undeclared_changes(manifest, ignore_ours=True)
        assert sorted(drifted) == sorted(adapted()), (
            'compared against the donor, the files that differ are not the ones COPIES.md declares: '
            f'{sorted(drifted)} against {sorted(adapted())}')
        for destination in sorted(adapted()):
            doctored = {'commit': manifest['commit'],
                        'files': [dict(e) for e in manifest['files']
                                  if e['destination'] == destination]}
            doctored['files'][0]['ours_sha256'] = '0' * 64
            _gone, drifted, _unchanged = undeclared_changes(doctored)
            assert drifted == [destination], f'our own pin does not bite on {destination}'
        # The edit goes into a COPY in a temporary directory, never into this checkout: a test that edits
        # a tracked source and restores it afterwards leaves the tree mutated if it is interrupted, and
        # can be read by a build or another session while it is
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            only = {'commit': manifest['commit'],
                    'files': [dict(e) for e in manifest['files'] if e['destination'] in adapted()]}
            assert len(only['files']) == 30, len(only['files'])
            for entry in only['files']:
                target = root / entry['destination']
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes((GAME / entry['destination']).read_bytes())
            assert undeclared_changes(only, root) == ([], [], []), 'the copies are not clean to start'
            for entry in only['files']:
                target = root / entry['destination']
                kept = target.read_bytes()
                target.write_bytes(kept + b'\n')
                _gone, drifted, _unchanged = undeclared_changes(only, root)
                assert drifted == [entry['destination']], \
                    f'a one-byte edit inside {entry["destination"]} is not caught'
                target.write_bytes(kept)
            assert undeclared_changes(only, root) == ([], [], []), 'the copies were not put back'
        assert was == {d: digest(GAME / d) for d in sorted(adapted())}, 'the checkout was written to'
        claimed = {'commit': manifest['commit'],
                   'files': [dict(e) for e in manifest['files']
                             if e['destination'] not in adapted()][:1]}
        claimed['files'][0]['ours_sha256'] = claimed['files'][0]['sha256']
        _gone, _drifted, unchanged = undeclared_changes(claimed)
        assert unchanged == [claimed['files'][0]['destination']], \
            'a file pinned as ours that is the donor\'s bytes exactly is not reported'

    def test_the_two_new_checks_report_instead_of_blowing_up(self):
        """The two checks E-COPIES-1 added, driven to failure on purpose and read. The controls inside
        them exercise undeclared_changes directly, which is not the same as reaching the assertion: a
        name left out of scope by a refactor would raise NameError in place of the message, exactly when
        somebody needs to read it. Nothing on disk is touched -- donor_pin is what gets doctored."""
        manifest = donor_pin()
        one = sorted(adapted())[0]
        doctored = {'commit': manifest['commit'], 'files': [dict(e) for e in manifest['files']]}
        for entry in doctored['files']:
            if entry['destination'] == one:
                del entry['ours_sha256']
        self.patch(sys.modules[__name__], 'donor_pin', lambda: doctored)

        try:
            self.test_every_copy_is_the_bytes_of_its_own_pin()
        except AssertionError as error:
            said = str(error)
        else:
            raise AssertionError('a copy with no pin of its own was accepted')
        assert one in said and 'not the bytes they are pinned by' in said, said

        try:
            self.test_the_manifest_and_the_document_declare_the_same_adaptations()
        except AssertionError as error:
            said = str(error)
        else:
            raise AssertionError('an adaptation declared with no pin of ours was accepted')
        assert one in said and 'with no pin of ours' in said, said

    def test_the_repin_tool_writes_nothing_until_it_is_told_to(self):
        """The cost of closing the exemption is one command, so that command has to be safe to run by
        reflex. Without --write it prints and stops, and its exit code is non-zero so a job notices; the
        manifest's bytes are compared before and after to say it. It also refuses to pin a file COPIES.md
        does not declare, and drops a pin for one that stops being declared: the document comes first.

        The last part is the case the auditor found on 2026-11-29: a file the document DOES declare and
        that is not in the checkout. There are no bytes to pin it by, and the tool used to announce it as
        a DROP, skip it in apply() and exit 0 from --write — reporting a pin it had not written, with the
        stale one still in place. It has to refuse instead, and refuse even when there is other work to
        do, which is why the copy below also has one pin genuinely stale."""
        manifest_path = GAME / 'third_party/aoc-import.json'
        before = manifest_path.read_bytes()
        run = subprocess.run([sys.executable, str(GAME / 'scripts/repin_copies.py')],
                             capture_output=True, text=True)
        assert run.returncode == 0, run.stdout + run.stderr   # nothing stale right now
        assert 'pinned by its own bytes already' in run.stdout, run.stdout
        assert manifest_path.read_bytes() == before, 'the dry run wrote the manifest'

        sys.path.insert(0, str(GAME / 'scripts'))
        import repin_copies
        manifest, declared = donor_pin(), adapted()
        assert repin_copies.stale(manifest, declared) == [], 'the tree is not pinned as it stands'
        # a file whose pin is stale, a file declared with no pin, and a pin for a file not declared
        doctored = {'commit': manifest['commit'], 'files': [dict(e) for e in manifest['files']]}
        by = {e['destination']: e for e in doctored['files']}
        one, two = sorted(declared)[0], sorted(declared)[1]
        by[one]['ours_sha256'] = '0' * 64
        del by[two]['ours_sha256']
        plain = next(d for d in by if d not in declared)
        by[plain]['ours_sha256'] = '0' * 64
        got = {d: (was, now) for d, was, now in repin_copies.stale(doctored, declared)}
        assert set(got) == {one, two, plain}, sorted(got)
        assert got[one] == ('0' * 64, digest(GAME / one)), got[one]
        assert got[two] == (None, digest(GAME / two)), got[two]
        assert got[plain] == ('0' * 64, None), got[plain]
        fixed = {e['destination']: e for e in repin_copies.apply(doctored, declared)['files']}
        assert fixed[one]['ours_sha256'] == digest(GAME / one)
        assert fixed[two]['ours_sha256'] == digest(GAME / two)
        assert 'ours_sha256' not in fixed[plain], 'a file COPIES.md does not declare was given our pin'
        assert manifest_path.read_bytes() == before, 'the manifest was written'

        root = self.tmp / 'game'                      # a copy: `one` is left out of it, `two` is edited
        (root / 'third_party').mkdir(parents=True)
        copy_manifest = root / 'third_party/aoc-import.json'
        copy_manifest.write_bytes(before)
        for destination in sorted(declared)[1:]:
            (root / destination).parent.mkdir(parents=True, exist_ok=True)
            (root / destination).write_bytes((GAME / destination).read_bytes())
        (root / two).write_bytes((GAME / two).read_bytes() + b'\n')
        self.patch(repin_copies, 'GAME', root)
        self.patch(repin_copies, 'MANIFEST', copy_manifest)
        self.patch(repin_copies, 'adapted', lambda: declared)
        self.patch(sys, 'argv', ['repin_copies.py', '--write'])
        assert repin_copies.missing(declared) == [one], repin_copies.missing(declared)
        assert [d for d, _was, _now in repin_copies.stale(json.loads(before), declared)] == [two], \
            'the stale pin the refusal has to take precedence over is not there'
        assert repin_copies.main() == 2, 'a declared file that is not in the checkout did not refuse'
        assert f'MISSING {one}' in self.printed(), self.printed()
        assert 'written' not in self.printed().rsplit('MISSING', 1)[1].replace('nothing written', ''), \
            'it reported writing a pin it could not write'
        assert copy_manifest.read_bytes() == before, '--write wrote the manifest anyway'
        with self.assertRaises(FileNotFoundError):
            repin_copies.apply(json.loads(before), declared)

    def test_the_pin_check_fires_on_a_hash_that_is_not_the_donor_s(self):
        """Same for the pin reading: change one hash and that entry has to come back wrong; name a path
        the commit does not carry and it has to come back gone."""
        manifest = donor_pin()
        doctored = {'commit': manifest['commit'],
                    'files': [dict(e) for e in manifest['files'][:4]]}
        doctored['files'][2]['sha256'] = '0' * 64
        gone, wrong = pins_at_commit(doctored)
        assert gone == [] and wrong == [doctored['files'][2]['source']], (gone, wrong)
        doctored['files'][1]['source'] = 'games/aoc/runtime/a-file-that-never-existed.c'
        gone, wrong = pins_at_commit(doctored)
        assert gone == ['games/aoc/runtime/a-file-that-never-existed.c'], gone

    def test_the_pin_check_reports_instead_of_blowing_up(self):
        """The diagnostic has to render. The control above drove `pins_at_commit` directly and never
        reached the assertion, so a name left out of scope by a refactor (`manifest`, 2026-11-27) would
        have raised NameError in place of the message, exactly when somebody needed to read it. This
        one makes the real test fail on purpose and reads what comes out."""
        manifest = donor_pin()
        doctored = {'commit': manifest['commit'], 'files': [dict(e) for e in manifest['files'][:3]]}
        doctored['files'][1]['sha256'] = '0' * 64
        self.patch(sys.modules[__name__], 'donor_pin', lambda: doctored)
        try:
            self.test_the_pinned_hashes_are_the_donor_at_the_pinned_commit()
        except AssertionError as error:
            said = str(error)
        else:
            raise AssertionError('a pin that is not the donor\'s bytes was accepted')
        assert manifest['commit'][:12] in said, said
        assert doctored['files'][1]['source'] in said, said

    def test_a_donor_file_that_moved_since_the_pin_is_recorded(self):
        """The donor is somebody else's folder and it moves on its own. A moved file is an UPDATE
        AVAILABLE, not a corrupted copy, so this does not ask for the copy to be refreshed — it asks for
        the movement to be written down, with the evidence that makes the record falsifiable:

          now_sha256  the donor's content today. A FURTHER move reds this test again, so a record cannot
                      cover updates nobody has looked at.
          since       a commit that really touched that file (checked against git, not believed).
          what        what the change does, and anything it gets wrong, read before it is described.
          decision    taken and re-pinned, or deliberately not taken. Pending is a decision too, and it
                      says whose it is.
        """
        manifest = donor_pin()
        gone, moved = [], {}
        for entry in manifest['files']:
            source = REPO / entry['source']
            if not source.is_file():
                gone.append(entry['source'])
            elif digest(source) != entry['sha256']:
                moved[entry['source']] = entry
        assert not gone, f'pinned donor files are gone from the repository: {gone[:5]}'
        recorded = {r['source']: r for r in manifest.get('donor_moved', [])}
        assert sorted(moved) == sorted(recorded), (
            'the donor moved under files this game copied and it is not written down (or a record is '
            f'stale). Moved: {sorted(moved)}. Recorded: {sorted(recorded)}. This is an update '
            'available, not a corrupted copy: record it in aoc-import.json donor_moved, with the '
            'decision, or take it and re-pin')
        for source, record in recorded.items():
            entry = moved[source]
            assert record['destination'] == entry['destination'], source
            assert record['pinned_sha256'] == entry['sha256'], f'{source}: the record contradicts the pin'
            assert record['now_sha256'] == digest(REPO / source), \
                f'{source}: the donor moved AGAIN since this record was written'
            for field in ('what', 'decision'):
                assert record.get(field, '').strip(), f'{source}: the record says no {field}'
            touched = subprocess.run(['git', 'diff-tree', '-r', '--no-commit-id', '--name-only',
                                      record['since'], '--', source],
                                     cwd=REPO, capture_output=True, text=True)
            assert touched.stdout.strip() == source, \
                f'{source}: {record["since"][:12]} is not a commit that touched it'
            copies = (GAME / 'third_party/COPIES.md').read_text()
            assert record['destination'] in copies and record['since'] in copies, \
                f'{source}: COPIES.md does not carry this movement, and that is where a person looks'

    def test_every_copied_file_is_in_the_manifest(self):
        manifest = json.loads((GAME / 'third_party/aoc-import.json').read_text())
        recorded = {e['destination'] for e in manifest['files']}
        ours = {'README.md', 'docs/reference/game-facts.md', 'docs/reference/nvn-abi.md',
                'build.py',                              # ours: the MNG Launcher's adapter to this game's two scripts
                '.gitignore',                            # ours: what never belongs in the checkout, including this port's own two test binaries
                'third_party/COPIES.md',
                'third_party/aoc-import.json', 'third_party/hwde-profile-import.json',
                'assets/expected-1.0.1.json', 'assets/nvn-abi.json', 'assets/first-boot.json',
                'scripts/extract_hwde.py', 'scripts/abi_gate.py', 'scripts/repin_copies.py',
                'scripts/boot_report.py',                # ours: what the first boot needs, and what it said
                'scripts/abi_report.py', 'scripts/abi_rooms.py', 'scripts/nvn_slots.py',
            'scripts/service_surface.py', 'scripts/service_layout.py',
            'scripts/service_fields.py',
            'scripts/channel_probe.py',              # ours: S8, whether a pipeline and a compute shader
                                                     # cross into the shared channel's formats and come back
            'docs/reference/service-surface.md',
                'runtime/games/0100AE00096EA000/game.tsv',
                'runtime/games/0100AE00096EA000/glslc_capture.tsv',
                'runtime/games/0100AE00096EA000/pso_manifest.tsv',   # ours: merged from recorded sessions by scripts/pso_seed.py
                'runtime/gfx/tests/t_dpool.c',           # ours: the descriptor-pool side table's test
                'runtime/gfx/tests/t_nv_meminfo.c',      # ours: the two nv:: memory-info readers' test
                'runtime/host/tests/t_audren_lock.c',   # ours: the audren update lock, measured before either mutex pair is resolved
                'runtime/host/tests/t_audio_buf.c',      # ours: the AudioOutBuffer side table's test
                'runtime/host/tests/t_movie.c',          # ours: the movie decoder's constructor take-overs
                'runtime/host/tests/t_audren_sys.c',     # ours: the AudioRenderSystem offset, measured off the SDK's prologue
                'runtime/host/tests/t_movie_stats.c',    # ours: S9, what the settings panel is told about a movie
                'tests/panel_movie_probe.m',             # ours: S9, the real panel built and read in three states
                'prebuilt/macos-arm64/nx_extract',       # ours: S11, the extractor compiled here by NativeAOT,
                                                         # so the player's Mac runs no .NET to read the card
                'prebuilt/macos-arm64/dmsh_xlate/dmsh_xlate',
                                                         # ours: S11, the shader translator, the same way. It
                                                         # replaced 12 copied files (a .NET apphost and its
                                                         # DLLs, declared from games/aoc) with one program
                                                         # compiled from nxnative's pinned source plus this
                                                         # port's patch -- so the chain now fingerprints the
                                                         # program that runs, not DLLs beside a generic host
                'prebuilt/macos-arm64/dotnet-runtime.LICENSE',   # ours: the MIT text that binary links in
                'tools/nx_extract/publish_native.sh',    # ours: S11, the only way to rebuild that binary, and
                                                         # a development tool -- no build of the game runs it
                'tools/dmsh_xlate/publish_native.sh',    # ours: S11, the same for the shader translator -- it
                                                         # builds nxnative's pinned source, which this
                                                         # repository deliberately does not carry, so the
                                                         # script is the whole record of how that binary is
                                                         # made and what it is verified against
                'tools/dmsh_xlate/patches/0001-fetch1d-json-without-the-generic-add.patch',
                                                         # ours: S11, the one line of that pinned source this
                                                         # port changes. NativeAOT has no JsonTypeInfo for
                                                         # System.Int32, so the fetch1d reflection threw and
                                                         # 20 of 61 jobs wrote no .res.json (2026-12-04). The
                                                         # script applies it to a copy, after checking the
                                                         # sources against the pin, so provenance is the
                                                         # commit AND this patch, both printed when it builds
                'runtime/gfx/nvn/nvn_abi_assert.h'}      # generated by abi_gate.py --emit-header
        # Only this game's python tests are out of scope, not any path with "tests" in it: the donor's own C
        # test bank under runtime/gfx/tests IS in the manifest (44 files), and excluding it by name made a
        # stray file there invisible to this check. Build output is named rather than ignored by pattern:
        # runtime/host/gen holds the generated game profile and the test bank's binaries have no suffix.
        def accounted_elsewhere(rel):
            return (rel.startswith('tests/') or rel.endswith('.pyc') or rel.startswith('runtime/host/gen/')
                    # the host test bank writes its binaries into runtime/host/tests/build/, which the
                    # root .gitignore already names as build output; until 2026-12-01 this reading did not,
                    # so running `make -C runtime/host/tests run` turned this check red
                    or rel.startswith('runtime/host/tests/build/')
                    or (rel.startswith('runtime/gfx/tests/')
                        and ('.dSYM/' in rel or '.' not in rel.rsplit('/', 1)[1])))
        on_disk = {p.relative_to(GAME).as_posix() for p in GAME.rglob('*')
                   if p.is_file() and not accounted_elsewhere(p.relative_to(GAME).as_posix())}
        unaccounted = on_disk - recorded - ours
        assert not unaccounted, f'files that are neither copied nor ours: {sorted(unaccounted)[:8]}'

    def test_the_donor_profile_folder_was_not_copied(self):
        assert not (GAME / 'runtime/games/01002B00111A2000').exists(), "the donor's own profile must not be here"


    # ---------------------------------------------------------------- version pins

    def test_pins_identify_1_0_1_and_the_base_is_named(self):
        import inspect_inputs as ii
        assert ii.TITLE == '0100AE00096EA000'
        assert set(ii.VERSIONS) == {'1.0.1'}
        assert ii.VERSIONS['1.0.1']['code'] == 65536
        try:
            ii.version_of(ii.BASE_ONLY['main'] + '0' * 32)
        except ValueError as error:
            message = str(error)
            assert '1.0.0' in message and 'BOTH' in message, message
        else:
            raise AssertionError('the base game must not be accepted as 1.0.1')

    def test_update_replaces_main_only(self):
        """The pins must keep saying that sdk, subsdk0 and subsdk1 are the base game's own builds: the whole
        merged-cartridge check rests on main alone telling the versions apart."""
        import inspect_inputs as ii
        pins = load('expected-1.0.1.json')
        assert pins['version'] == '1.0.1' and pins['version_code'] == 65536
        assert pins['modules']['main']['build_id'].startswith(ii.VERSIONS['1.0.1']['main'])
        for name, prefix in ii.COMMON.items():
            assert pins['modules'][name]['build_id'].startswith(prefix), name
        assert 'build ID' in pins['base_update_composition']

    def test_pinned_build_ids_are_the_whole_32_byte_field(self):
        pins = load('expected-1.0.1.json')
        for name, module in pins['modules'].items():
            assert len(module['build_id']) == 64, f'{name}: build_id must be the whole 32-byte field'

    def test_an_unpacked_romfs_is_checked_against_the_pinned_manifest(self):
        """The 12.75 GB tree is not pinned by a hash of its own, and must not be: a pin computed from the
        extraction it then verifies says nothing. What is pinned is nx_extract's MANIFEST of the same
        card, by its own SHA-256, and the manifest carries every file's path, size and first 32 bytes —
        so the tree is checked row by row against rows that chain to the asset.

        This drives that check on a tree of four files and then reds it five ways. Not a hash of the
        tree: a file whose first 32 bytes were replaced and whose size is unchanged is exactly what the
        per-file row catches and what totals never would."""
        import inspect_inputs as ii
        root = self.tmp / 'RomFS'
        (root / 'sound').mkdir(parents=True)
        bodies = {'sound/BGMProduct.g1l': b'G1L_' + bytes(range(60)),
                  'data.bin': bytes(range(40)),
                  'a/b/deep.bin': b'deep' * 16,
                  'tiny': b'xy'}
        for name, body in bodies.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(body)
        def manifest_for(rows):
            path = self.tmp / f'romfs_manifest_{len(list(self.tmp.glob("romfs_manifest_*")))}.tsv'
            path.write_text('# path\tbytes\tfirst 32 bytes (hex)\n' + ''.join(
                f'/{name}\t{len(body)}\t{body[:32].hex()}\n' for name, body in rows.items()))
            return path
        good = manifest_for(bodies)
        assert ii.tree_against_manifest(root, good) == 4
        if hasattr(hashlib, 'file_digest'):      # inspect_inputs.sha256 wants 3.11; this repo's python3 is 3.9
            assert ii.romfs_manifest_file(good) == dict(
                form='manifest', files=4, bytes=sum(len(b) for b in bodies.values()), sha256=ii.sha256(good))

        def refused(what, manifest=None, then=None):
            try:
                ii.tree_against_manifest(root, manifest or good)
            except ValueError as error:
                assert what in str(error), f'{what!r} not in {str(error)!r}'
            else:
                raise AssertionError(f'not caught: {what}')
            finally:
                if then:
                    then()
        gone = root / 'tiny'
        body = gone.read_bytes()
        gone.unlink()
        refused('missing from the tree', then=lambda: gone.write_bytes(body))
        stray = root / 'not-in-the-manifest'
        stray.write_bytes(b'!')
        refused('in the tree and not in the manifest', then=stray.unlink)
        bigger = dict(bodies, tiny=b'xyz')                        # the manifest says 3 bytes, disk has 2
        refused('not the size the manifest records', manifest=manifest_for(bigger))
        rows = dict(bodies)                                       # same length, different first 32 bytes
        rows['data.bin'] = bytes(range(40, 80))
        refused('first 32 bytes', manifest=manifest_for(rows))
        broken = self.tmp / 'broken.tsv'
        broken.write_text('# path\tbytes\thead\n/data.bin\n')
        refused('malformed romfs manifest row', manifest=broken)
        assert ii.tree_against_manifest(root, good) == 4, 'the controls left the tree changed'

        # The scope, proven rather than described: a body rewritten PAST its first 32 bytes, at the same
        # size, passes. No per-file digest is in the manifest, so this chain cannot see it, and the only
        # honest thing to do is say so wherever the result is reported -- which is what ROMFS_SCOPE is
        # for, and why this asserts the constant says 'not verified' and not just what was compared.
        deep = root / 'a/b/deep.bin'
        kept = deep.read_bytes()
        deep.write_bytes(kept[:32] + b'TAMPERED' * 4)
        assert len(deep.read_bytes()) == len(kept)
        assert ii.tree_against_manifest(root, good) == 4, 'the first 32 bytes are the whole of its reach'
        deep.write_bytes(kept)
        scope = ii.ROMFS_SCOPE.lower()
        assert 'first 32 bytes' in scope and 'not' in scope and 'verified' in scope, ii.ROMFS_SCOPE
        assert 'no per-file digest' in scope, ii.ROMFS_SCOPE

    @unittest.skipUnless(os.environ.get('HWDE_EXTRACT'),
                         'HWDE_EXTRACT must name an extracted root (extract_hwde.py --out <...>/extract)')
    def test_the_extraction_on_this_machine_verifies_through_that_chain(self):
        """The same thing on the real card, which is what the fast test above cannot reach: 8698 files
        and 13.69 GB, with the pin, the manifest and the tree all three present. And the chain's own
        controls — a manifest that is not the pinned one, and no manifest at all, must both refuse."""
        import inspect_inputs as ii
        root = Path(os.environ['HWDE_EXTRACT']).expanduser().resolve()
        pins_path = ii.pins_of(ii.VERSIONS['1.0.1'])
        pins = json.loads(pins_path.read_text())
        report = ii.inspect(root, pins_path)
        rom = report['romfs']
        assert report['version'] == '1.0.1', report['version']
        assert rom['form'] == 'directory', rom['form']
        assert (rom['files'], rom['bytes']) == (pins['romfs']['files'], pins['romfs']['bytes'])
        assert pins['romfs']['sha256'][:16] in rom['verified_against'], rom['verified_against']
        assert str(rom['files']) in rom['verified_against']
        # and the report carries the limit of that check beside the claim, never the claim alone
        assert rom['verification_scope'] == ii.ROMFS_SCOPE, rom.get('verification_scope')
        doctored = self.tmp / 'doctored-pins.json'
        pins['romfs'] = dict(pins['romfs'], sha256='0' * 64)
        doctored.write_text(json.dumps(pins))
        for pin_file, said in ((doctored, 'not the pinned one'),):
            try:
                ii.inspect(root, pin_file)
            except ValueError as error:
                assert said in str(error), str(error)
            else:
                raise AssertionError(f'not caught: {said}')
        moved = root / 'romfs_manifest.tsv'
        kept = moved.read_bytes()                      # the extraction is the owner's: put it back
        try:
            moved.unlink()
            try:
                ii.inspect(root, pins_path)
            except ValueError as error:
                assert 'carries none' in str(error), str(error)
            else:
                raise AssertionError('an unpacked tree with no manifest beside it was accepted')
        finally:
            moved.write_bytes(kept)
        assert ii.sha256(moved) == json.loads(pins_path.read_text())['romfs']['sha256']

    def test_this_game_takes_no_add_on_content(self):
        import inspect_inputs as ii
        try:
            ii.inspect_dlc(GAME, ii.VERSIONS['1.0.1'])
        except ValueError as error:
            assert 'add-on' in str(error)
        else:
            raise AssertionError('add-on content must be refused')


    # ---------------------------------------------------------------- the profile

    def test_profile_carries_the_upstream_values(self):
        keys = profile_keys()
        assert keys['title_id'] == '0100AE00096EA000'
        assert keys['modules'] == 'main subsdk0 subsdk1 sdk'
        assert keys['pad_layout'] == 'full'
        assert keys['romfs_marker'] == 'sound/BGMProduct.g1l'
        assert keys['package'] == 'v65536'
        assert (keys['mem_reserve'], keys['mem_alias'], keys['mem_stack'],
                keys['app_pool'], keys['sys_resource']) == ('0x100000000', '0x10000000', '0x10000000',
                                                            '0xCD500000', '0x0')

    def test_profile_marks_the_memory_layout_unverified(self):
        """E0 established that three of these five are constants in profile_guess.py and that agreeing with
        upstream only reproduces its rules. The profile must not read as if they were measured."""
        text = (GAME / 'runtime/games/0100AE00096EA000/game.tsv').read_text()
        assert 'UNVERIFIED' in text
        assert 'profile_guess.py' in text
        assert 'does NOT corroborate' in text or 'not corroborate' in text

    def test_profile_records_its_upstream_pin(self):
        text = (GAME / 'runtime/games/0100AE00096EA000/game.tsv').read_text()
        pin = json.loads((GAME / 'third_party/hwde-profile-import.json').read_text())
        assert pin['commit'] in text
        assert len(pin['commit']) == 40
        assert pin['files'][0]['destination'] == 'runtime/games/0100AE00096EA000/game.tsv'
        assert pin['not_yet_copied'], 'the files later stories still need must stay listed'


    # ---------------------------------------------------------------- the ABI gate

    def test_gate_derivation_matches_the_pins(self):
        import abi_gate
        sizes = abi_gate.header_sizes()
        pairs = abi_gate.fits_pairs()
        pins = load('nvn-abi.json')
        used = {nvn for _, nvn, _ in pairs}
        no_storage = {n for n, p in pins['types'].items() if p['status'] == 'no_host_storage'}
        assert used == set(pins['types']) - no_storage, \
            "the pins and the host's FITS pairs disagree on which types are written"
        assert not (used & no_storage), ('a type the pins say the host keeps nothing inside still has a FITS '
                                        'pair, so a host structure is back inside the game\'s object')
        assert 'H' not in used, "the FITS macro's own definition must not count as a type"
        for name, pin in pins['types'].items():
            assert pin['header_size'] == sizes[name], name
            # no_host_storage is the one status with no host structure to measure: that is what it means
            assert bool(pin['host_structs']) == (name not in no_storage), name

    def test_the_gate_agrees_with_the_pins_as_they_stand(self):
        """Open only while every type is settled; the moment one is not, it must say so and fail."""
        pins = load('nvn-abi.json')
        unsettled = [n for n, p in pins['types'].items()
                     if p['status'] not in ('confirmed', 'not_created', 'no_host_storage') or
                     (p['status'] == 'confirmed' and p.get('game_size') is None)]
        result = subprocess.run([sys.executable, str(GAME / 'scripts/abi_gate.py')],
                                capture_output=True, text=True)
        if unsettled:
            assert result.returncode == 1, 'the gate must fail while a size is unconfirmed'
            assert 'GATE CLOSED' in result.stdout
        else:
            assert result.returncode == 0, result.stdout
            assert 'GATE OPEN' in result.stdout

    def test_every_size_records_where_it_was_read(self):
        """A number with no instruction behind it is a guess; the gate rejects it, and so does this. A type
        with no number has to say what is missing and how it would be settled, so the gap is readable."""
        import re
        pins = load('nvn-abi.json')
        for name, pin in pins['types'].items():
            status = pin['status']
            if status == 'confirmed':
                why = pin.get('justification') or ''
                assert why, f'{name}: no justification'
                assert '815a2c19d176789688ff33ea875c26c5' in why, f'{name}: the build is not named'
                assert re.search(r'0x[0-9a-f]{5,6}', why), f'{name}: no address in the justification'
                assert pin['game_size'] is not None, name
            elif status == 'not_created':
                assert pin['game_size'] is None, name
                assert pin.get('justification'), f'{name}: nothing says how that was established'
            elif status == 'no_host_storage':
                # The size was never established and is no longer needed. What has to be on the record instead
                # is where the state lives, what each of the six questions the route had to review was decided
                # to be, and how a re-introduced access is caught now that no FITS pair would catch it.
                assert pin['game_size'] is None, f'{name}: no size is needed, yet one is pinned'
                assert not pin['host_structs'], f'{name}: a host structure is still named as going inside it'
                why = pin.get('justification') or ''
                assert why, f'{name}: nothing records how writing nothing was established'
                assert '815a2c19d176789688ff33ea875c26c5' in why, f'{name}: the build is not named'
                assert 't_dpool.c' in why, f'{name}: the test that runs the entry points is not named'
                assert 'PROT_NONE' in why, f'{name}: nothing says the object was made inaccessible'
                for question in ('initialisation', 'queries', 'destruction', 'pointer_reuse',
                                 'concurrency', 'exhaustion', 'ids'):
                    assert pin.get('decisions', {}).get(question), f'{name}: {question} is not decided'
                control = pin.get('negative_control') or ''
                assert control, f'{name}: no negative control recorded'
                assert 'object_access' in control, f'{name}: the control does not name what performs it'
                assert pin.get('not_established'), f'{name}: the account of the unknown size was dropped'
                assert pin.get('how_to_measure_the_size_if_ever_needed'), \
                    f'{name}: the routes to an actual size were dropped rather than kept available'
            else:
                assert status == 'unknown', f'{name}: unexpected status {status}'
                assert pin['game_size'] is None, f'{name}: pending, yet a size is pinned'
                assert pin.get('justification') is None, f'{name}: pending, yet it carries a justification'
                assert pin.get('not_established'), f'{name}: pending with no account of what is missing'
                assert pin.get('how_to_settle'), f'{name}: pending with no way out recorded'

    def test_the_api_is_either_measured_or_declared_unread_with_its_evidence(self):
        pins = load('nvn-abi.json')
        api = pins['required_api']
        assert api['status'] in ('confirmed', 'not_queried'), api['status']
        assert api.get('justification'), 'the API carries no evidence'
        if api['status'] == 'not_queried':
            assert api['value'] is None, 'a value that is never read must not be pinned as if it were'
            import abi_gate
            assert 'device_api' not in abi_gate.profile_keys(), \
                'game.tsv pins an API the game never reads'

    def test_emitted_header_asserts_only_confirmed_sizes(self):
        import abi_gate
        pins = load('nvn-abi.json')
        destination = self.tmp / 'nvn_abi_assert.h'
        abi_gate.emit_header(destination)
        text = destination.read_text()
        confirmed = [n for n, p in pins['types'].items()
                     if p['status'] == 'confirmed' and p.get('game_size') is not None]
        assert text.count('_Static_assert') == sum(
            len(pins['types'][n]['host_structs']) for n in confirmed)
        for name, pin in pins['types'].items():
            if pin['status'] == 'not_created':
                assert name in text.split('never creates')[1], \
                    f'{name} is never created: the header must say so, not assert a size'
            elif pin['status'] == 'confirmed':
                assert f'<= {pin["game_size"]:#x}, "' in text, name
            elif pin['status'] == 'no_host_storage':
                assert name in text.split('keeps NO storage inside')[1], \
                    f'{name}: the header must say the host keeps nothing inside it, not assert a size'
                assert not pin['host_structs'], name
            else:
                assert name in text.split('still unconfirmed')[1], \
                    f'{name} has no size: the header must name it as unconfirmed, not assert anything'
                for host in pin['host_structs']:
                    assert f'sizeof({host}) <=' not in text, f'{name}: {host} is asserted anyway'

    def test_the_header_in_the_tree_is_the_one_the_pins_describe(self):
        """A stale generated header would assert against sizes that are no longer the confirmed ones."""
        import abi_gate
        fresh = self.tmp / 'nvn_abi_assert.h'
        abi_gate.emit_header(fresh)
        in_tree = GAME / 'runtime/gfx/nvn/nvn_abi_assert.h'
        assert in_tree.read_text() == fresh.read_text(), 'run abi_gate.py --emit-header on it'


    # ---------------------------------------------------------------- the host code is held back

    def test_build_and_run_refuse_while_the_gate_is_closed(self):
        """Both entry points must consult the gate, so neither can produce or run host code behind its back."""
        for script, needle in (('build_hwde.py', 'the ABI gate is closed'),
                               ('run_hwde.py', 'the ABI gate is closed')):
            text = (GAME / 'scripts' / script).read_text()
            assert 'abi_gate.py' in text, f'{script} does not consult the gate'
            assert needle in text, f'{script} does not refuse when the gate is closed'

    def test_only_the_declared_references_of_the_repository_reach_this_folder(self):
        """What of the repository may name this game, file by file.

        Until S10 this read "still preparation: nothing of the repository may build, package or ship this
        game", and three references were allowed. That premise is spent: the ABI gate is open, the owner
        authorised the build and the boot, the game reaches Select Mode and Legend Mode in combat, and he
        authorised the Launcher integration as S10 (2026-12-03). So the rule is no longer "nothing" -- it is
        this list. It is not a switch that lets any reference through: a file not named here still fails the
        gate, which is the point.

        What this list does NOT promise, said plainly because the earlier wording promised it (review,
        2026-12-03): the Launcher now does know how to build this game -- that is what the repo.GAMES and
        GAME_FOLDERS entries below are -- so "no job may build this game" stopped being true in this same
        story. It is still true that no job builds it other than through games/hwde/build.py, and that
        nothing of the donor's identity travels with the copies; both of those are checked below, by the
        front end's own assertions and by the pins. And the list is itemised by file: a new mention of this
        game inside a file already named here passes the gate, so reviewing those files stays a reader's job.

        The three the preparation allowed, each the repository's own rule rather than wiring:

        - tests/test_active_players.py requires every games/*/runtime/host/front_mac.m to report the day's
          active player and says so in a comment ("add it to STARTS"). The donor's copy came over
          reporting the donor's id, which would have made this game count as Age of Calamity; it now
          reports "hwde". Nothing builds that front end yet.
        - tests/test_hwde_source.py runs this folder's tests as a child process, the way TMNT's are run.
          Before S2 they were pytest and the gate ran none of them.
        - tools/translator_changes.json records the shader translator this folder carries, byte-identical
          to the donor's, because every translator in the repository has to be accounted for there.
        """
        allowed = {
            'tests/test_active_players.py', 'tests/test_hwde_source.py',
            # S10, the Launcher integration (story S10, 2026-12-03). The catalogue entry and the four readings
            # the pages need, and nothing else: each one is a page of the Launcher serving an app the owner
            # built himself, never a job that builds this game.
            'tools/builder/games.py',        # the catalogue entry: its folder, its save, its lock, its packaged cache
            'tools/builder/saves.py',        # PROFILE_ENV: the variable names the game's folder, not the save
            'tools/builder/game_state.py',   # the lock a running game holds, named by the entry
            'tools/builder/storage.py',      # no external shader cache: it ships inside the signed app
            'tools/builder_jobs/tabs.py',    # the pages' context: the one profile the game is using
            'tools/builder_jobs/tab_storage.py',   # the work folder alone, and why there is no cache row
            'tools/builder_jobs/installed.py',     # the Launcher looks for this app's bundle id
            'update_runtime.py',             # what tells the window a found app is this game, and asks for a full build
            'tests/test_launcher_hwde.py',         # the entry, the window's wiring and the catalogue
            'tests/test_launcher_hwde_pages.py',   # the two pages in action: the lock, the profile, the cache
            # Carrying this folder in a released Launcher, which naming games/hwde/assets in the catalogue requires
            # (tests/test_launcher_source.py: carried code may not read a folder the Launcher leaves out).
            'tools/builder_jobs/repo.py',         # the games the Launcher carries, and this one's folder
            'tests/test_launcher_source.py',      # why this folder's gate may name the donor it was adapted from
            'tests/test_offline_store.py',        # this game's build folder, whose code downloads nothing
            'tests/test_packaging_standard.py',   # this game's packaging sources and its nine declared gaps
        }
        hits = []
        # The scripts of the root are read too (update_runtime.py names this game since S10): the rule is about
        # what of the repository reaches this folder, and a job at the root reaches it as much as one under tools/.
        roots = list((REPO / 'tools').rglob('*.py')) + list((REPO / 'tests').rglob('*.py')) + sorted(REPO.glob('*.py'))
        for path in roots:
            # the ledger is JSON, not code; it is checked below
            name = path.relative_to(REPO).as_posix()
            if name not in allowed and 'hwde' in path.read_text(errors='ignore'):
                hits.append(name)
        assert not hits, ('these files of the repository reference hwde and are not declared in this gate: '
                          f'{hits}. A reference is allowed by naming it here, with what it is for.')
        front = (GAME / 'runtime/host/front_mac.m').read_text()
        assert 'mng_active_start(@"hwde"' in front, 'the front end must report this game, not the donor'
        assert '@"aoc"' not in front, 'the donor id is still in the copy'
        ledger = json.loads((REPO / 'tools/translator_changes.json').read_text())['translators']
        ours = [k for k in ledger if k.startswith('games/hwde/')]
        # 2 until 2026-12-04, 1 since (S11): the translator was framework-dependent .NET, so the folder carried
        # a launcher AND the dmsh_xlate.dll it loaded, and both were recorded. It is now one program compiled
        # ahead of time, so there is one file to record. What used to hold it to the donor was byte equality
        # with games/aoc's; that cannot hold any more, because this program is compiled here from nxnative's
        # pinned source plus this port's patch. What replaces it is a measurement, not a hash: on the whole
        # corpus, in 250 translator calls, the two write 1,254 SPIR-V, 10 geometry .reader.spv and 1,254
        # .res.json byte for byte identical, with exit code 0 in all of them, so no player re-translates a
        # shader (games/hwde/docs/reference/game-facts.md, "E2 completa sobre el binario final"). The entry's
        # own necessary/evidence fields carry that; test_translator_changes.py is what holds them.
        assert ours == ['games/hwde/prebuilt/macos-arm64/dmsh_xlate/dmsh_xlate'], \
            f'the translator this folder carries must be recorded, and only it: {ours}'
        assert ledger[ours[0]]['code_sha256'] != \
            ledger['games/aoc/prebuilt/macos-arm64/dmsh_xlate/dmsh_xlate']['code_sha256'], \
            'this is the donor\'s program again: then it needs .NET, which the Launcher does not carry'
        last = ledger[ours[0]]['history'][-1]
        assert '1,254' in last['necessary'] and 'NativeAOT' in last['why'], \
            'the entry that made it ours must say why, and answer it with the comparison, not with a hash'


if __name__ == '__main__':
    unittest.main()
