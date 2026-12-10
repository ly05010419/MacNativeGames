#!/usr/bin/env python3
"""Prepare Animal Crossing's shader seed from the verified, prepared player data (reported in play, PR #1305: frame drops).

Without it, every shader the game meets for the first time is translated and compiled on the submit thread: in a
10-minute session of 3.0.1, 25 of the 26 frames over 50 ms were that (17.9 of 19.2 s lost, the worst 6.1 s for 61
shader libraries and 58 pipelines). The seed holds every shader the game's files carry, translated for the default
bind state: the app imports it into the shader cache at start (totk_shader_seed.h) and the start-up warm-up compiles it
(nvn_mtl.m warm_start, shader-seed/pso_manifest.tsv) before play.

Where the shaders are (a scan of 3.0.1): the uber shader and the other Shader/ archives (Yaz0 BFSHA), Effect/ and
Layout/ resources, the few Model/ files with their own BNSH, System/, and the main module. Every BNSH found is read as
NVN does: the shader key is SHA-256 of the control section (its first min(word +0x20, 0x880) bytes) and the code up to
the control's code size, as the runtime keys it (nvn_mtl.m ctl_key_len); Animal Crossing binds these sections
unmodified (405 of the 474 shaders of a player's sessions had a key found here). The rest are agl's: its shader packages
(.sharcb, magic BAHS: System/Agl, System/GSys, System/lp_resource, Shader/Park_Proc; 3,360 shaders in 3.0.3, the
engine's own for the title screen, post effects and lighting), read as Tears of the Kingdom's seed reads them
(sharcb_shaders). Until 2026-12-10 this read BNSH files only: a new player's first two minutes translated 56 shaders in
play, every one in these packages (TOTK_CTL_DUMP of that run). Vertex shaders are translated with
depth_minus_w (the game selects NVN's near-is-minus-w depth mode; every vertex variant of a player's cache has it).
A shader whose translation names shadow-compare slots (compare_slots) is translated a second time with depth textures
bound there, as games/totk's seed does: the game binds its shadow maps there, and 90 of the 475 variants of a player's
sessions were those.
The shared list's bind states (assets/shader_list.tsv, its V rows: what players met that the code's own translations
do not serve; the shader inbox grows it) are translated too, as Tears of the Kingdom's seed translates its list: each
row with its deps as the answers (answers_for), skipped when a variant made before it serves it (deps_match, the
runtime's), named as every build names a list row (listed_name), so the list's pipeline rows find it and the warm-up
builds them. 2026-12-10: 31 of the list's 546 render pipelines had no variant in the seed, every one for a depth texture
in a slot the code's own translation does not read as depth.

The requests are the runtime's own (totk_shader_rt.m totk_rt_variant): the code after the 0x30-byte NVN header (compute
keeps it), c1 the constant area, the bind-state answers and, for compute, the thread group size at control+0x748; the
variant is named as the runtime names one. The output is game-derived data: it stays in the ignored work folder and in
the app, never in the repository. Rerunning with the same inputs, translator, tool and list reuses the published seed.
Each translation is kept by its variant name in <seed>.translations (TranslationCache, as Tears of the Kingdom's): a
grown list or a new version of this file translates only what was not translated before.
Adapted from games/totk/scripts/prepare_shader_seed.py (container parsing, the seed manifest) for this game's data
layout; no other game's files are read.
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
from compression import zstd

HERE = Path(__file__).resolve()
GAME = HERE.parents[1]
CHAIN = re.search(r'#define DMSH_CHAIN "([^"]+)"', (GAME / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text()).group(1)
ANSWERS = dict(tex={}, img={}, attr={}, fout={})   # the default bind state
STAGES = {"vs": 0, "ps": 1, "cs": 5}
FOLDERS = ("Shader/", "Effect/", "Layout/", "System/", "Model/", "Swkbd/")
YAZ0, ZSTD, BNSH, BAHS = b"Yaz0", b"\x28\xb5\x2f\xfd", b"BNSH\0\0\0\0", b"BAHS"
SEED_FILE = re.compile(r"^(?:[0-9a-f]{64}\.variants|[0-9a-f]{64}-[0-9a-f]{12}_b\.(?:metal|json|metallib)|pso_manifest\.tsv)$")
LIST = GAME / "assets/shader_list.tsv"   # the shared list (games/totk/scripts/shader_list.py writes it)
KINDS = ("tex", "img", "attr", "fout")
KEY = re.compile(r"^[0-9a-f]{64}$")
VARIANT = re.compile(r"^[0-9a-f]{64}-[0-9a-f]{12}$")
# totk_shader_rt.m deps_match: what an unanswered slot stands for (an unanswered vertex input is not compared)
DEFAULTS = {"tex": "2d", "img": {}, "attr": "float", "fout": "float"}
# Seeds an earlier version of this file made, by its SHA-256 (the seed manifest's tool_sha256) -> the SHA-256 of the
# source of the request() it made them with. A seed whose requests are this file's (and whose chain and translator are
# the cache's) gives its translations to the translation cache instead of being translated again (TranslationCache.adopt).
# 24223ae5: this file as of 083513c7 (2026-11-22), which made every seed until the list's rows were translated.
ADOPTABLE = {"24223ae5646f9ee31a30169bbdeb034b7bbdea3f93de9e1bd4ab9d49cb228832":
             "c63b1c0501125a364c820a44a02411a5a6a9a900f9001c7df50e0a256413d070"}


def code_digest(path):
    """SHA-256 of a program's code, the same whatever signed it: a thin 64-bit Mach-O up to its code signature, with the
    three sizes the signature sets zeroed (__LINKEDIT's vmsize and filesize, LC_CODE_SIGNATURE's datasize); anything
    else hashed whole. MNG Launcher ships the translator signed with a Developer ID whose signature carries a time stamp,
    so every release is another file of the same code; named by the whole file, a Launcher build and a command-line
    build of one work folder emptied each other's translation cache, and every code update did it for players
    (2026-11-18). The same as games/oot/scripts/prepare_ns2_seed.py code_sha256 and totk_rt_translator.h totk_code_sha256."""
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


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def checked(data, offset, size):
    if offset < 0 or size < 0 or offset + size > len(data):
        raise ValueError("shader container range outside file")
    return data[offset:offset + size]


def control_key_len(control):
    """How many bytes of a control section the runtime hashes into the shader key (nvn_mtl.m ctl_key_len)."""
    size = struct.unpack_from("<I", control, 0x20)[0] if len(control) >= 0x24 else 0
    return size if 0x7cc <= size < 0x880 else 0x880


def yaz0(data):
    """Yaz0: a code byte, then 8 items, a literal byte or a back reference (distance, length)."""
    size = struct.unpack_from(">I", data, 4)[0]
    if size > 512 << 20:
        raise ValueError("unbounded Yaz0 file")
    out, o, i = bytearray(size), 0, 16
    try:
        while o < size:
            code = data[i]; i += 1
            for bit in (0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1):
                if o >= size:
                    break
                if code & bit:
                    out[o] = data[i]; o += 1; i += 1
                    continue
                first = data[i]; dist = ((first & 0xF) << 8 | data[i + 1]) + 1; length = first >> 4; i += 2
                if length:
                    length += 2
                else:
                    length = data[i] + 0x12; i += 1
                length = min(length, size - o)
                src = o - dist
                if src < 0:
                    raise ValueError("Yaz0 back reference before the start")
                if dist >= length:
                    out[o:o + length] = out[src:src + length]
                else:
                    for k in range(length):
                        out[o + k] = out[src + k]
                o += length
    except IndexError:
        raise ValueError("truncated Yaz0 file") from None
    return bytes(out)


def unpack(raw):
    if raw[:4] == YAZ0:
        return yaz0(raw)
    if raw[:4] == ZSTD:
        return zstd.decompress(raw)
    return raw


def sarc_members(data):
    """The members of a SARC archive (no names needed: only their bytes are scanned)."""
    endian = "<" if data[6:8] == b"\xff\xfe" else ">"
    header, size, start = struct.unpack_from(endian + "HxxII", data, 4)
    if size != len(data) or checked(data, header, 4) != b"SFAT":
        raise ValueError("invalid SARC header")
    count = struct.unpack_from(endian + "H", data, header + 6)[0]
    for i in range(count):
        _, _, lo, hi = struct.unpack_from(endian + "4I", checked(data, header + 12 + i * 16, 16))
        if hi < lo:
            raise ValueError("invalid SARC member")
        yield checked(data, start + lo, hi - lo)


def bnsh_shaders(data):
    """(key, stage, control, code) of every program of one BNSH file; offsets are relative to it."""
    if checked(data, 12, 2) != b"\xff\xfe" or checked(data, 96, 4) != b"grsc":
        raise ValueError("unsupported BNSH header")
    data = checked(data, 0, struct.unpack_from("<I", data, 28)[0])
    count, variations = struct.unpack_from("<IQ", data, 124)
    checked(data, variations, count * 64)
    for i in range(count):
        program = struct.unpack_from("<Q", data, variations + i * 64 + 16)[0]
        checked(data, program, 56)
        for stage, relative in (("vs", 8), ("ps", 40), ("cs", 48)):
            offset = struct.unpack_from("<Q", data, program + relative)[0]
            if not offset:
                continue
            control_off, code_off, code_size, control_size = struct.unpack_from("<QQII", checked(data, offset + 8, 24))
            control, code = checked(data, control_off, control_size), checked(data, code_off, code_size)
            if len(control) < 0x7cc:   # the SDK utility's older, shorter control layout: not one the game binds
                continue
            key_len = control_key_len(control)
            if len(control) < key_len:
                continue
            control = control[:key_len]
            c1, length = struct.unpack_from("<II", control, 0x700)
            if struct.unpack_from("<I", control, 0x714)[0] != STAGES[stage] or not 0 <= c1 <= length <= len(code) or not length:
                raise ValueError("invalid NVN shader bounds or stage")
            code = code[:length]
            yield sha256(control + code), stage, control, code


def sharcb_shaders(data):
    """(key, stage, control, code) of every program of an agl shader package (.sharcb, magic BAHS), read as Tears of the
    Kingdom's seed reads one (games/totk/scripts/prepare_shader_seed.py sharcb_shaders): the records between the header's
    start and the code pool are <u64 code offset in the pool, u32 control size (0x880 or 0x88c; 0x7d1 and 0x848 in Breath
    of the Wild), i32 offset of the control from the record>; a record may reuse an earlier record's control. Control (the
    bytes control_key_len names) and code hash to the runtime's key. agl binds them as they are: the 56 shaders of a new
    player's first two minutes that no BNSH file holds were all these (2026-12-10)."""
    if len(data) < 32 or data[:4] != BAHS:
        raise ValueError("expected an agl shader package")
    start, pool_size, pool = struct.unpack_from("<3I", data, 20)
    if not 32 <= start <= pool or pool + pool_size > len(data):
        raise ValueError("agl shader package layout outside the file")
    seen = set()
    for size in (b"\x80\x08\x00\x00", b"\x8c\x08\x00\x00", b"\xd1\x07\x00\x00", b"\x48\x08\x00\x00"):
        at = start
        while (at := data.find(size, at, pool)) >= 0:
            record, at = at - 8, at + 4
            if record < start or record % 4:
                continue
            code_off = struct.unpack_from("<Q", data, record)[0]
            control_at = record + struct.unpack_from("<i", data, record + 12)[0]
            key_len = control_key_len(data[control_at:control_at + 0x880]) if control_at >= start else 0
            if not key_len or not start <= control_at <= pool - key_len or code_off >= pool_size:
                continue
            control = data[control_at:control_at + key_len]
            c1, length = struct.unpack_from("<II", control, 0x700)
            stage = {0: "vs", 1: "ps", 5: "cs"}.get(struct.unpack_from("<I", control, 0x714)[0])
            if not stage or not 0 < length <= pool_size - code_off or c1 > length:
                continue
            code = data[pool + code_off:pool + code_off + length]
            key = sha256(control + code)
            if key not in seen:
                seen.add(key)
                yield key, stage, control, code


