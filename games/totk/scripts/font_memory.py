"""How much of the game's "UI" heap the fonts of a font archive take (Tears of the Kingdom, Font/Font*.<platform>.bfarc.zs).
make_mod_manifest.py grows that heap by what a mod's fonts take above the game's own.

The heap's size is written in System/HeapSize/...HeapDef: 45,688 KiB in 1.4.3, of which the English fonts leave 16 KB. The
game does not look whether it was enough: a font archive that names more fonts, or fonts with more kerning, leaves no room for
the heap the UI makes next, and the game ends about a second in, at main+0x9db544 (crash reports 1454-1457, a player with
other fonts; the same with the game's own fonts and one of them named once more).

What is counted, read in the game's code (1.0.0, 1.2.1, 1.4.3 and the Nintendo Switch 2 Edition) and compared with the blocks
of that heap in two languages of 1.4.3:
- 32,768 bytes for every font that a font definition (fcpx/*) names, in every text engine: the game makes three, the Nintendo
  Switch 2 Edition six; and 230 bytes in arrays beside them. A font named twice counts twice.
- for each of these that is an OpenType font with a GPOS table, unless its definition wants no kerning: 24 bytes, and 8 for
  every entry that nn::fontll makes of the table (kerning_entries).
Needs Python 3.14 (make_romfs_patches.py)."""
from collections import Counter
import struct

from make_romfs_patches import sarc_members

ENGINES = {'tk2': 6}                 # the game's text engines by version; three in the others
ENGINE = 32768                       # bytes a font takes in each of them
ARRAYS = 230                         # and in the arrays beside them (thirteen, 230 bytes for each font)
BLOCK = 32                           # the header of a block of the heap
FONTS = 16                           # a definition names one to this many: with more the game counts none at all, and ends
TABLE, ENTRY = 24, 8                 # a font's kerning table, and one of its entries
PLAIN = (b'\0\1\0\0', b'OTTO', b'ttcf', b'true')    # how a font file starts
SCRAMBLED = 0x18029a7f               # .bfotf: the first word is this one XORed with the key of all words
NEW_DEFINITION = 0x08000000          # a definition of a later version has the 40-byte entries with flags
KERN_ONLY, NO_KERNING = 1, 2 | 4     # of an entry's flags


def u16(data, at):
    return struct.unpack_from('>H', data, at)[0]


def language_features(table):
    """{tag: where its feature is} of the language nn::fontll takes from a GPOS table: the default one of the first script
    of DFLT, latn and kana, or that script's first when it has no default; a script without a language is passed over."""
    scripts, features = u16(table, 4), u16(table, 6)
    for i in range(u16(table, scripts)):
        record = scripts + 2 + 6 * i
        if table[record:record + 4] not in (b'DFLT', b'latn', b'kana'):
            continue
        script = scripts + u16(table, record + 4)
        language = u16(table, script)
        if not language and not u16(table, script + 2):
            continue
        language = script + (language or u16(table, script + 8))
        found = {}
        for j in range(u16(table, language + 4)):
            at = features + 2 + 6 * u16(table, language + 6 + 2 * j)
            found.setdefault(table[at:at + 4], features + u16(table, at + 4))
        return found
    return {}


def subtables(table, feature, kind):
    """Where the subtables of the feature's lookups of one kind are. Any other kind is passed over, an extension too."""
    lookups = u16(table, 8)
    for i in range(u16(table, feature + 2)):
        lookup = lookups + u16(table, lookups + 2 + 2 * u16(table, feature + 4 + 2 * i))
        if u16(table, lookup) == kind:
            for j in range(u16(table, lookup + 4)):
                yield lookup + u16(table, lookup + 6 + 2 * j)


def value_layout(form):
    """(size, where the two fields nn::fontll keeps are) of a value record: its placement and its advance along the line."""
    return 2 * (form & 0xff).bit_count(), [2 * (form & (bit - 1)).bit_count() for bit in (1, 4) if form & bit]


def class_sizes(table, at):
    """{class: how many glyphs a class definition lists in it}. Class 0 is every glyph not listed, and none of those counts."""
    if u16(table, at) == 1:
        return Counter(u16(table, at + 6 + 2 * i) for i in range(u16(table, at + 4)))
    sizes = Counter()
    for i in range(u16(table, at + 2)):
        first, last, kind = struct.unpack_from('>3H', table, at + 4 + 6 * i)
        sizes[kind] += max(last - first + 1, 0)
    return sizes


def pair_entries(table, at):
    """The entries of a pair adjustment: a pair of glyphs whose first one is moved, each pair of two classes' glyphs."""
    form, second = u16(table, at + 4), u16(table, at + 6)
    size, fields = value_layout(form)
    width = size + value_layout(second)[0]
    low = at & 0xffff                          # places further into the table are kept in 16 bits
    if u16(table, at) == 1:
        sets = [low + u16(table, at + 10 + 2 * i) for i in range(u16(table, at + 8))]
        return sum(any(u16(table, one + 4 + (2 + width) * i + field) for field in fields)
                   for one in sets for i in range(u16(table, one)))
    if u16(table, at) != 2:
        return 0
    first, last = (class_sizes(table, (at + u16(table, at + place)) & 0xffff) for place in (8, 10))
    rows, columns = u16(table, at + 12), u16(table, at + 14)
    return sum(first[i] * last[j] for i in range(rows) for j in range(columns)
               if any(u16(table, at + 16 + width * (columns * i + j) + field) for field in fields))


