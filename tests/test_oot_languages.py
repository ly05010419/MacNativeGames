"""Ocarina of Time's text languages (#2406: Polish played in English, and System Settings offered no per-app language).

The game picks its message archive Mals/<tag>.Product.110.sarc.zs from the language code nn::oe::GetDesiredLanguage
returns (runtime/services.c desired_language, from game_language.h). How, read from the v131072 main module (not run):
two functions after its two GetDesiredLanguage calls (main 0x11d32f0, 0x11d35f0) give the code a region group and a
language, and language * 7 + group indexes an int8 table (0x3f1a464) into the tag list at 0x3ef0980. GAME_TAGS is that
table written out; the SDK's own code list (sdk 0xc63b5c) has "pl" and "th" after "pt-BR".

Checked here: every archive the RomFS has (assets/romfs-v131072.tsv.gz) is reached by a Mac locale, the locales below
reach no archive the RomFS lacks (EUpt, THth), and the App's CFBundleLocalizations (games/oot/build.py) are exactly
the RomFS's languages, so macOS offers each of them as the app's language and no other.
Known gap, not fixed here: Portuguese outside Brazil gives "pt", which the game reads as EUpt, an archive this RomFS
does not have; what the console does then (its control data's language list) is not known yet."""
import gzip
import importlib.util
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define  # noqa: E402  a file as a game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / 'games/oot'
ROMFS = GAME / 'assets/romfs-v131072.tsv.gz'

# The game's code -> archive (main 0x11d32f0 group, 0x11d35f0 language, table 0x3f1a464, names 0x3ef0980).
GAME_TAGS = {'ja': 'JPja', 'en-US': 'USen', 'es-419': 'USes', 'fr-CA': 'USfr', 'pt-BR': 'USpt', 'en-GB': 'EUen',
             'es': 'EUes', 'fr': 'EUfr', 'de': 'EUde', 'it': 'EUit', 'pt': 'EUpt', 'nl': 'EUnl', 'ru': 'EUru',
             'ko': 'KRko', 'zh-Hans': 'CNzh', 'zh-Hant': 'TWzh', 'pl': 'EUpl', 'th': 'THth'}
# The language macOS names for an archive's text (an Apple localization identifier).
TAG_LOCALIZATION = {'JPja': 'ja', 'USen': 'en', 'EUen': 'en', 'USes': 'es', 'EUes': 'es', 'USfr': 'fr', 'EUfr': 'fr',
                    'USpt': 'pt-BR', 'EUpt': 'pt-PT', 'EUde': 'de', 'EUit': 'it', 'EUnl': 'nl', 'EUru': 'ru',
                    'KRko': 'ko', 'CNzh': 'zh-Hans', 'TWzh': 'zh-Hant', 'EUpl': 'pl', 'THth': 'th'}
# Mac locales a player may have, with the regional variants the console has (en-GB, fr-CA, es-419, pt-BR).
LOCALES = ('en', 'en-US', 'en-GB', 'en-AU', 'ja', 'ja-JP', 'fr', 'fr-FR', 'fr-CA', 'de', 'de-DE', 'de-AT', 'it', 'it-IT',
           'es', 'es-ES', 'es-MX', 'es-419', 'nl', 'nl-NL', 'ru', 'ru-RU', 'ko', 'ko-KR', 'zh-Hans', 'zh-Hans-CN',
           'zh-Hant', 'zh-Hant-TW', 'zh-HK', 'pt-BR', 'pl', 'pl-PL', 'th', 'th-TH', 'sv', 'sv-SE', 'tr')


def romfs_tags():
    with gzip.open(ROMFS, 'rt') as f:
        return {m[1] for line in f if (m := re.match(r'Mals/([A-Z]{2}[a-z]{2})\.Product\.', line))}


def split(locale):
    """BCP 47 subtags as services.c desired_language parses them: language, script (4 letters), region."""
    parts = re.split('[-_]', locale)
    script = next((p.title() for p in parts[1:] if len(p) == 4), '')
    region = next((p.upper() for p in parts[1:] if len(p) == 2 or (len(p) == 3 and p.isdigit())), '')
    return parts[0], script, region


def run_game_language(locales):
    """game_language.h as the Ocarina of Time runtime builds it (brazil = 1: services.c GAME_OOT), compiled and run:
    {locale: (code, region code)}."""
    d = tempfile.mkdtemp()
    try:
        src = Path(d, 'lang.c')
        calls = ''.join('{const char *c=game_language("%s","%s","%s",1);printf("%%s %%d\\n",c,game_language_region_code(c));}'
                        % split(locale) for locale in locales)
        src.write_text(f'#include <stdio.h>\n#include "{GAME / "runtime/game_language.h"}"\nint main(void){{{calls}return 0;}}\n')
        subprocess.run(['cc', *game_define('oot'), '-std=c11', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(Path(d, 'lang'))], check=True)
        out = subprocess.run([str(Path(d, 'lang'))], capture_output=True, text=True, check=True).stdout.splitlines()
    finally:
        shutil.rmtree(d, True)
    return {locale: (line.split()[0], int(line.split()[1])) for locale, line in zip(locales, out, strict=True)}


def load_build():
    spec = importlib.util.spec_from_file_location('oot_build_languages', GAME / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class GameLanguage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.codes = run_game_language(LOCALES)
        cls.tags = romfs_tags()

    def test_polish_plays_in_polish_on_a_european_console(self):   # #2406
        for locale in ('pl', 'pl-PL'):
            self.assertEqual(self.codes[locale], ('pl', 2), locale)
        self.assertIn('EUpl', self.tags)

    def test_every_locale_reaches_an_archive_the_romfs_has(self):
        for locale, (code, _) in self.codes.items():
            self.assertIn(GAME_TAGS.get(code), self.tags, f'{locale} -> {code}')

    @unittest.expectedFailure
    def test_portugal_reaches_an_archive_the_romfs_has(self):   # the known gap above
        code, _ = run_game_language(['pt-PT'])['pt-PT']
        self.assertIn(GAME_TAGS[code], self.tags)

    def test_every_archive_is_reachable(self):
        reached = {GAME_TAGS[code] for code, _ in self.codes.values()}
        self.assertEqual(self.tags - reached, set())


class AppLocalizations(unittest.TestCase):
    def test_the_apps_languages_are_the_romfs_languages(self):
        want = sorted({TAG_LOCALIZATION[tag] for tag in romfs_tags()})
        self.assertEqual(sorted(load_build().APP_LOCALIZATIONS), want)

    def test_package_app_writes_them(self):
        source = (GAME / 'build.py').read_text()
        package = source[source.index('def package_app('):source.index('\ndef ', source.index('def package_app(') + 1)]
        self.assertTrue('CFBundleLocalizations=list(APP_LOCALIZATIONS)' in package, 'package_app writes no CFBundleLocalizations')


if __name__ == '__main__':
    unittest.main()
