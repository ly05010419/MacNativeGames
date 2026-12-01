#!/usr/bin/env python3
"""S3: the movie decoder's constructor take-over.

HWDE links NintendoSDK_movie 3.5.1, whose `movie::Decoder` constructor takes two arguments
(DecoderType, DecoderOutputFormat) and has no DecoderMode at all. The host's own constructor takes four,
and the two take-overs that existed before this story were for SDK 4's three-argument and four-argument
forms, so neither fired: the SDK built its own decoder and `h_movie_Configure` read it as a host one,
a call through a null pointer (SIGSEGV addr=0 at the first movie).

The tests that read the game need the decompressed main image, so they are skipped unless HWDE_MAIN
points at it:

    runtime/tools/nso.py <extract>/ExeFS/main /tmp/main.bin
    HWDE_MAIN=/tmp/main.bin python3 -m unittest discover -s tests
"""
import os
import re
import unittest
from pathlib import Path

from support import GAME, Case

MOVIE_C = GAME / 'runtime/host/hle_movie.c'
MAIN = os.environ.get('HWDE_MAIN')
needs_main = unittest.skipUnless(
    MAIN and Path(MAIN).is_file(),
    'needs HWDE_MAIN pointing at the decompressed main image (runtime/tools/nso.py)')

SDK3 = '_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE'
SDK4 = SDK3 + 'NS_11DecoderModeE'          # SDK 4, no priority
SDK4_PRIO = SDK4 + 'i'                      # the host's own four-argument form

# HLE_FORCE(mangled, why, ret, cname, ...)
FORCE = re.compile(r'HLE_FORCE\(\s*"([^"]+)"\s*,\s*"(?:[^"\\]|\\.)*"\s*,\s*\w+\s*,\s*(\w+)')


def hooks():
    """{C function name: the mangled symbol it takes over} for hle_movie.c."""
    return {name: sym for sym, name in FORCE.findall(MOVIE_C.read_text())}


def strtab_has(image, symbol):
    """Whether the image holds this symbol as a whole NUL-terminated string. The three constructor
    names share a prefix, so a substring search cannot tell them apart: the terminator is what does."""
    return symbol.encode() + b'\0' in image


class ConstructorHook(Case):
    def test_the_sdk3_hook_takes_over_the_two_argument_constructor(self):
        self.assertEqual(hooks().get('h_movie_Decoder3'), SDK3,
                         'h_movie_Decoder3 must take over SDK 3\'s two-argument movie::Decoder constructor')

    def test_the_sdk4_hooks_are_still_there(self):
        h = hooks()
        self.assertEqual(h.get('h_movie_Decoder'), SDK4_PRIO)
        self.assertEqual(h.get('h_movie_Decoder4'), SDK4)

    def test_the_sdk3_hook_translates_the_output_format_instead_of_passing_it_through(self):
        """SDK 3's DecoderOutputFormat (1 PCM16, 2 ARGB, 3 NV12) is not the host's (1, 3, 4). Passing it
        through would make the host read the game's NV12 as ABGR and refuse the decoder for want of a
        native texture mode this SDK cannot ask for, which is the whole reason the hook exists."""
        body = MOVIE_C.read_text().split('h_movie_Decoder3,', 1)[1].split('\nstatic void md_free', 1)[0]
        self.assertIn('MD_FMT_NV12', body)
        self.assertIn('MD_FMT_PCM16', body)
        self.assertNotRegex(body, r'h_movie_Decoder\(self,\s*type,\s*fmt\b',
                            'the SDK 3 hook must not forward the game\'s output format unchanged')

    @needs_main
    def test_the_game_carries_this_constructor_and_no_other(self):
        image = Path(MAIN).read_bytes()
        self.assertTrue(strtab_has(image, SDK3), f'{SDK3} is not in the game\'s main')
        self.assertFalse(strtab_has(image, SDK4), 'the game has SDK 4\'s three-argument constructor after all')
        self.assertFalse(strtab_has(image, SDK4_PRIO), 'the game has the four-argument constructor after all')

    @needs_main
    def test_the_game_has_no_decoder_mode(self):
        """Why the hook passes mode 0 and does not read one: SDK 3 has no DecoderMode to read. If a
        future image does mention it, this fix is being used on the wrong SDK."""
        self.assertNotIn(b'DecoderMode', Path(MAIN).read_bytes())


if __name__ == '__main__':
    unittest.main()
