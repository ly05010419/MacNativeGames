"""The import into the running game (tools/builder/totk_blueprint_live.py, the Saves tab's blueprint_live_plan; user
2026-12-06: "直接生效"): with the history as the runtime reads it from memory, the same decision as the save's import
(plan_import) for the same history: the entry, the order, the camera, the picture number, the counter and the bytes. The
saves are the test's own (tests/test_totk_blueprint.py's layout); nothing from the game."""
import base64
import hashlib
import json
from pathlib import Path
import sys
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from tests.test_totk_blueprint import Base, SavesTab, blueprint  # noqa: E402
from tools.builder import totk_blueprint as T, totk_blueprint_live as L  # noqa: E402


def state_of(slot):
    """The slot's history as the runtime hands it over: unused entries are the game's 6688 zero bytes."""
    p, d = slot.progress, slot.direct
    return {'order': p.array(T.ORDER), 'favorite': [bool(f) for f in p.array(T.FAVORITE)], 'picture': d.array(T.PICTURE),
            'counter': p.inline(T.COUNTER), 'camera_pos': [list(v) for v in p.array(T.CAMERA_POS)],
            'camera_at': [list(v) for v in p.array(T.CAMERA_AT)],
            'blobs': [base64.b64encode(b or bytes(T.SIZE)).decode() for b in p.array(T.BLOB)]}


class SameAsTheSave(Base):
    def check(self, entries, favorite=(), replace=None, data=None):
        self.slot('slot_00', entries, favorite)
        account, slot = T.newest_slot(self.profile)
        bp = T.read_blueprint(self.cai(data=data))
        saved = T.plan_import(account, slot, bp, replace)
        live = L.plan_live(state_of(slot), bp, replace, taken=T.pictures_in_use(account, T.icons_of(self.profile)))
        p = saved.progress
        self.assertEqual(live['index'], saved.index)
        self.assertEqual(live['order'], p.array(T.ORDER))
        self.assertEqual(live['place'], p.array(T.ORDER)[saved.index] + 1)
        for got, want in zip(live['camera_pos'] + live['camera_at'],
                             list(p.array(T.CAMERA_POS)[saved.index]) + list(p.array(T.CAMERA_AT)[saved.index])):
            self.assertAlmostEqual(got, want, places=4)   # the save keeps 32-bit floats
        self.assertEqual(live['picture'], saved.picture)
        self.assertEqual(live['counter'], p.inline(T.COUNTER))
        self.assertEqual(base64.b64decode(live['cai']), p.array(T.BLOB)[saved.index])
        self.assertEqual(live['replaced'] is None, saved.replaced is None)
        if saved.replaced:
            self.assertEqual((live['replaced']['index'], live['replaced']['sha256']), (saved.replaced['index'], saved.replaced['sha256']))
        return live

    def test_a_free_entry(self):
        live = self.check({0: 1, 4: 0, 7: 2})
        self.assertEqual((live['index'], live['place']), (1, 1))

    def test_a_full_history(self):
        self.check({i: T.ENTRIES - 1 - i for i in range(T.ENTRIES)}, favorite=(0,))

    def test_in_place_of_a_chosen_entry(self):
        live = self.check({0: 1, 4: 0, 7: 2}, favorite=(4,), replace=7)
        self.assertEqual((live['index'], live['place']), (7, 3))

    def test_a_history_with_the_same_number_in_many_entries(self):
        """Issue 2634: 0 in one entry and 999 in the others. Every way of importing goes through, the page numbers the
        entries 1, 2, 3 ..., and what is written is the game's own 0, 1, 2 ..."""
        entries = {**{i: 999 for i in range(T.ENTRIES)}, 5: 0}
        for favorite, replace, index, place in (((5,), None, 29, 1), ((5,), 5, 5, 1), ((5,), 0, 0, 2)):
            with self.subTest(replace=replace):
                live = self.check(entries, favorite=favorite, replace=replace)
                self.assertEqual((live['index'], live['place']), (index, place))
                self.assertEqual(sorted(live['order']), list(range(T.ENTRIES)))
        slot = T.newest_slot(self.profile)[1]
        shown = L.history_of(state_of(slot))
        self.assertEqual(shown['history'], slot.history())
        self.assertEqual([r['order'] for r in shown['history']][:7], [1, 2, 3, 4, 5, 0, 6])

    def test_an_order_with_gaps_keeps_its_sequence(self):
        self.assertEqual(T.places([7, -1, 2, 2, -1, 40]), [2, -1, 0, 1, -1, 3])
        self.assertEqual(T.places([1, 0, -1, 2]), [1, 0, -1, 2])   # the game's own: unchanged

    def test_a_file_with_its_camera(self):
        import struct
        live = self.check({0: 0}, data=blueprint() + struct.pack('<6f', 1, 2, 3, 4, 5, 6))
        self.assertEqual(live['camera_pos'] + live['camera_at'], [1, 2, 3, 4, 5, 6])

    def test_the_picture_number_skips_the_game_s_own(self):
        self.slot('slot_00', {0: 0})
        _, slot = T.newest_slot(self.profile)
        state = state_of(slot)
        state['picture'][0] = 90                          # the game numbered its picture since the save
        live = L.plan_live(state, T.read_blueprint(self.cai()), taken={3})
        self.assertEqual(live['picture'], 91)

    def test_the_game_s_history_reads_as_the_save_s(self):
        self.slot('slot_00', {0: 1, 4: 0, 7: 2}, favorite=(4,))
        account, slot = T.newest_slot(self.profile)
        icons = T.icons_of(self.profile)
        live = L.history_of(state_of(slot), icons)
        self.assertEqual(live['history'], slot.history(icons))
        self.assertEqual((live['free'], live['default_replace']), (slot.free(), slot.default_replace()))

    def test_a_changed_entry_and_a_bad_state_are_refused(self):
        self.slot('slot_00', {0: 1, 4: 0})
        _, slot = T.newest_slot(self.profile)
        state, bp = state_of(slot), T.read_blueprint(self.cai())
        self.assertRaises(T.BlueprintError, L.plan_live, state, bp, 4, '0' * 64)
        sha = hashlib.sha256(base64.b64decode(state['blobs'][4])).hexdigest()
        self.assertEqual(L.plan_live(state, bp, 4, sha)['index'], 4)
        for broken in ({**state, 'order': state['order'][:29]}, {**state, 'counter': True}, {**state, 'favorite': [0] * 30},
                       {**state, 'blobs': ['eA=='] * 30}, {**state, 'camera_pos': [[0, 0]] * 30}, {k: v for k, v in state.items() if k != 'blobs'}):
            self.assertRaises(T.BlueprintError, L.plan_live, broken, bp)


