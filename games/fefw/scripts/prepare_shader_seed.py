#!/usr/bin/env python3
"""Prepare game shaders from the selected, verified local RomFS, without a played cache.

Every shader in the RomFS is found (Shader/ packages, SDK and boot packages, and the ones effects and UI layouts carry).
The startup shaders (Shader/, SDK, boot) are translated for the default bind state; then every bind state the shared
shader list (assets/shader_list.tsv, docs/shader-list.md) names for a shader of this game is translated too, so an
iPhone or iPad, which cannot translate while playing, carries what players have met. The output contains game-derived
data and belongs in the work folder, never in the repo.

Breath of the Wild (game='botw', games/botw/scripts/prepare_shader_seed.py): the same, with its own list and container
formats (Yaz0 instead of Zstandard, no dictionaries), its shaders in Pack/ (the boot packages' uking_*.sbfsha and the
engine's .sharcb inside System/*.ssarc), Effect/, Event/ and System/ (botw.md: a scan of every file of 1.6.0 found
them nowhere else), and the control section's own size (0x7d1, at +0x7c8) hashed into the key, as the runtime does.
"""
import argparse
import concurrent.futures
import hashlib
import inspect
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
from shader_list import ShaderList   # noqa: E402

CHAIN = re.search(r'#define DMSH_CHAIN "([^"]+)"\s*/\* game: fefw\b',
                  (Path(__file__).resolve().parents[1] / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()).group(1)
MIN_SHADERS = 12000
ZSTD = b'\x28\xb5\x2f\xfd'
YAZ0 = b'Yaz0'
ANSWERS = dict(tex={}, img={}, attr={}, fout={})
LIST = Path(__file__).resolve().parents[1]/'assets/shader_list.tsv'
# Per game: the RomFS folders that hold shaders (None: every file), the packages whose shaders are translated for the
# default bind state (the startup ones), the fewest startup shaders a seed may have, and whether every shader found is
# translated for the default bind state too (all_default; docs/shader-variants.md: since the translator takes texture
# kinds from the instructions and vertex input types from their use, the default state serves almost every draw).
GAMES = {
    'totk': dict(folders=None, min_shaders=MIN_SHADERS, list=LIST, all_default=True),
    'botw': dict(folders=('Pack/', 'Effect/', 'Event/', 'System/'), min_shaders=2000,
                 list=Path(__file__).resolve().parents[2]/'botw/assets/shader_list.tsv', all_default=True),
}
DEFAULTS = dict(tex='2d', img={})   # no vertex inputs or colour outputs: the pipeline gives each its bound format's type (nvn_mtl.m vs_vin, fn_retype_outputs)


def suffix(answers):
    return hashlib.sha256(json.dumps(answers, sort_keys=True, separators=(',', ':')).encode()).hexdigest()[:12]


SUFFIX = suffix(ANSWERS)


def deps_match(deps, answers):
    """Whether a variant translated with deps serves these answers: fefw_shader_rt.m deps_match, which the runtime picks
    variants with. "*": any texture kind. "*2d": a queried slot the translator proved gives the same MSL for a 2D
    texture and a 2D array. A depth format never changes the MSL (a list row may still say so: "..._depth"). Vertex input and
    colour output types are not compared: the pipeline redeclares them with their bound formats' types (nvn_mtl.m vs_vin,
    fn_retype_outputs)."""
    for kind, default in DEFAULTS.items():
        have = answers.get(kind, {})
        for slot, want in deps.get(kind, {}).items():
            got = have.get(slot, default)
            if kind == 'tex' and isinstance(got, str):
                got = got.removesuffix('_depth')
            if want in ('*', '*_depth'):
                if not isinstance(got, str):
                    return False
            elif want == '*2d':
                if got not in ('2d', '2darray'):
                    return False
            elif got != want:
                return False
    return True


def answers_for(deps):
    """The bind state to translate a listed row with: its deps, a "*" slot answered as the plain 2D texture it stands for."""
    answers = {**ANSWERS, **deps}
    answers['tex'] = {slot: {'*': '2d', '*2d': '2d', '*_depth': '2d_depth'}.get(kind, kind) for slot, kind in answers['tex'].items()}
    return answers


def code_digest(path):
    """SHA-256 of a program's code, the same whatever signed it: a thin 64-bit Mach-O up to its code signature, with the
    three sizes the signature sets zeroed (__LINKEDIT's vmsize and filesize, LC_CODE_SIGNATURE's datasize); anything
    else hashed whole. MNG Launcher ships the translator signed with a Developer ID whose signature carries a time stamp,
    so every release is another file of the same code; named by the whole file, a Launcher build and a command-line
    build of one work folder emptied each other's translation cache, and every code update did it for players
    (2026-11-18). The same as games/oot/scripts/prepare_ns2_seed.py code_sha256 and fefw_rt_translator.h totk_code_sha256."""
    data = bytearray(Path(path).read_bytes())
    whole = hashlib.sha256(bytes(data)).hexdigest()
    if len(data) < 32 or struct.unpack_from('<I', data, 0)[0] != 0xfeedfacf:
        return whole
    ncmds, sizeofcmds = struct.unpack_from('<II', data, 16)
    at, end, sig = 32, 32 + sizeofcmds, None
    for _ in range(ncmds):
        if at + 8 > end:
            return whole
        cmd, size = struct.unpack_from('<II', data, at)
        if size < 8 or at + size > end:
            return whole
        if cmd == 0x19 and data[at + 8:at + 24].rstrip(b'\0') == b'__LINKEDIT':   # LC_SEGMENT_64
            struct.pack_into('<Q', data, at + 32, 0)   # vmsize
            struct.pack_into('<Q', data, at + 48, 0)   # filesize
        elif cmd == 0x1d:   # LC_CODE_SIGNATURE
            sig = struct.unpack_from('<I', data, at + 8)[0]
            struct.pack_into('<I', data, at + 12, 0)   # datasize
        at += size
    if sig is None or sig > len(data):
        return whole
    return hashlib.sha256(bytes(data[:sig])).hexdigest()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def shader_key_scope(keys, version, source_romfs_sha256, *, chain=CHAIN):
    """The raw shader keys belonging to this game, including shaders not translated into the seed.

    This is deliberately independent of the startup/bind-state translation plan. A valid shader may fail translation,
    or only be needed when entering a later area; it still belongs to this game and may have usable cached variants.
    It can also be used to publish metadata from a previously saved, verified inventory without translating it again.
    """
    if chain != CHAIN:
        raise ValueError('shader key scope translation chain mismatch')
    if not isinstance(version, str) or not version or version != version.strip():
        raise ValueError('invalid shader key scope game version')
    if not isinstance(source_romfs_sha256, str) or not re.fullmatch('[0-9a-f]{64}', source_romfs_sha256):
        raise ValueError('invalid shader key scope RomFS hash')
    if isinstance(keys, (str, bytes)):
        raise ValueError('shader key scope requires a collection of raw shader hashes')
    values = set()
    for key in keys:
        if not isinstance(key, str) or not re.fullmatch('[0-9a-f]{64}', key):
            raise ValueError('invalid raw shader key')
        values.add(key)
    if not values:
        raise ValueError('empty shader key scope')
    return dict(schema=1, chain=chain, version=version, source_romfs_sha256=source_romfs_sha256, keys=sorted(values))


def file_identity(path):
    """What changes whenever a file's bytes may have: device, inode, size, modification and change time (writing moves
    both times; resetting the modification time still moves the change time)."""
    s = os.stat(path)
    return [s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns]


# <output>.verified.json: each seed file's identity and the SHA-256 it had when it was last checked. A whole-seed reuse
# hashed all 65,436 files again (30 s), and build_app.py did the same twice more (2026-10-21); a file whose identity is
# the recorded one keeps its digest. build_app.py reads the same record (seed_digests).
def verified_digests(output):
    """name -> SHA-256 for the files of output whose identity is the one recorded with it."""
    try:
        record = json.loads(output.with_name(output.name+'.verified.json').read_text())
        if record.get('schema') != 1:
            return {}
        known = {}
        for name, entry in record['files'].items():
            try:
                if Path(name).name == name and entry[:-1] == file_identity(output/name):
                    known[name] = entry[-1]
            except OSError:
                pass
        return known
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def record_verified(output, files):
    """Record the identity of output's files with the digests they were just checked or written with."""
    record = dict(schema=1, files={name: file_identity(output/name)+[sha] for name, sha in sorted(files.items())})
    path = output.with_name(output.name+'.verified.json')
    path.with_name(path.name+'.tmp').write_text(json.dumps(record, separators=(',', ':')))
    path.with_name(path.name+'.tmp').replace(path)


def reusable_seed(output, identity, min_shaders=MIN_SHADERS, translator_file=None):
    """Return a verified seed manifest, or None when it must be prepared again; the reason is printed (2026-11-11: a
    whole seed prepared again said nothing about why). A seed from before 2026-11-18 names its translator by the whole
    file (translator_sha256): that of translator_file, the same program, is this translator."""
    def again(why):
        print(f'the startup seed is prepared again: {why}', flush=True)
        return None
    marker = output/'seed-manifest.json'
    if not marker.is_file():
        return again('there is none in this work folder')
    try:
        old = json.loads(marker.read_text())
        files = old.get('files', {})
        # Older seeds lack the complete raw-key inventory. Their successful translation rows are not a substitute.
        if not isinstance(files, dict) or 'shader-keys.json' not in files:
            return again('the seed there is of an older format')
        changed = sorted(k for k, v in identity.items() if old.get(k) != v)
        if changed == ['translator_code_sha256'] and 'translator_code_sha256' not in old and translator_file and \
                old.get('translator_sha256') == translator_file:
            changed = []   # named by this very file before 2026-11-18
        if changed:
            return again('it was made with another ' + ', '.join(changed))
        if old.get('shaders', 0) < min_shaders:
            return again(f'it holds {old.get("shaders", 0)} shaders, fewer than {min_shaders}')
        known = verified_digests(output)
        if not all((output/name).is_file() and (known.get(name) or digest((output/name).read_bytes())) == sha
                   for name, sha in files.items()):
            return again('a file of it is missing or changed')
        record_verified(output, files)
        scope = json.loads((output/'shader-keys.json').read_text())
        if scope.get('schema') != 1 or scope.get('version') != identity['version'] or \
                scope.get('source_romfs_sha256') != identity['source_romfs_sha256']:
            return again('its shader key list is of another version or game data')
        if shader_key_scope(scope['keys'], scope['version'], scope['source_romfs_sha256'], chain=scope.get('chain')) != scope:
            return again('its shader key list does not match its keys')
        return old
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as e:
        return again(f'its manifest cannot be read ({type(e).__name__})')


# Two caches beside the seed folder (<output>.inventory, <output>.translations), so a packaging whose shared list grew
# scans nothing and translates only the new bind states. The list changes almost daily, and the whole-seed reuse above
# then read the RomFS again (49 s) and translated all 35,275 jobs again (95 s) for 447 new rows (2026-10-21).
INVENTORY_SCHEMA = 1
TRANSLATIONS_SCHEMA = 1


def translation_request(variant, stage, control, code, answers, code_path):
    """What the translator is asked for a job (the guest code written to code_path). A cached translation depends on this
    function's source and early_fragment_tests's (TranslationCache identity), not on the rest of this script: the variant
    name already names the shader's control and code and the bind state, and a change elsewhere here re-translated all
    31,000 jobs (5 min)."""
    c1, length = struct.unpack_from('<II', control, 0x700)
    code_path.write_bytes(code[0 if stage == 'cs' else 0x30:length])
    request = dict(variant=variant, stage=stage, code=str(code_path.resolve()), c1=code[c1:length].hex(),
                   depth_minus_w=True, **answers)
    if stage == 'cs':
        request['local'] = list(struct.unpack_from('<III', control, 0x748))
        if big_shared(control):   # compute_shared.h: the kernel's shared memory above the translator's 4 KiB default
            request['shared'] = big_shared(control)
    if early_fragment_tests(stage, control):
        request['early_fragment_tests'] = True
    return request


def big_shared(control):
    """A compute kernel's shared memory bytes (control+0x754, rounded up to 16) when above the translator's 4 KiB default,
    else 0: the rule of shared/third_party/d2r_gfx/gfx/nvn/compute_shared.h (totk_rt_compute_shared_request)."""
    raw = struct.unpack_from('<I', control, 0x754)[0]
    shared = (raw + 15) // 16 * 16
    return shared if raw <= 32768 and shared > 4096 else 0


def translation_input(stage, control, code):
    """Everything a translation reads of a shader, as one digest: the stage, the code the translator is given, where its
    constants (c1) start, a compute shader's group size and a fragment shader's early fragment tests (translation_request;
    fefw_shader_rt.m variant_request reads the same). Shaders that differ only in other control bytes translate to the
    same files: 3,416 of Tears of the Kingdom 1.4.3's 28,771, nearly all effects, differ only at +0x7d0..+0x7df."""
    c1, length = struct.unpack_from('<II', control, 0x700)
    return digest(stage.encode() + struct.pack('<II', c1, length) + code[min(c1, 0 if stage == 'cs' else 0x30):length] +
                  (control[0x748:0x754] if stage == 'cs' else b'') + (b'E' if early_fragment_tests(stage, control) else b'') +
                  (struct.pack('<I', big_shared(control)) if stage == 'cs' and big_shared(control) else b''))   # only such kernels' digests change


def translations_folder(beside, identity):
    """Where the translations live: beside the seed (<output>.translations), or with TOTK_TRANSLATION_CACHE set, in a
    folder there named after the identity, which packagings of other work folders (an APFS clone, another session's)
    share. The shared folder must be on the seed's volume (its files are hard links). The three most recently used
    identities are kept there."""
    shared = os.environ.get('TOTK_TRANSLATION_CACHE')
    if not shared:
        return beside, False
    root = Path(shared)
    folder = root/digest(json.dumps(identity, sort_keys=True).encode())[:16]
    folder.mkdir(parents=True, exist_ok=True)
    os.utime(folder)
    for old in sorted((p for p in root.iterdir() if p.is_dir()), key=lambda p: p.stat().st_mtime, reverse=True)[3:]:
        shutil.rmtree(old, ignore_errors=True)
    return folder, True


def cached_inventory(romfs, modules, game, folder, identity):
    """inventory(), kept in <folder>: inventory.json names the identity it was read with (the RomFS, the game modules,
    INVENTORY_SHA256), each shader's stage, source and the offsets of its control and code in shaders.bin, and the SHA-256
    of shaders.bin. Any difference reads the RomFS again."""
    try:
        saved = json.loads((folder/'inventory.json').read_text())
        if saved.get('identity') == identity:
            blob = (folder/'shaders.bin').read_bytes()
            if digest(blob) == saved['shaders_sha256']:
                shaders = {key: (stage, blob[c:c+cn], blob[d:d+dn], source)
                           for key, (stage, source, c, cn, d, dn) in saved['shaders'].items()}
                print(f'reusing the shader inventory of this RomFS ({len(shaders)} shaders)', flush=True)
                return None, shaders, set(saved['startup']), saved['archives']
    except (OSError, ValueError, KeyError, TypeError):
        pass
    index, shaders, startup, archives = inventory(romfs, modules, game)
    parts, table, at = [], {}, 0
    for key, (stage, control, code, source) in sorted(shaders.items()):
        table[key] = [stage, source, at, len(control), at+len(control), len(code)]
        parts += [bytes(control), bytes(code)]
        at += len(control)+len(code)
    blob = b''.join(parts)
    staging = folder.with_name(folder.name+'.partial')
    shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True)
    (staging/'shaders.bin').write_bytes(blob)
    (staging/'inventory.json').write_text(json.dumps(dict(identity=identity, shaders_sha256=digest(blob), shaders=table,
                                                          startup=sorted(startup), archives=archives), separators=(',', ':')))
    shutil.rmtree(folder, ignore_errors=True)
    staging.rename(folder)
    return index, shaders, startup, archives


