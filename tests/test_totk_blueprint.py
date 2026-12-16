"""The 蓝图 page's import (tools/builder/totk_save.py, totk_blueprint.py, tools/builder_jobs/saves_blueprints.py; user
2026-12-05: "设置里支持 导入cai文件"). The saves here are made by the test in the saves' layout (the item hashes are the
game's, the data made up); the blueprints are made-up parts. Nothing from the game, and the player's saves are never read."""
import base64
import hashlib
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest import mock
import zlib

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from tests.test_launcher_tabs import fake_app  # noqa: E402
from tools.builder import totk_blueprint as T, totk_save as S  # noqa: E402
from tools.builder_jobs import tabs  # noqa: E402

UID = '1848bd8338eb6c5ba3443d6957c62973'
OTHER_STRING, OTHER_BINARY = 111, 222      # items whose data comes after the history: they must move with it
SIZE = 0x40000


def save_file(items, size=SIZE, keys=b''):
    """A save in the game's layout: items {hash: (group, value)}, the data in pair order, keys as the Bool64bitKey block,
    zeros to size. Inline kinds hold an int; arrays a list (BinaryArray: bytes, BoolArray: bools, Vector3Array: tuples)."""
    pairs, data = [], b''
    by_group = {g: [(h, v) for h, (gg, v) in items.items() if gg == g] for g in S.GROUPS}
    start = S.HEADER + 8 * (len(items) + len(S.GROUPS))
    for group in S.GROUPS:
        pairs.append((0, 0))
        for h, value in by_group[group]:
            if group in S.INLINE:
                pairs.append((h, struct.unpack('<I', struct.pack('<i' if group == 'Int' else '<I', value))[0]))
                continue
            if group == 'Bool64bitKey':
                pairs.append((h, 0))
                continue
            pairs.append((h, start + len(data)))
            if group == 'BinaryArray':
                data += struct.pack('<I', len(value)) + b''.join(struct.pack('<I', len(b)) + b for b in value)
            elif group == 'BoolArray':
                words = [0] * ((len(value) + 31) // 32)
                for i, bit in enumerate(value):
                    words[i // 32] |= int(bit) << (i % 32)
                data += struct.pack(f'<I{len(words)}I', len(value), *words)
            elif group == 'Vector3Array':
                data += struct.pack('<I', len(value)) + b''.join(struct.pack('<3f', *v) for v in value)
            elif group == 'IntArray':
                data += struct.pack(f'<I{len(value)}i', len(value), *value)
            elif group == 'String64':
                data += value.ljust(64, b'\0')
            else:
                raise AssertionError(group)
    keys_at = start + len(data)
    pairs = [(h, keys_at if items.get(h, ('',))[0] == 'Bool64bitKey' else v) for h, v in pairs]
    head = struct.pack('<III', S.MAGIC, 0x49E946, start).ljust(S.HEADER, b'\0')
    body = head + b''.join(struct.pack('<II', h, v) for h, v in pairs) + data + keys
    return body.ljust(size, b'\0')


def blueprint(parts=('SpObj_FastWheel_A_01', 'AsbObj_StoneRectangle_B_LL_01'), box=(-1, -1, -1, 1, 1, 1), extra=b''):
    blob = bytearray(T.SIZE)
    blob[:8] = b'CmbAct\0\0'
    blob[8:11] = bytes((2, len(parts), len(parts) - 1))
    for i, name in enumerate(parts):
        at = T.PART_START + T.PART * i + T.NAME_AT
        blob[at:at + len(name)] = name.encode()
    struct.pack_into('<6f', blob, T.BOX_AT, *box)
    return bytes(blob) + extra


def history(entries, favorite=()):
    """progress.sav and direct_file_save_related.sav items for a history: entries {index: order}, the rest unused."""
    order = [entries.get(i, -1) for i in range(T.ENTRIES)]
    blobs = [blueprint(('SpObj_Rocket_A_01',) * (i % 3 + 1)) if order[i] >= 0 else b'' for i in range(T.ENTRIES)]
    progress = {T.BLOB: ('BinaryArray', blobs), T.ORDER: ('IntArray', order),
                T.CAMERA_POS: ('Vector3Array', [(0.0, 10.0, 20.0)] * T.ENTRIES),
                T.CAMERA_AT: ('Vector3Array', [(0.0, 9.0, 18.0)] * T.ENTRIES),
                T.FAVORITE: ('BoolArray', [i in favorite for i in range(T.ENTRIES)]), T.FLAG_B: ('BoolArray', [False] * T.ENTRIES),
                T.COUNTER: ('Int', len(entries)), OTHER_STRING: ('String64', b'after the history'),
                OTHER_BINARY: ('BinaryArray', [b'tail one', b'tail two']), 333: ('Bool64bitKey', None), 444: ('Bool', 1)}
    pictures = [i if order[i] >= 0 else -1 for i in range(T.ENTRIES)]
    direct = {T.PICTURE: ('IntArray', pictures), T.IN_USE: ('BoolArray', [o >= 0 for o in order]), 555: ('Bool64bitKey', None)}
    return save_file(progress, keys=b'\x07' * 24), save_file(direct, size=1152)


def png(drawn=True, width=8, height=4):
    """A PNG as the game writes its pictures (RGBA): one opaque pixel, or every pixel 0 (the game's empty ones)."""
    rows = bytearray()
    for y in range(height):
        rows += b'\0' + bytes(4 * width)
    if drawn:
        rows[1:5] = b'\x10\x20\x30\xff'

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))


