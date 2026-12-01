"""MNG Launcher is open source in launcher/ again (user 2026-12-01: "我要开源launcher 让社区支持新游戏"), all but its
SHARP covers: "sharp版本 只能我发布，开源不能有代码和那个ply文件". The official release draws them through a private
add-on (launcher/make_app.py --add-on, CoverAddOn.swift) that never enters this repository, nor the scenes it draws.

This fails when a tracked file or a file under launcher/ holds SHARP's code or names, or when a scene file (.ply, .sog,
.mngs, .spz, .splat) is tracked anywhere. It reads the working tree too, so an add-on copied in by mistake fails before
it is committed. The word "sharp" alone is English (DepthLayers' "edges made sharp"), and passes."""
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = ROOT / 'launcher'
SCENE = re.compile(r'\.(ply|sog|mngs|spz|splat)$', re.I)
# SHARP's Swift types, the model's repository, the add-on's scene folders and its environment keys. Other "Sharp" names
# are not it (.NET's SharpCompress in the translators' notices; the sharpening constant SHARP of totk_taa.m)
CODE = re.compile(r'\bSharp(Scenes?|Splats?\w*|Sog|Frames|Compact|Surface|View|ModeKey|WebKey|Live)\b|ml-sharp|sharp-sog'
                  r'|SharpScenes|\bsharpMode\b|\bsharpWeb\b|\bsharpLive\b|\bsharpScenes\b')
# under launcher/ the name itself too: the window has no other SHARP
LAUNCHER_CODE = re.compile(CODE.pattern + r'|\bSHARP\b')


def tracked():
    out = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '-z'], capture_output=True, check=True).stdout
    return [p for p in out.decode().split('\0') if p]


class LauncherOpenSource(unittest.TestCase):
    def test_no_scene_file_is_tracked(self):
        self.assertEqual([p for p in tracked() if SCENE.search(p)], [])

    def test_no_tracked_file_holds_sharp(self):
        hits = []
        for rel in tracked():
            path = ROOT / rel
            if not path.is_file() or path.stat().st_size > 4 << 20:
                continue
            text = path.read_bytes().decode('utf-8', 'ignore')
            if CODE.search(text) and rel != 'tests/test_launcher_open_source.py':
                hits.append(rel)
        self.assertEqual(hits, [], 'SHARP stays in the private add-on (launcher/make_app.py --add-on)')

    def test_nothing_under_launcher_holds_sharp(self):
        hits = [str(p.relative_to(ROOT)) for p in LAUNCHER.rglob('*')
                if p.is_file() and '.build' not in p.parts and '__pycache__' not in p.parts
                and (SCENE.search(p.name) or LAUNCHER_CODE.search(p.read_bytes().decode('utf-8', 'ignore')))]
        self.assertEqual(hits, [])

    def test_the_launcher_builds_without_an_add_on(self):
        picks = (LAUNCHER / 'Sources/MNGBuilder/CoverAddOns.swift').read_text()
        self.assertIn('let coverAddOn: (any CoverAddOn)? = nil', picks)
        self.assertTrue((LAUNCHER / 'Sources/MNGBuilder/CoverAddOn.swift').is_file())

    def test_the_check_finds_what_it_looks_for(self):
        for text in ('SharpSplatView(scene: s)', 'SharpScenes.shared', 'apple-ml-sharp/NOTICE', '.environment(\\.sharpMode, x)',
                     'SharpSog.read(url)', 'sharp-sog/web'):
            self.assertTrue(CODE.search(text), text)
        self.assertTrue(LAUNCHER_CODE.search('Apple SHARP') and not CODE.search('Apple SHARP'))
        for text in ('edges made sharp', 'sharpened(raw, w, h)', 'equally sharp', 'SharpCompress', 'constant float SHARP'):
            self.assertFalse(CODE.search(text), text)
        self.assertTrue(SCENE.search('ply/totk.ply') and SCENE.search('web/totk.SOG'))


if __name__ == '__main__':
    unittest.main()
