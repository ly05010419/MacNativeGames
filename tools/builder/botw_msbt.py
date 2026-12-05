"""MSBT, Breath of the Wild's message files, and the JSON form of a message BCML keeps in a package's texts.json (msyt's:
a list of {"text": ...} and {"control": {"kind": ...}}). Our own code (MIT) from the format's public description and
msyt's (MIT, github.com/SafaAlfulaij/msyt) list of what each control code holds.

A message is UTF-16 text with control codes in it: 0x000E, then the group, the type and the size of what follows (each
16 bits), then that many bytes. The JSON names the ones Breath of the Wild uses (set_colour, pause, choice...); "raw" is
any code by group and type. Both ways are here: contents_text (JSON to the bytes the game reads) and text_contents (the
bytes back to JSON; the tests read every message of the game and write it back byte for byte)."""
from dataclasses import dataclass, field
import struct

from tools.builder.botw_formats import FormatError

MAGIC = b'MsgStdBn'
CONTROL = 0x0E
PAD = b'\xab'
COLOURS = ['red', 'light_green1', 'blue', 'grey', 'light_green4', 'orange', 'light_grey']
PAUSES = ['short', 'long', 'longer']
RESET = 0xFFFF
FONTS = {'normal': 0xFFFF, 'hylian': 0x0000}
ICON_NAMES = {0: 'l_stick_forward', 1: 'l_stick_back', 2: 'l_stick_left', 3: 'l_stick_right', 4: 'r_stick_vertical',
              5: 'r_stick_horizontal', 6: 'd_pad_up', 7: 'd_pad_down', 8: 'd_pad_left', 9: 'd_pad_right', 13: 'y',
              17: 'b', 20: 'l', 21: 'r', 23: 'plus', 24: 'minus', 25: 'right_arrow', 26: 'left_arrow', 27: 'up_arrow',
              33: 'l_stick_press', 34: 'r_stick_press', 36: 'gamepad'}
ICON_KEYED = {10: 'a', 11: 'a', 12: 'x', 37: 'x', 38: 'x', 14: 'zl', 15: 'zl'}
ICON_MARK = 205
NUMBERS = ['zero', 'one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine', 'ten']
UNKNOWN_FILL = b'\xff\xff\x00\x00'


@dataclass
class Entry:
    text: bytes                         # UTF-16 with control codes, without the closing 0
    attributes: str = None              # an EventFlowMsg message's actor name, or None


@dataclass
class Msbt:
    entries: dict                       # label -> Entry, in the file's order
    groups: int = 101                   # the label hash table's size
    atr_size: int = 0                   # 4 when messages carry attributes (EventFlowMsg), else 0
    big_endian: bool = False
    extra: dict = field(default_factory=dict)   # other sections, kept as they came


def label_hash(label, groups):
    h = 0
    for ch in label.encode('utf-8'):
        h = (h * 0x492 + ch) & 0xFFFFFFFF
    return h % groups


def _sections(data, e):
    at, out = 0x20, []
    while at + 16 <= len(data):
        magic, size = data[at:at + 4], struct.unpack_from(e + 'I', data, at + 4)[0]
        out.append((magic, data[at + 16:at + 16 + size]))
        at += 16 + size
        at += -at % 16
    return out


def _utf16z(data, at, e):
    end = at
    while end + 1 < len(data) and data[end:end + 2] != b'\0\0':
        end += 2
    return data[at:end].decode('utf-16-be' if e == '>' else 'utf-16-le')


