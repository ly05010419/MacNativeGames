"""瞬移 in Ocarina of Time's settings panel without a code mod (user 2026-12-08: "能放在设置里面吗 我不想用 原来的 ui", "做吧 功能
一样就行 不一定要用模组"): games/oot/runtime/oot_warp.h warps Link the way the game's own warps go (Fast Travel's method, MIT),
from the frame step of the model swap's hooks; warp_page.h is the page. Also the parts of the one-press install the
character mod keeps: the progress bar of its code step, the download's pin, Fast Travel's add-ons switched off."""
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.builder_jobs import character_select as cs  # noqa: E402

OOT = ROOT / 'games/oot/runtime'


def murmur3(text):
    data, h, c1, c2 = text.encode(), 0, 0xCC9E2D51, 0x1B873593
    rot = lambda x, r: ((x << r) | (x >> (32 - r))) & 0xFFFFFFFF
    for i in range(0, len(data) // 4 * 4, 4):
        k = int.from_bytes(data[i:i + 4], 'little')
        k = rot(k * c1 & 0xFFFFFFFF, 15) * c2 & 0xFFFFFFFF
        h = (rot(h ^ k, 13) * 5 + 0xE6546B64) & 0xFFFFFFFF
    tail = data[len(data) // 4 * 4:]
    if tail:
        k = int.from_bytes(tail, 'little')
        h ^= rot(k * c1 & 0xFFFFFFFF, 15) * c2 & 0xFFFFFFFF
    h ^= len(data)
    for s, m in ((16, 0x85EBCA6B), (13, 0xC2B2AE35)):
        h ^= h >> s; h = h * m & 0xFFFFFFFF
    return h ^ (h >> 16)


class Warp(unittest.TestCase):
    @unittest.skipUnless(platform.system() == 'Darwin', 'xcrun clang')
    def test_the_state_machine_runs(self):
        tmp = tempfile.mkdtemp()
        try:
            exe = Path(tmp) / 'warp'
            build = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    str(ROOT / 'games/oot/tests/oot_warp_native.c'), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: warp state machine', run.stdout)
            self.assertIn('adult to adult after the age read: done', run.stdout)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_no_age_change(self):
        # user 2026-12-08: "瞬移 去掉 年龄 不要这个功能了", "只保留 瞬移功能"
        self.assertNotIn('ChildToAdult', (OOT / 'oot_warp.h').read_text())
        self.assertNotIn('settings_text("年龄"', (OOT / 'warp_page.h').read_text())

    def test_the_names_hash_as_the_game_does(self):
        # Fast Travel's game.hpp asserts these three
        self.assertEqual(murmur3('Sequence_ReservedNextBanc'), 0xEE27BF71)
        self.assertEqual(murmur3('Sequence_ReservedNextStartPosName'), 0x0B570AB2)
        self.assertEqual(murmur3('Sequence_ReservedNextPosition'), 0x52046B85)
        self.assertIn('oot_warp_h_area != 0xEE27BF71u', (OOT / 'oot_warp.h').read_text())

    def test_the_places(self):
        table = (OOT / 'oot_warp_places.h').read_text()
        areas = re.findall(r'\{"(\w+)", "[^"]+", ([01]), (\d+), (\d+)\},', table)
        spots = re.findall(r'\{"[^"]*", "\w*", \{-?[\d.]+f, -?[\d.]+f, -?[\d.]+f\}\},', table)
        self.assertEqual((len(areas), len(spots)), (51, 214))
        first = 0
        for _, _, start, count in areas:
            self.assertEqual(int(start), first)
            first += int(count)
        self.assertEqual(first, 214)
        self.assertIn('MIT', table)
        self.assertTrue((ROOT / 'games/oot/third_party/licenses/fast-travel-LICENSE').read_text().startswith('MIT License'))

    def test_the_frame_step_and_the_page(self):
        swap = (OOT / 'oot_model_swap.h').read_text()
        self.assertIn('if (!c && oot_ms_state == MS_IDLE) c = oot_warp_frame();', swap)
        self.assertIn('oot_warp_install(m);', swap)
        page = (OOT / 'warp_page.h').read_text()
        self.assertIn('go.buttonAction=^{if(oot_warp_request(settingsWarpSpot)==0)', page)
        self.assertIn('settings_show(0);', page)
        settings = (OOT / 'settings_game.h').read_text()
        self.assertIn('#include "warp_page.h"', settings)
        self.assertIn('settings_warp_rows(rows);', settings)
        self.assertIn('SETTINGS_PAGE_TRAVEL, SETTINGS_PAGE_MMD, SETTINGS_PAGE_AMIIBO, SETTINGS_PAGE_VR, SETTINGS_PAGES };', (ROOT / 'shared/runtime/settings_panel.h').read_text())
        self.assertIn('"warp %u %n"', (OOT / 'input_file.h').read_text())   # tests warp through the same request

    def test_no_code_mod_left(self):
        # one implementation: the mod's install, its controller tap and its record are gone
        self.assertFalse((ROOT / 'tools/builder_jobs/fast_travel.py').exists())
        self.assertFalse((OOT / 'fast_travel_install.h').exists())
        self.assertNotIn('oot_travel_tap', (OOT / 'gamepad_game.h').read_text())
        self.assertNotIn('fast-travel-patch', (OOT / 'game_patches_ns2.c').read_text())


class CharacterInstall(unittest.TestCase):
    """what OoT Character Select's one-press install kept from 2026-12-08"""
    def test_fast_travel_add_ons_go_off(self):
        calls = []
        def call(app, action, **args):
            calls.append((action, args))
            return {'mods': [{'id': 'cs', 'name': 'OoT Character Select', 'enabled': True, 'code': True},
                             {'id': 'ft', 'name': 'Fast Travel (All Places Patch)', 'enabled': False, 'code': True}]}
        with mock.patch.object(cs, 'library_call', side_effect=call):
            self.assertEqual(cs.switch_off('app', cs.CLASHES), ['Fast Travel (All Places Patch)'])
        self.assertIn(('code', {'mod': 'ft', 'on': False}), calls)
        self.assertNotIn(('enable', {'mod': 'ft', 'on': False}), calls)   # never enabled: no romfs/
        self.assertNotIn(('code', {'mod': 'cs', 'on': False}), calls)

    def test_download_takes_a_pin(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / 'z.zip'
            target.write_bytes(b'x' * 3)
            pin = dict(cs.PIN, size=3, sha256=cs.sha256(target))
            self.assertEqual(cs.download(target, Path(tmp) / 'log', pin=pin), target)
            self.assertIn('SHA-256 checked', (Path(tmp) / 'log').read_text())

    def test_progress(self):
        now, seen = [0.0], []
        meter = cs.CodeProgress(lambda **f: seen.append(f['progress']), clock=lambda: now[0])
        meter.line('code mods: merging Builder code mods into main\n'); self.assertEqual(seen, [])
        meter.line('mod-exefs\n'); self.assertEqual(seen[-1], 0)
        meter.line('rewrite-main\n'); self.assertEqual(seen[-1], 2)
        now[0] = 35; meter.tick(); self.assertEqual(seen[-1], 28)
        now[0] = 500; meter.tick(); self.assertEqual(seen[-1], 51)          # 95 % of the step at most
        meter.line('verify-rewrite-main\n'); now[0] = 1000; meter.tick(); self.assertEqual(seen[-1], 96)
        meter.line('prepare_runtime\n'); self.assertLessEqual(seen[-1], 99)
        page = (OOT / 'mod_install.h').read_text()
        self.assertIn('[bar appendString:i<v/10?@"▓":@"░"];', page)
        self.assertIn('stage=True, progress=status)', (ROOT / 'tools/builder_jobs/character_select.py').read_text())


if __name__ == '__main__':
    unittest.main()
