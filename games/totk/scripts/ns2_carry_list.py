#!/usr/bin/env python3
"""A Switch 1 game's shader list carried over to its Nintendo Switch 2 Edition: Tears of the Kingdom's (games/totk2),
Breath of the Wild's (games/botw2, --game botw). The NS2 Edition is the same game on the same runtime, with Nintendo's
Switch 2 builds of the same shaders, each where its Switch 1 build sits: the same file (its platform tag left out), the
same BNSH file in it, program and stage (a material shader file's programs by their options, shader_options); the same
entry of an agl package's table; a BNSH file a module embeds, by its name. So each warm row of the Switch 1 list
(games/totk/assets/shader_list.tsv, games/botw/assets/shader_list.tsv), and each compute variant the Switch 1 seed
makes for a depth texture, names the NS2 shaders at those places, renamed and laid out as the NS2 runtime names and lays
them out:

- a variant other than the default is named by its deps, the NS2 default translation's with the depth textures marked
  (totk_shader_rt.m totk_rt_portable_variant); a Switch 1 depth texture is carried by its rank among the texture slots,
  when both default translations sample as many textures, of the same kinds;
- vertex attributes go to the locations the NS2 vertex program's reflection gives the same input names;
- argument ids (T and B rows) become the NS2 default translation's for the same texture or sampler slot;
- a vertex and a fragment shader one BNSH program binds together go to the NS2 program at that position only (the game
  binds a program whole: 2026-12-10, pairing each shader by all its places carried 25,195 pairs no NS2 program has, 41%
  of the rows, against 494 such pairs in the Switch 1 list); shaders no program binds together (agl's BAHS entries)
  pair by their counterparts.

A row with anything the NS2 Edition does not have the same way (another texture count, an input it lacks, a storage
image) is left out, never guessed. The rows go into the NS2 Edition's list with the bind states (V rows) they name; its
seed translates those, and the packaging's resolve leaves out any row the seed cannot build.

Run in games/totk with the build environment's python; --check compares the carried rows with a played run's
contribution file, --apply writes them:
  scripts/ns2_carry_list.py --switch1 <work folder of the 1.4.3 build> --ns2 <work folder of the NS2 Edition build> \
      [--check <shader-list-contribution.txt>] [--apply]
  scripts/ns2_carry_list.py --game botw --switch1 <work folder of the 1.9.0 build> --ns2 <...> [--check ...] [--apply]
"""
import argparse
import collections
import functools
import json
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ns2_shader_corpus as corpus   # noqa: E402
import prepare_shader_seed as pss    # noqa: E402
import shader_list as sl             # noqa: E402

DEF = sl.DEFAULT_SUFFIX
NAME = sl.NAME
ATTR = sl.SKEY_BLEND + 8 * 8   # nvn_pso_skey.h pso_skey: pso_key's va_st attr[16] follows blend[8], at +336
ZSTD = b'\x28\xb5\x2f\xfd'
NS2_CONTROL = corpus.CTL_MAGIC + b'\xc9\0\0\0'
PLATFORMS = ('Nin_Ounce_NVN2', 'Nin_NX_NVN')
REPO = HERE.parents[2]
# One game: its Switch 1 and NS2 version folders (extracted/, build/shader-seed/), the RomFS folder that holds the NS2
# Edition's shaders (Breath of the Wild's are in its upgrade pack, add-on content 3), the two lists, the folders its
# Switch 1 shaders are in (None: those ns2_shader_corpus.py nintendo_files names), and whether the modules' own shaders
# are carried (Breath of the Wild's Switch 1 seed reads none of its modules', so its list names none).
Game = collections.namedtuple('Game', 'key switch1 ns2 ns2_romfs switch1_list ns2_list switch1_folders modules')
GAMES = {
    'totk': Game('totk', 'v143', 'tk2', 'romfs', 'games/totk/assets/shader_list.tsv', 'games/totk2/assets/shader_list.tsv', None,
                 True),
    'botw': Game('botw', 'botw190', 'bw2', 'aoc/3', 'games/botw/assets/shader_list.tsv', 'games/botw2/assets/shader_list.tsv',
                 ('Pack/', 'Effect/', 'Event/', 'System/', 'Layout/'), False),
}


