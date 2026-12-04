"""The window opens the first time at the size the user chose (2026-12-04, a screenshot of the window as they had it:
"launcher 默认大小 这么大"; its saved frame 1280 x 1086 points). Measured on the built Launcher with no saved frame:
.defaultSize sets the whole window, title bar included (1280 x 1058 opened as a 1058-point frame, 1280 x 1086 as the
user's). After that macOS keeps the size a player sets; the smallest stays 640 x 620."""
import re
import unittest

from _repos import MAC  # noqa: E402
APP = MAC / 'Sources/MNGBuilder/App.swift'


class WindowSize(unittest.TestCase):
    def test_it_opens_at_the_users_size(self):
        source = APP.read_text()
        self.assertEqual(re.findall(r'\.defaultSize\(width: (\d+), height: (\d+)\)', source), [('1280', '1086')])
        self.assertIn('.frame(minWidth: 640, minHeight: 620)', source)
        self.assertIn('.windowResizability(.contentMinSize)', source)


if __name__ == '__main__':
    unittest.main()