def msbt_read(data):
    if data[:8] != MAGIC:
        raise FormatError('not an MSBT file')
    e = '>' if data[8:10] == b'\xfe\xff' else '<'
    if data[0x0C] != 1:
        raise FormatError('MSBT: only UTF-16 messages are read')
    sections = _sections(data, e)
    found = {magic: body for magic, body in sections}
    lbl, txt = found.get(b'LBL1'), found.get(b'TXT2')
    if lbl is None or txt is None:
        raise FormatError('MSBT: no labels or no text')
    groups = struct.unpack_from(e + 'I', lbl)[0]
    labels = {}
    for g in range(groups):
        count, at = struct.unpack_from(e + 'II', lbl, 4 + 8 * g)
        for _ in range(count):
            n = lbl[at]
            labels[struct.unpack_from(e + 'I', lbl, at + 1 + n)[0]] = lbl[at + 1:at + 1 + n].decode('utf-8')
            at += 1 + n + 4
    count = struct.unpack_from(e + 'I', txt)[0]
    starts = list(struct.unpack_from(f'{e}{count}I', txt, 4)) + [len(txt)]
    texts = []
    for i in range(count):
        chunk = txt[starts[i]:starts[i + 1]]
        if chunk[-2:] == b'\0\0' and len(chunk) % 2 == 0:
            chunk = chunk[:-2]
        texts.append(chunk)
    atr, atr_size, attributes = found.get(b'ATR1'), 0, [None] * count
    if atr is not None:
        atr_count, atr_size = struct.unpack_from(e + 'II', atr)
        if atr_size == 4:
            offsets = struct.unpack_from(f'{e}{atr_count}I', atr, 8)
            attributes = [_utf16z(atr, o, e) for o in offsets] + [None] * (count - atr_count)
        elif atr_size:
            raise FormatError(f'MSBT: attributes of {atr_size} bytes are not read')
    if sorted(labels) != list(range(count)):
        raise FormatError('MSBT: labels and messages do not match')
    entries = {labels[i]: Entry(texts[i], attributes[i]) for i in range(count)}
    extra = {magic: body for magic, body in sections if magic not in (b'LBL1', b'ATR1', b'TXT2')}
    return Msbt(entries, groups, atr_size, e == '>', extra)


def _section(magic, body, e):
    out = magic + struct.pack(e + 'I', len(body)) + b'\0' * 8 + body
    return out + PAD * (-len(out) % 16)


def msbt_write(msbt):
    e = '>' if msbt.big_endian else '<'
    labels = list(msbt.entries)
    index = {label: i for i, label in enumerate(labels)}
    buckets = [[] for _ in range(msbt.groups)]
    for label in labels:
        buckets[label_hash(label, msbt.groups)].append(label)
    table, names, at = b'', b'', 4 + 8 * msbt.groups
    for bucket in buckets:
        table += struct.pack(e + 'II', len(bucket), at + len(names))
        for label in bucket:
            raw = label.encode('utf-8')
            names += bytes([len(raw)]) + raw + struct.pack(e + 'I', index[label])
    lbl = struct.pack(e + 'I', msbt.groups) + table + names
    enc = 'utf-16-be' if e == '>' else 'utf-16-le'
    atr = struct.pack(e + 'II', len(labels), msbt.atr_size)
    if msbt.atr_size == 4:
        strings, offsets, base = b'', [], 8 + 4 * len(labels)
        for label in labels:
            offsets.append(base + len(strings))
            strings += (msbt.entries[label].attributes or '').encode(enc) + b'\0\0'
        atr += struct.pack(f'{e}{len(offsets)}I', *offsets) + strings
    body, starts = b'', []
    head = 4 + 4 * len(labels)
    for label in labels:
        starts.append(head + len(body))
        body += msbt.entries[label].text + b'\0\0'
    txt = struct.pack(f'{e}I{len(starts)}I', len(starts), *starts) + body
    parts = [_section(b'LBL1', lbl, e), _section(b'ATR1', atr, e), _section(b'TXT2', txt, e)]
    parts += [_section(magic, extra, e) for magic, extra in msbt.extra.items()]
    size = 0x20 + sum(len(p) for p in parts)
    bom = b'\xfe\xff' if e == '>' else b'\xff\xfe'
    header = MAGIC + bom + b'\0\0' + bytes([1, 3]) + struct.pack(e + 'HHI', len(parts), 0, size) + b'\0' * 10
    return header + b''.join(parts)


# --- a message's control codes ------------------------------------------------------------------------------------------

def _u16(n, e):
    return struct.pack(e + 'H', n)


def _string(text, e):
    raw = text.encode('utf-16-be' if e == '>' else 'utf-16-le')
    return _u16(len(raw), e) + raw


