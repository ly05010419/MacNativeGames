"""MNG Launcher: an add-on (make_app.py --add-on, CoverAddOn.swift) may hand a case its own picture, shown ahead of the
window's GameTDB cover and the built app's icon (user 2026-12-02). The hook is generic: the open-source Launcher has no
add-on (CoverAddOns.swift picks none), the protocol's default answers nil, and nothing here names a game or a server,
so without an add-on every case is what it was (test_launcher_gametdb_covers.py)."""
import re
import unittest

from _repos import MAC  # noqa: E402  (MacNativeGames/launcher)

SOURCES = MAC / 'Sources/MNGBuilder'


def without_comments(text):
    return '\n'.join(line.split('//', 1)[0] for line in text.splitlines())


def catalog():
    text = (SOURCES / 'GameStrings.swift').read_text()
    body = text.split('static let all = [', 1)[1].split('\n    /// ', 1)[0]
    return re.findall(r'"(\w+)"', without_comments(body))


class AddOnPicture(unittest.TestCase):
    def setUp(self):
        self.addon = (SOURCES / 'CoverAddOn.swift').read_text()
        self.home = (SOURCES / 'HomePage.swift').read_text()

    def test_the_protocol_asks_and_answers_nil_by_default(self):
        protocol = self.addon[self.addon.index('protocol CoverAddOn {'):]
        protocol = protocol[:protocol.index('\n}\n')]
        self.assertIn('@MainActor func picturePath(game: String) -> String?', protocol)
        self.assertIn('@MainActor func pictureCenter(game: String) -> CGFloat?', protocol)
        default = self.addon[self.addon.index('extension CoverAddOn {'):]
        default = default[:default.index('\n}\n')]
        self.assertIn('@MainActor func picturePath(game: String) -> String? { nil }', default)
        self.assertIn('@MainActor func pictureCenter(game: String) -> CGFloat? { nil }', default)
        self.assertIn('let coverAddOn: (any CoverAddOn)? = nil', (SOURCES / 'CoverAddOns.swift').read_text())

    def test_the_add_on_s_picture_comes_first_then_gametdb_then_the_icon(self):
        found = re.findall(r'static func coverPath\(_ game: String, _ app: InstalledReport\.App\?\) -> String\? \{\n'
                           r'\s*(.+)\n\s*\}', self.home)
        self.assertEqual(found, ['coverAddOn?.picturePath(game: game) ?? GameCovers.shared.path(game) ?? picturePath(of: app)'])
        # the only way to a case's picture: every reader goes through coverPath
        code = without_comments(self.home)
        self.assertEqual(code.count('coverAddOn?.picturePath(game:'), 1)
        self.assertEqual(code.count('GameCovers.shared.path('), 1)

    def test_the_add_on_s_centre_only_for_its_own_picture(self):
        center = self.home[self.home.index('static func coverCenter('):]
        center = center[:center.index('\n    }\n')]
        self.assertIn('guard let path, let addOn = coverAddOn, addOn.picturePath(game: game) == path else { return 0.5 }',
                      center)
        self.assertIn('return addOn.pictureCenter(game: game) ?? 0.5', center)
        self.assertIn('center: Self.coverCenter(game, art?.path)', self.home)

    def test_a_picture_arriving_redraws_the_cases(self):
        # GameCard (the picture) and HomePage (the pictures an add-on prepares) both watch the add-on's changes
        watch = '@ObservedObject private var addOnChanges = CoverAddOnChanges.shared'
        self.assertEqual(self.home.count(watch), 2)
        card = self.home[self.home.index('struct GameCard: View {'):]
        self.assertIn(watch, card[:card.index('private var picturePath: String?')])

    def test_the_hook_names_no_game_and_no_server(self):
        code = without_comments(self.addon)
        self.assertNotRegex(code, r'https?://|\.com\b|\.net\b')
        named = [g for g in catalog() if re.search(rf'"{g}"', code)]
        self.assertEqual(named, [])


if __name__ == '__main__':
    unittest.main()
