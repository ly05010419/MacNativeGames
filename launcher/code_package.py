"""The file a code update is: the way from the code each MNG Launcher carries to the newest code.

User 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用，除非launcher有更新 才更新launcher". This module knows the format and
nothing of networks or of the player's folders (code_updates.py does). The release tool, which signs and publishes and is
not part of this repository, writes packages with it.

A package, MNG-Code-<number>.mngcode, is a ZIP whose entries are stored as they are:

    for-<Launcher version>-<12 digits>.part   one for each Launcher's carried code: what turns it into the new code
    MNGCode.bundle/…                          a code-signed bundle; its Contents/Resources/code.json is the statement

The statement says which code this is, what is new in it and in the ones before it, and for each carried code (the SHA-256 of
that Launcher's source archive) where in the package its part is, the part's SHA-256 and the digest of the folder it must give.
It may name more parts (steps) that lead to the same folder from an earlier update, which a Launcher that has that one takes
when it is smaller. The signature on the bundle is what is trusted; everything else is checked against the statement. code.zip,
published beside the package, holds the bundle alone: a Launcher reads it to learn of newer code, then fetches only its own part
of the package.

A part is  <u32 size of the index> <index> <group> <group> …, the index (JSON) and each group compressed with Zstandard, a
group with the old files it replaces as its dictionary. From Launcher 1.2.9's code to 1.3.0's that is 16.4 MB, where the new
files compressed alone are 55.6 MB (measured 2026-12-22). apply() turns the unpacked carried code into the new one; the caller
compares the digest of the finished folder with the statement's, so a mistake in here stops an update and never runs."""
import compression.zstd as zstd
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import struct
import subprocess
import zipfile
import zlib

FORMAT = 1
SUFFIX = '.mngcode'
STATEMENT_FILE = 'code.zip'            # the bundle alone, beside the package
BUNDLE = 'MNGCode.bundle'
IDENTIFIER = 'org.macnativegames.code'   # the bundle's, which the Launcher's requirement names
STATEMENT = 'Contents/Resources/code.json'
MAX_BUNDLE = 4 << 20                   # bytes and entries a bundle may unpack to: it is a page of JSON and a signature
MAX_BUNDLE_ENTRIES = 32
MAX_PART = 1 << 30
ALONE = 1 << 20                        # a file this large has a group of its own; smaller ones share groups of up to GROUP
GROUP = 8 << 20
# The runtimes of one source are much alike: each has the first one's new program as well as its own old one before it
# (1.2.9 -> 1.3.0: 9.3 MB instead of 11.1 for all of them)
SIBLING_FOLDER, SIBLING = '.prebuilt/', '.prebuilt/totk-native-v143'
LINK, PROGRAM, PLAIN = '120000', '100755', '100644'
CODESIGN = '/usr/bin/codesign'
_HEX = re.compile(r'[0-9a-f]{64}')


class PackageError(ValueError):
    """Not a code update, a damaged one, or one that is not signed as it must be."""


class NewerFormat(PackageError):
    """A code update made for newer Launchers."""


# --- folders ------------------------------------------------------------------------------------------------------------------
def tree(root):
    """{path: (mode, SHA-256 of the file, or of a link's target)} of everything under root."""
    root, out = os.fspath(root), {}
    for folder, folders, files in os.walk(root):
        for name in files + [name for name in folders if os.path.islink(os.path.join(folder, name))]:
            path = os.path.join(folder, name)
            said = os.path.relpath(path, root)
            if os.path.islink(path):
                out[said] = (LINK, hashlib.sha256(os.readlink(path).encode()).hexdigest())
                continue
            with open(path, 'rb') as f:
                out[said] = (PROGRAM if os.stat(path).st_mode & 0o100 else PLAIN, hashlib.file_digest(f, 'sha256').hexdigest())
    return out


def digest(files):
    """One SHA-256 for a tree(): two folders have the same one only when every path, mode and content is the same."""
    h = hashlib.sha256()
    for path in sorted(files):
        h.update('\0'.join((files[path][0], path, files[path][1])).encode() + b'\n')
    return h.hexdigest()


