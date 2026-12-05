"""The rest of a BCML package's logs merged into the player's files (tools/builder/mod_botw_logs.py, botw_byml.py,
botw_msbt.py; user 2026-12-05: "做 2"): actor info, game data, save data, events, the main field's static data, map
units, shops and text in every language. A fake built app whose RomFS holds made-up files in the game's formats, written
by our own writers; the logs are written the way BCML writes them. Nothing from the game."""
import json
import zlib

from test_builder_mod_bcml import PackageBase, sarc, table
from tools.builder import botw_byml as B, botw_formats as F, botw_msbt as M, mod_botw, mod_botw_logs as L

U = B.U32


def byml(tree):
    return F.yaz0_compress(B.byml_write(tree))


def actor(name, **fields):
    return {'name': name, 'instSize': 100, 'profile': 'Item', 'tags': {'a': 1}, **fields}


def flag(name, init=0):
    return {'DataName': name, 'HashValue': zlib.crc32(name.encode()) - 2**32 * (zlib.crc32(name.encode()) >= 2**31),
            'InitValue': init, 'IsSave': True}


def messages(entries, attributes=False):
    return M.msbt_write(M.Msbt({k: M.Entry(M.contents_text(v), 'Npc' if attributes else None)
                                for k, v in entries.items()}, groups=7, atr_size=4 if attributes else 0))


ACTORS = [actor('Weapon_Sword_001', attackPower=5), actor('Armor_001_Head', armorDefence=1)]
ACTOR_INFO = {'Actors': sorted(ACTORS, key=lambda a: zlib.crc32(a['name'].encode())),
              'Hashes': [h if h < 2**31 else U(h) for h in sorted(zlib.crc32(a['name'].encode()) for a in ACTORS)]}
SAVE = {'IsCommon': False, 'IsCommonAtSameAccount': False, 'IsSaveSecureCode': True, 'file_name': 'game_data.sav'}
SAVEDATA = sarc({'/saveformat_0.bgsvdata': B.byml_write({'file_list': [SAVE, [{'HashValue': 5, 'DataName': 'A'}]],
                                                         'save_info': [{'revision': 1}]}),
                 '/saveformat_1.bgsvdata': B.byml_write({'file_list': [{**SAVE, 'file_name': 'caption.sav'}, []],
                                                         'save_info': [{'revision': 1}]})}, True)
GAMEDATA = sarc({'/bool_data_0.bgdata': B.byml_write({'bool_data': [flag('Old_Flag'), flag('Gone_Flag')]}),
                 '/s32_data_0.bgdata': B.byml_write({'s32_data': [flag('Count')]})}, True)
STATIC = {'StartPos': [{'Map': 'A-1', 'PosName': 'Gate', 'Translate': {'X': 1.5, 'Y': 2.0, 'Z': -3.5}}]}
BOOTUP = sarc({'GameData/gamedata.ssarc': GAMEDATA, 'GameData/savedataformat.ssarc': SAVEDATA,
               'Event/EventInfo.product.sbyml': byml({'Old<Talk>': {'mode': 'Seamless'}, 'Keep<Talk>': {'mode': 'A'}}),
               'Map/MainField/Static.smubin': byml(STATIC)})
SWORDS = {'Weapon_Sword_001_Name': [{'text': "Traveler's Sword"}],
          'Weapon_Sword_001_Desc': [{'control': {'kind': 'set_colour', 'colour': 'red'}}, {'text': 'Sharp'},
                                    {'control': {'kind': 'reset_colour'}}]}


def language(lang, name):
    return sarc({f'Message/Msg_{lang}.product.ssarc': sarc({'ActorType/WeaponSmallSword.msbt': messages(
        {**SWORDS, 'Weapon_Sword_001_Name': [{'text': name}]})}, True)})


MAP = {'Objs': [{'HashId': U(10), 'UnitConfigName': 'Tree'}, {'HashId': U(20), 'UnitConfigName': 'Rock'},
                {'HashId': U(30), 'UnitConfigName': 'Bush'}], 'Rails': []}
SHOP_HEADER = {'TableNum': 1, 'Table01': 'Normal'}


