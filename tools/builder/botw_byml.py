"""BYML, Breath of the Wild's data tree (actor info, game data, events, maps), and the text form BCML writes it in for its
logs. Our own code from the format's public description (zeldamods.org "BYML"; version 2 as Breath of the Wild has it,
both byte orders read, written in the byte order given): MIT, like the rest of the builder.

The tree in Python: dict (a hash; written with its keys sorted, as the format wants), list (an array), str, bool, int (a
signed 32-bit integer), float (a 32-bit float), None (null), and the wider kinds as their own types: U32, S64, U64, F64.

The text form is the YAML subset BCML's library (oead / roead) writes: block mappings and sequences, flow {...} and [...],
plain and quoted scalars, the tags !u (U32), !l (S64), !ul (U64), !f64 (F64). An empty plain value is the empty string,
the way the game's own trees hold an unset name."""
import re
import struct

from tools.builder.botw_formats import FormatError

STRING, ARRAY, HASH, TABLE = 0xA0, 0xC0, 0xC1, 0xC2
BOOL, INT, FLOAT, UINT, INT64, UINT64, DOUBLE, NULL = 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xFF
VERSION = 2
HEADER = 16


class U32(int):
    pass


class S64(int):
    pass


class U64(int):
    pass


class F64(float):
    pass


# --- reading -----------------------------------------------------------------------------------------------------------

def byml_big_endian(data):
    if data[:2] == b'YB':
        return False
    if data[:2] == b'BY':
        return True
    raise FormatError('not a BYML file')


def byml_read(data):
    """The tree in a BYML file."""
    e = '>' if byml_big_endian(data) else '<'
    if len(data) < HEADER:
        raise FormatError('BYML: too short')
    key_at, string_at, root_at = struct.unpack_from(e + 'III', data, 4)

    def u24(at):
        return int.from_bytes(data[at + 1:at + 4], 'big' if e == '>' else 'little')

    def table(at):
        if not at:
            return []
        if data[at] != TABLE:
            raise FormatError(f'BYML: no string table at {at:#x}')
        count = u24(at)
        ends = struct.unpack_from(f'{e}{count + 1}I', data, at + 4)
        return [data[at + ends[i]:at + ends[i + 1]].split(b'\0', 1)[0].decode('utf-8') for i in range(count)]

    keys, strings = table(key_at), table(string_at)

    def value(kind, raw):
        if kind == STRING:
            return strings[raw]
        if kind in (ARRAY, HASH):
            return node(raw)
        if kind == BOOL:
            return bool(raw)
        if kind == INT:
            return struct.unpack(e + 'i', struct.pack(e + 'I', raw))[0]
        if kind == FLOAT:
            return struct.unpack(e + 'f', struct.pack(e + 'I', raw))[0]
        if kind == UINT:
            return U32(raw)
        if kind == INT64:
            return S64(struct.unpack_from(e + 'q', data, raw)[0])
        if kind == UINT64:
            return U64(struct.unpack_from(e + 'Q', data, raw)[0])
        if kind == DOUBLE:
            return F64(struct.unpack_from(e + 'd', data, raw)[0])
        if kind == NULL:
            return None
        raise FormatError(f'BYML: unknown node type {kind:#x}')

    def node(at):
        kind, count = data[at], u24(at)
        if kind == ARRAY:
            kinds = data[at + 4:at + 4 + count]
            base = at + 4 + (count + 3) // 4 * 4
            return [value(kinds[i], struct.unpack_from(e + 'I', data, base + 4 * i)[0]) for i in range(count)]
        if kind == HASH:
            out = {}
            for i in range(count):
                entry = at + 4 + 8 * i
                key = int.from_bytes(data[entry:entry + 3], 'big' if e == '>' else 'little')
                out[keys[key]] = value(data[entry + 3], struct.unpack_from(e + 'I', data, entry + 4)[0])
            return out
        raise FormatError(f'BYML: a container was expected at {at:#x}')

    if not root_at:
        return None
    return node(root_at)