class TranslationCache:
    """Each translation job's result by variant name (<key>-<suffix of its bind state>) in <folder>: <variant>_b.metal and
    _b.json as the service wrote them (hard links to the seed's own files, which nothing writes again), or
    <variant>.failed with the service's error. cache.json names what a result depends on besides the job (the chain, the
    translator, SPIRV-Cross, this script, which builds the requests); a different identity empties the folder. Entries
    that no job of the last preparation asked for are removed after it. digests.json keeps the SHA-256 of each file, so
    the seed manifest does not read tens of thousands of unchanged files again."""

    def __init__(self, folder, identity, shared=False, legacy=None):
        self.folder, self.shared = folder, shared   # shared (translations_folder): other work folders' entries stay
        try:
            old = json.loads((folder/'cache.json').read_text())
        except FileNotFoundError:
            old = None
        except (OSError, ValueError):
            old = {}
        same = old == identity
        if not same and legacy and old == legacy:   # named by the same translator's whole file before 2026-11-18: kept
            (folder/'cache.json').write_text(json.dumps(identity))
            print('translation cache: kept, its translator named by its code now (the same program)', flush=True)
            same = True
        if not same:   # said in the log, so a full translation is never left unexplained (2026-11-11)
            print('translation cache: ' + ('none in this work folder yet' if old is None else
                  'emptied, it was made with another ' + ', '.join(sorted(k for k in set(old) | set(identity)
                                                                          if old.get(k) != identity.get(k)))
                  if isinstance(old, dict) and old else 'emptied, its cache.json cannot be read'), flush=True)
            shutil.rmtree(folder, ignore_errors=True)
            folder.mkdir(parents=True)
            (folder/'cache.json').write_text(json.dumps(identity))
        try:
            self.digests = json.loads((folder/'digests.json').read_text()) if same else {}
        except (OSError, ValueError):
            self.digests = {}

    def take(self, variant, staging):
        """The service's reply for a job translated before (its files linked into staging), or None. A staging file that
        is already the cached one (the previous seed's, kept by prepare) is left as it is."""
        failed = self.folder/(variant+'.failed')
        if failed.is_file():
            return dict(ok=False, error=json.loads(failed.read_text()).get('error'))
        files = [variant+'_b.metal', variant+'_b.json']
        try:
            stats = [os.stat(self.folder/name) for name in files]
        except FileNotFoundError:
            return None
        if any(st.st_size == 0 for st in stats):
            # A translation cut short (2026-10-30: an empty MSL from 10-26 in the shared cache ended the game's warm-up):
            # not a cached reply, translated again.
            for name in files:
                (self.folder/name).unlink(missing_ok=True)
            return None
        cached = [st.st_ino for st in stats]
        for name, inode in zip(files, cached):
            try:
                if os.stat(staging/name).st_ino == inode:
                    continue
                (staging/name).unlink()
            except FileNotFoundError:
                pass
            os.link(self.folder/name, staging/name)
        return dict(ok=True)

    def put(self, variant, reply, staging):
        if not reply.get('ok'):
            (self.folder/(variant+'.failed')).write_text(json.dumps(dict(error=reply.get('error'))))
            return
        if any(not (staging/name).is_file() or (staging/name).stat().st_size == 0 for name in (variant+'_b.metal', variant+'_b.json')):
            return   # an empty reply is not kept: the next packaging translates it again
        for name in (variant+'_b.metal', variant+'_b.json'):
            (self.folder/name).unlink(missing_ok=True)
            try:
                os.link(staging/name, self.folder/name)
            except FileExistsError:   # another packaging sharing the folder put the same translation
                pass
            self.digests[name] = digest((staging/name).read_bytes())

    def digest(self, name, path):
        """The SHA-256 of a cached file that path is a link to (take / put made it one)."""
        if name not in self.digests:
            self.digests[name] = digest(path.read_bytes())
        return self.digests[name]

    def prune(self, variants):
        for p in ([] if self.shared else self.folder.iterdir()):
            for end in ('_b.metal', '_b.json', '.failed'):
                if p.name.endswith(end) and p.name[:-len(end)] not in variants:
                    p.unlink()
                    self.digests.pop(p.name, None)
        (self.folder/'digests.json').write_text(json.dumps(self.digests, separators=(',', ':')))


