"""The notice MNG Launcher shows before a build when this Mac has no Xcode Metal compiler names the game being built:
Xenoblade Chronicles 3, Kirby and Smash Bros. (classify.METAL_GAMES) were told "Ocarina of Time compiles its shaders...",
because a second classify.needs_metal for Ocarina of Time and Fortune's Weave replaced the one that names every game."""
import ast
import os
from pathlib import Path
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder_jobs import classify, repo  # noqa: E402

TAIL_EN = ("compiles its shaders with Xcode's Metal compiler: install the full Xcode and its Metal toolchain "
           '(Xcode › Settings › Components › Metal Toolchain, or xcodebuild -downloadComponent MetalToolchain)')
TAIL_ZH = ('要用 Xcode 的 Metal 编译器编着色器：请安装完整的 Xcode 和它的 Metal 工具链'
           '（Xcode › 设置 › 组件 › Metal Toolchain，或 xcodebuild -downloadComponent MetalToolchain）')


def needs_metal(game, lang):
    with mock.patch.dict(os.environ, {'MNG_LANG': lang}):
        return classify.needs_metal(game)


class NeedsMetalTests(unittest.TestCase):
    def test_metal_games_are_named(self):
        for game in classify.METAL_GAMES:
            with self.subTest(game=game):
                self.assertEqual(needs_metal(game, 'en'), f'{repo.GAMES[game]} {TAIL_EN}')
                self.assertEqual(needs_metal(game, 'zh'), f'{(classify._ZH_NAMES | classify.METAL_ZH_NAMES)[game]}{TAIL_ZH}')

    def test_every_build_that_stops_without_the_compiler_says_so_first(self):
        """Dread's and Echoes of Wisdom's players were told only by a failed build (the site's reports 801, 1357, 1436, 1533)."""
        stops = {p.relative_to(ROOT / 'games').parts[0] for p in (ROOT / 'games').glob('*/build.py') if 'metal_env()' in p.read_text(encoding='utf-8')}
        self.assertLessEqual({'dread', 'eow', 'kirby', 'xc3'}, stops)
        self.assertEqual(stops - set(classify.METAL_GAMES), set())

    def test_ocarina_and_fortunes_weave_keep_their_text(self):
        self.assertEqual(needs_metal('oot', 'en'), f'Ocarina of Time {TAIL_EN}')
        self.assertEqual(needs_metal('oot', 'zh'), f'时之笛{TAIL_ZH}')
        self.assertEqual(classify.oot_needs_metal(), needs_metal('oot', 'en'))
        self.assertEqual(needs_metal('fefw', 'en'), f"Fire Emblem: Fortune's Weave {TAIL_EN}")
        self.assertEqual(needs_metal('fefw', 'zh'), f'火焰纹章：万缕千丝{TAIL_ZH}')

    def test_defined_once(self):
        tree = ast.parse((ROOT / 'tools/builder_jobs/classify.py').read_text(encoding='utf-8'))
        defs = [n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == 'needs_metal']
        self.assertEqual(len(defs), 1)


if __name__ == '__main__':
    unittest.main()
