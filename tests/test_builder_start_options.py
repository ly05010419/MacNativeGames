"""tools/builder/start_options.py and game_state.py (S5.1): the options table, the store, 1.4.3's picture file, the
app's version, the running-game test, the GPU probe and Play, on fake apps and slots in a temporary folder."""
import fcntl
import os
from pathlib import Path
import shutil
import tempfile
import unittest

from tools.builder import game_state, start_options
from tools.builder.games import BOTW, TOTK
from tools.builder.ports import CommandResult, Outcome
from tools.builder.start_options import StartPaths, choose, env_for, play, read_picture, read_state


class Runner:
    def __init__(self, outcome=Outcome.OK, stdout=''):
        self.calls, self.outcome, self.stdout = [], outcome, stdout

    def run(self, argv, timeout_s):
        self.calls.append((list(argv), timeout_s))
        return CommandResult(self.outcome, 0 if self.outcome is Outcome.OK else 1, self.stdout, 'boom', 0.0, 1, True)


class Base(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp)
        self.tmp = Path(tmp)
        self.paths = StartPaths(self.tmp / 'Builder/start-options.json', self.tmp / 'data')

    def app(self, *versions, name='Tears of the Kingdom.app'):
        app = self.tmp / name
        for version in versions:
            (app / 'Contents/Resources/totk/extracted' / version).mkdir(parents=True)
        return app

    def hold_slot(self, game_folder, owner='user', pid=None):
        """The slot's lock held through a second open (flock clashes between opens on macOS), and its holder."""
        slot = self.paths.data / game_folder / 'game-slot'
        slot.mkdir(parents=True)
        (slot / 'lock').write_text('')
        fd = os.open(slot / 'lock', os.O_RDONLY)
        self.addCleanup(os.close, fd)
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        (slot / 'holder').write_text(f'owner={owner}\ngame_pid={pid or os.getpid()}\ngame_start=1\n')


class Version(Base):
    def test_the_one_entry_besides_firmware(self):
        self.assertEqual(game_state.app_version(self.app('firmware', 'v143')), 'v143')

    def test_two_versions_or_none_are_unknown(self):
        self.assertIsNone(game_state.app_version(self.app('v0', 'v143')))
        self.assertIsNone(game_state.app_version(self.app('firmware', name='Other.app')))
        self.assertIsNone(game_state.app_version(self.tmp / 'missing.app'))

    def test_reasons(self):
        self.assertEqual(read_state(TOTK, None, self.paths).reason, 'no_game_file')
        self.assertEqual(read_state(TOTK, self.tmp / 'missing.app', self.paths).reason, 'no_app')
        self.assertEqual(read_state(TOTK, self.app('v121'), self.paths).reason, 'unknown_version')


class Running(Base):
    def test_no_slot_or_a_free_lock(self):
        self.assertFalse(game_state.game_running(self.paths.data / 'TOTK'))
        slot = self.paths.data / 'TOTK/game-slot'
        slot.mkdir(parents=True)
        (slot / 'lock').write_text('')
        (slot / 'holder').write_text(f'owner=user\ngame_pid={os.getpid()}\n')
        self.assertFalse(game_state.game_running(self.paths.data / 'TOTK'))

    def test_a_held_lock_with_a_player_game(self):
        self.hold_slot('TOTK')
        self.assertTrue(game_state.game_running(self.paths.data / 'TOTK'))

    def test_a_held_lock_by_a_test_or_a_dead_pid_is_not_a_player_game(self):
        self.hold_slot('TOTK', owner='agent')
        self.assertFalse(game_state.game_running(self.paths.data / 'TOTK'))
        self.hold_slot('BotW', pid=2 ** 22 - 7)                         # no such process
        self.assertFalse(game_state.game_running(self.paths.data / 'BotW'))


class Probe(unittest.TestCase):
    def test_answers_and_the_long_timeout(self):
        for outcome, stdout, answer in ((Outcome.OK, 'true\n', 'yes'), (Outcome.OK, 'warning\nfalse\n', 'no'),
                                        (Outcome.OK, 'gibberish', 'unknown'), (Outcome.TIMEOUT, '', 'unknown')):
            runner = Runner(outcome, stdout)
            self.assertEqual(game_state.probe_metal4fx(runner), answer)
            self.assertEqual((runner.calls[0][0][:3], runner.calls[0][1]), (['/usr/bin/xcrun', 'swift', '-e'], 120.0))