def caption(when):
    return save_file({h: ('Int', v) for h, v in zip(T.SAVED_AT, when)}, size=2048)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.profile = self.tmp / 'profile'
        self.account = self.profile / 'save' / UID
        (self.profile / 'users.txt').parent.mkdir(parents=True)
        (self.profile / 'users.txt').write_text(f'*{UID}\tLocal\n')

    def slot(self, name, entries, favorite=(), when=(2026, 12, 5, 17, 0, 0)):
        progress, direct = history(entries, favorite)
        folder = self.account / name
        folder.mkdir(parents=True, exist_ok=True)
        (folder / 'progress.sav').write_bytes(progress)
        (folder / 'direct_file_save_related.sav').write_bytes(direct)
        (folder / 'caption.sav').write_bytes(caption(when))
        return folder

    def cai(self, name='car.cai', data=None):
        path = self.tmp / 'blueprints' / name
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(data if data is not None else blueprint())
        return path


class SaveLayout(unittest.TestCase):
    def test_the_game_item_names(self):
        """murmur3 of the names, as the hashes in the player's saves (read 2026-12-05)."""
        self.assertEqual((T.BLOB, T.ORDER, T.CAMERA_POS, T.CAMERA_AT, T.FAVORITE),
                         (2774999734, 3531572817, 3317639189, 4017413287, 1744090219))
        self.assertEqual(S.murmur3(b''), 0)
        self.assertEqual(S.murmur3(b'abc'), 0xB3DD93FA)

    def test_a_longer_element_moves_what_follows_and_keeps_the_size(self):
        progress, _ = history({0: 0})
        save = S.Save.read(progress)
        tail_before = save.item(OTHER_BINARY).value
        grown = save.with_binary(T.BLOB, 5, b'x' * 100)
        self.assertEqual(len(grown.buf), len(progress))
        self.assertEqual(grown.item(OTHER_BINARY).value, tail_before + 100)
        self.assertEqual(grown.item(333).value, save.item(333).value + 100)          # the Bool64bitKey block moved too
        self.assertEqual(grown.buf[grown.item(333).value:grown.item(333).value + 24], b'\x07' * 24)
        self.assertEqual(grown.array(OTHER_BINARY), [b'tail one', b'tail two'])
        self.assertEqual(S.changed_items(save, grown), [T.BLOB])
        self.assertEqual(save.buf, progress)                                          # the old one untouched
        shrunk = grown.with_binary(T.BLOB, 5, b'')
        self.assertEqual(shrunk.buf, progress)

    def test_no_room_and_not_a_save(self):
        progress, _ = history({0: 0})
        save = S.Save.read(progress)
        self.assertRaises(S.SaveError, save.with_binary, T.BLOB, 1, b'x' * SIZE)
        self.assertRaises(S.SaveError, S.Save.read, b'nope' * 20)
        broken = bytearray(progress)
        struct.pack_into('<I', broken, save.item(OTHER_STRING).pair + 4, save.item(OTHER_STRING).value + 4)
        self.assertRaises(S.SaveError, S.Save.read, bytes(broken))                  # a gap in the data: refused

    def test_elements_and_values(self):
        save = S.Save.read(history({0: 0, 1: 1})[0])
        changed = save.with_element(T.FAVORITE, 33 % T.ENTRIES, True).with_element(T.ORDER, 2, 7).with_inline(T.COUNTER, -1)
        self.assertTrue(changed.array(T.FAVORITE)[3])
        self.assertEqual((changed.array(T.ORDER)[2], changed.inline(T.COUNTER)), (7, -1))
        self.assertEqual(S.changed_items(save, changed), sorted((T.FAVORITE, T.ORDER, T.COUNTER)))
        self.assertRaises(S.SaveError, save.with_element, T.ORDER, T.ENTRIES, 0)


