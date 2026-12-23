"""tools/open_packages.py: every game builds from compressed packages (.nsz, .xcz) and, for the builds that take one title per
file, from a combined card; the build itself gets files it can read (the website's reports 343, 344, 352, 354-357, 367, 433)."""
import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools import open_packages  # noqa: E402
from tools.builder_jobs import build_job, classify, repo  # noqa: E402

SOURCE_NS = 1_700_000_000_123_456_789
FAKE_NSZ = '''#!/bin/sh
# nsz -D --keys <keys> -o <folder> <file>
echo "$@" >> "$(dirname "$0")/calls"
[ -e "$(dirname "$0")/fail" ] && { echo "Exception: nca hash mismatch"; exit 1; }
name=$(basename "$6"); case "$name" in *.xcz) out="${name%.xcz}.xci";; *) out="${name%.nsz}.nsp";; esac
tr a-z A-Z < "$6" > "$5/$out"
'''


class Temp(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.work = self.dir / 'work'
        self.bin = self.dir / 'env/bin'
        self.bin.mkdir(parents=True)
        (self.bin / 'nsz').write_text(FAKE_NSZ)
        (self.bin / 'nsz').chmod(0o755)

    def file(self, name):
        path = self.dir / name
        path.write_text('packed ' + name)
        os.utime(path, ns=(SOURCE_NS, SOURCE_NS))
        return str(path)

    def opened(self, game, argv):
        return open_packages.opened(game, argv, self.work, lambda: self.bin / 'python')

    def calls(self):
        log = self.bin / 'calls'
        return log.read_text().splitlines() if log.exists() else []


class Compressed(Temp):
    def test_the_base_the_update_and_an_add_on(self):
        argv = [self.file('base [v0].nsz'), '-k', 'prod.keys', '--update', self.file('up.nsz'), '--dlc', self.file('a.nsz'),
                '--dlc', self.file('b.nsp'), '--work', 'w', '-o', 'x.app']
        self.assertTrue(open_packages.needed('odyssey', argv))
        got = self.opened('odyssey', argv)
        self.assertEqual([Path(got[i]).name for i in (0, 4, 6, 8)], ['base [v0].nsp', 'up.nsp', 'a.nsp', 'b.nsp'])
        self.assertEqual(Path(got[0]).read_text(), 'PACKED BASE [V0].NSZ')
        self.assertEqual(got[1:4] + got[9:], argv[1:4] + argv[9:])
        for i in (0, 4, 6):                                  # a build tells its source by its time: the same in every build
            self.assertEqual(Path(got[i]).stat().st_mtime_ns, SOURCE_NS)
        self.assertEqual(len(self.calls()), 3)
        self.assertEqual(self.opened('odyssey', argv), got)  # a build that stopped: the files are there already
        self.assertEqual(len(self.calls()), 3)

    def test_a_compressed_card(self):
        got = self.opened('p5r', [self.file('card.xcz'), '-k', 'prod.keys'])
        self.assertEqual(Path(got[0]).name, 'card.xci')

    def test_what_a_build_opens_itself_is_left_to_it(self):
        base, packed = self.file('base.nsp'), self.file('p.nsz')
        for game in ('totk', 'botw', 'unicorn'):
            self.assertFalse(open_packages.needed(game, [base, '-k', 'k', '--update', packed]), game)
        self.assertTrue(open_packages.needed('totk', [packed, '-k', 'k']))
        self.assertTrue(open_packages.needed('botw', [base, '-k', 'k', '--dlc', packed]))

    def test_plain_packages_change_nothing(self):
        for game in repo.GAMES:
            self.assertFalse(open_packages.needed(game, [self.file('base.nsp'), '-k', 'k', '--update', self.file('u.nsp')]), game)

    def test_a_damaged_package_stops_with_its_name_and_the_tool_s_words(self):
        (self.bin / 'fail').touch()
        with self.assertRaisesRegex(ValueError, r'(?s)up\.nsz could not be decompressed.*nca hash mismatch'):
            self.opened('odyssey', [self.file('base.nsp'), '-k', 'k', '--update', self.file('up.nsz')])


class CombinedCard(Temp):
    fonts_unreadable = False

    def split(self, titles, update_version=None):
        """split_card.py's output, without a card (tests/test_card_with_update.py EachTitleAsAFile splits a small one), and
        the folder extract_shared_fonts.py makes; self.commands is what was run."""
        self.commands = []

        def run(cmd, log, words):
            self.commands.append([str(c) for c in cmd])
            folder = Path(cmd[cmd.index('--output') + 1])
            folder.mkdir(parents=True)
            if '--xci' in cmd:
                if self.fonts_unreadable:
                    raise ValueError(f'{words} (full output: {log})')
                (folder / 'manifest.json').write_text('{}')
                return
            rows = [dict(role=role, file=f'{role}-{i}.nsp', version=update_version if role == 'update' else 0)
                    for i, role in enumerate(titles)]
            for row in rows:
                (folder / row['file']).write_text(row['role'])
            (folder / 'split.json').write_text(json.dumps({'titles': rows, 'files': [r['file'] for r in rows]}))
        return mock.patch.object(open_packages, 'run', side_effect=run)

    def test_each_title_goes_to_the_build_as_a_file(self):
        with mock.patch.object(classify, 'card_titles', return_value=3), self.split(['base', 'update', 'dlc'], 1507328):
            got = self.opened('mk8dx', [self.file('card.xci'), '-k', 'k', '-o', 'x.app'])
            self.assertEqual([Path(got[i]).name for i in (0, 6, 8)], ['base-0.nsp', 'update-1.nsp', 'dlc-2.nsp'])
            self.assertEqual((got[5], got[7]), ('--update', '--dlc'))
            self.assertEqual(Path(got[0]).stat().st_mtime_ns, SOURCE_NS)

    def test_files_given_separately_win_and_a_build_without_add_ons_gets_none(self):
        update = self.file('u.nsp')
        with mock.patch.object(classify, 'card_titles', return_value=3), self.split(['base', 'update', 'dlc']):
            got = self.opened('lm3', [self.file('card.xci'), '-k', 'k', '--update', update])
        self.assertEqual(got[got.index('--update') + 1], update)
        self.assertNotIn('--dlc', got)

    def test_a_build_gets_only_what_it_has_an_option_for(self):
        """TMNT builds its base game only: games/tmnt/build.py has no --update."""
        for game, options in (('tmnt', []), ('eow', ['--update']), ('ssbu', ['--update', '--dlc'])):
            with self.subTest(game), mock.patch.object(classify, 'card_titles', return_value=3), \
                    self.split(['base', 'update', 'dlc'], 196608):
                argv = [self.file(f'{game}.xci'), '-k', 'k']
                got = open_packages.opened(game, argv, self.dir / f'work {game}', lambda: self.bin / 'python')
                self.assertEqual([a for a in got if a.startswith('--')], options)
                self.assertEqual(Path(got[0]).name, 'base-0.nsp')

    def test_an_update_the_build_does_not_take_is_left_out(self):
        """Metroid Dread is built as 1.0.0 without its update: a card with a version it does not build is that."""
        for version, given in ((327680, True), (65536, False)):
            with self.subTest(version=version), mock.patch.object(classify, 'card_titles', return_value=2), \
                    self.split(['base', 'update'], version):
                got = open_packages.opened('dread', [self.file('card.xci'), '-k', 'k'], self.dir / str(version),
                                           lambda: self.bin / 'python')
                self.assertEqual('--update' in got, given)

    def fonts(self, game, *more, ncas=112):
        """The fonts folder a build gets with a card of this many system update NCAs, and the commands run for it."""
        with mock.patch.object(classify, 'card_titles', return_value=2), self.split(['base', 'update'], 196608), \
                mock.patch.object(classify, 'card_update_ncas', return_value=ncas):
            card = self.file('card.xci')
            got = open_packages.opened(game, [card, '-k', 'k', *more], tempfile.mkdtemp(dir=self.dir), lambda: self.bin / 'python')
        reads = [c for c in self.commands if '--xci' in c]
        self.assertTrue(all(c[c.index('--xci') + 1] == card for c in reads), reads)
        return got[got.index('--shared-fonts') + 1] if '--shared-fonts' in got else None, len(reads)

    def test_the_card_s_own_system_fonts_go_with_it(self):
        """A build takes the system fonts from the card image it is given; split, its base game is an NSP, which holds none
        (a card sold with its update has them, one merged by a tool has not: an empty system update partition)."""
        folder, reads = self.fonts('eow')
        self.assertEqual(reads, 1)
        self.assertTrue((Path(folder) / 'manifest.json').is_file())
        self.assertEqual(self.fonts('eow', '--shared-fonts', '/given'), ('/given', 0))
        self.assertEqual(self.fonts('eow', '--firmware', '/fw'), (None, 0))
        self.assertEqual(self.fonts('eow', ncas=0), (None, 0))       # MNG Launcher gives the open-source ones
        self.assertEqual(self.fonts('dread'), (None, 0))             # reads no system fonts

    def test_fonts_that_cannot_be_read_do_not_stop_the_build_here(self):
        """Super Mario Party Jamboree goes on with the open-source ones; the others say which folder they need."""
        self.fonts_unreadable, said = True, io.StringIO()
        with contextlib.redirect_stdout(said):
            self.assertEqual(self.fonts('jamboree'), (None, 1))
        self.assertIn('the system fonts of card.xci could not be read', said.getvalue())

    def test_only_for_the_builds_that_take_one_title_per_file(self):
        card = self.file('card.xci')
        with mock.patch.object(classify, 'card_titles', return_value=2):
            self.assertEqual([g for g in repo.GAMES if open_packages.needed(g, [card, '-k', 'k'])],
                             [g for g in repo.GAMES if g in open_packages.ONE_TITLE])
        with mock.patch.object(classify, 'card_titles', return_value=1):
            self.assertFalse(open_packages.needed('mk8dx', [card, '-k', 'k']))

    def test_the_card_s_own_base_title(self):
        try:
            from games.acnh.tools import split_card
        except ImportError:
            self.skipTest('needs the cryptography package')
        titles = ['0100152000022000', '0100152000022800', '0100152000023001']
        records = [({'content_type': 1, 'title_id': t}, b'') for t in titles] + [({'content_type': 0, 'title_id': titles[0]}, b'')]
        card = Path(self.file('card.xci'))
        with mock.patch.object(split_card, 'container_entries', return_value=('xci', [])), \
                mock.patch.object(split_card, 'nca_inventory', return_value=records):
            self.assertEqual(split_card.base_title(card, {}), int(titles[0], 16))


class Wrapper(Temp):
    def run_main(self, code):
        seen = self.dir / 'seen.json'
        script = self.dir / 'build.py'
        script.write_text(f'import json,sys\njson.dump(sys.argv[1:], open({str(seen)!r}, "w"))\nprint("built")\nsys.exit({code})\n')
        with mock.patch.object(open_packages, 'python', lambda: self.bin / 'python'), \
                mock.patch.object(open_packages.opened, '__defaults__', (lambda: self.bin / 'python',)):
            got = open_packages.main(['--game', 'odyssey', '--work', str(self.work), '--', str(script), self.file('b.nsz'), '-k', 'k'])
        return got, json.loads(seen.read_text())

    def test_the_build_runs_and_its_files_go_afterwards(self):
        code, argv = self.run_main(0)
        self.assertEqual((code, Path(argv[0]).name, argv[1:]), (0, 'b.nsp', ['-k', 'k']))
        self.assertFalse((self.work / 'containers').exists())

    def test_a_build_that_stops_keeps_them_for_the_next_try(self):
        self.assertEqual(self.run_main(3)[0], 3)
        self.assertTrue((self.work / 'containers/base/b.nsp').is_file())

    def test_a_failure_is_the_error_line_the_launcher_shows(self):
        (self.bin / 'fail').touch()
        err = io.StringIO()
        with mock.patch.object(open_packages.opened, '__defaults__', (lambda: self.bin / 'python',)), mock.patch('sys.stderr', err), \
                mock.patch.object(subprocess, 'run', wraps=subprocess.run) as ran:
            self.assertEqual(open_packages.main(['--game', 'odyssey', '--work', str(self.work), '--', 'build.py', self.file('b.nsz'), '-k', 'k']), 1)
        self.assertTrue(err.getvalue().startswith('ERROR: b.nsz could not be decompressed'), err.getvalue())
        self.assertEqual(ran.call_count, 1)                  # the build was not started


class Launcher(Temp):
    def test_a_build_with_such_a_file_starts_through_it(self):
        base, plain = self.file('b.nsz'), self.file('b.nsp')
        script, argv = build_job.with_open_packages(Path('/r/build.py'), [base, '-k', 'k'], 'mk8dx', self.work)
        self.assertEqual(script, ROOT / 'tools/open_packages.py')
        self.assertEqual(argv, ['--game', 'mk8dx', '--work', str(self.work), '--', '/r/build.py', base, '-k', 'k'])
        self.assertEqual(build_job.with_open_packages(Path('/r/build.py'), [plain, '-k', 'k'], 'mk8dx', self.work),
                         (Path('/r/build.py'), [plain, '-k', 'k']))

    def item(self, name, role, title, version=0, game='odyssey', **more):
        return classify.Item(self.file(name), role, game=game, title=title, version=version, **more)

    def own(self, *items):
        plan = classify._plan(list(items))
        return [b for b in plan.blocks if b not in plan.keys_problems]

    def test_odyssey_asks_for_its_update_before_the_build(self):
        base, update = '0100000000010000', '0100000000010800'
        said = self.own(self.item('b.nsp', 'base', base))
        self.assertTrue(any('1.3.0 or 1.4.1' in b or '1.3.0 或 1.4.1' in b for b in said), said)
        self.assertEqual(self.own(self.item('b.nsp', 'base', base), self.item('u.nsz', 'update', update, 327680)), [])
        self.assertEqual(self.own(self.item('joined.nsp', 'base', base, holds_update=327680)), [])
        self.assertEqual(self.own(self.item('b.nsp', 'base', base, version=None)), [])   # no keys yet: told after them

    def test_a_combined_card_needs_no_separate_update(self):
        card = self.item('card.xci', 'base', '0100152000022000', game='mk8dx', holds_update=1507328)
        firmware = classify.Item('/fw', 'firmware')
        self.assertEqual(self.own(card, firmware), [])
        alone = self.item('b.xci', 'base', '0100152000022000', game='mk8dx')
        self.assertTrue(any('4.0.1' in b for b in self.own(alone, firmware)))


if __name__ == '__main__':
    unittest.main()