class Choices(Base):
    def test_automatic_by_default_and_a_choice_is_kept_in_the_panels_file(self):
        app, frame = self.app('firmware', 'v143'), self.paths.data / 'TOTK/graphics-frame.txt'
        self.assertEqual(set(read_state(TOTK, app, self.paths).choices.values()), {'auto'})
        state = choose(TOTK, app, self.paths, 'interpolation', 'interp')
        self.assertEqual((state.choices['interpolation'], frame.read_text()), ('interp', 'interp-3\n'))   # MFX_50
        self.assertEqual(read_state(TOTK, app, self.paths).choices['interpolation'], 'interp')
        self.assertEqual(choose(TOTK, app, self.paths, 'interpolation', 'auto').choices['interpolation'], 'auto')
        self.assertFalse(frame.exists())
        self.assertFalse(self.paths.store.exists())   # nothing the panel has is kept in the window's own store

    def test_the_panels_own_setting_is_shown_as_it_is(self):
        # the panel locked 72 fps (graphics-frame.txt lock-72): no window choice is that, so it shows as the panel's
        # own value, not as "auto" (user 2026-11-12); keeping it changes nothing, the game's default removes it
        app, frame = self.app('v143'), self.paths.data / 'TOTK/graphics-frame.txt'
        frame.parent.mkdir(parents=True); frame.write_text('lock-72\n')
        state = read_state(TOTK, app, self.paths)
        self.assertEqual((state.choices['interpolation'], state.notes), ('panel:lock-72', ()))
        choose(TOTK, app, self.paths, 'interpolation', 'panel:lock-72')
        self.assertEqual(frame.read_text(), 'lock-72\n')
        choose(TOTK, app, self.paths, 'interpolation', 'interpmax')   # another choice replaces it, as the panel would
        self.assertEqual(frame.read_text(), 'interp-4\n')
        frame.write_text('lock-72\n')
        self.assertEqual(choose(TOTK, app, self.paths, 'interpolation', 'auto').choices['interpolation'], 'auto')
        self.assertFalse(frame.exists())                                # the game's default: no file
        self.assertRaises(ValueError, choose, TOTK, app, self.paths, 'interpolation', 'panel:lock-30')   # not what is there

    def test_smoothing_and_aspect_files(self):
        app, data = self.app('v143'), self.paths.data / 'TOTK'
        choose(TOTK, app, self.paths, 'smoothing', 'on'); choose(TOTK, app, self.paths, 'aspect', '21:9')
        self.assertEqual(((data / 'graphics-taa.txt').read_text(), (data / 'graphics-aspect.txt').read_text()), ('1\n', '2.3333333\n'))
        state = read_state(TOTK, app, self.paths)
        self.assertEqual((state.choices['smoothing'], state.choices['aspect']), ('on', '21:9'))
        (data / 'graphics-taa.txt').write_text('0\n')   # the panel turned it off: the player's setting, shown as such
        self.assertEqual(read_state(TOTK, app, self.paths).choices['smoothing'], 'panel:0')

    def test_only_the_tables_choices(self):
        botw = self.app('botw190', name='Breath of the Wild.app')
        self.assertRaises(ValueError, choose, BOTW, botw, self.paths, 'aspect', '21:9')         # 1.4.3 only
        self.assertRaises(ValueError, choose, BOTW, botw, self.paths, 'interpolation', 'fast')

    def test_a_broken_or_strange_store_reads_as_automatic(self):
        app = self.app('v143')
        self.paths.store.parent.mkdir(parents=True)
        self.paths.store.write_text('{"games": {"totk": {"ground": "32"}}}')
        self.assertEqual(read_state(TOTK, app, self.paths).choices['ground'], 'auto')
        self.paths.store.write_text('{not json')
        state = read_state(TOTK, app, self.paths)
        self.assertEqual((state.choices['ground'], len(state.notes)), ('auto', 1))


class Picture(Base):
    def test_the_picture_is_the_panels_resolution_file(self):
        app, panel, own = self.app('v143'), self.paths.data / 'TOTK/graphics-output.txt', start_options.picture_file(TOTK, self.paths)
        own.parent.mkdir(parents=True); own.write_text('metalfx\n')     # 1.4.3's own file, from an earlier start
        self.assertEqual(read_state(TOTK, app, self.paths).choices['picture'], 'metalfx')   # read while the panel's is absent
        choose(TOTK, app, self.paths, 'picture', 'native-2k')
        self.assertEqual(panel.read_text(), '2\n')                       # OUTPUT_MODE_NATIVE
        self.assertFalse(own.exists())                                   # the game writes it again from the panel's
        self.assertEqual(env_for(read_state(TOTK, app, self.paths), 'yes'), {})
        choose(TOTK, app, self.paths, 'picture', 'auto')
        self.assertFalse(panel.exists())

    def test_botw_picture_is_the_same_file(self):
        app = self.app('botw190', name='Breath of the Wild.app')
        choose(BOTW, app, self.paths, 'picture', 'metalfx')
        self.assertEqual((self.paths.data / 'BotW/graphics-output.txt').read_text(), '1\n')   # OUTPUT_MODE_METALFX

    def test_reading_the_file(self):
        path = self.tmp / 'picture-mode.txt'
        for word, choice in (('native-4k', 'native-2k'), ('off', 'auto'), ('metalfx', 'metalfx')):
            path.write_text(word + '\n')
            self.assertEqual(read_picture(path), (choice, ''))
        path.write_text('sharp\n')
        self.assertEqual(read_picture(path)[0], 'auto')
        self.assertTrue(read_picture(path)[1])

    def test_not_written_while_the_game_runs(self):
        app, path = self.app('v143'), self.paths.data / 'TOTK/graphics-output.txt'
        self.hold_slot('TOTK')
        state = choose(TOTK, app, self.paths, 'picture', 'native-2k')
        self.assertEqual((path.exists(), state.notes[-1]), (False, 'running'))


