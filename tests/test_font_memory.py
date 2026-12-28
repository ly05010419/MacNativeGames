"""How much of the game's "UI" heap a font archive takes (games/totk/scripts/font_memory.py; crash reports 1454-1457).

Counted as the game counts it: a text engine's memory for every font a definition names, in every engine, and the kerning
entries nn::fontll makes of each of those fonts. The builders below make archives, definitions and fonts of their own (other
tests use them too); the expected numbers are worked out by hand."""
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'games/totk/scripts'), str(ROOT / 'tests')]
from font_memory import font_memory, kerning_entries   # noqa: E402
from test_mod_manifest import sarc                     # noqa: E402

ONE_FONT = 3 * 32768 + 230                 # three engines, and the arrays beside them
TABLE, ENTRIES = 32 + 24, 32               # the kerning table's block, and the header of its entries' block
X_PLACEMENT, Y_PLACEMENT, X_ADVANCE = 1, 2, 4


def words(*values):
    return struct.pack(f'>{len(values)}H', *(v & 0xffff for v in values))


def offsets(head, parts):
    """`head`, the offset of every part from the start of head, then the parts."""
    at, table = len(head) + 2 * len(parts), []
    for part in parts:
        table.append(at)
        at += len(part)
    return head + words(*table) + b''.join(parts)


def pairs(*sets, form=X_ADVANCE, second=0):
    """A pair adjustment by glyphs: per first glyph its [(second glyph, the words of its two values)]."""
    listed = [words(len(one)) + b''.join(words(glyph, *values) for glyph, values in one) for one in sets]
    body = offsets(words(1, 0, form, second, len(sets)), listed)
    return body[:2] + words(len(body)) + body[4:] + words(1, len(sets), *range(len(sets)))