def checked(data, offset, size):
    if offset < 0 or size < 0 or offset + size > len(data):
        raise ValueError('shader container range outside file')
    return data[offset:offset+size]


def control_key_len(control):
    """How many bytes of a control section the runtime hashes into the shader key (nvn_mtl.m prog_get ctl_key_len): the
    section's own size, the word at +0x20 (0x880 in Tears of the Kingdom's archives and agl packages; 0x7d1 and 0x848 in
    Breath of the Wild, where the game keeps each section in its own allocation and what follows it is not the
    shader's), never more than 0x880."""
    size = struct.unpack_from('<I', control, 0x20)[0] if len(control) >= 0x24 else 0
    return size if 0x7cc <= size < 0x880 else 0x880


def early_fragment_tests(stage, control):
    """Whether a fragment shader asks for early fragment tests: control byte +0x718 of the 0x880-byte sections, which the
    NVN driver reads as a fragment flag (the Switch then tests depth before the shader runs; the translator declares
    [[early_fragment_tests]]). Breath of the Wild's shorter sections (control_key_len below 0x880) are not read. Same
    rule as fefw_shader_rt.m variant_request."""
    return stage == 'ps' and control_key_len(control) == 0x880 and len(control) > 0x718 and bool(control[0x718] & 1)


def bound_control(control, game='totk', embedded=True):
    """The control section as the game hands it to NVN. Breath of the Wild rewrites the 0x848-byte sections of the agl
    programs it loads from embedded BNSH files before binding: a flag at +0x14, the size copies at +0x6f0 and +0x7c8,
    three words at +0x788..+0x794 and the 24 bytes at +0x7d0 (995 of 997 shaders of a recorded session, the other two
    a code shared with another shader); the agl packages' own records (embedded=False) are bound as they are (158 of
    160; botw.md). The key must hash what NVN sees."""
    if game != 'botw' or not embedded or len(control) != 0x848:
        return control
    c = bytearray(control)
    c[0x14:0x16] = bytes(2); c[0x6f0:0x6f4] = bytes(4); c[0x7c8:0x7cc] = bytes(4); c[0x7d0:0x7e8] = bytes(0x18)
    c[0x788] = 0; c[0x790] = 0x1c; c[0x794] = 0
    return bytes(c)


