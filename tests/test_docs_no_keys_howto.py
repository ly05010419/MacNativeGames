"""The documents say nothing about where a player's keys come from, and do not name the keys file.

User 2026-12-20 ("prod.keys 不侵权吗 为什么 有这么多？ 我要求不准侵权"): the repository's text for players names no key
file and no way of getting keys or dumping from a console; it says "your own keys file" and that is all. Code keeps the
`-k` / `--keys` options (they are the feature); only the documents (*.md) are checked here, and a pull request that adds
such a sentence fails this test."""
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FORBIDDEN = [
    (re.compile(r'prod\.keys', re.I), 'names the keys file'),
    (re.compile(r'(keys?|密钥)[^.\n]{0,40}(dumped|dump) (from|of)', re.I), 'says where keys are dumped from'),
    (re.compile(r'dumped from (your|the player\'s) own (Nintendo )?(Switch|console)', re.I), 'says where files are dumped from'),
    (re.compile(r'(从|自).{0,6}(Switch|主机).{0,4}(导出|转储|取出).{0,6}(密钥|keys)'), 'says where keys are taken from'),
    (re.compile(r'keys? from (your|the same) (own )?(Nintendo )?(Switch|console)', re.I), 'says where keys come from'),
]


def documents():
    names = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '*.md'], capture_output=True, text=True, check=True).stdout.split('\n')
    return [n for n in names if n]


class DocumentsNameNoKeys(unittest.TestCase):
    def test_no_document_names_the_keys_file_or_how_to_get_keys(self):
        found = []
        for name in documents():
            path = ROOT / name
            if not path.is_file():
                continue
            for number, line in enumerate(path.read_text(encoding='utf-8', errors='replace').split('\n'), 1):
                for pattern, why in FORBIDDEN:
                    if pattern.search(line):
                        found.append(f'{name}:{number}: {why}: {line.strip()[:100]}')
        self.assertEqual(found, [], 'say "your own keys file" and nothing more about keys:\n' + '\n'.join(found[:30]))

    def test_the_check_finds_what_it_is_for(self):
        for bad in ('bring your `prod.keys`', 'keys dumped from your own Switch', 'the keys from the same Switch',
                    'dumped from your own Nintendo Switch', '从你自己的 Switch 导出的密钥'):
            self.assertTrue(any(p.search(bad) for p, _ in FORBIDDEN), bad)
        for fine in ('bring your own keys file', 'the keys file that goes with the game files', '你的密钥文件'):
            self.assertFalse(any(p.search(fine) for p, _ in FORBIDDEN), fine)


if __name__ == '__main__':
    unittest.main()