class Blueprints(Base):
    def test_the_three_file_sizes(self):
        camera = struct.pack('<6f', 1, 2, 3, 4, 5, 6)
        self.assertIsNone(T.parse_blueprint(blueprint()).camera)
        self.assertEqual(T.parse_blueprint(blueprint(extra=camera)).camera, ((1, 2, 3), (4, 5, 6)))
        schematic = T.parse_blueprint(blueprint(extra=bytes(T.SCHEMATIC_SIZE - T.SIZE)))
        self.assertEqual((len(schematic.blob), schematic.parts), (T.SIZE, ['SpObj_FastWheel_A_01', 'AsbObj_StoneRectangle_B_LL_01']))
        self.assertEqual(schematic.summary()['size_m'], round(2 * 3 ** 0.5, 2))
        for bad in (b'CmbAct' + bytes(10), b'Nope!!' + bytes(T.SIZE - 6), blueprint(('A',) * 22)[:T.SIZE],
                    blueprint(('',))):
            self.assertRaises(T.BlueprintError, T.parse_blueprint, bad)

    def test_the_folder_lists_newest_first(self):
        old = self.cai('old.cai')
        os.utime(old, (1, 1))
        self.cai('new.cai')
        self.cai('broken.cai', b'not one')
        os.utime(self.tmp / 'blueprints/broken.cai', (0, 0))
        rows = T.blueprint_files(self.tmp / 'blueprints')
        self.assertEqual([r['name'] for r in rows], ['new.cai', 'old.cai', 'broken.cai'])
        self.assertEqual((rows[0]['parts'], 'error' in rows[2]), (2, True))
        self.assertEqual(T.blueprint_files(self.tmp / 'missing'), [])