def yaz0(data):
    """Yaz0 (Breath of the Wild's compression): a code byte, then 8 items, a literal byte or a back reference of
    (distance, length)."""
    if data[:4] != YAZ0:
        raise ValueError('expected Yaz0')
    size = struct.unpack_from('>I', data, 4)[0]
    if size > 512 << 20:
        raise ValueError('unbounded Yaz0 file')
    out, o, i, n = bytearray(size), 0, 16, len(data)
    try:
        while o < size:
            code = data[i]; i += 1
            for bit in (0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1):
                if o >= size:
                    break
                if code & bit:
                    out[o] = data[i]; o += 1; i += 1
                    continue
                first = data[i]; dist = ((first & 0xF) << 8 | data[i+1]) + 1; length = first >> 4; i += 2
                if length:
                    length += 2
                else:
                    length = data[i] + 0x12; i += 1
                length = min(length, size - o)
                src = o - dist
                if src < 0:
                    raise ValueError('Yaz0 back reference before the start')
                if dist >= length:
                    out[o:o+length] = out[src:src+length]
                else:
                    for k in range(length):
                        out[o+k] = out[src+k]
                o += length
    except IndexError:
        raise ValueError('truncated Yaz0 file') from None
    return bytes(out)


def sarc(data):
    if data[:4] != b'SARC':
        raise ValueError('expected SARC')
    endian = '<' if data[6:8] == b'\xff\xfe' else '>'
    header, size, start = struct.unpack_from(endian+'HxxII', data, 4)
    if size != len(data) or header < 20 or checked(data, header, 4) != b'SFAT':
        raise ValueError('invalid SARC header')
    count = struct.unpack_from(endian+'H', data, header+6)[0]
    names = header+12+count*16
    if checked(data, names, 4) != b'SFNT':
        raise ValueError('invalid SARC string table')
    names += 8
    result = {}
    for i in range(count):
        _, attribute, lo, hi = struct.unpack_from(endian+'4I', checked(data, header+12+i*16, 16))
        off = names+(attribute & 0xffffff)*4
        if attribute >> 24 != 1 or not names <= off < start or hi < lo or start+lo < start:
            raise ValueError('invalid SARC member')
        name = data[off:data.index(0, off, start)].decode('utf-8')
        if name.startswith('/'):   # Breath of the Wild's gamedata.ssarc names its members "/<name>.bgdata"
            name = name[1:]
        if name.startswith('/') or '\\' in name or any(p in ('', '.', '..') for p in name.split('/')) or name in result:
            raise ValueError('unsafe or duplicate SARC name')
        result[name] = checked(data, start+lo, hi-lo)
    return result


def bnsh_shaders(data, game='totk'):
    """BNSH absolute offsets are relative to each embedded BNSH, not BFSHA."""
    if data[:4] != b'BNSH' or checked(data, 12, 2) != b'\xff\xfe' or checked(data, 96, 4) != b'grsc':
        raise ValueError('unsupported BNSH header')
    size = struct.unpack_from('<I', data, 28)[0]
    data = checked(data, 0, size)
    count, variations = struct.unpack_from('<IQ', data, 124)
    checked(data, variations, count*64)
    for i in range(count):
        program = struct.unpack_from('<Q', data, variations+i*64+16)[0]
        checked(data, program, 56)
        for stage, relative in [('vs', 8), ('ps', 40), ('cs', 48)]:
            offset = struct.unpack_from('<Q', data, program+relative)[0]
            if not offset:
                continue
            control_off, code_off, code_size, control_size = struct.unpack_from('<QQII', checked(data, offset+8, 24))
            control = checked(data, control_off, control_size)
            code = checked(data, code_off, code_size)
            if len(control) < 0x7cc:
                # The SDK utility BNSH uses an older, shorter control layout.
                # Do not invent bytes to make it look like the game's NVN ABI.
                continue
            key_len = control_key_len(control)   # 0x880 (some sections are 0x88c), Breath of the Wild's 0x7d1
            if len(control) < key_len:
                continue
            control = bound_control(control[:key_len], game)   # what NVN and the runtime's key read
            c1, length = struct.unpack_from('<II', control, 0x700)
            actual = struct.unpack_from('<I', control, 0x714)[0]
            if actual != {'vs': 0, 'ps': 1, 'cs': 5}[stage] or not 0 <= c1 <= length <= len(code) or not length:
                raise ValueError('invalid NVN shader bounds or stage')
            code = code[:length]
            yield digest(control+code), stage, control, code