def shop_file(items):
    header = F.PObject({F.name_hash('TableNum'): L._int(1), F.name_hash('Table01'): L._string64('Normal')})
    table_obj = F.PObject({F.name_hash('ColumnNum'): L._int(len(items))})
    for j, name in enumerate(items, 1):
        table_obj.params[F.name_hash(f'ItemSort{j:03d}')] = L._int(j - 1)
        table_obj.params[F.name_hash(f'ItemName{j:03d}')] = L._string64(name)
        for key in L.SHOP_KEYS[1:]:
            table_obj.params[F.name_hash(f'{key}{j:03d}')] = L._int(j)
    return F.aamp_write(F.Aamp(F.PList({}, {F.name_hash('Header'): header, F.name_hash('Normal'): table_obj})))


SHOP_PACK = sarc({'Actor/ShopData/Npc_Shop.bshop': shop_file(['Item_Apple', 'Item_Meat'])}, True)
FILES = {'Actor/ActorInfo.product.sbyml': byml(ACTOR_INFO), 'Pack/Bootup.pack': BOOTUP,
         'Pack/Bootup_USen.pack': language('USen', "Traveler's Sword"), 'Pack/Bootup_CNzh.pack': language('CNzh', '旅人之剑'),
         'Pack/Bootup_JPja.pack': language('JPja', '旅人の剣'),
         'Pack/TitleBG.pack': sarc({'Map/MainField/A-1/A-1_Static.smubin': byml(MAP)}),
         'Actor/Pack/Npc_Shop.sbactorpack': SHOP_PACK,
         mod_botw.RSTB_PATH: table({'GameData/gamedata.sarc': 500, 'Message/Msg_USen.product.sarc': 300})}

ACTOR_LOG = """'{new}':
  instSize: 2048
  name: Weapon_Sword_890
  profile: WeaponSmallSword
  tags: {{tag1: 5,tag2: !u 0xB0C9E79A}}
  itemUseIconActorName:
'{old}':
  attackPower: 40
""".format(new=zlib.crc32(b'Weapon_Sword_890'), old=zlib.crc32(b'Weapon_Sword_001'))
GAMEDATA_LOG = """bool_data:
  add:
    IsGet_Weapon_Sword_890:
      DataName: IsGet_Weapon_Sword_890
      HashValue: -2066526901
      InitValue: 0
      IsSave: true
  del: [Gone_Flag]
s32_data:
  add: {}
  del: []
"""
SAVE_LOG = """add:
- {DataName: IsGet_Weapon_Sword_890, HashValue: -2066526901}
del: []
"""
EVENT_LOG = """New<Talk>:
  mode: Seamless
  subfile:
  - {file: InitTalk.bfevfl}
Old<Talk>:
  mode: Demo
"""
STATIC_LOG = """StartPos:
  2-3Sleepover:
    Map: B-7
    PosName: Sleepover
    Translate: {X: 1.2, Y: 2.5, Z: -3.9}
  22-3Gate:
    remove: true
"""
MAP_LOG = """A-1_Static:
  Objs:
    add:
    - HashId: !u 0xfffcedb1
      Translate: [1.0, 2.0, 3.0]
      UnitConfigName: Diary
    del: [!u 0x1e]
    mod:
      '20':
        HashId: !u 0x14
        UnitConfigName: BigRock
  Rails:
    add: []
    del: []
    mod: {}
"""
SHOP_PATH = '01007EF00011E000/romfs/Actor/Pack/Npc_Shop.sbactorpack//Actor/ShopData/Npc_Shop.bshop'


def shop_log():
    item = F.PObject({F.name_hash('ItemName'): L._string64('Weapon_Sword_890'), F.name_hash('ItemNum'): L._int(1),
                      F.name_hash('ItemAdjustPrice'): L._int(0), F.name_hash('ItemLookGetFlg'): L._int(0),
                      F.name_hash('ItemAmount'): L._int(1)})
    additions = F.PList({F.name_hash('Normal'): F.PList({}, {F.name_hash('Weapon_Sword_890'): item})},
                        {F.name_hash('TableNames'): F.PObject({F.name_hash('Normal'): L._string64('Normal')})})
    removals = F.PList({F.name_hash('Normal'): F.PList({}, {F.name_hash('Item_Meat'): F.PObject()})})
    diff = F.PList({F.name_hash('Additions'): additions, F.name_hash('Removals'): removals})
    names = F.PObject({F.name_hash('File0'): (20, SHOP_PATH.encode())})
    return F.aamp_write(F.Aamp(F.PList({F.name_hash(SHOP_PATH): diff}, {F.name_hash('Filenames'): names})))