# --- writing -----------------------------------------------------------------------------------------------------------

def _kind(v):
    if v is None:
        return NULL
    if isinstance(v, bool):
        return BOOL
    if isinstance(v, U32):
        return UINT
    if isinstance(v, S64):
        return INT64
    if isinstance(v, U64):
        return UINT64
    if isinstance(v, F64):
        return DOUBLE
    if isinstance(v, int):
        if not -2**31 <= v < 2**31:
            raise FormatError(f'BYML: {v} does not fit a 32-bit integer')
        return INT
    if isinstance(v, float):
        return FLOAT
    if isinstance(v, str):
        return STRING
    if isinstance(v, list):
        return ARRAY
    if isinstance(v, dict):
        return HASH
    raise FormatError(f'BYML: cannot write {type(v).__name__}')


def _collect(v, keys, strings):
    if isinstance(v, dict):
        for k, item in v.items():
            keys.add(k)
            _collect(item, keys, strings)
    elif isinstance(v, list):
        for item in v:
            _collect(item, keys, strings)
    elif isinstance(v, str):
        strings.add(v)


def _table(items, e):
    encoded = [s.encode('utf-8') + b'\0' for s in items]
    head = 4 + 4 * (len(items) + 1)
    ends, at = [], head
    for s in encoded:
        ends.append(at)
        at += len(s)
    ends.append(at)
    out = bytes([TABLE]) + _u24(len(items), e) + struct.pack(f'{e}{len(ends)}I', *ends) + b''.join(encoded)
    return out + b'\0' * (-len(out) % 4)


def _u24(n, e):
    return n.to_bytes(3, 'big' if e == '>' else 'little')


def byml_write(tree, big_endian=False):
    """A BYML file (version 2) of the tree; identical containers are written once."""
    e = '>' if big_endian else '<'
    if not isinstance(tree, (dict, list)):
        raise FormatError('BYML: the root must be a hash or an array')
    key_set, string_set = set(), set()
    _collect(tree, key_set, string_set)
    keys, strings = sorted(key_set), sorted(string_set)
    key_index, string_index = {k: i for i, k in enumerate(keys)}, {s: i for i, s in enumerate(strings)}
    key_table = _table(keys, e) if keys else b''
    string_table = _table(strings, e) if strings else b''
    out = bytearray(HEADER) + key_table + string_table
    written = {}

    def put(blob):
        if blob not in written:
            written[blob] = len(out)
            out.extend(blob)
        return written[blob]

    def raw(v, kind):
        if kind == STRING:
            return string_index[v]
        if kind in (ARRAY, HASH):
            return container(v)
        if kind == BOOL:
            return int(v)
        if kind == INT:
            return v & 0xFFFFFFFF
        if kind == FLOAT:
            return struct.unpack(e + 'I', struct.pack(e + 'f', v))[0]
        if kind == UINT:
            return int(v) & 0xFFFFFFFF
        if kind == NULL:
            return 0
        fmt = {INT64: 'q', UINT64: 'Q', DOUBLE: 'd'}[kind]
        return put(struct.pack(e + fmt, v))

    def container(v):
        if isinstance(v, dict):
            entries = sorted(((key_index[k], _kind(item), item) for k, item in v.items()), key=lambda t: t[0])
            body = b''.join(_u24(k, e) + bytes([kind]) + struct.pack(e + 'I', raw(item, kind))
                            for k, kind, item in entries)
            return put(bytes([HASH]) + _u24(len(v), e) + body)
        kinds = [_kind(item) for item in v]
        values = [raw(item, kind) for item, kind in zip(v, kinds)]
        types = bytes(kinds) + b'\0' * (-len(kinds) % 4)
        return put(bytes([ARRAY]) + _u24(len(v), e) + types + struct.pack(f'{e}{len(values)}I', *values))

    root = container(tree)
    magic = b'BY' if big_endian else b'YB'
    out[:HEADER] = magic + struct.pack(e + 'HIII', VERSION, HEADER if keys else 0,
                                       HEADER + len(key_table) if strings else 0, root)
    return bytes(out)