def scan(data, found, source, depth=0):
    """Every BNSH and agl shader package in data (and in the members of a SARC in it) into found: key -> (stage, control,
    code, source)."""
    if data[:4] == b"SARC" and depth < 2:
        try:
            for member in sarc_members(data):
                scan(unpack(member), found, source, depth + 1)
            return
        except ValueError:
            pass
    if data[:4] == BAHS:   # agl: the engine's own shaders (title screen, post effects, lighting), as Tears of the Kingdom's
        try:
            for key, stage, control, code in sharcb_shaders(data):
                found.setdefault(key, (stage, control, code, source))
        except (ValueError, struct.error):
            pass   # not a package this reads: its BNSH files, if any, are still found below
    pos = 0
    while (pos := data.find(BNSH, pos)) >= 0:
        try:
            for key, stage, control, code in bnsh_shaders(data[pos:]):
                found.setdefault(key, (stage, control, code, source))
        except (ValueError, struct.error):
            pass   # "BNSH" bytes that are not a shader file
        pos += 8


def inventory(prepared):
    """The shaders of the prepared RomFS and modules, and the RomFS identity they come from."""
    romfs = prepared / "update/romfs"
    index = json.loads((romfs / "index.json").read_text())
    found = {}
    with (romfs / "romfs.bin").open("rb") as blob:
        for f in index["files"]:
            if not f["path"].startswith(FOLDERS):
                continue
            blob.seek(f["offset"]); raw = blob.read(f["size"])
            if f["path"].startswith("Model/") and BNSH not in raw[:16] and raw[:4] not in (ZSTD, YAZ0):
                continue
            try:
                data = unpack(raw)
            except Exception as error:   # noqa: BLE001 - a file that is not a container is skipped, not fatal
                print(f"skipped {f['path']}: {error}", file=sys.stderr)
                continue
            scan(data, found, f["path"].split("/")[0])
    for module in sorted((prepared / "update/rewritten").glob("*/*.patched.bin")):
        scan(module.read_bytes(), found, module.stem.split(".")[0])
    return found, index["romfs_sha256"]


