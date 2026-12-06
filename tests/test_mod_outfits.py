"""tools/builder/mod_outfits.py (2026-12-05, user "1 做"): what a mod changes, as the 角色替换 page says what to wear.
A playable-character mod showed "in use" while the player saw Link: Rinkuru's attire changes only the 初始之勇者 set
(Armor_230). The armor pieces come from the mod's paths, their names from the game's PouchContent text (a small MSBT
made here; no game data in the repository); the names in these tests are the player's game's (CNzh 1.4.3)."""
from pathlib import Path
import struct
import tempfile
import unittest
import unittest.mock

from tools.builder import mod_outfits


def make_msbt(pairs):
    """An MSBT with one label group per pair (LBL1) and the texts (TXT2, UTF-16LE)."""
    labels = b''.join(bytes([len(k)]) + k.encode() + struct.pack('<I', i) for i, (k, _) in enumerate(pairs))
    table = struct.pack('<I', 1) + struct.pack('<II', len(pairs), 4 + 8)
    lbl = table + labels
    texts = [v.encode('utf-16-le') + b'\0\0' for _, v in pairs]
    starts, at = [], 4 + 4 * len(texts)
    for t in texts:
        starts.append(at)
        at += len(t)
    txt = struct.pack('<I', len(texts)) + b''.join(struct.pack('<I', s) for s in starts) + b''.join(texts)

    def section(magic, body):
        raw = magic + struct.pack('<I', len(body)) + b'\0' * 8 + body
        return raw + b'\xab' * (-len(raw) % 16)
    head = b'MsgStdBn' + b'\xff\xfe' + b'\0\0' + b'\x01\x03' + struct.pack('<H', 2) + b'\0' * 16
    return head + section(b'LBL1', lbl) + section(b'TXT2', txt)