def _raw(group, sub, fields, e):
    """A "raw" control's fields (msyt's field_1... per group / type) as its parameter bytes; the size is field_1."""
    if group == 1 and sub == 8:
        body = b''.join(bytes(u) for u in fields.get('unknown_1', []))
        body += b''.join(_u16(n, e) for n in fields['field_1']) + bytes(fields['field_2'])
        return len(body), body
    if (group, sub) in ((1, 0), (1, 1), (1, 3)):
        return fields['field_1'], struct.pack(e + 'I', fields['field_2'])
    if (group, sub) in ((0, 1), (0, 2), (0, 3)):
        return fields['field_1'], _u16(fields['field_2'], e)
    if (group, sub) == (0, 0):
        return fields['field_1'], _u16(fields['field_2'], e) + _u16(fields['field_3'], e)
    if (group, sub) in ((0, 4), (1, 2), (4, 3)) or group == 2:
        return fields['field_1'], b''
    raise FormatError(f'MSBT: raw control {group}/{sub} is not written')


def _control(ctl, e):
    """(group, type, parameter bytes) of one JSON control."""
    kind = ctl['kind']
    if kind == 'set_colour':
        return 0, 3, _u16(COLOURS.index(ctl['colour']), e)
    if kind == 'reset_colour':
        return 0, 3, _u16(RESET, e)
    if kind == 'text_size':
        return 0, 2, _u16(ctl['percent'], e)
    if kind == 'font':
        return 0, 1, _u16(FONTS[ctl['font_kind']], e)
    if kind == 'pause':
        if 'frames' in ctl:
            return 1, 0, struct.pack(e + 'I', ctl['frames'])
        return 5, PAUSES.index(ctl['length']), b''
    if kind == 'auto_advance':
        return 1, 3, struct.pack(e + 'I', ctl['frames'])
    if kind == 'choice':
        labels = ctl['choice_labels']
        if not 2 <= len(labels) <= 4:
            raise FormatError('MSBT: a choice has 2 to 4 options')
        body = b''.join(_u16(n, e) for n in labels) + bytes([ctl['selected_index'], ctl['cancel_index']])
        return 1, 2 + len(labels), body, ctl.get('unknown', len(body))   # msyt's "unknown" is the size it read
    if kind == 'single_choice':
        return 1, 10, _u16(ctl['label'], e) + bytes([1, ICON_MARK])
    if kind == 'icon':
        return 1, 7, bytes([_icon(ctl['icon']), ICON_MARK])
    if kind == 'sound':
        return 3, 1, bytes(ctl['unknown'])
    if kind == 'sound2':
        return 4, 1, bytes(ctl['unknown'])
    if kind == 'animation':
        return 4, 2, _string(ctl['name'], e)
    if kind == 'variable':
        return 2, ctl['variable_kind'], _string(ctl['name'], e) + _u16(0, e)
    if kind == 'raw':
        (group_name, sub), = ((k, v) for k, v in ctl.items() if k != 'kind')
        (sub_name, fields), = sub.items()
        group, number = NUMBERS.index(group_name), NUMBERS.index(sub_name)
        size, body = _raw(group, number, fields, e)
        return group, number, body, size
    raise FormatError(f'MSBT: the control "{kind}" is not written')


def _icon(icon):
    if isinstance(icon, str):
        for number, name in ICON_NAMES.items():
            if name == icon:
                return number
        raise FormatError(f'MSBT: unknown icon {icon}')
    (name, number), = icon.items()
    return number


def contents_text(contents, big_endian=False):
    """A message's JSON contents as the bytes the game reads (without the closing 0)."""
    e = '>' if big_endian else '<'
    out = b''
    for part in contents:
        if 'text' in part:
            out += part['text'].encode('utf-16-be' if e == '>' else 'utf-16-le')
            continue
        coded = _control(part['control'], e)
        group, sub, body = coded[:3]
        size = coded[3] if len(coded) > 3 else len(body)
        out += _u16(CONTROL, e) + _u16(group, e) + _u16(sub, e) + _u16(size, e) + body
    return out