class Import(Base):
    def test_the_newest_slot_by_its_caption_and_the_marked_user(self):
        self.slot('slot_00', {0: 0}, when=(2026, 12, 5, 17, 50, 42))
        newest = self.slot('slot_02', {0: 0}, when=(2026, 12, 5, 17, 52, 35))
        os.utime(newest / 'progress.sav', (1, 1))                                     # the file times do not decide
        (self.profile / 'save' / ('0' * 32)).mkdir()                                  # another user, not marked
        account, slot = T.newest_slot(self.profile)
        self.assertEqual((account.name, slot.path.name), (UID, 'slot_02'))

    def test_a_free_entry_becomes_the_newest(self):
        self.slot('slot_00', {0: 0, 1: 1, 2: 2})
        other = self.slot('slot_01', {0: 0, 3: 1}, when=(2026, 1, 1, 0, 0, 0))
        direct = S.Save.read((other / 'direct_file_save_related.sav').read_bytes()).with_element(T.PICTURE, 3, 9)
        (other / 'direct_file_save_related.sav').write_bytes(direct.buf)            # another slot uses picture 9
        icons = self.profile / 'cache/0/icon'
        icons.mkdir(parents=True)
        (icons / 'Draft_004.png').write_bytes(png(drawn=False))                       # a cached picture for 4 (an empty one too)
        account, slot = T.newest_slot(self.profile)
        plan = T.plan_import(account, slot, T.read_blueprint(self.cai()))
        self.assertEqual((plan.index, plan.replaced), (3, None))
        self.assertEqual(plan.progress.array(T.ORDER)[:4], [1, 2, 3, 0])
        self.assertEqual(plan.progress.inline(T.COUNTER), 4)
        self.assertEqual(plan.picture, 10)                                            # past 9 (other slot) and 4 (cached)
        self.assertEqual(plan.direct.array(T.PICTURE)[3], 10)
        self.assertTrue(plan.direct.array(T.IN_USE)[3])
        self.assertEqual(plan.progress.array(T.BLOB)[3], blueprint())
        self.assertEqual(plan.progress.array(OTHER_BINARY), [b'tail one', b'tail two'])
        self.assertEqual(set(plan.changed), {T.BLOB, T.ORDER, T.COUNTER, T.PICTURE, T.IN_USE})   # the camera: the same values
        # the camera: the newest entry's (a 1-part rocket, box 2 x 2 x 2) scaled to this blueprint's size (the same box)
        self.assertEqual(plan.progress.array(T.CAMERA_POS)[3], (0.0, 10.0, 20.0))

    def test_a_full_history_replaces_the_oldest_that_is_not_a_favourite(self):
        entries = {i: T.ENTRIES - 1 - i for i in range(T.ENTRIES)}                   # entry 0 is the oldest
        self.slot('slot_00', entries, favorite=(0,))
        account, slot = T.newest_slot(self.profile)
        self.assertEqual((slot.free(), slot.default_replace()), (None, 1))
        plan = T.plan_import(account, slot, T.read_blueprint(self.cai()))
        order = plan.progress.array(T.ORDER)
        self.assertEqual((plan.index, plan.replaced['index'], order[1], order[0]), (1, 1, 0, 29))   # older ones keep theirs
        self.assertEqual(sorted(order), list(range(T.ENTRIES)))
        self.assertFalse(plan.progress.array(T.FAVORITE)[1])
        chosen = T.plan_import(account, slot, T.read_blueprint(self.cai()), replace=0)
        self.assertEqual((chosen.index, chosen.progress.array(T.ORDER)), (0, slot.progress.array(T.ORDER)))   # its place kept
        self.assertEqual(chosen.progress.array(T.BLOB)[0], blueprint())
        self.assertRaises(T.BlueprintError, T.plan_import, account, slot, T.read_blueprint(self.cai()), T.ENTRIES)

    def test_an_import_in_place_of_a_chosen_entry(self):
        """导入到 第 N 个 (user 2026-12-06: "用户可以选择 导入都哪里 比如第一个蓝图"): also with room left, the entry chosen is
        replaced and the new one has its place; an empty entry is refused."""
        self.slot('slot_00', {0: 1, 4: 0, 7: 2}, favorite=(4,))
        account, slot = T.newest_slot(self.profile)
        first = T.plan_import(account, slot, T.read_blueprint(self.cai()), replace=4)   # the newest, a favourite
        self.assertEqual((first.index, first.replaced['index']), (4, 4))
        self.assertEqual(first.progress.array(T.ORDER), slot.progress.array(T.ORDER))
        self.assertEqual(first.progress.array(T.BLOB)[4], blueprint())
        self.assertFalse(first.progress.array(T.FAVORITE)[4])                          # another blueprint: not a favourite
        self.assertNotIn(T.ORDER, first.changed)
        self.assertRaises(T.BlueprintError, T.plan_import, account, slot, T.read_blueprint(self.cai()), 1)   # empty
        newest = T.plan_import(account, slot, T.read_blueprint(self.cai()))              # no choice: a free one, newest
        self.assertEqual((newest.index, newest.progress.array(T.ORDER)[1], newest.progress.array(T.ORDER)[4]), (1, 0, 1))

    def test_the_file_camera_and_the_write(self):
        folder = self.slot('slot_00', {0: 0})
        linked = self.tmp / 'save-backup-link'
        os.link(folder / 'progress.sav', linked)                                     # a hard link keeps the old bytes
        before = linked.read_bytes()
        account, slot = T.newest_slot(self.profile)
        camera = struct.pack('<6f', 0, 5, 9, 0, 4, 8)
        plan = T.plan_import(account, slot, T.read_blueprint(self.cai(data=blueprint(extra=camera))))
        self.assertEqual(plan.progress.array(T.CAMERA_AT)[plan.index], (0.0, 4.0, 8.0))
        backup = T.write_plan(plan, self.tmp / 'backups')
        self.assertEqual((backup / 'progress.sav').read_bytes(), before)
        self.assertEqual(linked.read_bytes(), before)
        self.assertEqual((folder / 'progress.sav').read_bytes(), plan.progress.buf)
        self.assertEqual(T.Slot.open(folder).history()[plan.index]['parts'], 2)
        self.assertFalse(list(folder.glob('*.blueprint-tmp')))


