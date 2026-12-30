"""scripts/live_layouts.py: the list that changes the UI layouts in the running game (runtime/layouts_live.h); and that a build
and an express update put the 16:10 layouts into the app."""
import struct, sys, tempfile, unittest
from pathlib import Path
from unittest import mock
ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'games/totk/scripts'), str(ROOT)]
try:
    import build_app, live_layouts as live, update_runtime
except ImportError as error:
    raise unittest.SkipTest(f'needs the build\'s Python: {error}')


def bflyt(panes):
    """[(depth, name, y, scale y, height)] as a BFLYT with the fields live_layouts.py reads."""
    body, count, depth = b'', 0, 0
    def section(magic, data=b''):
        nonlocal body, count
        body += magic + struct.pack('<I', 8 + len(data)) + data; count += 1
    for d, name, y, sy, h in panes:
        while depth < d: section(b'pas1'); depth += 1
        while depth > d: section(b'pae1'); depth -= 1
        data = bytearray(0x54 - 8 + 8); data[4:4 + len(name)] = name.encode()
        for field, value in (('y', y), ('sy', sy), ('h', h)): struct.pack_into('<f', data, live.tall.FIELD[field] - 8, value)
        section(b'pan1', bytes(data))
    while depth: section(b'pae1'); depth -= 1
    head = bytearray(0x14); head[0:4] = b'FLYT'; struct.pack_into('<H', head, 6, 0x14); struct.pack_into('<H', head, 0x10, count)
    return bytes(head) + body


class LiveLayouts(unittest.TestCase):
    def test_lines(self):
        def archive(k, corner):
            files = {'AppMap_00': [(0, 'RootPane', 0, k, 1080)] + [(1, f'N_Cut_0{i}', 0, 1, 60) for i in range(4)],
                     'PaBar_00': [(0, 'RootPane', 0, 1, 40), (1, 'N_Pattern_00', corner, 1, 40), (1, 'N_Other_00', 0, 1, 40)]}
            data, members = b'SARC' + bytes(60), {}
            for name, panes in files.items():
                blob = bflyt(panes); members[f'blyt/{name}.bflyt'] = (len(data), len(data) + len(blob)); data += blob
            return data, members
        (own, members), (new, _) = archive(1, 0), archive(0.9, 60)
        with mock.patch.object(live.m, 'sarc_members', lambda blarc: members), mock.patch.object(live.tall, 'LIST_EXTENSION', []), \
             mock.patch.object(live.tall, 'edits', lambda k: [('PaBar_00', 'N_Pattern_00', 'y', 0.0, 60.0)]):
            rows = [line.split('\t') for line in live.lines(own, new, 0.9)]
        self.assertEqual(rows[0], ['S', own[:64].hex()])
        words = {int(r[1]): (r[2], r[3]) for r in rows if r[0] == 'A'}
        self.assertEqual(len(words), 2)
        patched = bytearray(own)
        for at, (old, to) in words.items(): self.assertEqual(patched[at:at + 4].hex(), old); patched[at:at + 4] = bytes.fromhex(to)
        self.assertEqual(bytes(patched), new, 'the words make one archive from the other')
        screens = [r for r in rows if r[0] == 'L']
        self.assertEqual([r[1] for r in screens], ['AppMap_00'], 'a part is no screen')
        self.assertAlmostEqual(float(screens[0][3]), 0.9, 6)
        edits = [r for r in rows if r[0] == 'E']
        self.assertEqual(edits[0], ['E', '*', 'N_Pattern_00', 'y', '0.0', '60.0', 'N_Pattern_00', 'N_Other_00'])
        self.assertEqual([(r[2], r[3], float(r[4]), float(r[5])) for r in edits[1:]], [(f'N_Cut_0{i}', 'Y', -360.0, -420.0) for i in range(4)])


class InTheApp(unittest.TestCase):
    def test_an_update_makes_the_layouts_an_app_lacks(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(update_runtime, 'run') as run, \
             mock.patch.object(update_runtime, 'say'), mock.patch.object(update_runtime, 'check_work_romfs') as check, \
             mock.patch.object(update_runtime.build_app, 'adopt_game_data') as adopt:
            tree, res = Path(tmp) / 'tree', Path(tmp) / 'res'
            made = update_runtime.prepare_tall_layouts(tree, tree, res, 'v143', tree, {}, 'an app')
            self.assertEqual(made, tree / 'extracted/v143/romfs-patches-16x10')
            self.assertEqual([c.args[0][1] for c in run.call_args_list],
                             ['scripts/make_romfs_patches.py', 'scripts/make_romfs_patches.py', 'scripts/live_layouts.py'])
            self.assertEqual(adopt.call_args.args[1], 'an app', 'a work folder without the RomFS takes the app\'s')
            run.reset_mock()
            check.side_effect = update_runtime.BuildError('another RomFS')
            self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, 'v143', tree, {}, 'an app'), 'the app stays as it is')
            check.side_effect = None
            self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, 'v121', tree, {}, 'an app'), 'only 1.4.3 has them')
            folder = res / 'extracted/v143/romfs-patches-16x10'; folder.mkdir(parents=True); (folder / 'live.tsv').write_text('')
            self.assertIsNone(update_runtime.prepare_tall_layouts(tree, tree, res, 'v143', tree, {}, 'an app'), 'the app has them')
            run.assert_not_called()

    def test_the_runtime_reads_the_folder_the_build_makes(self):
        header = (ROOT / 'games/totk/runtime/ui_layouts.h').read_text()
        self.assertIn(f'#define UI_LAYOUT_TALL_FOLDER "{build_app.TALL_LAYOUTS}"', header)

    def test_auto_aspect_and_fullscreen_follow_live_layouts(self):
        """Auto aspect ratio (PR #2696) and full screen (native or around the notch) trigger live 16:10 layout updates."""
        settings = (ROOT / 'games/totk/runtime/settings_game.h').read_text()
        front = (ROOT / 'games/totk/runtime/frontend.m').read_text()
        layouts = (ROOT / 'games/totk/runtime/settings_layouts.h').read_text()
        auto_pick = settings[settings.index('if(v==SETTINGS_ASPECT_AUTO)'):settings.index('if(v==SETTINGS_ASPECT_AUTO)') + 260]
        self.assertIn('layouts_follow();', auto_pick)
        restore = settings[settings.index('if(settingsPendingAuto'):settings.index('if(settingsPendingAuto') + 260]
        self.assertIn('layouts_follow_auto();', restore)
        for marker in ('static void boot_overlay_hide(void){', 'static void front_sync_drawable(void){',
                       'static void panel_changed(void){', '-(void)windowDidEnterFullScreen:',
                       '-(void)windowDidExitFullScreen:'):
            idx = front.index(marker)
            self.assertIn('layouts_follow_auto();', front[idx:idx + 800], marker)
        self.assertIn('atomic_load(&presentedFrames)', layouts)
        self.assertIn('__attribute__((weak_import))', layouts)


if __name__ == '__main__': unittest.main()