def sharcb_shaders(data, game='totk'):
    """agl shader packages (.sharcb, magic BAHS): the records between the header's start and the code pool are
    <u64 code offset in the pool, u32 control size (0x880 or 0x88c; 0x7d1 in Breath of the Wild), i32 offset of the
    control from the record>; a record may reuse an earlier record's control. Control (the bytes control_key_len names)
    and code hash to the runtime's key."""
    if len(data) < 32 or data[:4] != b'BAHS':
        raise ValueError('expected an agl shader package')
    start, pool_size, pool = struct.unpack_from('<3I', data, 20)
    if not 32 <= start <= pool or pool + pool_size > len(data):
        raise ValueError('agl shader package layout outside the file')
    seen = set()
    for size in (b'\x80\x08\x00\x00', b'\x8c\x08\x00\x00', b'\xd1\x07\x00\x00', b'\x48\x08\x00\x00'):   # 0x880 / 0x88c; Breath of the Wild's 0x7d1 / 0x848
        at = start
        while (at := data.find(size, at, pool)) >= 0:
            record, at = at - 8, at + 4
            if record < start or record % 4:
                continue
            code_off = struct.unpack_from('<Q', data, record)[0]
            control_at = record + struct.unpack_from('<i', data, record+12)[0]
            key_len = control_key_len(data[control_at:control_at+0x880]) if control_at >= start else 0
            if not key_len or not start <= control_at <= pool - key_len or code_off >= pool_size:
                continue
            control = bound_control(data[control_at:control_at+key_len], game, embedded=False)
            c1, length = struct.unpack_from('<II', control, 0x700)
            stage = {0: 'vs', 1: 'ps', 5: 'cs'}.get(struct.unpack_from('<I', control, 0x714)[0])
            if not stage or not 0 < length <= pool_size - code_off or c1 > length:
                continue
            code = data[pool+code_off:pool+code_off+length]
            key = digest(control+code)
            if key not in seen:
                seen.add(key)
                yield key, stage, control, code


def startup_package(name, game='totk'):
    """The packages the startup shaders come from; effects and UI layouts carry more. Breath of the Wild: the boot and
    title packages (the materials, terrain, trees, grass and the engine's own shaders) and the System/ ones."""
    if game == 'botw':
        return name in ('Pack/Bootup.pack', 'Pack/Bootup_Graphics.pack', 'Pack/TitleBG.pack') or name.startswith('System/')
    return (name == 'Lib/NintendoSDK/TextureShader.bnsh' or name == 'Pack/Bootup.Nin_NX_NVN.pack.zs' or
            name.startswith('Shader/') and name.endswith('.zs'))


def decoder(romfs, read, game='totk'):
    """decode(raw) -> the file's content: Zstandard with the game's dictionaries (Tears of the Kingdom), Yaz0 (Breath of
    the Wild); other data unchanged."""
    if game == 'botw':
        return lambda raw: yaz0(raw) if raw[:4] == YAZ0 else raw
    import compression.zstd as zstd
    dictionaries = {}
    for raw in sarc(zstd.decompress(read('Pack/ZsDic.pack.zs'))).values():
        d = zstd.ZstdDict(raw)
        dictionaries[d.dict_id] = d
    def decode(raw):
        if raw[:4] != ZSTD:
            return raw
        info = zstd.get_frame_info(raw)
        if info.decompressed_size is None or info.decompressed_size > 512 << 20:
            raise ValueError('unbounded shader package')
        return zstd.decompress(raw, zstd_dict=dictionaries[info.dictionary_id] if info.dictionary_id else None)
    return decode


def inventory(romfs, modules=None, game='totk'):
    """Every shader in the RomFS and the game modules -> (stage, control, code, source path), the keys translated for
    the default bind state (startup packages, agl packages, the modules), the archives. modules: rewritten/<version>."""
    index = json.loads((romfs/'index.json').read_text())
    if index.get('status') != 'pass':
        raise ValueError('RomFS has not passed integrity verification')
    entries = {r['path']: r for r in index['files']}
    folders = GAMES[game]['folders']
    shaders, startup, archives = {}, set(), []
    with (romfs/'romfs.bin').open('rb') as stream:
        def read(name):
            row = entries[name]
            stream.seek(row['offset'])
            raw = stream.read(row['size'])
            if len(raw) != row['size']:
                raise ValueError('short RomFS shader read')
            return raw
        decode = decoder(romfs, read, game)
        def visit(name, data, keys, depth=0):
            if data[:4] == b'BAHS':   # agl: the engine's own shaders (title screen, post effects, lighting)
                for key, stage, control, code in sharcb_shaders(data, game):
                    shaders.setdefault(key, (stage, control, code, name))
                    keys.add(key); startup.add(key)
                # Breath of the Wild's agl packages keep most of their programs as embedded BNSH files: found below.
            if data[:4] == b'SARC':
                if depth > 4:
                    return
                for member, raw in sarc(data).items():
                    visit(name+'/'+member, decode(raw), keys, depth+1)
                return
            # BFSHA and BNSH files, and effect / layout resources, hold complete, independently addressed BNSH files.
            pos = 0
            while True:
                pos = data.find(b'BNSH\0\0\0\0', pos)
                if pos < 0:
                    break
                size = struct.unpack_from('<I', checked(data, pos+28, 4))[0]
                for key, stage, control, code in bnsh_shaders(checked(data, pos, size), game):
                    shaders.setdefault(key, (stage, control, code, name))
                    keys.add(key)
                pos += max(size, 8)
        for name in sorted(entries):
            if folders and not name.startswith(folders):
                continue
            raw = read(name)
            # Only containers can hold shaders: compressed files, packages and shader archives.
            if raw[:4] not in (ZSTD, YAZ0, b'SARC', b'FSHA', b'BNSH', b'BAHS') and b'BNSH\0\0\0\0' not in raw:
                continue
            data = decode(raw)
            keys = set()
            visit(name, data, keys)
            if startup_package(name, game):
                startup |= keys
            if keys or startup_package(name, game):
                archives.append(dict(path=name, sha256=digest(raw)))
        for module in sorted(Path(modules).glob('*.patched.bin')) if modules else []:
            keys = set()   # the game module embeds a few BNSH files
            visit('module:'+module.name[:-len('.patched.bin')], module.read_bytes(), keys)
            startup |= keys
        print(f'discovered {len(shaders)} unique shaders, {len(startup)} of them translated for the default bind state',
              flush=True)
    if not startup:
        raise ValueError('no startup shaders discovered')
    return index, shaders, startup, archives