def class_pairs(first, last, matrix, form=X_ADVANCE, second=0):
    """A pair adjustment by classes: two class definitions, and per class of `first` the words of its records."""
    records = b''.join(words(*row) for row in matrix)
    head, width = 16 + len(records), (form.bit_count() + second.bit_count())
    return words(2, 0, form, second, head, head + len(first), len(matrix), len(matrix[0]) // width) + records + first + last


def glyph_classes(*classes):
    return words(1, 10, len(classes), *classes)                      # one class per glyph, from glyph 10


def range_classes(*ranges):
    return words(2, len(ranges), *(v for one in ranges for v in one))


def singles(values, coverage, form=X_ADVANCE):
    """A single adjustment: one value for all (words), or a value per glyph (a list of words)."""
    if isinstance(values, tuple):
        head = words(1, 0, form, *values)
    else:
        head = words(2, 0, form, len(values)) + b''.join(words(*v) for v in values)
    return head[:2] + words(len(head)) + head[4:] + coverage


def gpos(features, scripts=((b'DFLT', None),)):
    """A GPOS table: `features` as (tag, lookup type, [subtables]). `scripts` as (tag, indices of its default language's
    features, None for all of them, {language: indices} without a default one, or [] for a script without a language)."""
    def language(chosen):
        return words(0, 0xffff, len(chosen), *chosen)
    lookups = [offsets(words(kind, 0, len(parts)), parts) for _, kind, parts in features]
    lookup_list = offsets(words(len(lookups)), lookups)
    tables = [words(0, 1, i) for i in range(len(features))]
    at = 2 + 6 * len(features)
    feature_list = words(len(features)) + b''.join(tag + words(at + 6 * i) for i, (tag, _, _) in enumerate(features)) + b''.join(tables)
    listed = []
    for _, chosen in scripts:
        chosen = range(len(features)) if chosen is None else chosen
        if isinstance(chosen, dict):
            head, body = words(0, len(chosen)), b''
            for tag, one in chosen.items():
                head, body = head + tag + words(4 + 6 * len(chosen) + len(body)), body + language(one)
            listed.append(head + body)
        else:
            listed.append(words(4, 0) + language(chosen) if chosen else words(0, 0))
    at, script_list = 2 + 6 * len(scripts), words(len(scripts))
    for (tag, _), one in zip(scripts, listed):
        script_list += tag + words(at)
        at += len(one)
    script_list += b''.join(listed)
    first = 10
    return words(1, 0, first, first + len(script_list), first + len(script_list) + len(feature_list)) + script_list + feature_list + lookup_list


def otf(table=None, magic=b'OTTO', at=0):
    """A font file with a GPOS table (or none), its table directory at `at` of a larger file."""
    tables = {b'name': b'a name '} | ({b'GPOS': table} if table is not None else {})
    head, body, start = magic + words(len(tables), 0, 0, 0), b'', at + 12 + 16 * len(tables)
    for tag, data in sorted(tables.items()):
        head += tag + struct.pack('>3I', 0, start + len(body), len(data))
        body += data
    return head + body


def collection(*tables):
    """A collection of fonts, each with its own GPOS table."""
    out, starts, at = b'', [], 12 + 4 * len(tables)
    for table in tables:
        starts.append(at + len(out))
        out += otf(table, at=at + len(out))
    return b'ttcf' + struct.pack(f'>II{len(tables)}I', 0x20000, len(tables), *starts) + out


def scrambled(font, key=0x5a17c3e9):
    """A font as the game's archives hold it (.bfotf): every 32-bit word XORed with a key, which the first word gives."""
    font += bytes(-len(font) % 4)
    body = struct.pack('>I', len(font)) + font
    return struct.pack('<I', 0x18029a7f ^ key) + b''.join(struct.pack('<I', word ^ key) for word, in struct.iter_unpack('<I', body))


def definition(*fonts, old=False, two=False):
    """A font definition (fcpx/*.bfcpx): `fonts` as (file, index in a collection, flag byte), in the game's own format or an
    older one's; two: one that joins two others."""
    width, first = (0x18, 0x10) if old else (0x28, 0x14)
    names, at = b'', first + width * len(fonts)
    records = b''
    for name, index, flags in fonts:
        where = at + len(names)
        records += (struct.pack('<f3I2I', 1, index, where, 0, 0, 0) if old else
                    struct.pack('<ff3I', 1, 1, index, where, 0)[:0x10] + bytes([0, flags]) + bytes(0x16))
        names += name.encode() + b'\0'
    root = struct.pack('<4I', 1, 0, len(fonts), first) if old else struct.pack('<5I', 1, 0, 0, len(fonts), first)
    if two:
        root, records, names = struct.pack('<3I', 2, 12, 12) + root, records, names
    return b'FCPX' + struct.pack('<5I', 0, 0x08000000 if old else 0x09030000, 0, 0, 4) + root + records + names


def archive(definitions, fonts):
    """A font archive, decompressed: {definition: its bytes} and {font file: its bytes}."""
    return sarc({**{f'fcpx/{n}.bfcpx': d for n, d in definitions.items()}, **{f'scft/{n}': f for n, f in fonts.items()}})


KERN = pairs([(1, (5,)), (2, (0,)), (3, (-7,))])         # two of its three pairs move a glyph


class Entries(unittest.TestCase):
    """The kerning entries of one GPOS table."""
    def check(self, count, *features, palt=True, **more):
        self.assertEqual(kerning_entries(gpos(features, **more), palt), count)

    def test_pairs_of_glyphs(self):
        self.check(2, (b'kern', 2, [KERN]))
        self.check(4, (b'kern', 2, [KERN, KERN]))
        wide = X_PLACEMENT | Y_PLACEMENT | X_ADVANCE | 8
        self.check(2, (b'kern', 2, [pairs([(1, (0, 9, 0, 9, 9)), (2, (4, 0, 0, 0, 0))], [(3, (0, 0, 4, 0, 0))],
                                          form=wide, second=X_ADVANCE)]))
        self.check(0, (b'kern', 2, [pairs([(1, (9,))], form=Y_PLACEMENT)]))

    def test_pairs_of_classes(self):
        # first: 2 glyphs of class 1, 1 of class 2; last: 5 + 1 of class 1, 3 of class 2; class 0 is nowhere written out
        first, last = glyph_classes(1, 2, 1), range_classes((20, 24, 1), (30, 32, 2), (40, 40, 1), (50, 49, 1))
        self.check(2 * 6 + 1 * 3, (b'kern', 2, [class_pairs(first, last, [(7, 7, 7), (7, 5, 0), (7, 0, -5)])]))
        self.check(2 * 3, (b'kern', 2, [class_pairs(first, last, [(0,) * 6, (1, 0, 0, 0, 2, 9), (0,) * 6],
                                                    form=X_ADVANCE | X_PLACEMENT)]))
        # class 0 where it is written out: one glyph
        self.check(2 * 1, (b'kern', 2, [class_pairs(first, glyph_classes(0, 1), [(7, 7), (7, 0)])]))

    def test_a_table_past_64_kb(self):
        """The game keeps a subtable's place in 16 bits: the sets of one that starts at byte 65,558 are looked for from byte
        22. Here that is among the pairs of the first, all words 7: a set of 7 pairs, not the 3 that are there."""
        near = pairs([(7, (7,))] * 16370)
        far = words(1, 0, X_ADVANCE, 0, 1, 1000) + bytes(988) + words(3, 1, 5, 2, 5, 3, 5)
        self.check(16370, (b'kern', 2, [near]))
        self.check(3, (b'kern', 2, [far]))
        self.check(16370 + 7, (b'kern', 2, [near, far]))

    def test_only_the_lookups_the_game_reads(self):
        self.check(0, (b'kern', 9, [KERN]))                          # behind an extension: not read
        self.check(0, (b'kern', 1, [singles((3,), words(1, 4, 1, 2, 3, 4))]))
        self.check(0, (b'vkrn', 2, [KERN]))

    def test_proportional_widths(self):
        four, ranges = words(1, 4, 1, 2, 3, 4), words(2, 2, 1, 40, 0, 50, 90, 40)
        self.check(4, (b'palt', 1, [singles((3,), four)]))
        self.check(2, (b'palt', 1, [singles((3,), ranges)]))         # the game takes the ranges for the glyphs
        self.check(0, (b'palt', 1, [singles((0,), four)]))
        self.check(3, (b'palt', 1, [singles([(1, 0), (0, 0), (0, 2), (5, 5)], four, form=X_PLACEMENT | X_ADVANCE)]))
        self.check(2 + 4, (b'kern', 2, [KERN]), (b'palt', 1, [singles((3,), four)]))
        self.check(2, (b'kern', 2, [KERN]), (b'palt', 1, [singles((3,), four)]), palt=False)

    def test_the_language_the_game_takes(self):
        both = ((b'kern', 2, [KERN]), (b'palt', 1, [singles((3,), words(1, 4, 1, 2, 3, 4))]))
        self.check(4, *both, scripts=((b'cyrl', [0]), (b'latn', [1]), (b'DFLT', [0])))
        self.check(2, *both, scripts=((b'kana', []), (b'DFLT', [0])))
        self.check(4, *both, scripts=((b'latn', {b'JAN ': [1], b'KOR ': [0]}),))     # no default language: its first
        self.check(0, *both, scripts=((b'cyrl', [0, 1]),))


class Archives(unittest.TestCase):
    """The memory all fonts of an archive take together."""
    fonts = {'A.bfotf': scrambled(otf(gpos([(b'kern', 2, [KERN])]))), 'Plain.bfotf': otf(gpos([(b'kern', 2, [KERN])])),
             'Zero.bfotf': scrambled(otf(gpos([(b'kern', 2, [pairs([(1, (0,))])])]))), 'None.bfotf': scrambled(otf())}

    def check(self, size, *fonts, engines=3, **more):
        self.assertEqual(font_memory(archive({'One': definition(*fonts, **more)}, self.fonts), engines), size)

    def test_every_naming_counts(self):
        self.check(ONE_FONT, ('shared.bfttf', 0, 0))                 # one of the console's own fonts, in no archive
        self.check(6 * 32768 + 230, ('shared.bfttf', 0, 0), engines=6)
        two = {'One': definition(('None.bfotf', 0, 0), ('None.bfotf', 0, 0)), 'Two': definition(('None.bfotf', 0, 0))}
        self.assertEqual(font_memory(archive(two, self.fonts), 3), 3 * ONE_FONT)
        self.check(2 * (ONE_FONT + TABLE + ENTRIES + 2 * 8), ('A.bfotf', 0, 0), ('A.bfotf', 0, 0))

    def test_kerning_of_a_font(self):
        self.check(ONE_FONT + TABLE + ENTRIES + 2 * 8, ('Plain.bfotf', 0, 0))
        self.check(ONE_FONT + TABLE, ('Zero.bfotf', 0, 0))           # a GPOS table without an entry
        for flags, size in ((1, TABLE + ENTRIES + 2 * 8), (2, 0), (4, 0), (8, TABLE + ENTRIES + 2 * 8)):
            with self.subTest(flags=flags):
                self.check(ONE_FONT + size, ('A.bfotf', 0, flags))

    def test_a_definition_that_wants_kerning_only(self):
        table = gpos([(b'kern', 2, [KERN]), (b'palt', 1, [singles((3,), words(1, 4, 1, 2, 3, 4))])])
        for flags, entries in ((0, 6), (1, 2)):
            made = archive({'One': definition(('B.otf', 0, flags))}, {'B.otf': otf(table)})
            self.assertEqual(font_memory(made, 3), ONE_FONT + TABLE + ENTRIES + entries * 8)

    def test_fonts_of_a_collection(self):
        four = pairs([(1, (1,)), (2, (1,)), (3, (1,)), (4, (1,))])
        made = scrambled(collection(gpos([(b'kern', 2, [KERN])]), gpos([(b'kern', 2, [four])])))
        for index, entries in ((0, 2), (1, 4)):
            one = archive({'One': definition(('C.bfotf', index, 0))}, {'C.bfotf': made})
            self.assertEqual(font_memory(one, 3), ONE_FONT + TABLE + ENTRIES + entries * 8)

    def test_other_formats_of_a_definition(self):
        self.check(ONE_FONT + TABLE + ENTRIES + 2 * 8, ('A.bfotf', 0, 0), old=True)
        self.check(0, ('A.bfotf', 0, 0), two=True)                   # the game makes no engines of one that joins two

    def test_more_fonts_than_the_game_takes(self):
        """One to 16 a definition, in all four versions (1.4.3: main+0xc65880). With more the game counts none, asks its heap
        for blocks of no bytes and ends on a null pointer."""
        self.check(16 * ONE_FONT, *[('None.bfotf', 0, 0)] * 16)
        for count in (0, 17):
            made = archive({'One': definition(*[('None.bfotf', 0, 0)] * count)}, self.fonts)
            with self.subTest(count=count), self.assertRaisesRegex(ValueError, f'fcpx/One.bfcpx: names {count} fonts'):
                font_memory(made, 3)

    def test_what_cannot_be_read_is_said(self):
        for name, font in (('Bad.bfotf', b'no font at all, but long enough'), ('Cut.bfotf', self.fonts['A.bfotf'][:40])):
            made = archive({'One': definition((name, 0, 0))}, {name: font})
            with self.subTest(name), self.assertRaisesRegex(ValueError, name):
                font_memory(made, 3)
        with self.assertRaises(ValueError):
            font_memory(b'no archive', 3)


if __name__ == '__main__':
    unittest.main()