def _decode(group, sub, body, e):
    u16 = lambda at: struct.unpack_from(e + 'H', body, at)[0]
    u32 = lambda at: struct.unpack_from(e + 'I', body, at)[0]
    text = lambda at: body[at + 2:at + 2 + u16(at)].decode('utf-16-be' if e == '>' else 'utf-16-le')
    if group == 0 and sub == 3 and len(body) == 2:
        c = u16(0)
        if c == RESET:
            return {'kind': 'reset_colour'}
        if c < len(COLOURS):
            return {'kind': 'set_colour', 'colour': COLOURS[c]}
    if group == 0 and sub == 2 and len(body) == 2:
        return {'kind': 'text_size', 'percent': u16(0)}
    if group == 0 and sub == 1 and len(body) == 2 and u16(0) in FONTS.values():
        return {'kind': 'font', 'font_kind': next(k for k, v in FONTS.items() if v == u16(0))}
    if group == 5 and sub < len(PAUSES) and not body:
        return {'kind': 'pause', 'length': PAUSES[sub]}
    if group == 1 and sub == 0 and len(body) == 4:
        return {'kind': 'pause', 'frames': u32(0)}
    if group == 1 and sub == 3 and len(body) == 4:
        return {'kind': 'auto_advance', 'frames': u32(0)}
    if group == 1 and sub in (4, 5, 6) and len(body) == 2 * (sub - 2) + 2:
        n = sub - 2
        return {'kind': 'choice', 'choice_labels': [u16(2 * i) for i in range(n)], 'selected_index': body[2 * n],
                'cancel_index': body[2 * n + 1], 'unknown': len(body)}
    if group == 1 and sub == 10 and len(body) == 4 and body[2:] == bytes([1, ICON_MARK]):
        return {'kind': 'single_choice', 'label': u16(0)}
    if group == 1 and sub == 7 and len(body) == 2 and body[1] == ICON_MARK:
        n = body[0]
        if n in ICON_KEYED:
            return {'kind': 'icon', 'icon': {ICON_KEYED[n]: n}}
        return {'kind': 'icon', 'icon': ICON_NAMES.get(n) or {'unknown': n}}
    if group == 3 and sub == 1:
        return {'kind': 'sound', 'unknown': list(body)}
    if group == 4 and sub == 1:
        return {'kind': 'sound2', 'unknown': list(body)}
    if group == 4 and sub == 2 and len(body) >= 2 and u16(0) == len(body) - 2:
        return {'kind': 'animation', 'name': text(0)}
    if group == 2 and len(body) >= 4 and u16(0) == len(body) - 4 and u16(len(body) - 2) == 0:
        return {'kind': 'variable', 'variable_kind': sub, 'name': text(0)}
    return {'kind': 'raw', 'group': group, 'type': sub, 'bytes': list(body)}


def text_contents(text, big_endian=False):
    """The bytes of a message as JSON contents; codes it cannot name come out as {"kind": "raw", "group", "type",
    "bytes"} (only for checking: contents_text writes msyt's raw form)."""
    e = '>' if big_endian else '<'
    enc = 'utf-16-be' if e == '>' else 'utf-16-le'
    out, at, start = [], 0, 0
    while at + 1 < len(text):
        if struct.unpack_from(e + 'H', text, at)[0] == CONTROL and at + 8 <= len(text):
            if at > start:
                out.append({'text': text[start:at].decode(enc)})
            group, sub, size = struct.unpack_from(e + 'HHH', text, at + 2)
            out.append({'control': _decode(group, sub, text[at + 8:at + 8 + size], e)})
            at = start = at + 8 + size
            continue
        at += 2
    if start < len(text):
        out.append({'text': text[start:].decode(enc)})
    return out


def generic_contents_text(contents, big_endian=False):
    """contents_text that also takes text_contents' own raw form."""
    e = '>' if big_endian else '<'
    out = b''
    for part in contents:
        ctl = part.get('control')
        if ctl is not None and ctl['kind'] == 'raw' and 'group' in ctl:
            body = bytes(ctl['bytes'])
            out += _u16(CONTROL, e) + _u16(ctl['group'], e) + _u16(ctl['type'], e) + _u16(len(body), e) + body
        else:
            out += contents_text([part], big_endian)
    return out