class Uncarried(Exception):
    """Something of a row the NS2 Edition does not have the same way: the row is left out."""


Translation = collections.namedtuple('Translation', 'slots kinds deps args')
Translation.__doc__ = """A shader's default translation: its texture slots in order, the kind each is sampled as (a depth
texture's as a texture's), its deps and the argument id of each texture and sampler ({(kind, slot): id})."""


def neutral(name):
    """A file's name without its platform tag."""
    for tag in PLATFORMS:
        name = name.replace(tag, '@')
    return name


# ---- where each shader sits ----

def bnsh_files(data):
    """(offset, size) of each BNSH file in data, in order."""
    at = 0
    while (at := data.find(b'BNSH\0\0\0\0', at)) >= 0:
        size = struct.unpack_from('<I', data, at + 28)[0] if at + 0x88 <= len(data) else 0
        if data[at + 0x60:at + 0x64] != b'grsc' or not 0x88 <= size <= len(data) - at:
            at += 8
            continue
        yield at, size
        at += size


def vertex_inputs(b, prog):
    """A BNSH program's vertex inputs by name ({name: location}), from its reflection (nn::gfx ResShaderReflection:
    +0x78 points at six stage reflections; the vertex one's input dictionary (_DIC) and slot array (+0x38) list the
    inputs first). None without a reflection, {} without inputs."""
    if prog + 0x80 > len(b):
        return None
    refl = struct.unpack_from('<Q', b, prog + 0x78)[0]
    if not 0 < refl <= len(b) - 48:
        return None
    vs = struct.unpack_from('<Q', b, refl)[0]
    if not 0 < vs <= len(b) - 64:
        return None
    dic, slots = struct.unpack_from('<Q', b, vs)[0], struct.unpack_from('<Q', b, vs + 0x38)[0]
    if not dic or b[dic:dic + 4] != b'_DIC':
        return {}
    count = struct.unpack_from('<i', b, dic + 4)[0]
    if not 0 <= count <= 64 or not 0 < slots <= len(b) - 4 * count or dic + 8 + (count + 1) * 16 > len(b):
        return None
    out = {}
    for i in range(count):   # entry 0 of the dictionary is its root
        name_at = struct.unpack_from('<Q', b, dic + 8 + (i + 1) * 16 + 8)[0]
        n = struct.unpack_from('<H', b, name_at)[0]
        out[b[name_at + 2:name_at + 2 + n].decode('latin1')] = struct.unpack_from('<i', b, slots + 4 * i)[0]
    return out


def string_at(b, at):
    size = struct.unpack_from('<H', b, at)[0]
    return b[at + 2:at + 2 + size].decode('latin1')


def dictionary(b, at):
    """The names of a resource dictionary (_DIC), in order; its entry 0 is its root."""
    count = struct.unpack_from('<i', b, at + 4)[0]
    return [string_at(b, struct.unpack_from('<Q', b, at + 8 + (i + 1) * 16 + 8)[0]) for i in range(count)]


FSHA_MODEL = 0xc0    # the size of a shading model's record
FSHA_PROGRAM = 0x30  # one program of a shading model: +0x10 <u64 its record in the BNSH file's program table>
BNSH_PROGRAM = 64     # one record of a BNSH file's program table
FSHA_OPTION = 0x28   # <u64 name, u64 choices (_DIC), u64, u8 choices, u8 default, ... u8 key word (+30), u8 shift, u32 mask>


def shader_options(d):
    """The programs of a material shader file (FSHA 3.1, Breath of the Wild's) named by their options: {a shading model's
    BNSH file's offset: [name of each BNSH program]}, or None for any other file. A model's programs are in the order of
    their option keys: one option more in the NS2 Edition's uking_mat (uking_ao_force_soften, 14,400 programs for 14,148) moves
    three programs in four to another index, where another program sits. A name lists the options that are not at their
    default, so a program is found again whatever options the other file adds. The header: +0x48 <u64 models>, +0x70
    <u16 count>."""
    if d[:4] != b'FSHA' or struct.unpack_from('<I', d, 8)[0] != 0x30001:
        return None
    models, count = struct.unpack_from('<Q', d, 0x48)[0], struct.unpack_from('<H', d, 0x70)[0]
    out = {}
    for m in range(count):
        at = models + m * FSHA_MODEL
        out[struct.unpack_from('<Q', d, at + 0x80)[0]] = model_programs(d, at)
    return out