def variant_name(key, stage, answers=ANSWERS):
    """The runtime's name for a variant (totk_rt_variant: the answers, with depth_minus_w for vertex, as sorted compact
    JSON)."""
    named = dict(answers)
    if stage == "vs":
        named["depth_minus_w"] = True
    return key + "-" + sha256(json.dumps(named, sort_keys=True, separators=(",", ":")).encode())[:12]


def depth_answers(slots):
    """The bind state with depth textures in the shadow-compare slots (games/totk answers_for of "*_depth")."""
    return dict(ANSWERS, tex={str(slot): "2d_depth" for slot in slots})


def read_list(path):
    """The shared list's V rows as sorted (key, deps): a shader and the bind state one of its translations depended on."""
    try:
        lines = Path(path).read_text().splitlines()
    except FileNotFoundError:
        return []
    rows = set()
    for line in lines:
        fields = line.split("\t")
        if len(fields) != 3 or fields[0] != "V" or not KEY.match(fields[1]):
            continue
        try:
            deps = json.loads(fields[2])
        except ValueError:
            continue
        if isinstance(deps, dict) and set(deps) <= set(KINDS) and all(isinstance(v, dict) for v in deps.values()):
            rows.add((fields[1], json.dumps(deps, sort_keys=True, separators=(",", ":"))))
    return [(key, json.loads(deps)) for key, deps in sorted(rows)]


