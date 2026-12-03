#!/usr/bin/env python3
"""Can an HWDE render pipeline and a compute shader cross into the shared channel's formats and come back
meaning the same thing? Local only: nothing is uploaded and the runtime is not touched.

The two formats differ in one place, the width of the two shader names in a pipeline key:
  ours   (runtime/gfx/nvn/nvn_pso_skey.h:17)   char vs[24], fs[24]   -> 432 bytes a row
  theirs (games/totk/.../nvn_pso_skey.h:35)    char vs[80], fs[80]   -> 544 bytes a row
Everything after the names is the same size in both (384 bytes: vs_stage, fs_stage, merged, fz, fz_desc,
pso_key), so a conversion carries that tail verbatim and only re-writes the names. What the names hold is
not the same, though:
  ours    "<16 hex>_b"                      (shader_split.py:78, sha256(...)[:16])
  theirs  "<64 hex>-<12 hex>_b"             (shader_list.py:72 VARIANT)
and 16 hex is the exact prefix of the 64 (measured over all 1,004 of this game's shaders, 2026-12-03), so:
  * ours -> theirs needs a correspondence 16 hex -> 64 hex. Nothing the port ships holds it: shader_map.tsv
    keeps only dm_ctl_sha16. It is rebuilt from the game's shaders by the split.
  * theirs -> ours is a truncation, free, and it loses the 12-hex suffix. Our 24-byte name has nowhere to
    put it, so a row whose suffix is not the default is REFUSED rather than silently truncated - the fault
    their own header records ("the old 24-byte fields silently truncated them and made recorded render PSOs
    impossible to warm").
A compute shader's answers are refused outright: theirs are bind state (prepare_shader_seed.py ANSWERS =
tex / img / attr / fout) and ours are the thread group and shared memory the control section gives. There is
no slot for `shared`, so it cannot be represented and is not quietly dropped.
"""
import binascii
import hashlib
import json
import re
import struct

OURS_NAME, THEIRS_NAME = 24, 80          # char vs[N], fs[N]
TAIL = 384                               # everything after the two names, the same in both
OURS_ROW = 2 * OURS_NAME + TAIL          # 432
THEIRS_ROW = 2 * THEIRS_NAME + TAIL      # 544
OURS_KEY = re.compile(r'^([0-9a-f]{16})_b$')
THEIRS_KEY = re.compile(r'^([0-9a-f]{64})-([0-9a-f]{12})_b$')
# prepare_shader_seed.py: suffix(ANSWERS) with ANSWERS = dict(tex={}, img={}, attr={}, fout={})
DEFAULT_ANSWERS = '{"attr":{},"fout":{},"img":{},"tex":{}}'
DEFAULT_SUFFIX = hashlib.sha256(DEFAULT_ANSWERS.encode()).hexdigest()[:12]


class NotRepresentable(Exception):
    """The value has no slot in the other format. Raised instead of dropping it."""


def _name(text, width):
    raw = text.encode()
    if len(raw) >= width:
        raise NotRepresentable(f'{text!r} needs {len(raw) + 1} bytes, the field holds {width}')
    return raw + b'\0' * (width - len(raw))


def _read_name(blob, at, width):
    return blob[at:at + width].rstrip(b'\0').decode()


def split_ours(blob):
    """(vs name, fs name, tail) of one of our rows."""
    if len(blob) != OURS_ROW:
        raise ValueError(f'{len(blob)} bytes, ours are {OURS_ROW}')
    return (_read_name(blob, 0, OURS_NAME), _read_name(blob, OURS_NAME, OURS_NAME),
            blob[2 * OURS_NAME:])


def split_theirs(blob):
    if len(blob) != THEIRS_ROW:
        raise ValueError(f'{len(blob)} bytes, theirs are {THEIRS_ROW}')
    return (_read_name(blob, 0, THEIRS_NAME), _read_name(blob, THEIRS_NAME, THEIRS_NAME),
            blob[2 * THEIRS_NAME:])


def widen(name, keymap, suffix=DEFAULT_SUFFIX):
    """Our "<16 hex>_b" -> their "<64 hex>-<12 hex>_b". Needs the correspondence; an empty name stays empty
    (a pipeline with no shader in that stage)."""
    if not name:
        return ''
    m = OURS_KEY.match(name)
    if not m:
        raise NotRepresentable(f'{name!r} is not one of our shader names')
    short = m.group(1)
    full = keymap.get(short)
    if full is None:
        raise NotRepresentable(f'no full digest known for {short}: the correspondence has to be rebuilt '
                               f'from the game shaders (shader_map.tsv keeps only the short key)')
    if full[:16] != short:
        raise ValueError(f'the correspondence is wrong: {full} does not begin with {short}')
    return f'{full}-{suffix}_b'


def narrow(name):
    """Their "<64 hex>-<12 hex>_b" -> our "<16 hex>_b". Refuses a suffix our field cannot hold."""
    if not name:
        return ''
    m = THEIRS_KEY.match(name)
    if not m:
        raise NotRepresentable(f'{name!r} is not one of their variant names')
    full, suffix = m.groups()
    if suffix != DEFAULT_SUFFIX:
        raise NotRepresentable(f'{name!r} was translated for answers {suffix}, not the default '
                               f'{DEFAULT_SUFFIX}: our {OURS_NAME}-byte name has no room for the suffix, '
                               f'so narrowing it would lose which answers it was built for')
    return f'{full[:16]}_b'