def single_entries(table, at):
    """The entries of a single adjustment: one for every glyph that is moved. nn::fontll takes the count from its coverage,
    which is the glyphs' only when it lists glyphs: of one that lists ranges it is the ranges'."""
    kind, form = u16(table, at), u16(table, at + 4)
    glyphs = u16(table, (at & 0xffff) + u16(table, at + 2) + 2)
    size, fields = value_layout(form)
    if kind == 1:
        return glyphs if any(u16(table, at + 6 + field) for field in fields) else 0
    if kind == 2:
        return sum(any(u16(table, at + 8 + size * i + field) for field in fields) for i in range(glyphs))
    return 0


def kerning_entries(table, palt=True):
    """How many entries nn::fontll's kerning table has for a GPOS table (ScalableFontEngine::PickKerningFromGposTable): the
    pairs of the first kern feature and, when the definition wants them, the proportional widths of the first palt."""
    features = language_features(table)
    count = 0
    if b'kern' in features:
        count += sum(pair_entries(table, at) for at in subtables(table, features[b'kern'], 2))
    if palt and b'palt' in features:
        count += sum(single_entries(table, at) for at in subtables(table, features[b'palt'], 1))
    return count


def plain_font(data):
    """A font file as every other program reads it: .bfotf is a font whose 32-bit words are XORed with a key, after two words
    that hold the key and the font's length (make_button_icons.py writes them)."""
    if data[:4] in PLAIN:
        return data
    key = struct.unpack_from('<I', data)[0] ^ SCRAMBLED
    length = int.from_bytes(struct.pack('<I', struct.unpack_from('<I', data, 4)[0] ^ key), 'big')
    body = data[8:8 + length]
    whole = len(body) & ~3
    words = int.from_bytes(body[:whole], 'little') ^ int.from_bytes(struct.pack('<I', key) * (whole // 4), 'little')
    font = words.to_bytes(whole, 'little') + body[whole:]
    if font[:4] not in PLAIN:
        raise ValueError('not a font')
    return font


def gpos_table(font, index):
    """The GPOS table of a font, or of the font `index` of a collection; None without one."""
    at = struct.unpack_from('>I', font, 12 + 4 * index)[0] if font[:4] == b'ttcf' else 0
    for i in range(u16(font, at + 4)):
        tag, _, start, size = struct.unpack_from('>4s3I', font, at + 12 + 16 * i)
        if tag == b'GPOS':
            return font[start:start + size]
    return None


def kerning_memory(font, index, palt):
    table = gpos_table(plain_font(font), index)
    if table is None:
        return 0
    entries = kerning_entries(table, palt)
    return BLOCK + TABLE + (BLOCK + ENTRY * entries if entries else 0)


def named_fonts(definition):
    """(file, its index in a collection, flags) of every font a definition names; none for one that joins two others, of
    which the game makes no engines."""
    def u32(at):
        return struct.unpack_from('<I', definition, at)[0]
    if definition[:4] != b'FCPX':
        raise ValueError('not a font definition')
    root = 0x14 + u32(0x14)
    if u32(root) != 1:
        return []
    new = u32(8) > NEW_DEFINITION
    count, first, size, index, name = (0xc, 0x10, 0x28, 8, 0xc) if new else (8, 0xc, 0x18, 4, 8)
    named, fonts = u32(root + count), []
    if not 1 <= named <= FONTS:
        raise ValueError(f'names {named} fonts, and the game takes 1 to {FONTS}')
    for i in range(named):
        entry = root + u32(root + first) + size * i
        start = root + u32(entry + name)
        fonts.append((definition[start:definition.index(0, start)].decode(), u32(entry + index),
                      definition[entry + 0x11] if new else 0))
    return fonts


def font_memory(archive, engines):
    """The bytes of the "UI" heap that the fonts of a font archive (decompressed) take, in a game with so many text engines.
    Raises ValueError, naming the file, when the archive, a definition or a font it names cannot be read."""
    broken = (AssertionError, IndexError, OverflowError, UnicodeDecodeError, ValueError, struct.error)
    try:
        files = {name: archive[slice(*place)] for name, place in sarc_members(archive).items()}
    except broken:
        raise ValueError('not a font archive') from None
    total, tables = 0, {}
    for definition in (name for name in files if name.startswith('fcpx/')):
        try:
            fonts = named_fonts(files[definition])
        except broken as error:
            raise ValueError(f'{definition}: {error}') from None
        total += len(fonts) * (engines * ENGINE + ARRAYS)
        for font, index, flags in fonts:
            file, palt = files.get('scft/' + font), not flags & KERN_ONLY    # one of the console's own fonts is in no archive
            if file is None or flags & NO_KERNING or not font.endswith(('.otf', '.bfotf')):
                continue
            if (font, index, palt) not in tables:
                try:
                    tables[font, index, palt] = kerning_memory(file, index, palt)
                except broken as error:
                    raise ValueError(f'scft/{font}: {error}') from None
            total += tables[font, index, palt]
    return total