class SavesTab(Base):
    def setUp(self):
        super().setUp()
        self.home = self.tmp / 'home'
        self.app = fake_app(self.tmp)
        env = mock.patch.dict(os.environ, {k: v for k, v in os.environ.items() if k != 'TOTK_PROFILE_DIR'}, clear=True)
        env.start()
        self.addCleanup(env.stop)

    def call(self, action, **args):
        return tabs.call('saves', action, self.app, args, home=self.home)

    def test_list_then_import(self):
        self.slot('slot_00', {0: 0})
        self.cai()
        listed = self.call('blueprints', profile=str(self.profile), folder=str(self.tmp / 'blueprints'))
        self.assertTrue(listed['ok'], listed)
        result = listed['result']
        self.assertEqual((result['slot'], result['free'], [f['name'] for f in result['files']]), ('slot_00', 1, ['car.cai']))
        with mock.patch('tools.builder_jobs.tab_saves.running', return_value=True):
            refused = self.call('blueprint_import', file=str(self.cai()), profile=str(self.profile))
        self.assertFalse(refused['ok'])
        done = self.call('blueprint_import', file=str(self.cai()), profile=str(self.profile))
        self.assertTrue(done['ok'], done)
        self.assertEqual((done['result']['ok'], done['result']['index'], done['result']['replaced']), (True, 1, None))
        self.assertEqual(done['result']['place'], 1)
        placed = self.call('blueprint_import', file=str(self.cai()), replace=0, profile=str(self.profile))   # 导入到 第 2 个
        self.assertTrue(placed['ok'], placed)
        self.assertEqual((placed['result']['index'], placed['result']['place'], placed['result']['replaced']['index']), (0, 2, 0))
        rows = {r['index']: r for r in self.call('blueprints', profile=str(self.profile))['result']['history']}
        stale = self.call('blueprint_import', file=str(self.cai()), replace=0, expect='0' * 64, profile=str(self.profile))
        self.assertFalse(stale['ok'])                                                 # the game saved another there
        kept = self.call('blueprint_import', file=str(self.cai()), replace=0, expect=rows[0]['sha256'], profile=str(self.profile))
        self.assertTrue(kept['ok'], kept)
        self.assertFalse(self.call('blueprint_import', file=str(self.cai()), expect='0' * 64, profile=str(self.profile))['ok'])
        self.assertTrue(Path(done['result']['backup'], 'progress.sav').is_file())
        self.assertTrue(str(Path(done['result']['backup'])).startswith(str(self.home)))
        bad = self.call('blueprint_import', file=str(self.cai('bad.cai', b'x')), profile=str(self.profile))
        self.assertFalse(bad['ok'])
        self.assertFalse(self.call('blueprint_import', file=str(self.cai()), replace=True, profile=str(self.profile))['ok'])
        self.assertFalse(self.call('blueprint_import', file=str(self.cai()), replace=5, profile=str(self.profile))['ok'])   # empty

    def test_share_reads_one_entry_with_its_picture(self):
        """blueprints lists each entry's sha256 and the game's picture when the cache has it (Draft_NNN.png, three digits);
        blueprint_export answers one entry's 6688 bytes, the same sha256 and that picture, and refuses an empty or
        missing entry (user 2026-12-06: "列出自己的蓝图 可以点击按钮 分享")."""
        self.slot('slot_00', {0: 1, 4: 0})
        icons = self.profile / 'cache/0/icon'
        icons.mkdir(parents=True)
        (icons / 'Draft_004.png').write_bytes(png())                                  # entry 4's picture number is 4
        (icons / 'Draft_4.png').write_bytes(png())                                    # not the game's name for it
        (icons / 'Draft_000.png').write_bytes(png(drawn=False))                       # entry 0's: the game drew nothing
        listed = self.call('blueprints', profile=str(self.profile), folder=str(self.tmp / 'blueprints'))['result']
        rows = {r['index']: r for r in listed['history']}
        self.assertEqual(rows[4]['picture_file'], str(icons / 'Draft_004.png'))
        self.assertNotIn('picture_file', rows[0])                                     # an empty picture is none
        self.assertNotIn('sha256', rows[1])                                           # unused
        blob = S.Save.read((self.account / 'slot_00/progress.sav').read_bytes()).array(T.BLOB)[4]
        self.assertEqual(rows[4]['sha256'], hashlib.sha256(blob).hexdigest())
        got = self.call('blueprint_export', index=4, profile=str(self.profile))
        self.assertTrue(got['ok'], got)
        result = got['result']
        self.assertEqual(base64.b64decode(result['cai']), blob)
        self.assertEqual((result['sha256'], result['picture_file'], result['order'], result['slot']),
                         (rows[4]['sha256'], str(icons / 'Draft_004.png'), 0, 'slot_00'))
        self.assertEqual(result['parts'], 2)
        with mock.patch('tools.builder_jobs.tab_saves.running', return_value=True):  # read only: also while the game runs
            self.assertTrue(self.call('blueprint_export', index=0, profile=str(self.profile))['ok'])
        self.assertTrue(T.drawn(icons / 'Draft_004.png'))
        self.assertFalse(T.drawn(icons / 'Draft_000.png'))
        self.assertFalse(T.drawn(self.cai()))                                         # not a PNG
        for index in (1, 30, -1, True, '4'):
            self.assertFalse(self.call('blueprint_export', index=index, profile=str(self.profile))['ok'], index)

    def test_no_save_yet(self):
        (self.profile / 'save' / UID).mkdir(parents=True)
        result = self.call('blueprints', profile=str(self.profile), folder=str(self.tmp / 'blueprints'))['result']
        self.assertIn('save_error', result)