def to_channel(blob, keymap):
    """One of our 432-byte rows -> their 544-byte row. The tail is carried byte for byte."""
    vs, fs, tail = split_ours(blob)
    if len(tail) != TAIL:
        raise ValueError(f'tail is {len(tail)} bytes, both formats carry {TAIL}')
    return _name(widen(vs, keymap), THEIRS_NAME) + _name(widen(fs, keymap), THEIRS_NAME) + tail


def to_ours(blob):
    """Their 544-byte row -> our 432-byte row."""
    vs, fs, tail = split_theirs(blob)
    if len(tail) != TAIL:
        raise ValueError(f'tail is {len(tail)} bytes, both formats carry {TAIL}')
    return _name(narrow(vs), OURS_NAME) + _name(narrow(fs), OURS_NAME) + tail


def round_trip(blob, keymap):
    """Our row -> theirs -> ours. Returns the row that came back; the caller compares it byte for byte."""
    return to_ours(to_channel(blob, keymap))


def compute_answers_to_channel(answers):
    """Our compute answers -> theirs. There is no slot for either field, so this always refuses: the point
    is that `shared` is never dropped in silence."""
    have = json.loads(answers) if isinstance(answers, str) else dict(answers)
    theirs = set(json.loads(DEFAULT_ANSWERS))
    missing = sorted(k for k in have if k not in theirs)
    if missing:
        raise NotRepresentable(
            f'{", ".join(missing)} has no slot in the channel\'s answers ({", ".join(sorted(theirs))}): '
            f'ours is the thread group and shared memory of a compute shader, theirs is bind state. '
            f'Carrying {have} as the default answers would drop ' +
            ', '.join(f'{k}={have[k]!r}' for k in missing))
    return have


def rows(text):
    """The (kind, payload) pairs of a pso_manifest.tsv / pso_user.tsv, comments and blanks dropped."""
    for line in text.splitlines():
        if not line or line.startswith('#'):
            continue
        part = line.split('\t')
        yield part[0], part[1:]


def unhex(text):
    return binascii.unhexlify(text)


def hexed(blob):
    return binascii.hexlify(blob).decode()


def stages(blob):
    """(vs_stage, fs_stage, merged, fz) of either row, read from its tail."""
    tail = split_theirs(blob)[2] if len(blob) == THEIRS_ROW else split_ours(blob)[2]
    return struct.unpack_from('<BBBB', tail, 0)


# --- the correspondence 16 hex -> 64 hex -------------------------------------------------------------
# Built from the game's shaders, because nothing the port ships holds it: shader_map.tsv keeps only
# dm_ctl_sha16 (4 columns). The digest itself is the split's, read through the split's own ctl_len so the
# two can never drift apart.

def _split_module():
    import importlib.util
    import os
    import pathlib
    here = pathlib.Path(__file__).resolve().parents[1] / 'runtime/gfx/tools/shader_split.py'
    os.environ.setdefault('DM_GAME', '0100AE00096EA000')
    spec = importlib.util.spec_from_file_location('hwde_shader_split', here)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def full_key(ctl, code, split=None):
    """The whole 64-hex digest of a shader, of which our shader_map.tsv keeps the first 16."""
    split = split or _split_module()
    return hashlib.sha256(ctl[:split.ctl_len(ctl)] + code).hexdigest()


def keymap_from_capture(folder):
    """16 hex -> 64 hex for the GLSLC outputs captured next to a build (the shaders the game compiles while
    it plays). The RomFS and main shaders need the split's whole walk; this is the part a test can do in a
    second."""
    import pathlib
    split = _split_module()
    out = {}
    for path in sorted(pathlib.Path(folder).glob('*.glslc')):
        for _label, _stage, ctl, code in split.glslc_shaders(path.read_bytes(), path.name):
            full = full_key(ctl, code, split)
            out[full[:16]] = full
    return out


# --- through the real merger --------------------------------------------------------------------------
# Chaining to_channel and to_ours only proves the two halves undo each other. What matters is whether the
# channel's own merger takes the rows and gives them back, so these write a contribution file the way a
# player's app would and read what comes out of it.

def contribution(seed_text, keymap, deps='{}'):
    """A contribution file's lines for a pso_manifest.tsv / pso_user.tsv: a V row declaring every shader (so
    the merger knows the bind state its name stands for), then the S and R rows in the channel's widths.
    `deps` empty means the default answers, which is what this game's shaders are translated for."""
    lines, declared = [], set()

    def declare(short):
        full = keymap.get(short)
        if full is None:
            raise NotRepresentable(f'no full digest known for {short}')
        if full not in declared:
            declared.add(full)
            lines.append(f'V\t{full}\t{deps}')
        return full

    warm = []
    for kind, part in rows(seed_text):
        if kind == 'S':
            m = OURS_KEY.match(part[0])
            if not m:
                raise NotRepresentable(f'{part[0]!r} is not one of our shader names')
            full = declare(m.group(1))
            warm.append(f'S\t{full}-{DEFAULT_SUFFIX}_b\t{part[1]}')
        elif kind == 'R':
            blob = unhex(part[0])
            for name in split_ours(blob)[:2]:
                if name:
                    declare(OURS_KEY.match(name).group(1))
            warm.append(f'R\t{hexed(to_channel(blob, keymap))}')
        elif kind == 'C':
            raise NotRepresentable('a C row names a compute shader, whose answers the channel cannot hold')
    return lines + warm


def merged_pipelines(lst):
    """The render pipeline keys a ShaderList holds, as hex, in the order they were merged."""
    return [row[1] for row in lst.warm if row[0] == 'R']