# What the shader inventory (cached_inventory: its file format, inventory() and everything inventory() calls here) is
# read with, besides the RomFS and the modules. tests/test_shader_inventory_key.py checks this list against the calls.
INVENTORY_CODE = ('cached_inventory', 'inventory', 'decoder', 'startup_package', 'bnsh_shaders', 'sharcb_shaders',
                  'bound_control', 'control_key_len', 'sarc', 'yaz0', 'checked', 'digest')


def inventory_sha256():
    """The source of INVENTORY_CODE and the constants it reads (the containers' magic numbers, each game's shader
    folders); not each game's list path, which names where the repo is."""
    constants = dict(ZSTD=ZSTD.hex(), YAZ0=YAZ0.hex(), folders={game: GAMES[game]['folders'] for game in sorted(GAMES)})
    return digest((''.join(inspect.getsource(globals()[name]) for name in INVENTORY_CODE) +
                   json.dumps(constants, sort_keys=True)).encode())


INVENTORY_SHA256 = inventory_sha256()   # once, at import: the code as it was loaded, whatever replaces a function later


def located(locators, read, game='totk'):
    """Shaders the shared list locates outside BNSH files (agl .sharcb, the game module), read where it says and kept
    only when control and code hash to the listed key (another game version's bytes never are). read(source) -> bytes."""
    found = {}
    for key, source, control_at, code_at, length in sorted(locators):
        data = read(source)
        if data is None or not 0 < length <= 16 << 20:
            continue
        control, code = data[control_at:control_at+0x880], data[code_at:code_at+length]
        key_len = control_key_len(control) if len(control) >= 0x7cc else 0
        control = control[:key_len]
        if key_len and digest(control+code) != key:   # a program the game rewrites (an embedded BNSH one)?
            control = bound_control(control, game)
        if not key_len or len(control) != key_len or len(code) != length or digest(control+code) != key:
            continue
        stage = {0: 'vs', 1: 'ps', 5: 'cs'}.get(struct.unpack_from('<I', control, 0x714)[0])
        c1, size = struct.unpack_from('<II', control, 0x700)
        if stage and size == length and 0 <= c1 <= length:
            found[key] = (stage, control, code, source)
    return found


def source_reader(romfs, modules, game='totk'):
    """read(source) for locator rows: a RomFS path, each '/' after a package entering it (.zs / Yaz0 decompressed), or
    module:<name>, a game module's image (rewritten/<version>/<name>.patched.bin). None when it is not there."""
    index = json.loads((romfs/'index.json').read_text())
    entries = {r['path']: r for r in index['files']}
    stream = (romfs/'romfs.bin').open('rb')
    def raw(name):
        row = entries[name]; stream.seek(row['offset']); return stream.read(row['size'])
    decode = decoder(romfs, raw, game)
    cache = {}
    def read(source):
        if source in cache:
            return cache[source]
        data = None
        if source.startswith('module:'):
            path = Path(modules)/f'{source[7:]}.patched.bin' if modules else None
            data = path.read_bytes() if path and path.is_file() else None
        else:
            parts = source.split('/')
            for cut in range(len(parts), 0, -1):
                if '/'.join(parts[:cut]) in entries:
                    data = decode(raw('/'.join(parts[:cut])))
                    for member in parts[cut:]:
                        members = sarc(data) if data[:4] == b'SARC' else {}
                        if member not in members:
                            data = None; break
                        data = decode(members[member])
                    break
        cache[source] = data
        return data
    return read



def builtin_variants(seed, key):
    """The variants a seed made from the game code alone for a shader: its default bind state, and with compare slots
    (shadow maps) the one with them bound to depth textures; [] when the seed has no default variant of it. A seed
    prepared with the shared list also holds listed variants of the shader; those are not built in. Rows are taken by
    the bind state's suffix: a shader another one's translations serve (prepare, translation_input) names that one's."""
    index = Path(seed)/f'{key}.variants'
    try:
        rows = {'-'+str(r['variant']).split('-')[-1]: r for r in json.loads(index.read_text())
                if isinstance(r, dict) and 'variant' in r}
    except (OSError, ValueError):
        return []
    default = rows.get('-'+SUFFIX)
    if not default:
        return []
    try:
        refl = json.loads((Path(seed)/f'{default["variant"]}_b.json').read_text())
    except (OSError, ValueError):
        refl = {}
    found = [default]
    if refl.get('compare_slots'):
        depth = answers_for({'tex': {str(s): '*_depth' for s in refl['compare_slots']}})
        if rows.get('-'+suffix(depth)):
            found.append(rows['-'+suffix(depth)])
    return found


def builtin_serves(seed, key, deps):
    """Whether the seed's built-in variants serve a shared-list row (key, deps), as the runtime would pick them: such a
    row is a default variant, which every build makes by itself (user 2026-10-22: the list keeps non-default ones)."""
    answers = answers_for(json.loads(deps) if isinstance(deps, str) else deps)
    return any(deps_match(v.get('deps', {}), answers) for v in builtin_variants(seed, key))

def plan(shaders, startup, listed, all_default=False):
    """Translation jobs (key, answers, variant, why): the default bind state for every startup shader (every shader found
    with all_default), then each bind state the shared list names for a shader found in this game ('listed'). A listed
    state a variant made before already serves is not translated (prepare), and one whose translation gives the deps of
    an earlier variant is dropped, since only the translator knows a shader's deps. A default translation that
    compare-samples textures (shadow maps) adds a job with those slots bound to depth textures ('compare', prepare)."""
    jobs = [(key, ANSWERS, key+'-'+SUFFIX, 'default') for key in sorted(shaders if all_default else startup)]
    for key, deps in sorted(listed):
        if key in shaders:
            answers = answers_for(json.loads(deps))
            jobs.append((key, answers, key+'-'+suffix(answers), 'listed'))
    return jobs


