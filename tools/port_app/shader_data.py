"""The startup shader seed and the precompiled Metal libraries of a port's app as a signed bundle of their own, and the
seed checked against its manifest with the digests recorded for it: Tears of the Kingdom's build_app.py check_seed,
seed_digests, shader_bundle, seal_shader_bundle and link_shader_data, for the ports packed through tools/port_app (user
2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！").

Mario Kart 8 Deluxe's app carried its seed (90,997 files) and its libraries loose in Resources/game/build: every
packaging cloned them into the new app, the app's seal listed each one, and the seed was only checked for being there
(build_mk8dx.seed_ready). Tears of the Kingdom's app carries them in Contents/Helpers/ShaderData-<version>.bundle,
signed once in the work folder and kept while they are the same; its seal then records only the bundle's signature, and
an unchanged bundle stays in the installed app (bundle.install_app). Every seed file is checked against seed-manifest.json,
a file whose identity is the one recorded in <seed>.verified.json with the digest it was checked with (the seed tool's
record_verified, games/totk/scripts/prepare_shader_seed.py) without being read again.

    manifest = shader_data.check_seed(seed, chain)
    helper = shader_data.shader_bundle(seed, libs, work / 'build/shader-bundles', version, bundle_id, logs)
    shader_data.place(helper, app, build)   # Contents/Helpers/ShaderData-<version>.bundle, build/shader-seed, build/shader-libs

The game reads them through the links at their usual places (build/shader-seed beside its build folder, build/shader-libs
beside its binary), and reads the seed where it is: the bundle is inside a signed app (totk_shader_seed.h
totk_seed_sealed, tests/test_port_seed_in_place.py). build_app.py is not imported (bundle.py says why);
tests/test_port_shader_data.py checks the two agree."""
from hashlib import sha256
import json
import os
from pathlib import Path
import plistlib
import shutil

from . import bundle
from .pipelines import run_logged, say

FORMAT = 1   # of the stamp beside a bundle in the work folder
SHADER_DATA = ('shader-seed', 'shader-libs')   # build/<name> in the app: links into its ShaderData bundle (build_app.SHADER_DATA)


class SeedProblem(ValueError):
    """The seed does not check out against its manifest."""


def file_sha256(path):
    h = sha256()
    with open(path, 'rb') as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
    return h.hexdigest()


def identity(path):
    """What a file is taken to be unchanged by (prepare_shader_seed.file_identity): device, inode, size, times."""
    s = os.stat(path)
    return [s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns]


def seed_digests(seed):
    """name -> SHA-256 for the seed files whose identity is still the one recorded with it (build_app.seed_digests)."""
    seed = Path(seed)
    try:
        record = json.loads(seed.with_name(seed.name + '.verified.json').read_text())
        if record.get('schema') != 1:
            return {}
        known = {}
        for name, entry in record['files'].items():
            try:
                if Path(name).name == name and entry[:-1] == identity(seed / name):
                    known[name] = entry[-1]
            except OSError:
                continue
        return known
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def record_verified(seed, files):
    """<seed>.verified.json: each file's identity with the digest it was just checked with (prepare_shader_seed.record_verified)."""
    seed = Path(seed)
    record = {'schema': 1, 'files': {name: identity(seed / name) + [digest] for name, digest in sorted(files.items())}}
    path = seed.with_name(seed.name + '.verified.json')
    tmp = path.with_name(path.name + '.tmp')
    tmp.write_text(json.dumps(record, separators=(',', ':')))
    tmp.replace(path)


def check_seed(seed, chain):
    """seed-manifest.json of the seed folder, every file it names checked (build_app.check_seed): the runtime's translation
    chain, safe names, each file's SHA-256 as the manifest gives it. A file still as it was recorded is not read again;
    when others were, the record is written again with them, so the next packaging reads none. Raises SeedProblem."""
    seed = Path(seed)
    try:
        manifest = json.loads((seed / 'seed-manifest.json').read_text())
        files = manifest['files']
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SeedProblem(f'no readable seed manifest in {seed}: {error}') from None
    if manifest.get('chain') != chain:
        raise SeedProblem(f"the seed is of the translation chain {manifest.get('chain')}, the runtime's is {chain}")
    if not isinstance(files, dict) or not files:
        raise SeedProblem('the seed manifest names no files')
    known, hashed = seed_digests(seed), 0
    for name, digest in files.items():
        if not isinstance(name, str) or Path(name).name != name or name in ('.', '..'):
            raise SeedProblem(f'unsafe file name in the seed manifest: {name!r}')
        if name not in known:
            try:
                known[name] = file_sha256(seed / name)
            except OSError as error:
                raise SeedProblem(f'{name}: {error}') from None
            hashed += 1
        if known[name] != digest:
            raise SeedProblem(f'{name}: SHA-256 {known[name][:16]}… is not the manifest\'s {str(digest)[:16]}…')
    if hashed:
        record_verified(seed, {name: known[name] for name in files})
    say(f'   shader seed: {len(files):,} files checked against its manifest ({hashed:,} read, the rest by their recorded digests)')
    return manifest