# --- the text form -----------------------------------------------------------------------------------------------------

_INT = re.compile(r'^[-+]?(0x[0-9a-fA-F]+|[0-9]+)$')
_FLOAT = re.compile(r'^[-+]?(\d+\.\d*|\.\d+|\d+)([eE][-+]?\d+)?$|^[-+]?\.?(inf|Inf|INF)$|^\.?(nan|NaN|NAN)$')
_TAGS = {'!u': U32, '!l': S64, '!ul': U64, '!f64': F64, '!f': float, '!i': int}


def _plain(text):
    if text in ('null', '~', 'Null', 'NULL'):
        return None
    if text in ('true', 'True', 'TRUE'):
        return True
    if text in ('false', 'False', 'FALSE'):
        return False
    if _INT.match(text):
        n = int(text, 0)
        return n if -2**31 <= n < 2**31 else (U32(n) if 0 <= n < 2**32 else S64(n))
    if _FLOAT.match(text):
        return float(text.replace('.inf', 'inf').replace('.nan', 'nan'))
    return text


def _tagged(tag, text):
    kind = _TAGS.get(tag)
    if kind is None:
        raise FormatError(f'BYML text: unknown tag {tag}')
    if kind in (F64, float):
        return kind(float(text))
    return kind(int(text, 0))


class _Flow:
    """One flow node ({...}, [...] or a scalar) read from a string, from position at."""
    def __init__(self, text):
        self.text, self.at = text, 0

    def space(self):
        while self.at < len(self.text) and self.text[self.at] in ' \t':
            self.at += 1

    def node(self, stops=''):
        self.space()
        c = self.text[self.at:self.at + 1]
        if c == '{':
            return self.mapping()
        if c == '[':
            return self.sequence()
        return self.scalar(stops)

    def mapping(self):
        self.at += 1
        out = {}
        while True:
            self.space()
            if self.text[self.at:self.at + 1] == '}':
                self.at += 1
                return out
            key = self.scalar(':', key=True)
            self.space()
            if self.text[self.at:self.at + 1] != ':':
                raise FormatError(f'BYML text: ":" expected in {self.text!r}')
            self.at += 1
            out[key] = self.node(',}')
            self.space()
            if self.text[self.at:self.at + 1] == ',':
                self.at += 1

    def sequence(self):
        self.at += 1
        out = []
        while True:
            self.space()
            if self.text[self.at:self.at + 1] == ']':
                self.at += 1
                return out
            out.append(self.node(',]'))
            self.space()
            if self.text[self.at:self.at + 1] == ',':
                self.at += 1

    def scalar(self, stops, key=False):
        self.space()
        tag = None
        if self.text[self.at:self.at + 1] == '!':
            end = self.at
            while end < len(self.text) and self.text[end] not in ' ,]}':
                end += 1
            tag, self.at = self.text[self.at:end], end
            self.space()
        c = self.text[self.at:self.at + 1]
        if c in ('"', "'"):
            value = self.quoted(c)
            return _tagged(tag, value) if tag else value
        start = self.at
        while self.at < len(self.text):
            ch = self.text[self.at]
            if ch in stops and (ch != ':' or self.text[self.at + 1:self.at + 2] in (' ', '', ',', '}', ']')):
                break
            if ch in ',]}' and stops:
                break
            self.at += 1
        text = self.text[start:self.at].strip()
        if tag:
            return _tagged(tag, text)
        return text if key else (_plain(text) if text else '')

    def quoted(self, mark):
        self.at += 1
        out = []
        while True:
            if self.at >= len(self.text):
                raise FormatError('BYML text: unclosed quote')
            ch = self.text[self.at]
            if ch == mark:
                if mark == "'" and self.text[self.at + 1:self.at + 2] == "'":
                    out.append("'")
                    self.at += 2
                    continue
                self.at += 1
                return ''.join(out)
            if mark == '"' and ch == '\\':
                nxt = self.text[self.at + 1]
                if nxt == 'u':
                    out.append(chr(int(self.text[self.at + 2:self.at + 6], 16)))
                    self.at += 6
                    continue
                out.append({'n': '\n', 't': '\t', 'r': '\r', '0': '\0'}.get(nxt, nxt))
                self.at += 2
                continue
            out.append(ch)
            self.at += 1