def _inside(root, path):
    """root/path for a path that stays in root."""
    if not path or path.startswith('/') or '\0' in path or any(piece in ('', '.', '..') for piece in path.split('/')):
        raise PackageError(f'a path outside the code: {path!r}')
    return Path(root, path)


# --- Zstandard with a dictionary of old files -------------------------------------------------------------------------------------
def _dictionary(prefix):
    return zstd.ZstdDict(prefix, is_raw=True).as_prefix if len(prefix) >= 8 else None   # zstd takes none shorter


def _pack(data, prefix, level):
    options = {zstd.CompressionParameter.compression_level: level, zstd.CompressionParameter.enable_long_distance_matching: 1,
               zstd.CompressionParameter.window_log: max(20, min(30, (len(data) + len(prefix)).bit_length()))}
    c = zstd.ZstdCompressor(options=options, zstd_dict=_dictionary(prefix))
    return c.compress(data) + c.flush()


def _unpack(packed, prefix, size):
    d = zstd.ZstdDecompressor(zstd_dict=_dictionary(prefix), options={zstd.DecompressionParameter.window_log_max: 31})
    try:
        data = d.decompress(packed)
    except zstd.ZstdError as error:
        raise PackageError(f'a group that does not unpack: {error}') from None
    if len(data) != size or not d.eof or d.unused_data:
        raise PackageError('a group of another size than the index says')
    return data


# --- a part: from one carried code to the new one -------------------------------------------------------------------------------
def write_part(old_root, new_root, out, level=19):
    """Write what turns the folder old_root into new_root to the binary file out. Returns the new folder's digest."""
    old, new = tree(old_root), tree(new_root)
    plain = {path: made[1] for path, made in old.items() if made[0] != LINK}
    size = {path: os.stat(Path(new_root, path)).st_size for path, made in new.items() if made[0] != LINK}
    changed = sorted(path for path in size if old.get(path) != new[path])
    same = {content: path for path, content in sorted(plain.items(), reverse=True)}
    named = {}
    for path in sorted(plain):
        named.setdefault(path.rsplit('/', 1)[-1], []).append(path)

    def like(path):
        """The old file a new one is most like: the one it replaces, one with the same content elsewhere (files move to
        shared/), or the one of that name nearest in size."""
        if path in plain:
            return path
        if new[path][1] in same:
            return same[new[path][1]]
        others = named.get(path.rsplit('/', 1)[-1], [])
        return min(others, key=lambda p: abs(os.stat(Path(old_root, p)).st_size - size[path]), default=None)

    groups, waiting, held = [], [], 0
    for path in changed:
        if size[path] >= ALONE:
            groups.append([path])
            continue
        if waiting and held + size[path] > GROUP:
            groups.append(waiting)
            waiting, held = [], 0
        waiting.append(path)
        held += size[path]
    if waiting:
        groups.append(waiting)
    groups.sort(key=lambda paths: paths != [SIBLING])   # first, when it changed: the others are packed after it
    index, blocks = [], []
    for paths in groups:
        before = [['new', SIBLING]] if (groups[0] == [SIBLING] and paths != [SIBLING] and len(paths) == 1
                                        and paths[0].startswith(SIBLING_FOLDER)) else []
        before += [['old', path] for path in dict.fromkeys(like(p) for p in paths) if path]
        data = b''.join(Path(new_root, path).read_bytes() for path in paths)
        packed = _pack(data, _before(before, old_root, new_root), level)
        index.append({'packed': len(packed), 'size': len(data), 'before': before,
                      'files': [[path, new[path][0] == PROGRAM, size[path]] for path in paths]})
        blocks.append(packed)
    links = [[path, os.readlink(Path(new_root, path))] for path in sorted(new) if new[path][0] == LINK and old.get(path) != new[path]]
    said = _pack(json.dumps({'gone': sorted(set(old) - set(new)), 'links': links, 'groups': index}).encode(), b'', level)
    out.write(struct.pack('<I', len(said)) + said)
    for packed in blocks:
        out.write(packed)
    return digest(new)