TEXTS = {'USen': {'ActorType/WeaponSmallSword.msyt': {
    'Weapon_Sword_890_Name': {'contents': [{'text': 'Aegis'}]},
    'Weapon_Sword_001_Desc': {'contents': [{'control': {'kind': 'pause', 'length': 'long'}}, {'text': 'Dull'}]}},
    'EventFlowMsg/Npc_New.msyt': {'Talk_00': {'attributes': 'Npc_New', 'contents': [
        {'text': 'Hi'}, {'control': {'kind': 'choice', 'choice_labels': [1, 2], 'selected_index': 0, 'cancel_index': 1,
                                     'unknown': 6}}]}}}}


class Logs(PackageBase):
    FILES = FILES

    def nested(self, mod_id, chain):
        data = (self.romfs(mod_id) / chain[0]).read_bytes()
        for name in chain[1:]:
            data = F.sarc_read(F.yaz0_decompress(data)).files[name]
        return F.yaz0_decompress(data)

    def test_every_log_merged_into_the_game_files(self):
        bnp = self.package('Mythra', {}, {
            'actorinfo.yml': ACTOR_LOG.encode(), 'gamedata.yml': GAMEDATA_LOG.encode(), 'savedata.yml': SAVE_LOG.encode(),
            'eventinfo.yml': EVENT_LOG.encode(), 'mainstatic.yml': STATIC_LOG.encode(), 'map.yml': MAP_LOG.encode(),
            'shop.aamp': shop_log(), 'texts.json': TEXTS})
        [mod_id] = self.add(bnp)
        self.assertEqual(self.library.state['notes'][mod_id], ['bnp_merged'])

        info = B.byml_read(self.nested(mod_id, ['Actor/ActorInfo.product.sbyml']))
        names = [a['name'] for a in info['Actors']]
        self.assertEqual(info['Hashes'], sorted(zlib.crc32(n.encode()) for n in names))
        actors = {a['name']: a for a in info['Actors']}
        self.assertEqual(actors['Weapon_Sword_890']['tags'], {'tag1': 5, 'tag2': 0xB0C9E79A})
        self.assertIsInstance(actors['Weapon_Sword_890']['tags']['tag2'], B.U32)
        self.assertEqual(actors['Weapon_Sword_890']['itemUseIconActorName'], '')
        self.assertEqual((actors['Weapon_Sword_001']['attackPower'], actors['Weapon_Sword_001']['tags']), (40, {'a': 1}))
        self.assertEqual(actors['Armor_001_Head'], actor('Armor_001_Head', armorDefence=1))

        gamedata = F.sarc_read(self.nested(mod_id, ['Pack/Bootup.pack', 'GameData/gamedata.ssarc'])).files
        flags = [e['DataName'] for e in B.byml_read(gamedata['/bool_data_0.bgdata'])['bool_data']]
        self.assertEqual(flags, ['Old_Flag', 'IsGet_Weapon_Sword_890'])
        self.assertEqual(B.byml_read(gamedata['/s32_data_0.bgdata']), {'s32_data': [flag('Count')]})
        saves = F.sarc_read(self.nested(mod_id, ['Pack/Bootup.pack', 'GameData/savedataformat.ssarc'])).files
        first = B.byml_read(saves['/saveformat_0.bgsvdata'])
        self.assertEqual([e['HashValue'] for e in first['file_list'][1]], [-2066526901, 5])
        self.assertEqual(first['save_info'], [{'revision': 1}])
        self.assertEqual(B.byml_read(saves['/saveformat_1.bgsvdata'])['file_list'][0]['file_name'], 'caption.sav')

        events = B.byml_read(self.nested(mod_id, ['Pack/Bootup.pack', 'Event/EventInfo.product.sbyml']))
        self.assertEqual(events, {'Old<Talk>': {'mode': 'Demo'}, 'Keep<Talk>': {'mode': 'A'},
                                  'New<Talk>': {'mode': 'Seamless', 'subfile': [{'file': 'InitTalk.bfevfl'}]}})
        static = B.byml_read(self.nested(mod_id, ['Pack/Bootup.pack', 'Map/MainField/Static.smubin']))
        self.assertEqual([p['PosName'] for p in static['StartPos']], ['Sleepover'])   # Gate removed by its key

        unit = B.byml_read(self.nested(mod_id, ['Pack/TitleBG.pack', 'Map/MainField/A-1/A-1_Static.smubin']))
        self.assertEqual([(o['HashId'], o['UnitConfigName']) for o in unit['Objs']],
                         [(10, 'Tree'), (20, 'BigRock'), (0xfffcedb1, 'Diary')])

        shop = F.aamp_read(self.nested(mod_id, ['Actor/Pack/Npc_Shop.sbactorpack', 'Actor/ShopData/Npc_Shop.bshop']))
        self.assertEqual({t: list(items) for t, items in L._shop_tables(shop).items()},
                         {'Normal': ['Item_Apple', 'Weapon_Sword_890']})

        for lang, kept in (('USen', "Traveler's Sword"), ('CNzh', '旅人之剑'), ('JPja', '旅人の剣')):
            msg = F.sarc_read(self.nested(mod_id, [f'Pack/Bootup_{lang}.pack', f'Message/Msg_{lang}.product.ssarc']))
            swords = M.msbt_read(msg.files['ActorType/WeaponSmallSword.msbt']).entries
            self.assertEqual(M.text_contents(swords['Weapon_Sword_890_Name'].text), [{'text': 'Aegis'}])
            self.assertEqual(M.text_contents(swords['Weapon_Sword_001_Name'].text), [{'text': kept}])
            self.assertEqual(M.text_contents(swords['Weapon_Sword_001_Desc'].text),
                             [{'control': {'kind': 'pause', 'length': 'long'}}, {'text': 'Dull'}])
            npc = M.msbt_read(msg.files['EventFlowMsg/Npc_New.msbt'])
            self.assertEqual((npc.atr_size, npc.entries['Talk_00'].attributes), (4, 'Npc_New'))

        sizes = F.rstb_read((self.romfs(mod_id) / mod_botw.RSTB_PATH).read_bytes())
        self.assertGreater(sizes.get('GameData/gamedata.sarc'), 500)
        self.assertGreater(sizes.get('Message/Msg_USen.product.sarc'), 300)

    def test_a_later_mod_wins_and_the_largest_instance_size(self):
        first = self.package('First', {}, {'actorinfo.yml': b"'%d':\n  attackPower: 7\n  instSize: 5000\n"
                                           % zlib.crc32(b'Weapon_Sword_001')})
        second = self.package('Second', {}, {'actorinfo.yml': b"'%d':\n  attackPower: 9\n  instSize: 300\n"
                                             % zlib.crc32(b'Weapon_Sword_001'),
                                             'texts.json': {'EUen': {'ActorType/WeaponSmallSword.msyt': {
                                                 'Weapon_Sword_001_Name': {'contents': [{'text': 'Second'}]}}}}})
        ids = [*self.add(first), *self.add(second)]
        out = self.tmp / 'together'
        mod_botw.merge(self.repo, self.app, 'botw190', [self.library.path(m) / mod_botw.SOURCE for m in ids], out)
        info = B.byml_read(F.yaz0_decompress((out / 'romfs/Actor/ActorInfo.product.sbyml').read_bytes()))
        sword = next(a for a in info['Actors'] if a['name'] == 'Weapon_Sword_001')
        self.assertEqual((sword['attackPower'], sword['instSize']), (9, 5000))
        boot = F.sarc_read((out / 'romfs/Pack/Bootup_CNzh.pack').read_bytes()).files
        msg = F.sarc_read(F.yaz0_decompress(boot['Message/Msg_CNzh.product.ssarc'])).files
        entry = M.msbt_read(msg['ActorType/WeaponSmallSword.msbt']).entries['Weapon_Sword_001_Name']
        self.assertEqual(M.text_contents(entry.text), [{'text': 'Second'}])        # EUen: the nearest for CNzh

    @property
    def repo(self):
        from pathlib import Path
        return Path(__file__).resolve().parents[1]