def _inline(text):
    flow = _Flow(text)
    value = flow.node()
    flow.space()
    if flow.at < len(text) and not text[flow.at:].lstrip().startswith('#'):
        raise FormatError(f'BYML text: unexpected {text[flow.at:]!r}')
    return value


def _balanced(text):
    depth, mark, escaped = 0, None, False
    for ch in text:
        if escaped:
            escaped = False
        elif mark == '"' and ch == '\\':
            escaped = True
        elif mark:
            mark = None if ch == mark else mark
        elif ch in '\'"':
            mark = ch
        elif ch in '{[':
            depth += 1
        elif ch in '}]':
            depth -= 1
    return depth <= 0


def _split_key(content):
    """(key, the rest after ':') of a block mapping line, or None when the line is not one."""
    if content[:1] in ('"', "'"):
        flow = _Flow(content)
        key = flow.quoted(content[0])
        rest = content[flow.at:].lstrip()
        return (key, rest[1:].strip()) if rest.startswith(':') else None
    if content[:1] in '{[':
        return None
    m = re.match(r'^([^:#]*?):(\s+|$)', content)
    return (m.group(1).strip(), content[m.end():].strip()) if m else None


def byml_from_text(text):
    """The tree in BCML's text form."""
    lines = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith('#') or stripped in ('---', '...'):
            continue
        lines.append([len(line) - len(line.lstrip(' ')), stripped])

    def is_item(i):
        return lines[i][1] == '-' or lines[i][1].startswith('- ')

    def value_after(i, indent, rest):
        """The value whose text starts on line i (after a key or '-'); the next line."""
        if rest == '':
            if i + 1 < len(lines) and (lines[i + 1][0] > indent or (lines[i + 1][0] == indent and is_item(i + 1))):
                return block(i + 1)
            return '', i + 1
        if rest[:1] in '{[' or (rest.startswith('!') and rest.split(' ', 1)[-1][:1] in '{['):
            while not _balanced(rest) and i + 1 < len(lines):
                i += 1
                rest += ' ' + lines[i][1]
        return _inline(rest), i + 1

    def block(i):
        return sequence(i) if is_item(i) else mapping(i)

    def sequence(i):
        indent, out = lines[i][0], []
        while i < len(lines) and lines[i][0] == indent and is_item(i):
            rest = lines[i][1][1:].lstrip()
            pair = _split_key(rest) if rest else None
            if pair is not None:
                lines[i] = [indent + len(lines[i][1]) - len(rest), rest]
                item, i = mapping(i)
            else:
                item, i = value_after(i, indent, rest)
            out.append(item)
        return out, i

    def mapping(i):
        indent, out = lines[i][0], {}
        while i < len(lines) and lines[i][0] == indent and not is_item(i):
            pair = _split_key(lines[i][1])
            if pair is None:
                raise FormatError(f'BYML text: not a mapping line: {lines[i][1]!r}')
            out[pair[0]], i = value_after(i, indent, pair[1])
        if i < len(lines) and lines[i][0] > indent:
            raise FormatError(f'BYML text: unexpected indentation at {lines[i][1]!r}')
        return out, i

    if not lines:
        return {}
    if len(lines) == 1 and _split_key(lines[0][1]) is None and not is_item(0):
        return _inline(lines[0][1])
    tree, end = block(0)
    if end != len(lines):
        raise FormatError(f'BYML text: unexpected {lines[end][1]!r}')
    return tree