def answers_for(deps):
    """The bind state a list row is translated with: its deps, "*" / "*_depth" answered as the plain / depth 2D texture
    they stand for (games/totk/scripts/prepare_shader_seed.py answers_for; the runtime's totk_contrib_answers)."""
    answers = {**ANSWERS, **{kind: deps[kind] for kind in KINDS if kind in deps}}
    answers["tex"] = {slot: {"*": "2d", "*_depth": "2d_depth"}.get(kind, kind) for slot, kind in answers["tex"].items()}
    return answers


def listed_name(key, answers):
    """A list row's variant, named as every build names it (shader_list.py answers_suffix of listed_answers, the
    runtime's totk_contrib_listed_name): by the answers alone, without the depth mode (its index row records that), so the
    list's pipeline rows, which name it so, find it in this seed."""
    return key + "-" + sha256(json.dumps(answers, sort_keys=True, separators=(",", ":")).encode())[:12]


def deps_match(deps, answers):
    """Whether a variant translated with deps serves these answers: totk_shader_rt.m deps_match, which the runtime picks
    variants with. "*" / "*_depth": any texture kind, without / with a depth format."""
    for kind, default in DEFAULTS.items():
        have = answers.get(kind) or {}
        for slot, want in (deps.get(kind) or {}).items():
            got = have.get(slot)
            if got is None:
                if kind == "attr":
                    continue
                got = default
            if want in ("*", "*_depth"):
                if not isinstance(got, str) or got.endswith("_depth") != (want == "*_depth"):
                    return False
            elif got != want:
                return False
    return True


