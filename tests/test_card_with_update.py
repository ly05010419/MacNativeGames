"""A game file that holds the base game and its update (a card image of both, "1G+1U") is built as the update's version,
from that one file.

Issue #2629: Tears of the Kingdom with its 1.4.3 update on one card image was built as 1.0.0 without a word. The base
game's Program was read from the card, the update beside it was left out, and neither the build nor MNG Launcher said so;
the app was then "updated" as 1.0.0 whenever the same card was dropped again. Breath of the Wild has read its version from
the card since PR #682; Super Mario Bros. Wonder did as Tears of the Kingdom (its build: tests/test_mvdk_wonder_update.py).

The cards here are made up, a few KB each (tests/test_game_containers.py, tests/switch_packages.py): no game files, no
real keys."""
import contextlib
from dataclasses import asdict
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from test_game_containers import (AREA, EXEFS, HEADER, SCRIPTS, TITLE, TITLEKEK, bktr, card_with_update,  # noqa: E402
                                  nca, partition, romfs)
from test_updates import fake_venv  # noqa: E402
import build_app  # noqa: E402
from extract_exefs import container_entries, load_keys  # noqa: E402
from extract_update_romfs import merge  # noqa: E402
import switch_packages as sp  # noqa: E402
from tools.builder_jobs import build_job, classify  # noqa: E402

UPDATE_EXEFS = (('main', b'the main of the update'), ('main.npdm', b'the metadata of the update'))
WONDER = 0x010015100B514000


def keys_text():
    return '\n'.join(f'{n} = {k.hex()}' for n, k in
                     [('header_key', HEADER), ('key_area_key_application_00', AREA), ('titlekek_00', TITLEKEK)])


def base_files(title=TITLE):
    return [('base.nca', nca(title=title)), ('base-control.nca', nca(title=title, content=2)),
            ('base.cnmt.nca', nca(title=title, content=1))]


def update_files(title=TITLE, exefs=UPDATE_EXEFS):
    return [('update.nca', bktr(nca(title=title, exefs=exefs))), ('update-control.nca', nca(title=title, content=2)),
            ('update.cnmt.nca', nca(title=title + 0x800, content=1))]


class Files(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.root)
        self.keys = self.root / 'the keys'
        self.keys.write_text(keys_text())

    def card(self, name='card.xci', files=None):
        path = self.root / name
        path.write_bytes(card_with_update(files or base_files() + update_files()))
        return path