def _before(said, old_root, new_root):
    return b''.join(_inside(old_root if where == 'old' else new_root, path).read_bytes() for where, path in said)


def apply(package, offset, size, root, made):
    """Turn the folder root (the carried code, unpacked) into the new code, with the part at offset in the file package;
    the part's SHA-256 has been checked. made is an empty folder on root's disk, where the new files wait until all are
    there (an old one is still read for the files after it)."""
    root, made = Path(root), Path(made)
    with open(package, 'rb') as f:
        f.seek(offset)

        def take(count):
            data = f.read(count)
            if count < 0 or len(data) != count or f.tell() > offset + size:
                raise PackageError('a part that ends too early')
            return data
        said = take(struct.unpack('<I', take(4))[0])
        try:
            index = json.loads(zstd.decompress(said))
            for group in index['groups']:
                data = _unpack(take(group['packed']), _before(group['before'], root, made), group['size'])
                at = 0
                for path, program, length in group['files']:
                    target = _inside(made, path)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(data[at:at + length])
                    target.chmod(0o755 if program else 0o644)
                    at += length
            gone, links = [_inside(root, path) for path in index['gone']], [(_inside(root, p), to) for p, to in index['links']]
        except (zstd.ZstdError, KeyError, TypeError, ValueError) as error:
            raise error if isinstance(error, PackageError) else PackageError(f'a part that cannot be read: {error}') from None
        if f.tell() != offset + size:
            raise PackageError('a part with more than its index says')
    for path in gone:
        path.unlink(missing_ok=True)
    for folder in sorted({parent for path in gone for parent in path.parents if parent != root and root in parent.parents},
                         key=lambda p: -len(p.parts)):
        try:
            folder.rmdir()   # git keeps no empty folder
        except OSError:
            pass
    for path, to in links:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.unlink(missing_ok=True)
        path.symlink_to(to)
    for folder, _, files in os.walk(made):
        for name in files:
            source = Path(folder, name)
            target = root / source.relative_to(made)
            target.parent.mkdir(parents=True, exist_ok=True)
            os.replace(source, target)


# --- the package ----------------------------------------------------------------------------------------------------------------
def write_package(target, parts, said, sign, folder):
    """Write the package target and STATEMENT_FILE beside it. parts: [(part file, SHA-256 of the carried source archive,
    Launcher version, digest of the new folder)], a step's the digest of the earlier update's folder and None for the version;
    said: commit, number, time, games, notes. sign(bundle) signs the bundle made in folder; it is signed once every part has its
    place. Returns the statement."""
    target, folder = Path(target), Path(folder)
    carried, steps = {}, []
    with zipfile.ZipFile(target, 'w', zipfile.ZIP_STORED) as z:
        for file, start, version, made in parts:
            name = f'for-{version or "update"}-{start[:12]}-{made[:12]}.part'
            z.write(file, name)
            with open(file, 'rb') as f:
                content = hashlib.file_digest(f, 'sha256').hexdigest()
            z.fp.flush()
            with open(target, 'rb') as f:   # where the entry's bytes begin: after its own header, name and extra field
                at = z.getinfo(name).header_offset
                f.seek(at + 26)
                name_size, extra_size = struct.unpack('<HH', f.read(4))
            part = {'offset': at + 30 + name_size + extra_size, 'size': os.stat(file).st_size, 'sha256': content, 'tree': made}
            if version is None:
                steps.append({'from': start, **part})
            else:
                carried[start] = {'launcher': version, **part}
        statement = {'format': FORMAT, **said, 'package': target.name, 'carried': carried, 'steps': steps}
        check(statement)
        bundle = folder / BUNDLE
        shutil.rmtree(bundle, ignore_errors=True)
        (bundle / STATEMENT).parent.mkdir(parents=True)
        (bundle / STATEMENT).write_text(json.dumps(statement, ensure_ascii=False, indent=1) + '\n')
        (bundle / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': IDENTIFIER, 'CFBundlePackageType': 'BNDL', 'CFBundleName': 'MNGCode',
            'CFBundleShortVersionString': str(said['number']), 'CFBundleVersion': str(said['number'])}))
        sign(bundle)
        entries = sorted(path for path in bundle.rglob('*') if path.is_file())
        for path in entries:
            z.write(path, path.relative_to(folder).as_posix())
    with zipfile.ZipFile(target.with_name(STATEMENT_FILE), 'w', zipfile.ZIP_DEFLATED) as z:
        for path in entries:
            z.write(path, path.relative_to(folder).as_posix())
    return statement