class Play(Base):
    def test_play_passes_only_what_the_panel_does_not_have(self):
        app = self.app('botw190', name='Breath of the Wild.app')
        for option, choice in (('picture', 'metalfx'), ('interpolation', 'interp30'), ('ground', '16')):
            choose(BOTW, app, self.paths, option, choice)
        runner = Runner()
        result = play(runner, BOTW, app, self.paths, 'yes')
        self.assertTrue(result.ok)
        self.assertEqual(runner.calls[0][0], ['/usr/bin/open', '--env', 'TOTK_ANISO=16', str(app)])

    def test_interpolation_only_after_the_gpu_said_yes_or_unknown(self):
        app = self.app('v143')
        choose(TOTK, app, self.paths, 'interpolation', 'interpmax')
        state = read_state(TOTK, app, self.paths)
        for gpu in ('no', 'checking', None):                            # B1: still being checked holds it back too
            self.assertEqual(env_for(state, gpu), {'TOTK_MFX': '0'})     # this start without it; the file is kept
        for gpu in ('yes', 'unknown'):
            self.assertEqual(env_for(state, gpu), {})
        result = play(Runner(), TOTK, app, self.paths, 'checking')
        self.assertEqual((result.ok, result.env, result.held), (True, {'TOTK_MFX': '0'}, ('interpolation',)))
        self.assertEqual(play(Runner(), TOTK, app, self.paths, 'yes').held, ())
        self.assertEqual((self.paths.data / 'TOTK/graphics-frame.txt').read_text(), 'interp-4\n')

    def test_a_frame_lock_or_off_is_never_held(self):
        # user 2026-12-10: the Launcher started 1.4.3 4 s after it opened (GPU still "checking") with graphics-frame.txt
        # not asking for interpolation, passed TOTK_MFX=0, and the game then skipped the file and greyed out its frame
        # lock row ("由 TOTK_MFX 设置"). Only interpolation is held back: a lock or "off" starts with nothing passed.
        app, frame = self.app('v143'), self.paths.data / 'TOTK/graphics-frame.txt'
        frame.parent.mkdir(parents=True)
        for word in ('lock-60\n', 'lock-72\n', 'off\n'):
            frame.write_text(word)
            state = read_state(TOTK, app, self.paths)
            for gpu in ('no', 'checking', None, 'yes', 'unknown'):
                self.assertEqual(env_for(state, gpu), {}, (word, gpu))
            result = play(Runner(), TOTK, app, self.paths, 'checking')
            self.assertEqual((result.ok, result.env, result.held), (True, {}, ()), word)
            self.assertEqual(frame.read_text(), word)
        frame.write_text('interp-2\n')                                  # 40+40: the panel's own interpolation, held too
        state = read_state(TOTK, app, self.paths)
        self.assertEqual(state.choices['interpolation'], 'panel:interp-2')
        self.assertEqual(env_for(state, 'checking'), {'TOTK_MFX': '0'})
        self.assertEqual(env_for(state, 'yes'), {})

    def test_refusals(self):
        app = self.app('v143')
        self.hold_slot('TOTK')
        runner = Runner()
        self.assertEqual(play(runner, TOTK, app, self.paths, 'yes').reason, 'running')
        self.assertEqual(play(runner, TOTK, self.tmp / 'gone.app', self.paths, 'yes').reason, 'no_app')
        self.assertEqual(runner.calls, [])

    def test_a_version_without_start_options_still_opens(self):
        # #2385: Tears of the Kingdom 1.0.0 (v0) has no Launcher start options; Start game opened nothing. It opens the app
        # as it is, with nothing passed
        app = self.app('v0')
        runner = Runner()
        result = play(runner, TOTK, app, self.paths, 'yes')
        self.assertEqual((result.ok, result.env), (True, {}))
        self.assertEqual(runner.calls[0][0], ['/usr/bin/open', str(app)])
        self.hold_slot('TOTK')
        self.assertEqual(play(Runner(), TOTK, app, self.paths, 'yes').reason, 'running')

    def test_open_failing(self):
        app = self.app('v143')
        result = play(Runner(Outcome.NONZERO), TOTK, app, self.paths, 'yes')
        self.assertEqual((result.ok, result.reason, result.detail), (False, 'open_failed', 'boom'))


if __name__ == '__main__':
    unittest.main()
