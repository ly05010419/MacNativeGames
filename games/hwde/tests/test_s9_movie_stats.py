"""S9: the panel keeps a movie apart from the game and from presentation.

The numbers themselves are measured in the host test bank (runtime/host/tests/t_movie_stats.c, 21 checks,
with seven sabotages of the publisher that each turn it red). What is held here is the wiring, which a C
test that includes hle_movie.c cannot see: that every place a movie ends or changes gives the published
numbers up, that the panel reads them through the host getter rather than inventing a field, and that the
decoded rate is never labelled as frames shown.
"""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
MOVIE = GAME / 'runtime/host/hle_movie.c'
FRONT = GAME / 'runtime/host/front_mac.m'
PANEL = GAME / 'runtime/host/front_settings.m'
HEADER = GAME / 'runtime/host/front_settings.h'
sys.path.insert(0, str(GAME / 'scripts'))


def body(path, anchor):
    """The text of one C function, from its opening line to the first line that closes at column 0. The
    anchor must name the definition, not a mention: HWDE's movie file talks about h_movie_Configure in a
    comment 90 lines above the function, and anchoring on the bare name read that comment instead."""
    text = path.read_text()
    at = text.index(anchor)
    start = text.rindex('\n', 0, at) + 1
    end = text.index('\n}\n', start) + 3
    out = text[start:end]
    assert out.split('\n', 1)[0].rstrip().endswith(('{', ',')), f'{anchor!r} is not a definition in {path.name}'
    return out


def hooked(name):
    """The anchor for one of the SDK take-overs: HLE_FORCE(..., <name>, ...)."""
    return f', {name},'


class EveryEndingGivesItUp(unittest.TestCase):
    """A movie that is over must not leave its size and rate sitting over the next scene."""

    ENDINGS = {'static void md_free': 'the destructor',
               hooked('h_movie_Stop'): 'Stop',
               hooked('h_movie_Reset'): 'Reset',
               hooked('h_movie_Configure'): 'Configure (another movie on the same decoder)'}

    def test_each_one_calls_mv_forget(self):
        for name, what in self.ENDINGS.items():
            self.assertIn('mv_forget', body(MOVIE, name), f'{what} does not give the panel up')

    def test_only_the_owner_can_clear_it(self):
        """mv_forget compares the decoder against the published owner before clearing anything, so one
        movie ending cannot blank another movie's numbers."""
        text = body(MOVIE, 'static void mv_forget')
        self.assertIn('g_mv_who) == (uintptr_t)d', text)

    def test_giving_the_panel_up_and_clearing_it_are_one_step(self):
        """Found by audit, 2026-12-03: with ownership released by one atomic and the figures zeroed by the
        next, a decoder could be overtaken in between by another claiming the panel and publishing, and
        then zero the newcomer's figures. Every publication, handover and clearing is under g_mv_mu now,
        and t_movie_stats's first concurrency control reproduces the old fault (red before, green after)."""
        for name in ('static void mv_publish', 'static void mv_forget'):
            text = body(MOVIE, name)
            self.assertIn('mv_begin()', text, f'{name} does not take the writers\' lock')
            self.assertIn('mv_end()', text, f'{name} does not release it')
        # mv_begin is one line, so it is read off the text rather than through body()
        self.assertRegex(MOVIE.read_text(),
                         r'static void mv_begin\(void\) \{ pthread_mutex_lock\(&g_mv_mu\);')

    def test_the_window_counters_are_only_touched_under_that_lock(self):
        """They are plain fields, so two threads writing them is a data race whatever the globals are: the
        worker wrote them while whichever thread called Stop zeroed them. TSan reported 3 races on
        mv_win_ns / mv_win_n before the fix and none after (the Makefile's tsan goal)."""
        text = MOVIE.read_text()
        holders = ('static void mv_publish', 'static void mv_forget')
        inside = ''.join(body(MOVIE, name) for name in holders)
        every = re.findall(r'[^\n]*mv_win_(?:ns|n)\b[^\n]*', text)
        for line in every:
            if 'uint64_t mv_win_ns' in line:        # the declaration in mdec_t
                continue
            self.assertIn(line.strip(), inside.replace('\n', '\n'),
                          f'mv_win_* touched outside the writers\' lock: {line.strip()!r}')

    def test_the_endings_give_the_panel_up_after_the_waiting_not_before(self):
        """The other half of the same audit: Stop ran mv_forget before md_reset waited for the packet in
        flight, so the worker could take the panel straight back; and the destructor cleared before the
        worker thread was joined. The call has to come after the wait in all three."""
        stop = body(MOVIE, hooked('h_movie_Stop'))
        self.assertLess(stop.index('md_reset('), stop.index('mv_forget('), 'Stop clears before it waits')
        reset = body(MOVIE, hooked('h_movie_Reset'))
        self.assertLess(reset.index('md_reset('), reset.index('mv_forget('), 'Reset clears before it waits')
        free = body(MOVIE, 'static void md_free')
        self.assertLess(free.index('pthread_join('), free.index('mv_forget('),
                        'the destructor clears before the worker is joined')

    def test_the_rate_is_measured_over_a_window_not_per_picture(self):
        text = body(MOVIE, 'static void mv_publish')
        self.assertRegex(text, r'mv_win_ns', 'the rate is not measured over a window')
        self.assertIn('MD_AUDIO(d)', text, 'an audio decoder could take the panel and publish no picture')