def _is_part(part, start):
    """part says where the bytes are that lead from start (two digests, as every start and end is named)."""
    return (isinstance(part, dict) and type(part.get('offset')) is int and part['offset'] >= 0 and type(part.get('size')) is int
            and 0 < part['size'] <= MAX_PART and all(_HEX.fullmatch(str(d)) for d in (start, part.get('sha256'), part.get('tree'))))


def _is_note(note):
    """What one update brought: its number, when it was published, and a line or more in both languages."""
    return (isinstance(note, dict) and type(note.get('number')) is int and isinstance(note.get('time'), str)
            and isinstance(note.get('items'), list) and all(
                isinstance(item, dict) and all(isinstance(item.get(k), str) and item[k].strip() for k in ('zh', 'en'))
                for item in note['items']))


def check(said):
    """said when it is a statement this Launcher reads; raises NewerFormat for a later format, PackageError otherwise. What it
    does not know is left alone: a later release tool may say more without a newer Launcher."""
    if not isinstance(said, dict) or type(said.get('format')) is not int:
        raise PackageError('not the statement of a code update')
    if said['format'] != FORMAT:
        raise NewerFormat(f'format {said["format"]}')
    notes, games, carried, steps = said.get('notes'), said.get('games'), said.get('carried'), said.get('steps', [])
    good = (re.fullmatch(r'[0-9a-f]{40}', str(said.get('commit'))) and type(said.get('number')) is int and said['number'] > 0
            and isinstance(said.get('time'), str) and re.fullmatch(r'MNG-Code-[0-9]+\.mngcode', str(said.get('package')))
            and isinstance(games, dict) and all(isinstance(k, str) and isinstance(v, str) for k, v in games.items())
            and isinstance(notes, list) and all(_is_note(note) for note in notes)
            and isinstance(carried, dict) and all(_is_part(part, start) for start, part in carried.items())
            and isinstance(steps, list) and all(_is_part(step, step.get('from') if isinstance(step, dict) else None) for step in steps))
    if not good:
        raise PackageError('a statement with something missing')
    return said


def read_statement(file, requirement, folder):
    """The statement of a package or of STATEMENT_FILE, once its bundle's signature satisfies requirement. The bundle is
    unpacked into folder (an empty one, removed by the caller)."""
    folder = Path(folder)
    try:
        with zipfile.ZipFile(file) as z:
            entries = [e for e in z.infolist() if e.filename.startswith(BUNDLE + '/') and not e.is_dir()]
            if not entries:
                raise PackageError('not a code update')
            if len(entries) > MAX_BUNDLE_ENTRIES or sum(e.file_size for e in entries) > MAX_BUNDLE \
                    or any(stat.S_ISLNK(e.external_attr >> 16) for e in entries):
                raise PackageError('not the bundle of a code update')
            for e in entries:
                target = _inside(folder, e.filename)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(z.read(e))
    except (zipfile.BadZipFile, EOFError, NotImplementedError, RuntimeError, zlib.error) as error:
        raise PackageError(f'not a code update: {error}') from None
    bundle = folder / BUNDLE
    done = subprocess.run([CODESIGN, '--verify', '--strict', '-R=' + requirement, str(bundle)], capture_output=True, text=True)
    if done.returncode:
        raise PackageError('its signature is not the Launcher\'s: ' + (done.stderr.strip().splitlines() or ['no reason given'])[0]
                           .replace(str(folder) + '/', ''))
    try:
        return check(json.loads((bundle / STATEMENT).read_text()))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        raise PackageError(f'its statement cannot be read: {error}') from None
