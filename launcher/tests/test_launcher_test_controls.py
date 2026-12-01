"""The Launcher's test controls (3D, 景深强度, 慢速模式) are the maintainer's alone: never in the release, and since
2026-12-01 not in the open-source window either (user: "开源 用户版 不要 三个测试按钮（精深强度 龟速 和 3d选择）", "只能我
自己调整 代码私有"). The private add-on draws them (CoverAddOn.testControls); this window only holds the values.

User 2026-11-20, with a screenshot of the controls: "记住 这些 只能测试版 显示，正式版 没有" (11-19: "龟速模式 按钮 只能我
开发版 看到"). The release is the downloaded Launcher (`Paths.isRelease`: its Info.plist has MNGSourceArchiveSHA256).

Hiding the button is not enough: a value a hidden control sets can still act (an @AppStorage value kept from a
development build, or a default that is not the release's). So in HomePage.swift:
  - the values are bound ($name) only in the call to the add-on's testControls, on a line that asks !Paths.isRelease;
  - every other use of them is on a line that asks `Paths.isRelease` (the release's own value);
and no Swift file of the window draws such a control (a picker for them, their names or the tortoise).
"""
import re
import unittest

from _repos import MAC  # noqa: E402
SOURCES = MAC / 'Sources/MNGBuilder'
HOME = SOURCES / 'HomePage.swift'
NAMED = {'threeD', 'depthReach', 'slowMotion'}
CALL = 'coverAddOn?.testControls('
# what drawing one of the controls takes: their pickers, their labels' words, the slow-motion icon
CONTROL_UI = re.compile(r'Picker\("3D"|selection: \$(threeD|depthReach|slowMotion)\b|"tortoise"|慢速模式|景深强度|"Slow motion"'
                        r'|"Depth strength"|slowMotionTimes|depthReaches|slowMotions')


def code(line):
    """A line without its comment."""
    return line.split('//', 1)[0]


def problems(text):
    """What lets a test control show or act where it must not, as readable lines."""
    found = []
    bound = False
    for line in (code(l) for l in text.splitlines()):
        for name in NAMED:
            if not re.search(rf'(?<![\w.]){re.escape(name)}\b|\${re.escape(name)}\b', line):
                continue
            if re.search(rf'\bvar {re.escape(name)}\b', line):
                continue   # its declaration
            if f'${name}' in line:
                if CALL in line and '!Paths.isRelease' in line:
                    bound = True
                else:
                    found.append(f'{name} bound outside the add-on\'s gated test controls: {line.strip()}')
            elif 'Paths.isRelease' not in line:
                found.append(f'{name} used without asking Paths.isRelease: {line.strip()}')
    if not bound:
        found.append(f'the values are not handed to the add-on ({CALL}... on a line asking !Paths.isRelease)')
    return found


def ui(texts):
    """The window's Swift files that draw a test control."""
    return sorted(name for name, text in texts.items()
                  if any(CONTROL_UI.search(code(l)) for l in text.splitlines()))


class TestControlsMaintainerOnly(unittest.TestCase):
    def test_values_act_in_a_development_build_only(self):
        self.assertEqual(problems(HOME.read_text()), [])

    def test_the_open_source_window_draws_no_test_control(self):
        self.assertEqual(ui({p.name: p.read_text() for p in SOURCES.glob('*.swift')}), [])
        self.assertIn('@MainActor func testControls(choice: Binding<Int>, slowMotion: Binding<Int>) -> AnyView?',
                      (SOURCES / 'CoverAddOn.swift').read_text())

    def test_check_catches_an_ungated_value(self):
        # the opposite case: the same page with one value no longer gated must fail
        text = HOME.read_text()
        gated = '.environment(\\.coverAddOnChoice, Paths.isRelease ? coverAddOn?.releaseChoice : (coverAddOn == nil ? nil : threeD))'
        self.assertIn(gated, text)
        broken = text.replace(gated, '.environment(\\.coverAddOnChoice, coverAddOn == nil ? nil : threeD)')
        self.assertTrue(any('threeD used without asking' in p for p in problems(broken)))

    def test_check_catches_controls_handed_over_in_the_release(self):
        text = HOME.read_text()
        self.assertIn('if !Paths.isRelease, let controls = ' + CALL, text)
        broken = text.replace('if !Paths.isRelease, let controls = ' + CALL, 'if let controls = ' + CALL)
        self.assertTrue(any('bound outside' in p for p in problems(broken)))

    def test_check_catches_a_control_drawn_by_the_window(self):
        menu = 'Menu { Picker("3D", selection: $threeD) { Text("景深").tag(0) } } label: { Label("3D", systemImage: "cube") }'
        self.assertEqual(ui({'HomePage.swift': menu}), ['HomePage.swift'])
        self.assertEqual(ui({'X.swift': 'Label(T.s("Slow motion", "慢速模式"), systemImage: "tortoise")'}), ['X.swift'])


if __name__ == '__main__':
    unittest.main()