class LivePlanJob(SavesTab):
    def test_the_job_answers_while_the_game_runs(self):
        self.slot('slot_00', {0: 1, 4: 0})
        _, slot = T.newest_slot(self.profile)
        state = self.tmp / 'state.json'
        state.write_text(json.dumps(state_of(slot)))
        with mock.patch('tools.builder_jobs.tab_saves.running', return_value=True):
            done = self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), profile=str(self.profile))
        self.assertTrue(done['ok'], done)
        self.assertEqual((done['result']['index'], done['result']['place'], done['result']['file']), (1, 1, 'car.cai'))
        self.assertTrue(done['result']['message'])
        bare = self.tmp / 'new-player'                                                 # no save yet: the cache's numbers
        (bare / 'cache/0/icon').mkdir(parents=True)
        (bare / 'cache/0/icon/Draft_007.png').write_bytes(b'')
        fresh = json.loads(state.read_text())
        fresh['counter'] = 7
        state.write_text(json.dumps(fresh))
        first = self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), profile=str(bare))
        self.assertTrue(first['ok'], first)
        self.assertEqual(first['result']['picture'], 8)
        (self.tmp / 'empty.json').write_text('{}')
        for bad in ('empty.json', 'missing.json'):
            self.assertFalse(self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(self.tmp / bad),
                                       profile=str(self.profile))['ok'])
        self.assertFalse(self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), replace=True,
                                   profile=str(self.profile))['ok'])

    def test_the_page_gets_the_game_s_history_beside_the_save_s(self):
        self.slot('slot_00', {0: 1, 4: 0})
        _, slot = T.newest_slot(self.profile)
        game = state_of(slot)
        game['order'][4], game['order'][9] = -1, 2                    # the game holds another history than the save
        game['blobs'][9] = game['blobs'][0]
        state = self.tmp / 'view.json'
        state.write_text(json.dumps(game))
        done = self.call('blueprints', state_file=str(state), profile=str(self.profile))
        self.assertTrue(done['ok'], done)
        used = sorted(r['index'] for r in done['result']['live']['history'] if r['order'] >= 0)
        self.assertEqual(used, [0, 9])
        self.assertEqual(sorted(r['index'] for r in done['result']['history'] if r['order'] >= 0), [0, 4])   # the save's
        self.assertIn('live', self.call('blueprints', state_file=str(state), profile=str(self.tmp / 'no-save'))['result'])
        (self.tmp / 'bad.json').write_text('{}')
        self.assertIn('live_error', self.call('blueprints', state_file=str(self.tmp / 'bad.json'), profile=str(self.profile))['result'])
        self.assertNotIn('live', self.call('blueprints', profile=str(self.profile))['result'])

    def test_an_entry_the_game_changed_is_refused_in_the_player_s_words(self):
        self.slot('slot_00', {0: 1, 4: 0})
        _, slot = T.newest_slot(self.profile)
        state = self.tmp / 'state.json'
        state.write_text(json.dumps(state_of(slot)))
        with mock.patch.dict('os.environ', {'MNG_LANG': 'zh'}):
            done = self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), replace=4, expect='0' * 64,
                             profile=str(self.profile))
        self.assertFalse(done['ok'])
        self.assertIn('重新选“导入到”', json.dumps(done, ensure_ascii=False))

    def test_the_message_of_a_full_history_names_the_entry_it_took(self):
        self.slot('slot_00', {i: T.ENTRIES - 1 - i for i in range(T.ENTRIES)})   # entry 0 the oldest (order 29)
        _, slot = T.newest_slot(self.profile)
        state = self.tmp / 'state.json'
        state.write_text(json.dumps(state_of(slot)))
        with mock.patch.dict('os.environ', {'MNG_LANG': 'zh'}):
            first = self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), profile=str(self.profile))
            chosen = self.call('blueprint_live_plan', file=str(self.cai()), state_file=str(state), replace=4, profile=str(self.profile))
        self.assertEqual((first['result']['index'], first['result']['place']), (0, 1), first)
        self.assertEqual(first['result']['message'], '导入成功：究极建造历史记录的第 1 个（换掉了原来的第 30 个）。请在游戏里玩吧！')
        self.assertEqual(chosen['result']['message'], f'导入成功：替换了究极建造历史记录的第 {chosen["result"]["place"]} 个。请在游戏里玩吧！')


if __name__ == '__main__':
    unittest.main()