class Readers(Files):
    """games/totk/scripts: the update's Program is taken from the card as from an update package."""

    def extract(self, game, out, *more, script=SCRIPTS / 'extract_exefs.py'):
        done = subprocess.run([sys.executable, '-B', script, game, '--keys', self.keys, '--output', self.root / out / 'exefs',
                               *more], capture_output=True, text=True)
        return done, self.root / out / 'exefs/main'

    def test_the_update_s_code_and_the_base_game_s(self):
        for name, files in (('base first', base_files() + update_files()), ('update first', update_files() + base_files())):
            with self.subTest(order=name):
                card = self.card(f'{name}.xci', files)
                done, main = self.extract(card, f'{name} u', '--update')
                self.assertEqual(done.returncode, 0, done.stderr)
                self.assertEqual(main.read_bytes(), dict(UPDATE_EXEFS)['main'])
                done, main = self.extract(card, f'{name} b')
                self.assertEqual(done.returncode, 0, done.stderr)
                self.assertEqual(main.read_bytes(), dict(EXEFS)['main'])

    def test_what_holds_no_update_is_still_refused(self):
        for name, files, words in (
                ('the base game alone', base_files(), 'Expected a BKTR update'),
                ('two updates', base_files() + update_files() + [('again.nca', bktr(nca()))], 'Expected one update Program'),
                ('another game s update', update_files(WONDER), 'Update belongs to another game'),
                ('another game s update beside this game', base_files() + update_files(WONDER), 'Update belongs to another game')):
            with self.subTest(name):
                done, _ = self.extract(self.card(f'{name}.xci', files), name, '--update')
                self.assertNotEqual(done.returncode, 0)
                self.assertIn(words, done.stderr)

    def test_the_games_that_share_the_reader_name_their_title(self):
        """games/{wonder,mvdk,kirby}/scripts/extract_exefs.py: one file with Tears of the Kingdom's, not copies of it."""
        card = self.card(files=base_files(WONDER) + update_files(WONDER))
        for game in ('wonder', 'mvdk', 'kirby'):
            script = ROOT / f'games/{game}/scripts/extract_exefs.py'
            self.assertEqual(script.resolve(), SCRIPTS / 'extract_exefs.py')
            done, main = self.extract(card, game, '--update', '--title-id', f'{WONDER:016x}', script=script)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(main.read_bytes(), dict(UPDATE_EXEFS)['main'])
        done, _ = self.extract(card, 'without its title', '--update')
        self.assertIn('Update belongs to another game', done.stderr)

    def test_wonder_s_own_readers(self):
        """games/wonder/scripts: which titles the file holds, and the two Programs its merge reads from it."""
        folder = ROOT / 'games/wonder/scripts'
        card = self.card(files=base_files(WONDER) + update_files(WONDER))
        done = subprocess.run([sys.executable, '-B', folder / 'identify_game.py', card, '--keys', self.keys],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual([n['bktr'] for n in json.loads(done.stdout)['ncas'] if n['content_type'] == 0], [False, True])
        spec = importlib.util.spec_from_file_location('wonder_merge', folder / 'merge_romfs.py')
        wonder = importlib.util.module_from_spec(spec)
        with mock.patch.object(sys, 'path', list(sys.path)):
            spec.loader.exec_module(wonder)
        keys, title = load_keys(self.keys), f'{WONDER:016X}'
        for patch, name in ((False, 'base.nca'), (True, 'update.nca')):
            f, record, _, _ = wonder.open_program(card, keys, title, patch=patch)
            f.close()
            self.assertEqual(record['name'], name)
        alone = self.card('alone.xci', base_files(WONDER))
        with alone.open('rb') as f, self.assertRaisesRegex(ValueError, 'Expected one update Program NCA'):
            wonder.program_header(f, container_entries(f, alone.stat().st_size)[1], keys, title, patch=True)

    def test_the_merge_reads_both_from_the_card(self):
        card = self.card()
        helper = self.root / 'hactool'   # notes what it was given; the merge itself is hactool's (the real local build)
        helper.write_text('#!' + sys.executable + '\n'
                          'import hashlib,os,sys,pathlib\n'
                          'base=pathlib.Path(next(s.split("=",1)[1] for s in sys.argv if s.startswith("--basenca="))).read_bytes()\n'
                          'at,size=(int(os.environ["MNG_BASE_RANGE_"+n]) for n in ("OFFSET","SIZE"))\n'
                          'print("base", hashlib.sha256(base[at:at+size]).hexdigest())\n'
                          'print("update", hashlib.sha256(pathlib.Path(sys.argv[-1]).read_bytes()).hexdigest())\n'
                          'out=pathlib.Path(next(s.split("=",1)[1] for s in sys.argv if s.startswith("--section")))\n'
                          f'out.write_bytes({romfs()!r})\n'
                          'for i in range(6): print(f"Level {i} (GOOD)")\n')
        helper.chmod(0o755)
        with mock.patch('extract_update_romfs.shutil.disk_usage', return_value=mock.Mock(free=100 * 2**30)), \
                contextlib.redirect_stdout(io.StringIO()):
            merge(card, card, self.keys, helper, self.root / 'merged')
        said = (self.root / 'merged/merge.log').read_text()
        held = dict(base_files() + update_files())
        self.assertIn('base ' + hashlib.sha256(held['base.nca']).hexdigest(), said)
        self.assertIn('update ' + hashlib.sha256(held['update.nca']).hexdigest(), said)


class Stop(Exception):
    pass


class TearsOfTheKingdom(Files):
    """build_app.main on a card: its readers run, its long steps are noted (it stops at the shaders)."""

    def build(self, game, *more, free=1000, pins=UPDATE_EXEFS):
        """(what the build said, its steps' mocks, its error). pins: the code the 1.4.3 update has here."""
        def prepare_work(work, py, logs):
            tree = work / 'totk'
            if not tree.exists():
                tree.mkdir(parents=True)
                (tree / 'scripts').symlink_to(SCRIPTS, target_is_directory=True)
                fake_venv(tree)
            return tree
        self.tree, said, error = self.root / 'work/totk', io.StringIO(), None
        firmware = self.root / 'firmware'
        firmware.mkdir(exist_ok=True)
        steps = {name: mock.Mock() for name in ('step_code', 'step_data', 'step_update_data')}
        with mock.patch.multiple(build_app, prerequisites=lambda args: Path(sys.executable), prepare_work=prepare_work,
                                 step_shaders=mock.Mock(side_effect=Stop), **steps), \
                mock.patch.object(build_app.shutil, 'disk_usage', return_value=mock.Mock(free=free * 2**30)), \
                mock.patch.dict(build_app.UPDATED143, {'exefs_sha256': {n: hashlib.sha256(d).hexdigest() for n, d in pins}}), \
                contextlib.redirect_stdout(said):
            try:
                build_app.main([str(a) for a in (game, '-k', self.keys, '--work', self.root / 'work', '--firmware', firmware,
                                                 '-o', self.root / 'Tears of the Kingdom.app', *more)])
            except (build_app.BuildError, Stop) as e:
                error = e
        return said.getvalue(), steps, error

    @staticmethod
    def built(steps):
        """[(the file the code came from, the version)], in order."""
        return [(call.args[1], call.kwargs.get('version', 'v0')) for call in steps['step_code'].call_args_list]

    def test_the_update_on_the_card_is_the_version_built(self):
        card = self.card()
        said, steps, error = self.build(card)
        self.assertIsInstance(error, Stop, said)
        self.assertEqual(self.built(steps), [(card, 'v0'), (card, 'v143')])
        self.assertTrue(steps['step_data'].call_args.kwargs['update'])
        call = steps['step_update_data'].call_args
        self.assertEqual((call.args[1], call.args[2], call.kwargs['version']), (card, card, 'v143'))
        self.assertIn('1.4.3', said)
        # the code it was told by is kept for step_code, as a separate update's is
        self.assertEqual((self.tree / 'extracted/v143/exefs/main').read_bytes(), dict(UPDATE_EXEFS)['main'])
        self.assertFalse((self.tree / 'extracted/update-detection').exists())

    def test_a_package_that_holds_both_is_told_the_same_way(self):
        """The same two titles in one NSP."""
        both = self.root / 'both.nsp'
        both.write_bytes(partition(base_files() + update_files()))
        said, steps, error = self.build(both)
        self.assertIsInstance(error, Stop, said)
        self.assertEqual(self.built(steps), [(both, 'v0'), (both, 'v143')])

    def test_the_base_game_alone_is_1_0_0(self):
        said, steps, error = self.build(self.card(files=base_files()))
        self.assertIsInstance(error, Stop, said)
        self.assertEqual([version for _, version in self.built(steps)], ['v0'])
        steps['step_update_data'].assert_not_called()
        self.assertNotIn('update', said)

    def test_an_update_it_does_not_build_is_said_and_left_out(self):
        """A card can carry the update it was sold with; the base game in it is whole."""
        said, steps, error = self.build(self.card(), pins=(('main', b'another version'),))
        self.assertIsInstance(error, Stop, said)
        self.assertEqual([version for _, version in self.built(steps)], ['v0'])
        steps['step_update_data'].assert_not_called()
        self.assertRegex(said, r'also holds an update.*1\.2\.1.*1\.4\.3.*1\.0\.0')
        self.assertIn('--update', said)
        self.assertFalse((self.tree / 'extracted/update-detection').exists())

    def test_an_update_given_separately_wins(self):
        card, given = self.card(), self.root / 'given.nsp'
        other = (('main', b'the main of the file given'), ('main.npdm', b'its metadata'))
        given.write_bytes(partition(update_files(exefs=other)))
        said, steps, error = self.build(card, '--update', given, pins=other)
        self.assertIsInstance(error, Stop, said)
        self.assertEqual(self.built(steps), [(card, 'v0'), (given, 'v143')])
        self.assertEqual(steps['step_update_data'].call_args.args[2], given)

    def test_the_space_it_needs_is_an_update_s(self):
        """Told before the disk is looked at: merging needs more room than 1.0.0 alone."""
        said, steps, error = self.build(self.card(), free=30)
        self.assertIsInstance(error, build_app.BuildError, said)
        self.assertIn('about 40 GB free', str(error))
        steps['step_code'].assert_not_called()
        said, steps, error = self.build(self.card(files=base_files()), free=30)
        self.assertIsInstance(error, Stop, said)


class TheWindow(unittest.TestCase):
    """MNG Launcher: what the build will make is said when the file is dropped, and an app of 1.0.0 is not updated as one."""

    TOTK, BOTW, WONDER, KIRBY = '0100F2C0115B6000', '01007EF00011E000', '010015100B514000', '01004D300C5AE000'

    def setUp(self):
        self.root = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.root)
        (self.root / 'prod.keys').write_text(sp.keys_text())

    def plan(self, title, update_version, *more):
        """The plan of a card holding this game and its update of this version."""
        patch = f'{int(title, 16) | 0x800:016X}'
        card = sp.xci(self.root / 'card.xci', [(title, 'base', 0), (patch, 'update', update_version)])
        files = [self.root / 'prod.keys', card]
        for version in more:   # an update dropped beside it
            files.append(sp.nsp(self.root / f'{version}.nsp', [(patch, 'update', version)]))
        with mock.patch.object(classify, 'no_metal_compiler', return_value=False), \
                mock.patch.object(classify, 'card_update_ncas', return_value=1):
            return classify.plan(classify.classify([str(f) for f in files]))

    def same(self, plan, version):
        """Whether dropping these files on an installed app of this version updates it instead of building it."""
        return build_job.same_version(asdict(plan), {'game': plan.game, 'version': version})

    def test_the_version_on_the_card_is_said(self):
        for title, held, shown in ((self.TOTK, 720896, '1.4.3'), (self.TOTK, 393216, '1.2.1'), (self.BOTW, 1114112, '1.9.0'),
                                   (self.WONDER, 327680, '1.2.1')):
            with self.subTest(title=title, version=shown):
                plan = self.plan(title, held)
                self.assertEqual((plan.update, plan.update_version), (None, held))   # the build takes it from the card
                self.assertTrue(any(shown in note for note in plan.notes), plan.notes)
                self.assertFalse([b for b in plan.blocks if 'update' in b or '更新' in b], plan.blocks)

    def test_an_update_that_is_not_built_is_said_to_give_1_0_0(self):
        for title in (self.TOTK, self.WONDER, self.KIRBY):
            with self.subTest(title=title):
                plan = self.plan(title, 65536)
                self.assertEqual((plan.update, plan.update_version), (None, None))
                self.assertTrue(any('1.0.0' in note for note in plan.notes), plan.notes)
                self.assertFalse([b for b in plan.blocks if 'update' in b or '更新' in b], plan.blocks)

    def test_an_update_dropped_beside_the_card_wins(self):
        plan = self.plan(self.TOTK, 393216, 720896)
        self.assertEqual((Path(plan.update).name, plan.update_version), ('720896.nsp', 720896))
        self.assertFalse([note for note in plan.notes if '1.2.1' in note], plan.notes)

    def test_the_app_the_card_was_built_into_as_1_0_0_is_built_again(self):
        """The players of the issue: the same card on the 1.0.0 app gave an express update, and 1.0.0 again."""
        plan = self.plan(self.TOTK, 720896)
        self.assertFalse(self.same(plan, 'v0'))
        self.assertTrue(self.same(plan, 'v143'))
        self.assertFalse(self.same(plan, 'v121'))
        self.assertTrue(self.same(self.plan(self.BOTW, 1114112), 'botw190'))
        self.assertTrue(self.same(self.plan(self.TOTK, 65536), 'v0'))   # an update that is not built: 1.0.0 it is


if __name__ == '__main__':
    unittest.main()