class TheNintendoSwitch2Edition(unittest.TestCase):
    """The 蓝图 page on the NS2 Edition (user 2026-12-12: "ns2的 王国 要和ns1一样都有"): its saves are 1.4.3's format (its
    own slots read 0x49e946, 30 entries), its history in the same GameData tables behind main+0x3c21540 (run k1-chain),
    and it shares into Tears of the Kingdom's list, the one game the site takes."""
    RUNTIME = REPO / 'games/totk/runtime'

    def test_the_job_takes_the_edition(self):
        from types import SimpleNamespace
        from tools.builder_jobs import saves_blueprints
        for game in ('totk', 'tk2'):
            saves_blueprints._totk(SimpleNamespace(spec=SimpleNamespace(id=game)))
        with self.assertRaises(tabs.TabError):
            saves_blueprints._totk(SimpleNamespace(spec=SimpleNamespace(id='botw')))

    def test_the_manager_of_each_build(self):
        live = (self.RUNTIME / 'blueprint_live.h').read_text()
        block = live[live.index('#if defined(GAME_TOTK2)'):]
        block = block[:block.index('#endif') + 6]
        lines = [l for l in block.splitlines() if l.startswith(('#', 'enum'))]
        self.assertEqual(lines, ['#if defined(GAME_TOTK2)', 'enum { BL_MGR_AT = 0x3c21540 };', '#else',
                                 'enum { BL_MGR_AT = 0x3ad66b0 };', '#endif'])
        self.assertEqual(live.count('BL_MGR_AT ='), 2)   # one manager address per build, nowhere else

    def test_page_on_and_one_shared_list(self):
        settings = (self.RUNTIME / 'settings_game.h').read_text()
        block = settings[settings.index('#if defined(GAME_TOTK2) && !TARGET_OS_IPHONE'):]
        self.assertIn('#define SETTINGS_HAS_BLUEPRINTS 1', block[:block.index('#endif')])
        site = (self.RUNTIME / 'blueprint_site.h').read_text()
        self.assertIn('#define BLUEPRINT_GAME "totk"', site)
        self.assertNotIn('GAME_INBOX_ID', site)   # the Edition's inbox id (totk2) is not a blueprint game on the site
        self.assertEqual(site.count('@BLUEPRINT_GAME'), 3)   # the list, the share, the picker

    def test_scripted_runs_answer_the_dialogs(self):
        """A game run with TOTK_BLUEPRINT_ANSWER (tests only, unset for players) gets no modal window: run k4-blueprints
        stood at the 选择 dialog until its close timed out. The place it names, the outcome in the log."""
        tab = (self.RUNTIME / 'blueprint_tab.h').read_text()
        for function in ('static NSInteger blueprint_ask_alert(', 'static void blueprint_tell_alert('):
            body = tab[tab.index(function):]
            self.assertLess(body.index('getenv("TOTK_BLUEPRINT_ANSWER")'), body.index('NSAlert *alert=[NSAlert new]'))
        self.assertIn('[where indexOfItemWithTag:tag]>=0?tag:NSNotFound', tab)   # a place the pop-up lacks: not imported


if __name__ == '__main__':
    unittest.main()