def request(variant, stage, control, code, code_path, answers=ANSWERS):
    c1, length = struct.unpack_from("<II", control, 0x700)
    code_path.write_bytes(code[0 if stage == "cs" else 0x30:length])
    rq = dict(variant=variant, stage=stage, code=str(code_path.resolve()), c1=code[c1:length].hex(),
              depth_minus_w=stage == "vs", **answers)
    if stage == "cs":
        rq["local"] = list(struct.unpack_from("<III", control, 0x748))
        shared = (struct.unpack_from("<I", control, 0x754)[0] + 15) // 16 * 16   # compute_shared.h: the kernel's shared memory,
        if 4096 < shared <= 32768:   # given only above the translator's 4 KiB default
            rq["shared"] = shared
    return rq


def identity(romfs_sha256, translator, shader_list=LIST):
    # the translator by its code, any signature (2026-11-18: MNG Launcher re-signs it with a time stamp for every release);
    # the list it translated the rows of: a grown list makes the seed again, translating only the new rows (the
    # translation cache), as Tears of the Kingdom's express update translates a grown list's shaders
    return dict(chain=CHAIN, source_romfs_sha256=romfs_sha256, translator_code_sha256=code_digest(translator),
                tool_sha256=sha256(HERE.read_bytes()),
                shader_list_sha256=sha256(Path(shader_list).read_bytes()) if Path(shader_list).is_file() else None)


def reusable(output, ident):
    try:
        manifest = json.loads((output / "seed-manifest.json").read_text())
    except (OSError, ValueError):
        return False
    return all(manifest.get(k) == v for k, v in ident.items()) and all((output / n).is_file() for n in manifest.get("files", {}))


def translations_identity(translator):
    """What a translation depends on besides its job (the shader and the answers its variant name stands for): the chain,
    the translator's code and how a request is made. No SPIRV-Cross: every translation of this chain takes route B, the
    translator's own Metal (7,937 of 7,937 in the seed of 2026-12-09)."""
    return dict(schema=1, chain=CHAIN, translator_code_sha256=code_digest(translator),
                request_sha256=sha256(inspect.getsource(request).encode()))