class Formats(PackageBase):
    def test_byml_every_kind_both_byte_orders(self):
        tree = {'b': True, 'i': -5, 'f': 1.5, 'u': U(0xFFFFFFFF), 'l': B.S64(-2**40), 'ul': B.U64(2**63),
                'd': B.F64(0.1), 'n': None, 's': 'é', 'list': [1, 'x', {'k': [True]}], 'same': [1, 'x', {'k': [True]}]}
        for big in (False, True):
            data = B.byml_write(tree, big)
            self.assertEqual((data[:2], B.byml_read(data)), (b'BY' if big else b'YB', tree))
        self.assertEqual(B.byml_read(B.byml_write(tree)).keys(), tree.keys())
        self.assertRaises(F.FormatError, B.byml_write, {'big': 2**40})

    def test_byml_text_as_bcml_writes_it(self):
        text = """'1':
  aabb: {X: 0.5,Y: -1.0}
  tags: {a: !u 0xFF, b: 'it''s'}
  empty:
  list:
  - {file: a.bfevfl}
  - plain
  nested:
    deeper: [1, 2.5, true, null, "q\\"d"]
  big: !l 5
key: value
"""
        self.assertEqual(B.byml_from_text(text), {
            '1': {'aabb': {'X': 0.5, 'Y': -1.0}, 'tags': {'a': 255, 'b': "it's"}, 'empty': '',
                  'list': [{'file': 'a.bfevfl'}, 'plain'], 'nested': {'deeper': [1, 2.5, True, None, 'q"d']}, 'big': 5},
            'key': 'value'})
        self.assertIsInstance(B.byml_from_text(text)['1']['big'], B.S64)
        self.assertEqual(B.byml_from_text('add:\n- {HashValue: 1}\ndel: []\n'), {'add': [{'HashValue': 1}], 'del': []})
        self.assertEqual(B.byml_from_text("a:\n  b:\n  - c: 1\n    d: 2\n"), {'a': {'b': [{'c': 1, 'd': 2}]}})

    def test_msbt_round_trip_and_control_bytes(self):
        contents = [{'text': 'A'}, {'control': {'kind': 'set_colour', 'colour': 'blue'}},
                    {'control': {'kind': 'variable', 'variable_kind': 17, 'name': 'Count'}},
                    {'control': {'kind': 'icon', 'icon': {'zl': 15}}}, {'control': {'kind': 'icon', 'icon': 'b'}},
                    {'control': {'kind': 'sound', 'unknown': [7, 11]}}, {'control': {'kind': 'animation', 'name': 'Pose'}},
                    {'control': {'kind': 'pause', 'frames': 20}}, {'control': {'kind': 'text_size', 'percent': 125}}]
        text = M.contents_text(contents)
        self.assertEqual(text[2:12], bytes.fromhex('0e00 0000 0300 0200 0200'))      # set_colour blue: 0 / 3, 2 bytes
        self.assertEqual(M.text_contents(text), contents)
        raw = [{'control': {'kind': 'raw', 'zero': {'four': {'field_1': 0}}}},
               {'control': {'kind': 'raw', 'one': {'one': {'field_1': 4, 'field_2': 7}}}}]
        self.assertEqual(M.contents_text(raw), bytes.fromhex('0e00 0000 0400 0000') + bytes.fromhex('0e00 0100 0100 0400 07000000'))
        msbt = M.Msbt({'One': M.Entry(text, 'Npc_A'), 'Two': M.Entry('ü'.encode('utf-16-le'), '')}, 3, 4)
        again = M.msbt_read(M.msbt_write(msbt))
        self.assertEqual((again.entries, again.groups, again.atr_size), (msbt.entries, 3, 4))
        self.assertEqual(M.msbt_write(again), M.msbt_write(msbt))

    def test_nearest_language(self):
        self.assertEqual(L.nearest_language('USen', ['USen', 'EUen']), 'USen')
        self.assertEqual(L.nearest_language('EUfr', ['USfr', 'USen']), 'USfr')
        self.assertEqual(L.nearest_language('CNzh', ['EUde', 'USen']), 'USen')
        self.assertEqual(L.nearest_language('CNzh', ['EUde']), 'EUde')
        self.assertIsNone(L.nearest_language('CNzh', []))