def prepare(romfs, output, translator, spirv_cross, version, shader_list=None, modules=None, game='totk'):
    shader_list = shader_list or GAMES[game]['list']
    min_shaders = GAMES[game]['min_shaders']
    shared = ShaderList.load(shader_list)
    listed = shared.variants
    identity = dict(schema=1, chain=CHAIN, version=version, game=game,
                    source_romfs_sha256=json.loads((romfs/'index.json').read_text())['romfs_sha256'],
                    translator_code_sha256=code_digest(translator),   # its code, any signature (2026-11-18)
                    spirv_cross_sha256=digest(spirv_cross.read_bytes()),
                    preparation_sha256=digest(Path(__file__).read_bytes()),
                    shader_list_sha256=digest(Path(shader_list).read_bytes()) if Path(shader_list).is_file() else None)
    translator_file = digest(translator.read_bytes())   # what seeds and caches named before; the manifest keeps it too
    old = reusable_seed(output, identity, min_shaders, translator_file=translator_file)
    if old is not None:
        print(f'reusing {old["shaders"]} verified prepared startup shaders', flush=True)
        return old
    # The previous seed becomes the staging folder: most of its files are this run's too (links into the translation
    # cache), so they stay where they are instead of 65,000 deletions and links (53 s on the external volume, 2026-10-21).
    # Without its manifest it is not a seed until this run writes one; what this run does not want is removed at the end.
    staging = output.with_name(output.name+'.partial')
    if output.is_dir():
        if staging.exists():
            shutil.rmtree(staging)
        output.rename(staging)
    staging.mkdir(parents=True, exist_ok=True)
    (staging/'seed-manifest.json').unlink(missing_ok=True)
    # The inventory is keyed by the code that reads it (INVENTORY_SHA256), not by this whole script as the seed is: keyed
    # so, any edit here, a comment too, read the whole RomFS again (49 s). The translations are keyed alike (request_sha256).
    scanned = dict(schema=INVENTORY_SCHEMA, game=game, source_romfs_sha256=identity['source_romfs_sha256'],
                   modules={p.name: digest(p.read_bytes()) for p in sorted(Path(modules).glob('*.patched.bin'))} if modules else {},
                   inventory_sha256=INVENTORY_SHA256)
    _, shaders, startup, archives = cached_inventory(romfs, modules, game, output.with_name(output.name+'.inventory'), scanned)
    translations = dict(schema=TRANSLATIONS_SCHEMA, chain=CHAIN, translator_code_sha256=identity['translator_code_sha256'],
                        spirv_cross_sha256=identity['spirv_cross_sha256'],
                        request_sha256=digest((inspect.getsource(translation_request) +
                                               inspect.getsource(early_fragment_tests)).encode()))
    legacy = {k: v for k, v in translations.items() if k != 'translator_code_sha256'}
    legacy['translator_sha256'] = translator_file   # a cache named by this very file before 2026-11-18 is this translator's
    folder, common = translations_folder(output.with_name(output.name+'.translations'), translations)
    cache = TranslationCache(folder, translations, shared=common, legacy=legacy)
    extra = located({where for where in shared.locators if where[0] not in shaders}, source_reader(romfs, modules, game), game)
    shaders.update(extra)
    print(f'{len(extra)} more shaders read where the shared list locates them (agl .sharcb, game module)', flush=True)
    # Shaders with the same translation_input are translated once, as the first of them by key: the others get a .variants
    # index naming its variants (the runtime loads a variant by the name its row gives, and shares the Metal library of
    # one name); shader_list.py resolve names warm-up rows recorded with their own names through that index.
    same = {}
    for key in sorted(shaders):
        stage, control, code, _ = shaders[key]
        same.setdefault(translation_input(stage, control, code), []).append(key)
    served = {key: keys[0] for keys in same.values() for key in keys[1:]}   # shader -> the shader translated for it
    print(f'{len(served)} shaders translate as another one does and are served by its variants', flush=True)
    jobs = plan({key: shader for key, shader in shaders.items() if key not in served}, {served.get(key, key) for key in startup},
                {(served.get(key, key), deps) for key, deps in listed}, GAMES[game]['all_default'])
    # One translator service per core. A shader's jobs (its default bind state, then its listed ones) run in order on
    # one service, because whether a listed job is translated and kept depends on that shader's earlier results; the
    # files each job writes are named after its own shader. The results are then taken in the order of `jobs`, so the
    # output is the same as translating everything one at a time.
    by_key = {}
    for index, job in enumerate(jobs):
        by_key.setdefault(job[0], []).append(index)
    outcome = [None]*len(jobs)   # ('ok', variant, rows) / ('failed', record) / None (skipped or a duplicate of deps)
    derived = {}   # key -> results of the jobs a translation added (its compare-sampled slots bound to depth textures)
    produced = {}   # key -> {canonical deps: variant}; a shader's .variants rows
    lock = threading.Lock()
    pending = iter(by_key.items())
    done = [0, 0, 0]   # completed, failed, of them taken from the translation cache
    stop = threading.Event()   # a service failed: the others stop after their current shader
    started = time.monotonic()

    def worker():
        process = None   # started at this worker's first job the translation cache does not hold
        try:
            while not stop.is_set():
                with lock:
                    item = next(pending, None)
                if item is None:
                    return
                key, indices = item
                mine = {}
                queue = [(index, *jobs[index][1:]) for index in indices]
                while queue:
                    index, answers, variant, why = queue.pop(0)
                    stage, control, code, source = shaders[key]
                    if why != 'default':   # a variant made already serves this bind state, as the runtime would pick it
                        if any(deps_match(json.loads(d), answers) for d in mine):   # (shader_list.py resolve names rows so)
                            continue
                    reply = cache.take(variant, staging)
                    reused = reply is not None
                    if not reused:
                        if process is None:
                            process = subprocess.Popen([str(translator), '--service', '--spirv-cross', str(spirv_cross),
                                                        '--out', str(staging), '--chain', CHAIN],
                                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
                        # The translator writes the MSL over the file in place (Service.cs File.WriteAllBytes), and a staging
                        # file may be a hard link to the translation cache (take / put link them): a translation made again
                        # rewrote the cached file through it, and one cut short left it empty (2026-10-30, the 0-byte
                        # 5e0447ea... that ended the game). Unlinked first, the translator writes a file of its own.
                        for name in (variant+'_b.metal', variant+'_b.json'):
                            (staging/name).unlink(missing_ok=True)
                        code_path = staging/(variant+'.code')
                        request = translation_request(variant, stage, control, code, answers, code_path)
                        process.stdin.write(json.dumps(request)+'\n'); process.stdin.flush()
                        response = process.stdout.readline()
                        if not response:
                            raise ValueError('shader preparation service exited unexpectedly')
                        reply = json.loads(response)
                        code_path.unlink()
                        cache.put(variant, reply, staging)
                    if reply.get('ok'):
                        refl = json.loads((staging/(variant+'_b.json')).read_text())
                        if refl['chain'] != CHAIN or refl['stage'] != stage:
                            raise ValueError('prepared shader identity mismatch')
                        deps = json.dumps(refl['deps'], sort_keys=True, separators=(',', ':'))
                        if deps in mine:   # same deps as a variant already made: keep one
                            for name in (variant+'_b.metal', variant+'_b.json'):
                                (staging/name).unlink(missing_ok=True)
                            continue
                        mine[deps] = variant
                        rows =[f'S\t{variant}_b\t'+str({'vs': 0, 'ps': 1, 'cs': 5}[stage])]
                        if stage == 'cs':
                            rows.append(f'C\t{variant}_b')
                        result = ('ok', variant, rows)
                        if why == 'default' and refl.get('compare_slots'):   # its shadow maps bound too: next, before listed rows
                            depth = answers_for({'tex': {str(s): '*_depth' for s in refl['compare_slots']}})
                            queue.insert(0, (None, depth, key+'-'+suffix(depth), 'compare'))
                    else:
                        result = ('failed', dict(key=key, variant=variant, why=why, stage=stage, source=source,
                                                 error=reply.get('error')))
                    if index is None:
                        with lock:
                            derived.setdefault(key, []).append(result)
                    else:
                        outcome[index] = result
                    with lock:
                        done[0 if reply.get('ok') else 1] += 1
                        done[2] += reused
                        if (done[0]+done[1]) % 100 == 0:
                            print(f'prepared {done[0]}/{len(jobs)}, skipped {done[1]}, {done[2]} from the translation cache; '
                                  f'{time.monotonic()-started:.1f}s', flush=True)
                if mine:   # the shader's index, once all its jobs are done
                    (staging/(key+'.variants')).write_text(json.dumps([dict(variant=v, deps=json.loads(d)) for d, v in
                                                                       mine.items()], separators=(',', ':'))+'\n')
                    with lock:
                        produced[key] = mine
        except BaseException:
            stop.set()
            raise
        finally:
            if process is not None:
                process.stdin.close(); process.wait()

    # At most 8 services, as compile_seed.py compiles: each translator holds its own working memory.
    workers = max(1, min(8, os.cpu_count() or 4, len(by_key)))
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        for future in [pool.submit(worker) for _ in range(workers)]:
            future.result()
    for key, first in sorted(served.items()):
        if first not in produced:
            continue
        (staging/(key+'.variants')).write_text((staging/(first+'.variants')).read_text())
        produced[key] = produced[first]
    failed, rows, completed = [], [], []
    for result in outcome+[result for key in sorted(derived) for result in derived[key]]:
        if result and result[0] == 'ok' and all((staging/(result[1]+end)).is_file() and (staging/(result[1]+end)).stat().st_size
                                               for end in ('_b.metal', '_b.json')):
            completed.append(result[1]); rows.extend(result[2])   # an empty MSL or reflection is a failure, not a shipped shader
        elif result:
            failed.append(result[1])
    ready = sum(1 for key in startup if key in produced)
    if ready < min_shaders:
        raise ValueError(f'only {ready} shaders prepared; at least {min_shaders} are required for first-launch warm-up')
    # Only ship completed runtime inputs. Failed translations can leave MSL
    # behind before publishing reflection; those must not become cached shaders.
    wanted = set()
    for variant in completed:
        wanted.update([variant+'_b.metal', variant+'_b.json', variant.split('-')[0]+'.variants'])
    wanted.update(key+'.variants' for key in served if key in produced)
    for p in staging.iterdir():
        if p.name not in wanted:
            p.unlink(missing_ok=True)
    scope = shader_key_scope(shaders, version, identity['source_romfs_sha256'])
    (staging/'shader-keys.json').write_text(json.dumps(scope, separators=(',', ':'))+'\n')
    (staging/'pso_manifest.tsv').write_text('# Prepared from this app\'s local game data; '+CHAIN+'\n'+'\n'.join(rows)+'\n')
    # On filesystems without native extended-attribute support (exFAT, FAT32), macOS can
    # transparently create "._name" AppleDouble sidecar files for anything written here,
    # including pso_manifest.tsv itself. Exclude them so the manifest's own file list never
    # ships a name the runtime's strict filename check (fefw_shader_seed.h) would reject.
    wanted_final = wanted | {'pso_manifest.tsv', 'shader-keys.json'}
    # Each completed variant's two files are links to the translation cache, whose digests it keeps; the rest are read.
    linked = {variant+end for variant in completed for end in ('_b.metal', '_b.json')}
    report = dict(**identity, translator_sha256=translator_file, shaders=len(completed), discovered=len(shaders), located=len(extra), startup_shaders=ready,
                  served_by_another=sum(1 for key in served if key in produced),   # translation_input: no files of their own
                  all_default=GAMES[game]['all_default'],   # every shader has its default variant: the runtime contributes only other states
                  listed_variants=sum(1 for _, _, _, why in jobs if why == 'listed'), skipped=failed,
                  archives=archives, seconds=time.monotonic()-started,
                  files={p.name: cache.digest(p.name, p) if p.name in linked else digest(p.read_bytes())
                         for p in sorted(staging.iterdir()) if p.name in wanted_final})
    (staging/'seed-manifest.json').write_text(json.dumps(report, indent=2)+'\n')
    if output.exists():
        shutil.rmtree(output)
    staging.rename(output)
    cache.prune({variant for _, _, variant, _ in jobs} |
                {r[1] if r[0] == 'ok' else r[1]['variant'] for results in derived.values() for r in results})
    record_verified(output, report['files'])
    print(f'startup seed ready: {len(completed)} shader variants ({ready} startup shaders, the rest from the shared list), '
          f'{len(failed)} skipped; {done[2]} translations taken from the cache, {done[0]+done[1]-done[2]} translated', flush=True)
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['romfs', 'output', 'translator', 'spirv-cross']:
        p.add_argument('--'+name, type=Path, required=True)
    p.add_argument('--version', required=True)
    p.add_argument('--shader-list', type=Path, help='the shared shader list (default: the game\'s, assets/shader_list.tsv)')
    p.add_argument('--modules', type=Path, help='rewritten/<version>: the game module images the list locates shaders in')
    p.add_argument('--game', choices=sorted(GAMES), default='totk', help='totk (default) or botw: the game the RomFS belongs to')
    a = p.parse_args()
    prepare(a.romfs.resolve(), a.output.resolve(), a.translator.resolve(), a.spirv_cross.resolve(), a.version,
            a.shader_list.resolve() if a.shader_list else None, a.modules.resolve() if a.modules else None, a.game)


if __name__ == '__main__':
    main()