class TranslationCache:
    """Each translation's result by variant name in <seed>.translations, as Tears of the Kingdom's seed keeps them
    (games/totk/scripts/prepare_shader_seed.py TranslationCache): <variant>_b.metal and _b.json (hard links to the seed's
    own files, which nothing writes again), or <variant>.failed with the translator's error. cache.json names what they
    depend on (translations_identity); another identity empties the folder. What no job of a run asked for is removed
    after it (prune)."""

    def __init__(self, folder, identity):
        self.folder, self.identity = folder, identity
        try:
            old = json.loads((folder / "cache.json").read_text())
        except FileNotFoundError:
            old = None
        except (OSError, ValueError):
            old = {}
        self.fresh = old != identity
        if self.fresh:   # said in the log, so a whole translation is never left unexplained
            changed = sorted(k for k in set(old or {}) | set(identity) if (old or {}).get(k) != identity.get(k))
            print("translation cache: " + ("none yet" if old is None else "emptied, it was made with another " +
                                           ", ".join(changed)), flush=True)
            shutil.rmtree(folder, ignore_errors=True)
            folder.mkdir(parents=True)
            (folder / "cache.json").write_text(json.dumps(identity))

    def adopt(self, seed):
        """The translations of a seed an earlier version of this file made with this file's requests (ADOPTABLE), the
        cache's chain and translator, every file as its manifest recorded it: taken as cached, its failures too, so the
        version that changed nothing a request carries translates nothing again. -> the translations taken."""
        try:
            manifest = json.loads((seed / "seed-manifest.json").read_text())
        except (OSError, ValueError):
            return 0
        if (manifest.get("chain") != self.identity["chain"]
                or manifest.get("translator_code_sha256") != self.identity["translator_code_sha256"]
                or ADOPTABLE.get(manifest.get("tool_sha256")) != self.identity["request_sha256"]):
            return 0
        files, taken = manifest.get("files") or {}, 0
        for name in sorted(files):
            if not name.endswith("_b.metal") or not VARIANT.match(name[:-len("_b.metal")]):
                continue
            pair = (name, name[:-len(".metal")] + ".json")
            if not all(files.get(n) and (seed / n).is_file() and sha256((seed / n).read_bytes()) == files[n] for n in pair):
                continue   # changed since its manifest: translated again
            for n in pair:
                (self.folder / n).unlink(missing_ok=True)
                os.link(seed / n, self.folder / n)
            taken += 1
        for failure in manifest.get("skipped") or []:
            variant = failure.get("variant") if isinstance(failure, dict) else None
            if isinstance(variant, str) and VARIANT.match(variant):
                (self.folder / (variant + ".failed")).write_text(json.dumps(dict(error=failure.get("error"))))
        return taken

    def take(self, variant, staging):
        """The translator's reply for a variant translated before (its files linked into staging), or None."""
        failed = self.folder / (variant + ".failed")
        if failed.is_file():
            return dict(ok=False, error=json.loads(failed.read_text()).get("error"))
        names = (variant + "_b.metal", variant + "_b.json")
        if not all((self.folder / n).is_file() and (self.folder / n).stat().st_size for n in names):
            return None   # none, or a translation cut short (an empty file): translated again
        for n in names:
            (staging / n).unlink(missing_ok=True)
            os.link(self.folder / n, staging / n)
        return dict(ok=True)

    def put(self, variant, reply, staging):
        if not reply.get("ok"):
            (self.folder / (variant + ".failed")).write_text(json.dumps(dict(error=reply.get("error"))))
            return
        for n in (variant + "_b.metal", variant + "_b.json"):
            (self.folder / n).unlink(missing_ok=True)
            os.link(staging / n, self.folder / n)

    def prune(self, variants):
        for p in self.folder.iterdir():
            for end in ("_b.metal", "_b.json", ".failed"):
                if p.name.endswith(end) and p.name[:-len(end)] not in variants:
                    p.unlink()