class NothingTouchesTheDecoderToDraw(unittest.TestCase):
    def test_the_getter_takes_no_lock_at_all(self):
        """The UI draws on the main thread; taking any lock there would stall a frame behind a packet. It
        reads through the sequence counter and retries instead, and when it runs out of tries it reports
        the last whole reading it took - never half a movie, and never a blink to "--" in the middle of
        one, which is what reporting nothing would have caused."""
        text = body(MOVIE, 'void dm_movie_stats')
        self.assertNotIn('pthread_mutex', text, 'the reader takes a lock')
        self.assertNotIn('mv_begin', text, 'the reader takes the writers\' lock')
        self.assertIn('g_mv_seq', text, 'the reader does not check the sequence counter')
        self.assertIn('_Thread_local', text, 'the last reading is shared between readers')
        self.assertIn('g_mv_read_gaveup', text, 'giving up is not counted, so nobody can see it happen')

    def test_the_published_values_are_atomic(self):
        text = MOVIE.read_text()
        for name in ('g_mv_wh', 'g_mv_cdps', 'g_mv_ns', 'g_mv_who'):
            self.assertRegex(text, rf'_Atomic \w+ {name}\b', f'{name} is not atomic')


class ThePanelKeepsThemApart(unittest.TestCase):
    def test_the_front_reads_the_host_getter(self):
        self.assertIn('dm_movie_stats', FRONT.read_text(), 'the snapshot does not ask the host')

    def test_the_movie_has_its_own_fields(self):
        text = HEADER.read_text()
        for field in ('movie_width', 'movie_height', 'movie_dec_fps', 'movie_age_s'):
            self.assertIn(field, text, f'{field} is not in the settings struct')

    def test_the_movie_is_not_folded_into_the_game_s_fps(self):
        """The game's FPS row must not take a movie's numbers: they are different things."""
        text = body(PANEL, 'static NSString *performance_text')
        head = text[:text.index('Picture')]
        self.assertNotIn('movie_dec_fps', head, "a movie's rate reached the game's FPS line")

    def test_the_decoded_rate_is_never_called_frames_shown(self):
        text = PANEL.read_text()
        self.assertIn('decoded/s', text, 'the rate is not labelled as decoded')
        for wrong in ('movie fps', 'Movie FPS', 'frames shown %'):
            self.assertNotIn(wrong, text)
        self.assertIn('not frames shown', text, 'the full stats pane does not say what the rate is not')

    def test_an_absent_movie_shows_nothing(self):
        text = body(PANEL, 'static NSString *movie_text')
        self.assertIn('movie_age_s < 0', text, 'with no movie the panel would show a size of 0 x 0')
        self.assertIn('@"--"', text)


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class TheRealPanel(unittest.TestCase):
    """The panel itself, built and read back: AppKit lays the real DmSettingsPanel and DmPerformanceHUD out
    and the probe reads their labels in the three states that matter - no movie, one playing, one just
    over. The window is real so the layout runs, and never shown (transparent, no shadow, mouse through).
    This is how "check the panel visible during the video and after it ends" is held without a screenshot."""

    def test_the_probe_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'panel-probe'
            build = subprocess.run(['xcrun', 'clang', '-arch', 'arm64', '-O1', '-fobjc-arc', '-Wall', '-Wextra',
                                    str(GAME / 'tests/panel_movie_probe.m'), str(GAME / 'runtime/host/front_settings.m'),
                                    '-framework', 'Cocoa', '-framework', 'QuartzCore', '-o', str(binary)],
                                   capture_output=True, text=True)
            # A probe that will not build is a broken probe, not an absent toolchain: this class already
            # skips when xcrun is missing, so reaching here with a compile error and calling it "skipped"
            # would hide exactly what the test is for (auditor, 2026-12-03).
            self.assertEqual(build.returncode, 0, f'the panel probe does not build:\n{build.stderr[-1500:]}')
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('0 failed', run.stdout)


class ThePanelSideTrace(unittest.TestCase):
    """The figures the panel is about to draw also go to the console, because a number that lives half a
    second on a HUD no screenshot reaches is not evidence of the decoder -> snapshot -> panel path. It is
    gated by DM_MOVIE_TRACE and written only when the figures change, so a movie at 30 pictures a second
    does not flood the log (auditor's remaining point, 2026-12-03)."""

    def setUp(self):
        self.src = (GAME / 'runtime/host/front_mac.m').read_text()
        start = self.src.index('static DmMacSettings settings_snapshot(void)')
        self.snapshot = self.src[start:self.src.index('\nstatic void settings_refresh', start)]

    def test_the_snapshot_logs_what_the_panel_will_draw(self):
        self.assertIn('[movie] [panel]', self.snapshot,
                      'the snapshot does not say on the console what the panel is about to draw for the movie')

    def test_the_trace_is_gated_so_a_normal_run_logs_nothing(self):
        self.assertIn('getenv("DM_MOVIE_TRACE")', self.snapshot,
                      'the panel-side trace is not behind DM_MOVIE_TRACE, so every run would carry it')

    def test_it_logs_only_on_a_change(self):
        """Without this it would be two lines a second for the whole of a movie."""
        self.assertRegex(self.snapshot, r'last_w\b.*\n(?:.*\n)*?.*!=\s*last_w',
                         'the trace does not compare against the last figures it logged')

    def test_no_movie_and_a_movie_are_told_apart(self):
        self.assertIn('no movie', self.snapshot)
        self.assertIn('decoded/s', self.snapshot)
        self.assertNotIn('frames shown', self.snapshot)   # the same mislabel the panel is tested against

    def test_the_gate_uses_the_same_variable_as_the_decoder_side(self):
        """One switch for both halves of the path, or a run could record one end and not the other."""
        self.assertIn('DM_MOVIE_TRACE', (GAME / 'runtime/host/hle_movie.c').read_text())


if __name__ == '__main__':
    unittest.main()
