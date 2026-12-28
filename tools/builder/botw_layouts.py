"""Breath of the Wild's screens in a layout archive (Layout/*.sblarc: blyt/<screen>.bflyt, anim/<screen>_<name>.bflan).

An animation names the groups of panes it moves, and the game binds each by name without asking whether the screen has it: a
missing one ends the game at its start (the site's reports 1738-1740, main+0x22630 reads address 0x20). A mod made for
another version brings its screen, and the merge, file by file, keeps this version's animations it does not bring: the two
need not agree. So a screen whose animations name a group it has not is taken whole, with its animations, from the game.
In 1.9.0's own Common.sblarc all 1306 names are found."""
import struct

SCREEN, ANIMATION = 'blyt/', 'anim/'


def _sections(data):
    """(tag, bytes) of each section of a little-endian FLYT / FLAN; none for anything else or a damaged file."""
    if data[:4] not in (b'FLYT', b'FLAN') or data[4:6] != b'\xff\xfe':
        return
    at, count = struct.unpack_from('<H', data, 6)[0], struct.unpack_from('<H', data, 0x10)[0]
    for _ in range(count):
        if at + 8 > len(data):
            return
        tag, size = struct.unpack_from('<4sI', data, at)
        if size < 8 or at + size > len(data):
            return
        yield tag, data[at:at + size]
        at += size


def _name(raw):
    return bytes(raw).split(b'\0')[0]


def groups(screen):
    """The names of a bflyt's groups."""
    return {_name(s[8:8 + 0x21]) for tag, s in _sections(screen) if tag == b'grp1'}


def wanted(animation):
    """The group names a bflan binds."""
    names = set()
    for tag, s in _sections(animation):
        if tag == b'pat1' and len(s) >= 0x14:
            count, at = struct.unpack_from('<H', s, 0xa)[0], struct.unpack_from('<I', s, 0x10)[0]
            names |= {_name(s[at + 0x24 * i:at + 0x24 * (i + 1)]) for i in range(count)}
    return names


def screen_of(name):
    """blyt/X.bflyt for anim/X_<name>.bflan, itself for a screen, None for any other file."""
    if name.startswith(ANIMATION) and name.endswith('.bflan') and '_' in name:
        return SCREEN + name[len(ANIMATION):].rsplit('_', 1)[0] + '.bflyt'
    return name if name.startswith(SCREEN) and name.endswith('.bflyt') else None


def whole(game, merged):
    """(merged with every screen that lacks a group its animations name replaced by the game's own, those screens)."""
    broken = set()
    for name, data in merged.items():
        screen = screen_of(name)
        if screen == name or screen not in merged or screen not in game:
            continue
        if (merged[screen] != game[screen] or data != game.get(name)) and not wanted(data) <= groups(merged[screen]):
            broken.add(screen)
    if not broken:
        return merged, []
    kept = {n: d for n, d in merged.items() if screen_of(n) not in broken or n in game}
    return {n: game[n] if screen_of(n) in broken else d for n, d in kept.items()}, sorted(broken)
