"""Breath of the Wild's screens and their animations stay one version's (tools/builder/botw_layouts.py): a screen a mod
brings from another version, under this version's animations, named a group of panes it had not, and the game ended at its
start (website crash reports 1738-1740, 2026-12-25). Made-up screens; nothing from the game."""
import struct
import unittest

from tools.builder import botw_formats as F, mod_botw

A, B = 'blyt/PaMap_00.bflyt', 'blyt/PaMenu_00.bflyt'
A_IN, A_OUT, B_IN = 'anim/PaMap_00_In.bflan', 'anim/PaMap_00_Out.bflan', 'anim/PaMenu_00_In.bflan'


def file(magic, sections):
    body = b''.join(tag + struct.pack('<I', 8 + len(data)) + data for tag, data in sections)
    return magic + b'\xff\xfe' + struct.pack('<HIIHH', 0x14, 0, 0x14 + len(body), len(sections), 0) + body


def screen(*groups, text=b'text'):
    return file(b'FLYT', [(b'txt1', text)] + [(b'grp1', g.encode().ljust(0x24, b'\0')) for g in groups])


def animation(*groups, speed=0):
    head = struct.pack('<HHIIHHI', 0, len(groups), 0, 0x1c, 0, 0, speed)
    return file(b'FLAN', [(b'pat1', head + b''.join(g.encode().ljust(0x24, b'\0') for g in groups))])


GAME = {A: screen('G_In', 'G_Out'), A_IN: animation('G_In'), A_OUT: animation('G_Out'),
        B: screen('G_In'), B_IN: animation('G_In')}


def pack(files):
    layout = F.yaz0_compress(F.sarc_write(F.Sarc(dict(files), {n: 4 for n in files}, False)), 0x80)
    return F.sarc_write(F.Sarc({'Layout/Common.sblarc': layout}, {'Layout/Common.sblarc': 0x80}, False))


def merged(mod):
    out = F.sarc_read(mod_botw.merge_file(pack(GAME), pack(mod))).files['Layout/Common.sblarc']
    return F.sarc_read(F.yaz0_decompress(out)).files


class Screens(unittest.TestCase):
    def test_a_screen_of_another_version_is_the_games_own_and_the_rest_the_mods(self):
        menu = screen('G_In', text=b'their font')
        self.assertEqual(merged({A: screen('G_In', text=b'old'), B: menu}), {**GAME, B: menu})

    def test_its_own_animations_go_with_it(self):
        old = {A: screen('G_In'), A_IN: animation('G_In', speed=2), 'anim/PaMap_00_Old.bflan': animation('G_In')}
        self.assertEqual(merged(old), GAME)

    def test_a_mods_animation_of_a_group_the_games_screen_has_not(self):
        self.assertEqual(merged({A_IN: animation('G_New')}), GAME)

    def test_a_mod_that_brings_both_is_kept(self):
        both = {A: screen('G_In', 'G_Out', 'G_New'), A_IN: animation('G_In', 'G_New')}
        self.assertEqual(merged(both), {**GAME, **both})

    def test_a_new_screen_is_kept(self):
        new = {'blyt/PaNew_00.bflyt': screen('G_X'), 'anim/PaNew_00_In.bflan': animation('G_X')}
        self.assertEqual(merged(new), {**GAME, **new})

    def test_mods_merged_before_are_merged_again(self):
        self.assertIn('botw_layouts.py', mod_botw.RULES)


if __name__ == '__main__':
    unittest.main()
