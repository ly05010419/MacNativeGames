"""What a build's folders need from the disk they are on, tried before the build starts (MNG Launcher's build job,
build_app.py).

The work folder holds the shader seed, whose translation cache keeps each translation as a hard link to the seed's own
file (games/totk/scripts/prepare_shader_seed.py TranslationCache), and bundles signed there (the game data bundle,
build_app.data_bundle); the app is signed in its own folder. A disk formatted exFAT or MS-DOS (FAT) makes no hard links
(link() fails with ENOTSUP) and keeps a file's extended attributes in a second file beside it, "._<name>", and an app
signed there does not verify ("code has no resources but signature indicates they must be present"): measured on this
project's Mac on 2026-12-14 with disk images of both. Three Breath of the Wild builds of that day (reports 64-66 on the
site) stopped a minute into the shader seed on such a disk with "OSError: [Errno 45] Operation not supported".

The checks do the two things themselves in a hidden temporary folder they remove, so a disk of any other type that can
do them passes; one that cannot be written to is left for the build to say so. Standard library only."""
import ctypes
import ctypes.util
import errno
import os
import shutil
import tempfile
from pathlib import Path

LINKS, ATTRIBUTES = 'links', 'attributes'
NEEDS = {'work': (LINKS, ATTRIBUTES), 'app': (ATTRIBUTES,)}
NO_LINKS = (errno.ENOTSUP, errno.EOPNOTSUPP, errno.EPERM)


class _StatFS(ctypes.Structure):   # <sys/mount.h> struct statfs (64-bit inodes, the only one on Apple silicon)
    _fields_ = [('f_bsize', ctypes.c_uint32), ('f_iosize', ctypes.c_int32), ('f_blocks', ctypes.c_uint64),
                ('f_bfree', ctypes.c_uint64), ('f_bavail', ctypes.c_uint64), ('f_files', ctypes.c_uint64),
                ('f_ffree', ctypes.c_uint64), ('f_fsid', ctypes.c_int32 * 2), ('f_owner', ctypes.c_uint32),
                ('f_type', ctypes.c_uint32), ('f_flags', ctypes.c_uint32), ('f_fssubtype', ctypes.c_uint32),
                ('f_fstypename', ctypes.c_char * 16), ('f_mntonname', ctypes.c_char * 1024),
                ('f_mntfromname', ctypes.c_char * 1024), ('f_flags_ext', ctypes.c_uint32),
                ('f_reserved', ctypes.c_uint32 * 7)]


def _libc():
    return ctypes.CDLL(ctypes.util.find_library('c'), use_errno=True)


def existing(path):
    """path, or the nearest folder above it that exists (a work folder a first build has yet to make)."""
    path = Path(path).expanduser().absolute()
    while not path.exists() and path != path.parent:
        path = path.parent
    return path


def filesystem(path):
    """The type of the disk path is on, as macOS names it (apfs, hfs, exfat, msdos, smbfs, ...); '' when unknown."""
    found = _StatFS()
    try:
        if _libc().statfs(os.fsencode(existing(path)), ctypes.byref(found)):
            return ''
    except (OSError, AttributeError):
        return ''
    return found.f_fstypename.decode(errors='replace')


def _set_attribute(path):
    """Give path an extended attribute (macOS setxattr; Python's os has none here). False when it cannot."""
    libc = _libc()
    setxattr = libc.setxattr
    setxattr.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_int]
    setxattr.restype = ctypes.c_int
    value = b'1'
    return setxattr(os.fsencode(path), b'org.macnativegames.disk-check', value, len(value), 0, 0) == 0


def lacks(path, needs=(LINKS, ATTRIBUTES)):
    """Which of needs the disk path is on cannot do: LINKS (a second name for a file, a hard link) and ATTRIBUTES (a
    file's extended attributes kept with the file, not in a "._" file beside it). [] when it does them all, or when no
    folder can be made there to try them in (the build then says what it cannot write)."""
    try:
        probe = Path(tempfile.mkdtemp(prefix='.mng-disk-check-', dir=existing(path)))
    except OSError:
        return []
    missing = []
    try:
        first = probe / 'a'
        first.write_bytes(b'1')
        if LINKS in needs:
            try:
                os.link(first, probe / 'b')
            except OSError as e:
                if e.errno not in NO_LINKS:
                    raise
                missing.append(LINKS)
        if ATTRIBUTES in needs and _set_attribute(first) and ('._' + first.name) in os.listdir(probe):
            missing.append(ATTRIBUTES)
    except OSError:
        return []   # the disk refused something else: not what this check is for
    finally:
        shutil.rmtree(probe, ignore_errors=True)
    return missing


def problem(path, role):
    """(English, Chinese) of what the disk of a build's folder cannot do, role 'work' (the work folder) or 'app' (the
    folder the app is written in); None when it does what the build needs there."""
    missing = lacks(path, NEEDS[role])
    if not missing:
        return None
    kind = filesystem(path) or 'unknown'
    en, zh = [], []
    if LINKS in missing:
        en.append("makes no hard links (the shader seed's translation cache keeps its files as hard links)")
        zh.append('不能建硬链接（着色器种子的翻译缓存用硬链接存文件）')
    if ATTRIBUTES in missing:
        en.append('keeps a file\'s extended attributes in a second "._" file beside it, so what is signed there does not '
                  'verify')
        zh.append('文件的扩展属性会另存成旁边的“._”文件，在那里签名的东西验证不过')
    if role == 'work':
        return (f'the work folder {path} is on a disk formatted {kind}, which ' + ' and '.join(en) + ': choose a work '
                'folder on a disk formatted APFS or Mac OS Extended',
                f'工作目录 {path} 所在的盘是 {kind} 格式，' + '，'.join(zh) + '：请把工作目录放到 APFS 或“Mac OS 扩展”格式的盘上')
    return (f'the app\'s folder {path} is on a disk formatted {kind}, which ' + ' and '.join(en) + ': choose a folder on '
            'a disk formatted APFS or Mac OS Extended for the app',
            f'App 所在的文件夹 {path} 是 {kind} 格式的盘，' + '，'.join(zh) + '：请把 App 放到 APFS 或“Mac OS 扩展”格式的盘上')


def problems(work, app):
    """problem() of a build's work folder and of its app's folder, those it has, in that order."""
    found = [problem(work, 'work')] if work else []
    if app:
        found.append(problem(Path(app).parent, 'app'))
    return [p for p in found if p]


def disks(work, app):
    """One line for a build's log: the type of the disk of its work folder and of its app's folder, and the space free
    on each, e.g. "disks: work folder apfs, 26 GB free; app folder exfat, 3 GB free". A failed build's report sends the
    log whole (MNG Launcher's build job): the site's reports 83 and 85 (2026-12-14) stopped writing into a work folder
    on an external disk and said only how much space was free there, not what kind of disk it was."""
    parts = []
    for name, folder in (('work folder', work), ('app folder', Path(app).parent if app else None)):
        if not folder:
            continue
        try:
            free = f'{round(shutil.disk_usage(existing(folder)).free / 1e9)} GB free'
        except OSError as e:
            free = f'free space unknown ({e.strerror or e})'
        parts.append(f'{name} {filesystem(folder) or "of an unknown type"}, {free}')
    return 'disks: ' + ('; '.join(parts) or 'none')