def translate(shaders, groups, staging, translator, jobs, cache, made, failed):
    """Translate groups, [(key, [(answers, variant, listed)])], with up to `jobs` translator services: one shader's jobs one
    after another on one service, so a listed job that a variant made before it serves (deps_match) is skipped, as Tears
    of the Kingdom's seed skips one. Each result comes from the cache when it holds one. The variants made go into made
    {key: [(variant, stage, deps, compare_slots)]}, the failures into failed. -> (the variants asked for, how many of
    them came from the cache)."""
    pending, lock, done, asked, cached = iter(groups), threading.Lock(), [0], set(), [0]
    total, started = sum(len(wanted) for _, wanted in groups), time.monotonic()

    def ask(service, variant, stage, control, code, answers):
        code_path = staging / (variant + ".code")
        service.stdin.write(json.dumps(request(variant, stage, control, code, code_path, answers)) + "\n"); service.stdin.flush()
        line = service.stdout.readline()
        if not line:
            raise RuntimeError("the translator service exited")
        code_path.unlink(missing_ok=True)
        return json.loads(line)

    def worker():
        service = None   # started at the first job the cache does not answer
        try:
            while True:
                with lock:
                    group = next(pending, None)
                if group is None:
                    return
                key, wanted = group
                stage, control, code, source = shaders[key]
                for answers, variant, listed in wanted:
                    with lock:
                        mine = list(made.get(key, ()))
                    if (any(name == variant for name, _, _, _ in mine)   # made already (a list row's answers are a phase's)
                            or listed and any(deps_match(deps, answers) for _, _, deps, _ in mine)):
                        with lock:
                            done[0] += 1
                        continue
                    reply = cache.take(variant, staging)
                    if reply is None:
                        if service is None:
                            service = subprocess.Popen([str(translator), "--service", "--spirv-cross",
                                                        str(translator.parent / "spirv-cross"), "--out", str(staging),
                                                        "--chain", CHAIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
                        reply = ask(service, variant, stage, control, code, answers)
                        cache.put(variant, reply, staging)
                    else:
                        with lock:
                            cached[0] += 1
                    refl = None
                    if reply.get("ok"):
                        refl = json.loads((staging / (variant + "_b.json")).read_text())
                        if refl.get("chain") != CHAIN or refl.get("stage") != stage:
                            raise RuntimeError(f"{variant}: translation identity mismatch")
                    with lock:
                        asked.add(variant)
                        if refl is None:
                            failed.append(dict(key=key, variant=variant, stage=stage, source=source, error=str(reply.get("error"))[:300]))
                        else:
                            made.setdefault(key, []).append((variant, stage, refl.get("deps") or {}, refl.get("compare_slots") or []))
                        done[0] += 1
                        if done[0] % 1000 == 0:
                            print(f"  {done[0]} / {total} translations, {time.monotonic() - started:.0f} s", flush=True)
        finally:
            if service is not None:
                service.stdin.close(); service.wait()

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for future in [pool.submit(worker) for _ in range(jobs)]:
            future.result()
    return asked, cached[0]


def listed_jobs(shaders, rows):
    """The list's rows as translation jobs by shader, [(key, [(answers, variant, True)])], and how many rows name a shader
    this version's files do not hold (another version's)."""
    groups, other = {}, 0
    for key, deps in rows:
        if key not in shaders:
            other += 1
            continue
        answers = answers_for(deps)
        groups.setdefault(key, []).append((answers, listed_name(key, answers), True))
    return sorted(groups.items()), other


def write_indexes(staging, made, listed):
    """Each shader's .variants index (its default variant first, which the runtime tries first) and pso_manifest.tsv; a
    translation that came out the same as one before it is left out, that one serves both. -> (depth variants, listed
    variants) kept."""
    rows, depth, kept = [], 0, 0
    for key, variants in sorted(made.items()):
        records, seen = [], []
        for variant, stage, deps, _ in variants:
            if deps in seen:
                for name in (variant + "_b.metal", variant + "_b.json"):
                    (staging / name).unlink(missing_ok=True)
                continue
            seen.append(deps)
            if variant in listed:
                kept += 1
            elif len(seen) > 1:
                depth += 1
            record = dict(variant=variant, deps=deps)
            if stage == "vs":
                record["depth_minus_w"] = True
            records.append(record)
            rows.append(f"S\t{variant}_b\t{STAGES[stage]}")
            if stage == "cs":
                rows.append(f"C\t{variant}_b")
        (staging / f"{key}.variants").write_text(json.dumps(records, sort_keys=True, separators=(",", ":")) + "\n")
    (staging / "pso_manifest.tsv").write_text(f"# Prepared from this app's local game data; {CHAIN}\n" + "\n".join(rows) + "\n")
    return depth, kept


def file_digests(staging, output):
    """Each seed file's SHA-256 for the manifest. A file the published seed holds as it is (the same inode: a translation
    the cache linked in again) keeps the digest that seed's manifest recorded rather than being read again."""
    try:
        old = json.loads((output / "seed-manifest.json").read_text()).get("files") or {}
    except (OSError, ValueError):
        old = {}

    def digest(path):
        try:
            if path.name in old and os.stat(output / path.name).st_ino == path.stat().st_ino:
                return old[path.name]
        except FileNotFoundError:
            pass
        return sha256(path.read_bytes())
    return {p.name: digest(p) for p in sorted(staging.iterdir())}


def prepare(prepared, translator, output, jobs, version, shader_list=LIST):
    started = time.monotonic()
    shaders, romfs_sha256 = inventory(prepared)
    by_source = {}
    for stage, _, _, source in shaders.values():
        by_source[source] = by_source.get(source, 0) + 1
    print(f"found {len(shaders)} shaders ({', '.join(f'{k} {v}' for k, v in sorted(by_source.items()))}) in {time.monotonic() - started:.0f} s", flush=True)
    ident = identity(romfs_sha256, translator, shader_list)
    if reusable(output, ident):
        print(f"{output}: already prepared from these inputs; kept")
        return
    cache = TranslationCache(output.with_name(output.name + ".translations"), translations_identity(translator))
    if cache.fresh and (taken := cache.adopt(output)):
        print(f"translation cache: took the published seed's {taken} translations (made with this file's requests)", flush=True)
    staging = output.with_name(output.name + ".partial")
    shutil.rmtree(staging, ignore_errors=True); staging.mkdir(parents=True)
    made, failed, asked, cached = {}, [], set(), [0]

    def run(groups):
        more, hits = translate(shaders, groups, staging, translator, jobs, cache, made, failed)
        asked.update(more); cached[0] += hits

    def job(key, answers):
        return [(answers, variant_name(key, shaders[key][0], answers), False)]
    run([(key, job(key, ANSWERS)) for key in sorted(shaders)])
    run([(key, job(key, depth_answers(made[key][0][3]))) for key in sorted(made) if made[key][0][3]])
    rows = read_list(shader_list)
    groups, other = listed_jobs(shaders, rows)
    before = set(asked)
    run(groups)
    listed = asked - before   # what the list's rows added
    for leftover in [*staging.glob("*.spv"), *staging.glob("*.res.json"), *staging.glob("*.code")]:   # translator intermediates
        leftover.unlink()
    depth, kept = write_indexes(staging, made, listed)
    stray = sorted(p.name for p in staging.iterdir() if not SEED_FILE.match(p.name))
    if stray:
        raise SystemExit(f"unexpected files in the seed: {stray[:5]}")
    files = file_digests(staging, output)
    manifest = dict(schema=1, **ident, translator_sha256=sha256(translator.read_bytes()), game="acnh", version=version, shaders=len(made), discovered=len(shaders), depth_variants=depth,
                    listed_rows=len(rows), listed_elsewhere=other, listed_variants=kept,
                    sources=by_source, skipped=failed, files=files, prepared=time.strftime("%Y-%m-%d %H:%M"))
    (staging / "seed-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    shutil.rmtree(output, ignore_errors=True)
    staging.rename(output)
    cache.prune(asked)
    print(f"{output}: {len(made)} shaders translated ({depth} with a shadow-map variant too), {kept} variants for the "
          f"list's {len(rows) - other} rows of this version ({other} of others), {len(failed)} failed, {len(files)} files; "
          f"{cached[0]} of {len(asked)} translations from the cache, {time.monotonic() - started:.0f} s", flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--prepared", type=Path, required=True, help="the prepare.py work folder (update/romfs, update/rewritten)")
    p.add_argument("--translator", type=Path, required=True, help="the pinned totk_xlate (the native work's build/shader-service)")
    p.add_argument("--output", type=Path, required=True, help="the seed folder (package_native_app.py bundles <work>/build/shader-seed)")
    p.add_argument("--version", help="the label in the seed's manifest (default: the prepared folder's game version)")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    p.add_argument("--shader-list", type=Path, default=LIST, help="the list whose rows are translated too (default: the game's)")
    a = p.parse_args()
    if not a.translator.is_file():
        raise SystemExit(f"{a.translator}: no translator (run build_host.py first)")
    if a.version is None:
        sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
        from games.acnh.prepare import prepared_profile
        a.version = prepared_profile(a.prepared.resolve())["display_version"]
    prepare(a.prepared.resolve(), a.translator.resolve(), a.output.resolve(), a.jobs, a.version, a.shader_list.resolve())


if __name__ == "__main__":
    main()