class Pieces(unittest.TestCase):
    def test_the_pieces_from_the_paths(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for rel in ('Model/Armor_230.Armor_230_Head.bfres.mc', 'Model/Armor_230.Armor_230_RaulSkin_Upper.bfres.mc',
                        'Model/Armor_001.Armor_001_Head_A.bfres.mc', 'Model/Armor_001.Armor_001_Head_B.bfres.mc',
                        'Pack/Actor/Armor_Royal3_Upper.pack.zs', 'TexToGo/Armor_230_Hair_Alb.txtg',
                        'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs', 'Model/Npc_Zelda.Npc_Zelda.bfres.mc'):
                (root / rel).parent.mkdir(parents=True, exist_ok=True)
                (root / rel).write_bytes(b'x')
            self.assertEqual(mod_outfits.pieces(root), ['Armor_001_Head', 'Armor_230_Head', 'Armor_230_RaulSkin_Upper', 'Armor_Royal3_Upper'])
        self.assertEqual(mod_outfits.pieces('/nonexistent'), [])

    def test_the_game_s_text(self):
        data = make_msbt([('Armor_230_Head_Name', '初始之勇者帽子'), ('Armor_230_Upper_Name', '初始之勇者服'), ('Other', 'x')])
        self.assertEqual(mod_outfits.msbt(data), {'Armor_230_Head_Name': '初始之勇者帽子', 'Armor_230_Upper_Name': '初始之勇者服', 'Other': 'x'})
        with self.assertRaises(ValueError):
            mod_outfits.msbt(b'not an msbt')


class Wear(unittest.TestCase):
    NAMED = {'Armor_230_Head': '初始之勇者帽子', 'Armor_230_Upper': '初始之勇者服', 'Armor_230_Lower': '初始之勇者裤子',
             'Armor_001_Head': '海利亚兜帽', 'Armor_005_Head': '旷野之勇者帽子', 'Armor_006_Head': '卓拉头盔', 'Armor_008_Head': '橡胶头盔'}

    def test_one_set_is_said_once(self):   # Rinkuru's attire: what the player had to find out
        found = ['Armor_230_Head', 'Armor_230_Lower', 'Armor_230_RaulSkin_Upper', 'Armor_230_Upper']
        self.assertEqual(mod_outfits.wear(found, self.NAMED, True), '穿上：初始之勇者（帽子 / 服 / 裤子）')

    def test_many_are_a_few_and_how_many(self):   # Rico's: 44 helmets in the player's game
        found = ['Armor_001_Head', 'Armor_005_Head', 'Armor_006_Head', 'Armor_008_Head']
        self.assertEqual(mod_outfits.wear(found, self.NAMED, True), '穿上：海利亚兜帽、旷野之勇者帽子、卓拉头盔 等 4 件')

    def test_one_name_is_said_once(self):   # Zonai Link: five pieces, three of them 古代勇者之魂
        named = {'Armor_1_Head': '古代勇者之魂', 'Armor_1_Upper': '古代勇者之魂', 'Armor_1_Lower': '古代勇者之魂',
                 'Armor_2_Head': '海利亚兜帽'}
        self.assertEqual(mod_outfits.wear(['Armor_1_Head', 'Armor_1_Lower', 'Armor_1_Upper', 'Armor_2_Head'], named, True),
                         '穿上：古代勇者之魂、海利亚兜帽')

    def test_english_and_nothing(self):
        named = {'Armor_001_Head': 'Hylian Hood', 'Armor_005_Head': 'Cap of the Wild'}
        self.assertEqual(mod_outfits.wear(['Armor_001_Head', 'Armor_005_Head'], named, False), 'Wear: Hylian Hood, Cap of the Wild')
        self.assertEqual(mod_outfits.wear(['Armor_999_Head'], self.NAMED, True), '')   # a piece the game does not name
        self.assertEqual(mod_outfits.wear([], self.NAMED, True), '')


class NewArmor(unittest.TestCase):
    """2026-12-06 (user: "模型 还是原来的"): Nayru Water Dress adds armor the game does not have (Armor_WDO, bought
    from Beedle): the line says it is new and names it from the mod's own text."""
    OWN = {'Armor_WDO_Head': 'Nayru Gerudo Crown', 'Armor_WDO_Upper': 'Nayru Water Dress', 'Armor_WDO_Lower': 'Nayru Water Leggings'}

    def test_new_armor_is_said_to_be_got_first(self):
        found = ['Armor_WDO_Head', 'Armor_WDO_Lower', 'Armor_WDO_RaulSkin_Upper', 'Armor_WDO_Upper']
        self.assertEqual(mod_outfits.wear(found, Wear.NAMED, True, self.OWN),
                         '新衣服：Nayru（Gerudo Crown / Water Dress / Water Leggings），先在游戏里买到或拿到再穿上')
        self.assertEqual(mod_outfits.wear(found, Wear.NAMED, False, self.OWN),
                         'New armor: Nayru (Gerudo Crown / Water Dress / Water Leggings); get it in the game first, then wear it')
        both = mod_outfits.wear(['Armor_230_Head', 'Armor_WDO_Upper'], Wear.NAMED, True, self.OWN)
        self.assertEqual(both, '穿上：初始之勇者帽子 · 新衣服：Nayru Water Dress，先在游戏里买到或拿到再穿上')
        self.assertEqual(mod_outfits.wear(found, Wear.NAMED, True, {}), '')         # named by nobody: nothing to say
        # a piece the game names keeps the game's name, though the mod's text renames it
        self.assertEqual(mod_outfits.wear(['Armor_230_Head'], Wear.NAMED, True, {'Armor_230_Head': 'Riju Hat'}), '穿上：初始之勇者帽子')

    def test_the_mod_s_own_text(self):
        from test_clarity_mod import sarc
        pouch = make_msbt([('Armor_WDO_Upper_Name', 'Nayru Water Dress'), ('Armor_WDO_Upper_Caption', 'A gown')])
        with tempfile.TemporaryDirectory() as d, unittest.mock.patch.dict('os.environ', MNG_LANG='zh'):
            mals = Path(d) / 'Mals'
            mals.mkdir()
            (mals / 'CNzh.Product.142.sarc.zs').write_bytes(sarc({'ActorMsg/PouchContent.msbt': pouch}))
            (mals / 'USen.Product.142.sarc.zs').write_bytes(b'other')
            self.assertEqual(mod_outfits.mod_names(d, lambda data: data), {'Armor_WDO_Upper': 'Nayru Water Dress'})
            (mals / 'CNzh.Product.142.sarc.zs').write_bytes(b'not a sarc')
            self.assertEqual(mod_outfits.mod_names(d, lambda data: data), {})
        self.assertEqual(mod_outfits.mod_names('/nonexistent', lambda data: data), {})


if __name__ == '__main__':
    unittest.main()