def stamp_of(seed, libs):
    """What a ShaderData bundle was made from: each seed file's and each library's name, size and modification time
    (build_app.shader_bundle; a library compiled again by another Metal compiler keeps its name, so its time counts too)."""
    def listing(paths):
        h = sha256()
        for p in paths:
            s = p.stat()
            h.update(f'{p.name} {s.st_size} {s.st_mtime_ns}\n'.encode())
        return h.hexdigest()
    seed_files = sorted(p for p in Path(seed).iterdir() if p.is_file()) if seed else []
    return {'format': FORMAT, 'seed': listing(seed_files), 'libs': listing(sorted(Path(p) for p in libs))}


def shader_bundle(seed, libs, folder, version, bundle_id, logs):
    """The ShaderData bundle of the seed folder (None: no seed) and the library files, signed, at
    <folder>/ShaderData-<version>.bundle (build_app.shader_bundle): kept when the stamp beside it says it was made from
    the same files, otherwise made and signed again, the reason said."""
    helper = Path(folder) / f'ShaderData-{version}.bundle'
    stamp = helper.with_name(helper.name + '.json')
    want = stamp_of(seed, libs)
    try:
        have = json.loads(stamp.read_text()) if (helper / 'Contents/_CodeSignature/CodeResources').is_file() else None
    except (OSError, ValueError):
        have = None
    if have == want:
        say('   shader data: the signed bundle of the last packaging is kept (the same seed and libraries)')
        return helper
    say('   shader data: the bundle is made and signed again (about a minute): ' + (
        'there is none in this work folder' if have is None else
        'files of the shader seed changed' if have.get('seed') != want['seed'] else
        'the shader libraries changed' if have.get('libs') != want['libs'] else 'its record is of another format'))
    stamp.unlink(missing_ok=True)
    seal(helper, seed, libs, version, bundle_id, logs)
    stamp.write_text(json.dumps(want) + '\n')
    return helper


def seal(helper, seed, libs, version, bundle_id, logs):
    """A ShaderData bundle at helper from the seed folder and the library files, signed and checked
    (build_app.seal_shader_bundle). The Mac's pipeline files an older seed kept (pipelines-*) stay out: build/pipelines
    holds them."""
    helper, logs = Path(helper), Path(logs)
    helper.parent.mkdir(parents=True, exist_ok=True)
    for old in helper.parent.glob(helper.name + '.partial-*'):   # a stopped packaging's
        shutil.rmtree(old)
    tmp = helper.with_name(f'{helper.name}.partial-{os.getpid()}')
    res = tmp / 'Contents/Resources'
    res.mkdir(parents=True)
    if seed:
        bundle.clone_tree(seed, res / 'shader-seed')
        for old in (res / 'shader-seed').glob('pipelines-*'):
            old.unlink()
    (res / 'shader-libs').mkdir()
    for lib in libs:
        bundle.clone_file(lib, res / 'shader-libs' / Path(lib).name)
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=f'{bundle_id}.shaders.{version}', CFBundleName='Startup shaders', CFBundlePackageType='BNDL',
        CFBundleShortVersionString=version, CFBundleVersion='1')))
    run_logged(['codesign', '--force', '--sign', '-', tmp], logs / 'sign-shaders.log')   # nested: not the app
    run_logged(['codesign', '--verify', '--strict', tmp], logs / 'verify-shaders.log')
    if helper.exists():
        shutil.rmtree(helper)
    tmp.rename(helper)
    return helper


def place(helper, app, build):
    """The ShaderData bundle in the app being assembled (Contents/Helpers, as clones) and the links the game reads it by,
    build/shader-seed and build/shader-libs (relative: the app moves; build_app.place_shader_bundle, link_shader_data).
    The app is then signed without --deep, so the bundle keeps its own signature."""
    target = Path(app) / 'Contents/Helpers' / Path(helper).name
    if target.exists():
        shutil.rmtree(target)
    bundle.clone_tree(helper, target)
    inside = target / 'Contents/Resources'
    for name in SHADER_DATA:
        if not (inside / name).is_dir():
            continue
        link = Path(build) / name
        link.parent.mkdir(parents=True, exist_ok=True)
        if link.is_symlink() or link.is_file():
            link.unlink()
        elif link.is_dir():
            shutil.rmtree(link)
        link.symlink_to(os.path.relpath(inside / name, link.parent))
    return target