def model_programs(d, model):
    """The names of one shading model's programs, by their index in its BNSH file. Its record: <u64 name, static options,
    their _DIC, dynamic options, ...>, +0x60 <u64 programs>, +0x68 <u64 key table>, +0x80 <u64 BNSH file>, +0xa8 <u16
    static options, u16 dynamic options, u32 programs>. The key table is in the order of the model's programs, which is
    not the BNSH file's: each program says where its BNSH program is. Read as one order (until 2026-12-17) the options
    named other programs: 750 of the 1,750 NS2 ones called gsys_weight=4 read no bone, and the carried list's pipelines
    were mostly of shaders no mesh draws so."""
    static, _, dynamic = struct.unpack_from('<3Q', d, model + 8)
    keys = struct.unpack_from('<Q', d, model + 0x68)[0]
    statics, dynamics, programs = struct.unpack_from('<HHI', d, model + 0xa8)
    options = []
    for at in [static + i * FSHA_OPTION for i in range(statics)] + [dynamic + i * FSHA_OPTION for i in range(dynamics)]:
        name, choices = struct.unpack_from('<2Q', d, at)
        default, word, shift, mask = d[at + 25], d[at + 30], d[at + 31], struct.unpack_from('<I', d, at + 32)[0]
        options.append((string_at(d, name), dictionary(d, choices), default, word, shift, mask))
    words = max((word for _, _, _, word, _, _ in options), default=-1) + 1
    programs_at, bnsh = struct.unpack_from('<Q', d, model + 0x60)[0], struct.unpack_from('<Q', d, model + 0x80)[0]
    count, table = struct.unpack_from('<IQ', d, bnsh + 0x7c)
    names = [None] * count
    for i in range(programs):
        key = struct.unpack_from(f'<{words}I', d, keys + i * words * 4)
        chosen = [(name, choices, default, (key[word] & mask) >> shift) for name, choices, default, word, shift, mask in options]
        at = struct.unpack_from('<Q', d, programs_at + i * FSHA_PROGRAM + 0x10)[0] - bnsh - table
        if at % BNSH_PROGRAM or not 0 <= at < count * BNSH_PROGRAM or names[at // BNSH_PROGRAM] is not None:
            raise ValueError('a material shader file with a program outside its BNSH file, or two on one BNSH program')
        names[at // BNSH_PROGRAM] = ','.join(sorted(f'{name}={choices[v]}' for name, choices, default, v in chosen if v != default))
    if None in names:
        raise ValueError('a material shader file with a BNSH program no options name')
    if len(set(names)) != programs:
        raise ValueError('a material shader file with two programs of the same options')
    return names


def check_skinning(program, read):
    """Stop when a material program's options and its vertex inputs are not of one program: one that skins (gsys_weight 1
    and more) reads bone indices, one that does not (0) reads none. True of all 14,400 programs of both games' uking_mat,
    and of none of the orders that pair options with another program's shaders (model_programs)."""
    weight = dict(o.split('=', 1) for o in program.split(',') if o).get('gsys_weight', '-1')
    if read is None or weight == '-1':
        return
    if (weight != '0') != any(name.startswith('aBlendIndex') for name in read):
        raise ValueError(f'a material program of gsys_weight={weight} that reads {sorted(read)}: its options are another program\'s')


def program_positions(b, label, stage_key, positions, inputs, names=None):
    """One BNSH file's program stages: '<label>|<program>|<stage slot>' -> key, and a vertex stage's position -> its
    program's inputs. A program is named by its index, or by names (shader_options)."""
    count, table = struct.unpack_from('<IQ', b, 0x7c)
    if table + count * 64 > len(b):
        raise ValueError(f'{label}: BNSH program table outside the file')
    if names is not None and len(names) != count:
        raise ValueError(f'{label}: {count} programs, option keys for {len(names)}')
    for i in range(count):
        prog = struct.unpack_from('<Q', b, table + i * 64 + 16)[0]
        if not prog:
            continue
        if prog + 56 > len(b):
            raise ValueError(f'{label}: BNSH program outside the file')
        program = i if names is None else names[i]
        if struct.unpack_from('<Q', b, prog + 8)[0]:
            inputs[f'{label}|{program}|0'] = read = vertex_inputs(b, prog)
            if names is not None:
                check_skinning(program, read)
        for slot in range(6):
            stage = struct.unpack_from('<Q', b, prog + 8 + slot * 8)[0]
            if stage and stage + 32 <= len(b) and (key := stage_key(b, stage)):
                positions[f'{label}|{program}|{slot}'] = key


def switch1_stage_key(b, stage, game='totk'):
    """A Switch 1 BNSH stage's key (prepare_shader_seed.py bnsh_shaders), None for the SDK's shorter control layout."""
    control_off, code_off, code_size, control_size = struct.unpack_from('<QQII', b, stage + 8)
    control = b[control_off:control_off + control_size]
    if len(control) < 0x7cc or len(control) < pss.control_key_len(control):
        return None
    control = pss.bound_control(control[:pss.control_key_len(control)], game)
    length = struct.unpack_from('<I', control, 0x704)[0]
    return pss.digest(control + b[code_off:code_off + min(code_size, length)])


def ns2_stage_key(b, stage):
    """A Switch 2 BNSH stage's key (ns2_shader_corpus.py nintendo_shaders), None when it is no NVN2 shader."""
    control_off, code_off, code_size, control_size = struct.unpack_from('<QQII', b, stage + 8)
    control = b[control_off:control_off + max(control_size, corpus.CTL_SIZE)].ljust(corpus.CTL_SIZE, b'\0')
    if control[:8] != NS2_CONTROL or struct.unpack_from('<I', control, 0x44)[0] != code_size:
        return None
    code = b[code_off:code_off + code_size]
    return corpus.shader_key(control, code) if corpus.stage_of(control, code) is not None else None


def bahs_entries(d):
    """The records of an agl package's (BAHS) binary table: the corpus reader's walk, so the two never disagree about
    which records are shaders."""
    return corpus.bahs_entries(d)


def switch1_agl_key(d, record, game='totk'):
    """A Switch 1 agl record's key (prepare_shader_seed.py sharcb_shaders): <u64 code offset in the pool, u32 control
    size, i32 control offset from the record>."""
    _, _, pool = struct.unpack_from('<3I', d, 20)
    code_off, _, rel = struct.unpack_from('<QIi', d, record)
    control = d[record + rel:record + rel + 0x880]
    control = pss.bound_control(control[:pss.control_key_len(control)], game, embedded=False)
    length = struct.unpack_from('<I', control, 0x704)[0]
    return pss.digest(control + d[pool + code_off:pool + code_off + length])


def ns2_agl_key(d, record):
    """A Switch 2 agl record's key (ns2_shader_corpus.py nintendo_shaders): <u32 code offset in the code region, u32 0,
    u32 control size, i32 control offset from the record>."""
    _, region = struct.unpack_from('<II', d, 0x18)
    off, _, size, rel = struct.unpack_from('<IIIi', d, record)
    control = d[record + rel:record + rel + max(size, corpus.CTL_SIZE)].ljust(corpus.CTL_SIZE, b'\0')
    if control[:8] != NS2_CONTROL:
        return None
    code = d[region + off:region + off + struct.unpack_from('<I', control, 0x44)[0]]
    return corpus.shader_key(control, code) if corpus.stage_of(control, code) is not None else None


def bodies(name, data, decode, depth=0):
    """(name, bytes) of a file, or of each file in its archives, decompressed: Breath of the Wild keeps Yaz0 archives
    inside archives."""
    data = decode(data) if data[:4] == ZSTD else pss.yaz0(data) if data[:4] == pss.YAZ0 else data
    if data[:4] != b'SARC':
        yield name, data
        return
    if depth == 8:
        raise ValueError(f'{name}: archives nested too deep')
    for member, body in pss.sarc(data).items():
        yield from bodies(f'{name}/{member}', body, decode, depth + 1)


def scan(romfs, modules, stage_key, agl_key, folders=None):
    """Every shader of a game's files and modules by position ({position: key}) and its vertex programs' inputs
    ({position: inputs}); the files are those in folders, or those ns2_shader_corpus.py nintendo_files names."""
    src, decode = corpus.Source(romfs), corpus.zstd_decoder(romfs)
    positions, inputs = {}, {}
    for name in sorted(f for f in src.files if f.startswith(folders)) if folders else corpus.nintendo_files(src):
        for label, body in bodies(name, bytes(src.open(name)[:]), decode):
            label = neutral(label)
            if body[:4] == b'BAHS':
                for i, record in enumerate(bahs_entries(body)):
                    if key := agl_key(body, record):
                        positions[f'{label}|bahs|{i}|0'] = key
                continue
            names = shader_options(body)
            for ordinal, (at, size) in enumerate(bnsh_files(body)):
                program_positions(body[at:at + size], f'{label}|{ordinal}', stage_key, positions, inputs,
                                  names[at] if names is not None else None)
    for module in modules:   # a module's BNSH files by their own names (the NS2 Edition's say _Nvn2_ for _Nvn_)
        data = Path(module).read_bytes()
        for at, size in bnsh_files(data):
            b = data[at:at + size]
            name_at = struct.unpack_from('<I', b, 0x10)[0]
            name = b[name_at:name_at + 64].split(b'\0')[0].decode('latin1').replace('_Nvn2_', '_Nvn_')
            program_positions(b, f'module:{Path(module).stem}/{name}|0', stage_key, positions, inputs)
    return positions, inputs


class Side:
    """One game's shaders by position, and its vertex programs' inputs by position."""

    def __init__(self, positions, inputs):
        self.positions, self.inputs = positions, inputs
        self.at = collections.defaultdict(list)   # key -> its positions
        for position, key in positions.items():
            self.at[key].append(position)


# ---- the translations ----

def read_translation(t):
    """A translation's JSON (totk_xlate: deps and bindings) as a Translation."""
    kinds, args = collections.defaultdict(list), {}
    for b in t['bindings']:
        if b.get('kind') in ('tex', 'samp_tex'):
            args[(b['kind'], b['reg'])] = b['arg_id']   # reg: the texture slot (fp_t_tcb_<2 * (slot + 4)>)
        if b.get('kind') == 'tex':
            kinds[b['reg']].append(re.sub(r'<.*', '', b['msl_type']).replace('depth', 'texture'))
    slots = sorted(int(s) for s in t['deps'].get('tex', {}))
    return Translation(slots, ['+'.join(sorted(kinds[s])) if s in kinds else None for s in slots], t['deps'], args)


class Seed:
    """A seed folder's translations (<variant>_b.json)."""

    def __init__(self, folder):
        self.folder = Path(folder)
        self._defaults = {}

    def translation(self, key):
        """The shader's default translation, or None."""
        if key not in self._defaults:
            t = self.read(f'{key}-{DEF}_b')
            self._defaults[key] = read_translation(t) if t else None
        return self._defaults[key]

    def read(self, name):
        """A variant's translation JSON ("<variant>_b"), or None."""
        path = self.folder / f'{name}.json'
        return json.loads(path.read_text()) if path.is_file() else None


def carry_bind_state(answers, s1, ns2):
    """The NS2 deps (shader_list.canonical) for a Switch 1 variant's bind state (its answers, or its translation's deps),
    or None for the default variant: the NS2 runtime tells textures apart only as depth or not, and names any other
    variant by its deps, the default translation's with the depth slots '*_depth'."""
    if answers.get('img'):
        raise Uncarried('storage images')
    depth = {int(s) for s, kind in answers.get('tex', {}).items() if kind.endswith('_depth')}
    if not depth:
        return None
    if s1 is None or ns2 is None:
        raise Uncarried('a default translation missing')
    if ns2.deps.get('img'):
        raise Uncarried('storage images')
    if len(s1.slots) != len(ns2.slots):
        raise Uncarried('texture slot counts differ')
    if s1.kinds != ns2.kinds:
        raise Uncarried('texture kinds differ')
    to2 = dict(zip(s1.slots, ns2.slots))
    if not depth <= to2.keys():
        raise Uncarried('a depth texture the default translation does not sample')
    marked = {to2[s] for s in depth}
    return sl.canonical(dict(ns2.deps, tex={str(s): '*_depth' if s in marked else '*' for s in ns2.slots}))


def move_attributes(state, moves, named):
    """A pipeline key's state (after its two names) with its vertex attributes at the NS2 locations: moves maps a
    Switch 1 location to the NS2 one of the same input name; an attribute at a location the Switch 1 shader does not name
    stays where the game put it."""
    b = bytearray(state)
    at = ATTR - 2 * NAME
    new = [0] * 16
    for location, word in enumerate(struct.unpack_from('<16I', b, at)):
        if not word:
            continue
        if location in moves:
            to = moves[location]
        elif location in named:
            raise Uncarried('a vertex input the NS2 program does not have')
        else:
            to = location
        if not 0 <= to < 16 or new[to]:
            raise Uncarried('two vertex attributes at one location')
        new[to] = word
    struct.pack_into('<16I', b, at, *new)
    return bytes(b)


def move_args(text, ids):
    """'<argument id>:<rest>;' entries (a T or B row's) with each id moved by ids ({Switch 1 id: NS2 id})."""
    out = ''
    for part in text.split(';')[:-1]:
        arg, _, rest = part.partition(':')
        if int(arg) not in ids:
            raise Uncarried('an argument id without a counterpart')
        out += f'{ids[int(arg)]}:{rest};'
    return out


def split_key(key):
    """A pipeline key's vertex and fragment variant names ("<variant>_b", '' for none) and its state."""
    b = bytes.fromhex(key)
    return (b[:NAME].split(b'\0')[0].decode('ascii', 'replace'), b[NAME:2 * NAME].split(b'\0')[0].decode('ascii', 'replace'),
            b[2 * NAME:])


class Carrier:
    """Switch 1 warm rows -> the NS2 Edition's. answers: the Switch 1 list's bind states (A rows, suffix -> answers)."""

    def __init__(self, s1, ns2, s1_seed, ns2_seed, answers):
        self.s1, self.ns2, self.seeds, self.answers = s1, ns2, (s1_seed, ns2_seed), answers
        self.why = collections.Counter()   # what left rows out
        self.v_rows = set()                # (NS2 key, deps) of the variants other than the default the carried rows name
        self._names, self._deps = {}, {}

    def names(self, name):
        """{(NS2 "<variant>_b", Switch 1 key, NS2 key)} for a Switch 1 "<variant>_b"; '' (no shader) stays ''."""
        if not name:
            return {('', '', '')}
        if name not in self._names:
            self._names[name] = self._carry_name(name)
        return self._names[name]

    def _carry_name(self, name):
        if not sl.VARIANT.match(name):
            self.why['not a variant name'] += 1
            return set()
        k1, suffix = name[:64], name[65:-2]
        out = set()
        for k2 in sorted({self.ns2.positions[p] for p in self.s1.at.get(k1, ()) if p in self.ns2.positions}):
            try:
                deps = None if suffix == DEF else carry_bind_state(self.switch1_state(name), self.seeds[0].translation(k1),
                                                                    self.seeds[1].translation(k2))
            except Uncarried as e:
                self.why[str(e)] += 1
                continue
            new = f'{k2}-{DEF if deps is None else sl.answers_suffix(sl.listed_answers(deps))}_b'
            if deps is not None:
                self._deps[new] = (k2, deps)
            out.add((new, k1, k2))
        return out

    def switch1_state(self, name):
        """A Switch 1 variant's bind state: its A row's answers, or (a variant the Switch 1 seed makes for its shadow
        maps, named after its depth slots only) its translation's deps."""
        suffix = name[65:-2]
        if suffix in self.answers:
            return json.loads(self.answers[suffix])
        t = self.seeds[0].read(name)
        if t is None:
            raise Uncarried('a bind state the Switch 1 list does not keep')
        return t['deps']

    def vertex_moves(self, k1):
        """{(NS2 key, moves or None)} for a Switch 1 vertex shader at each of its positions, and the locations it names."""
        out, named = set(), set()
        for p in self.s1.at.get(k1, ()):
            if not p.endswith('|0'):
                continue
            r1, r2 = self.s1.inputs.get(p), self.ns2.inputs.get(p)
            named |= {v for v in (r1 or {}).values() if v >= 0}
            if p not in self.ns2.positions:
                continue
            moves = None if r1 is None or r2 is None else tuple(sorted(
                (r1[n], r2[n]) for n in r1 if n in r2 and r1[n] >= 0 and r2[n] >= 0))
            out.add((self.ns2.positions[p], moves))
        return out, named

    def program_pairs(self, vs1, fs1):
        """Whether a BNSH program of the Switch 1 game binds these two shaders together (slots 0 and 4 of one program),
        and {(NS2 vertex key, NS2 fragment key)} of the NS2 programs at those positions. A program is bound whole, so a
        pair one program holds is carried to that program's NS2 pair only, never to another program's counterpart of
        either shader; agl's BAHS entries (one stage each, made into programs at run time) are bound by no program."""
        bound, pairs = False, set()
        for p in self.s1.at.get(vs1, ()):
            base, _, slot = p.rpartition('|')
            if slot != '0' or self.s1.positions.get(base + '|4') != fs1:
                continue
            bound = True
            v2, f2 = self.ns2.positions.get(p), self.ns2.positions.get(base + '|4')
            if v2 and f2:
                pairs.add((v2, f2))
        return bound, pairs

    def arg_map(self, k1, k2):
        """{Switch 1 argument id: NS2 argument id} of a shader's textures and samplers, by texture slot rank."""
        s1, ns2 = self.seeds[0].translation(k1), self.seeds[1].translation(k2)
        if s1 is None or ns2 is None:
            raise Uncarried('a default translation missing')
        if len(s1.slots) != len(ns2.slots) or s1.kinds != ns2.kinds:
            raise Uncarried('texture slots differ')
        to2 = dict(zip(s1.slots, ns2.slots))
        return {a: ns2.args[(kind, to2[slot])] for (kind, slot), a in s1.args.items()
                if slot in to2 and (kind, to2[slot]) in ns2.args}

    def args(self, text, k1, k2):
        return text if text == '-' else move_args(text, self.arg_map(k1, k2))

    def carry_row(self, row):
        """The NS2 rows for one Switch 1 warm row (shader_list.py warm_row, without flags)."""
        if row[0] in ('S', 'C'):
            return {(row[0], name, *row[2:]) for name, _, _ in self.names(row[1])}
        vs, fs, state = split_key(row[1])
        moves, named = self.vertex_moves(vs[:64])
        bound, together = self.program_pairs(vs[:64], fs[:64]) if fs else (False, set())
        if bound and not together:
            self.why['a program without its NS2 counterpart'] += 1
            return set()
        out = set()
        for k2, m in sorted(moves, key=str):
            try:
                st = state if m is None else move_attributes(state, dict(m), named)
            except Uncarried as e:
                self.why[str(e)] += 1
                continue
            for vname, vk1, vk2 in self.names(vs):
                for fname, fk1, fk2 in (self.names(fs) if vk2 == k2 else ()):
                    if bound and (vk2, fk2) not in together:
                        continue
                    key = sl.pipeline_key((vname.encode().ljust(NAME, b'\0') + fname.encode().ljust(NAME, b'\0') + st).hex())
                    try:
                        if row[0] == 'R':
                            out.add(('R', key))
                        elif row[0] == 'T':
                            out.add(('T', key, self.args(row[2], fk1, fk2)))
                        else:
                            out.add(('B', key, self.args(row[2], vk1, vk2), self.args(row[3], fk1, fk2)))
                    except Uncarried as e:
                        self.why[str(e)] += 1
        return out

    def rows(self, warm):
        """The NS2 rows ({row: flags}) for Switch 1 warm rows ({row: flags}); v_rows: the bind states they name."""
        out = {}
        for row, flags in warm.items():
            for new in self.carry_row(row):
                out[new] = ''.join(f for f in 'tm' if f in out.get(new, '') + flags)
        self.v_rows = {self._deps[n] for row in out for n in sl.row_variants(row) if n in self._deps}
        return out


def write_list(path, rows, variants):
    """Add rows ({row: flags}) and the bind states they name ({(key, deps)}) to the NS2 Edition's list, keeping its
    header: shader_list.py save writes Tears of the Kingdom's, without the list's key rule."""
    path = Path(path)
    if not path.is_file() or corpus.list_key_rule(path) != corpus.KEY_RULE:
        raise SystemExit(f'{path}: not a list of shader key rule {corpus.KEY_RULE}')
    old = path.read_text().splitlines(keepends=True)
    header = ''.join(old[:next((i for i, line in enumerate(old) if not line.startswith('#')), len(old))])
    lst = sl.ShaderList.load(path)
    for key, deps in sorted(variants):
        lst.add_variant(key, deps)
    for row, flags in rows.items():
        lst.add_warm(row, flags)
    lst.save(path)
    body = [line for line in path.read_text().splitlines(keepends=True) if not line.startswith('#')]
    path.write_text(header + ''.join(body))


def depth_compute_rows(seed_folder):
    """The Switch 1 seed's compute variants other than the default ({('C', "<variant>_b"): 'm'}): those it makes for a
    shader's shadow maps, which the NS2 seed makes only for a bind state its list names (prepare_ns2_seed.py lists a
    compute pipeline for every compute variant it makes)."""
    out = {}
    for line in (Path(seed_folder) / 'pso_manifest.tsv').read_text().splitlines():
        row = sl.warm_row(line.split('\t'))
        if row and row[0] == 'C' and row[1][65:-2] != DEF:
            out[row] = 'm'
    return out


def side(work, version, stage_key, agl_key, romfs='romfs', folders=None, modules=True):
    tree = Path(work) / 'totk'
    romfs, elf = tree / f'extracted/{version}' / romfs, tree / f'extracted/{version}/elf'
    if not romfs.is_dir() or modules and not elf.is_dir():
        raise SystemExit(f'{work}: no extracted/{version} ({romfs.name}{", elf" if modules else ""}) in its totk folder')
    positions, inputs = scan(romfs, sorted(elf.glob('*.elf')) if modules else [], stage_key, agl_key, folders)
    print(f'{version}: {len(positions)} program stages, {len(set(positions.values()))} shaders', flush=True)
    return Side(positions, inputs), Seed(tree / f'build/shader-seed/{version}')


def check(carried, played_path):
    """How many of a played run's rows of each kind the carried rows hold."""
    played = [r for r in (sl.warm_row(line.split('\t')) for line in Path(played_path).read_text().splitlines()) if r]
    for kind in 'RTBCS':
        mine = [r for r in played if r[0] == kind]
        print(f'  {kind}: played {len(mine)}, carried exactly {sum(r in carried for r in mine)}')


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split('\n\n')[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--game', choices=sorted(GAMES), default='totk')
    p.add_argument('--switch1', type=Path, required=True, help="the Switch 1 build's work folder (its totk/extracted/<version>)")
    p.add_argument('--ns2', type=Path, required=True, help="the NS2 Edition build's work folder (its totk/extracted/<version>)")
    p.add_argument('--switch1-list', type=Path, help="default: the Switch 1 game's")
    p.add_argument('--list', type=Path, help="default: the NS2 Edition's")
    p.add_argument('--check', type=Path, help="a played run's contribution file: how many of its rows are carried")
    p.add_argument('--apply', action='store_true', help='write the carried rows into --list')
    a = p.parse_args(argv)
    game = GAMES[a.game]
    target = a.list or REPO / game.ns2_list
    s1, s1_seed = side(a.switch1, game.switch1, functools.partial(switch1_stage_key, game=game.key),
                       functools.partial(switch1_agl_key, game=game.key), folders=game.switch1_folders, modules=game.modules)
    ns2, ns2_seed = side(a.ns2, game.ns2, ns2_stage_key, ns2_agl_key, game.ns2_romfs, modules=game.modules)
    old = sl.ShaderList.load(a.switch1_list or REPO / game.switch1_list)
    carrier = Carrier(s1, ns2, s1_seed, ns2_seed, old.answers)
    warm = dict(old.warm)
    for row, flags in depth_compute_rows(s1_seed.folder).items():
        warm[row] = ''.join(f for f in 'tm' if f in warm.get(row, '') + flags)
    rows = carrier.rows(warm)
    counts = collections.Counter(r[0] for r in rows)
    print(f'carried: {dict(sorted(counts.items()))}, {len(carrier.v_rows)} bind states; left out: {dict(carrier.why)}')
    if a.check:
        check(rows, a.check)
    if a.apply:
        write_list(target, rows, carrier.v_rows)
        print(f'wrote {target}')


if __name__ == '__main__':
    main()
