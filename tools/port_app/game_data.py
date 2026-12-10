"""The RomFS image of a port's app as a signed bundle of its own: Tears of the Kingdom's build_app.py data_bundle and
data_bundle_info (Mario vs. Donkey Kong's build_mvdk.data_bundle is the same), for the ports packed through tools/port_app
(user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！").

Mario Kart 8 Deluxe's app carried its 12 GB merged RomFS loose in Resources/game/romfs: the app's seal hashed the image
at every packaging and the --deep check read it again (an express update: 283 s, 2026-12-09). Tears of the Kingdom's
app carries its image in Contents/Helpers/GameData-<version>.bundle, signed once in the work folder and kept while the
image is the same (the stamp beside it: size, modification time and the SHA-256 the image was verified with). The app's
seal records only that bundle's signature: codesign signs and checks an app (without --deep) by the cdhash of the
nested bundle, not by reading the files in it (tried 2026-12-10: a byte changed in a signed nested bundle, the app still
signs and checks, --deep refuses it; tests/test_port_game_data.py). The installed app's bundle stays when the new one is
the same (bundle.install_app: the same entry in both seals), so the image keeps its inode and times and the runtime's
record of its full hash (runtime/romfs.c proof_for, kept in the player's data folder) still holds.

    helper = game_data.data_bundle(image, sha256, work / 'build/data-bundles', version, bundle_id, logs)
    game_data.place(helper, app, game / 'romfs/romfs.bin')   # Contents/Helpers/GameData-<version>.bundle and the link

or, for an image extracted with its index (romfs.bin, index.json) in the work folder, the three steps in one:

    game_data.carry(app, work / 'extracted/<version>/romfs', <the image's place in the app>, version, bundle_id, work, pin)

The game opens the image through the link at its usual place and checks its SHA-256 itself, as before. build_app.py is
not imported (bundle.py says why); tests/test_port_game_data.py checks the two agree."""
import json
import os
from pathlib import Path
import plistlib
import shutil

from . import bundle
from .pipelines import run_logged, say

FORMAT = 2   # of the stamp beside a bundle in the work folder (build_app.data_bundle's: size, mtime_ns, sha256)
IMAGE = 'Contents/Resources/romfs.bin'   # the image in the bundle (build_app.adopt_game_data reads it there)


def info(bundle_id, version):
    """The bundle's Info.plist (build_app.data_bundle_info): a stamp is believed only for a bundle that has this one."""
    return plistlib.dumps(dict(
        CFBundleIdentifier=f'{bundle_id}.data.{version}', CFBundleName='Game data', CFBundlePackageType='BNDL',
        CFBundleShortVersionString=version, CFBundleVersion='1'))


def index_sha256(folder, pin=None):
    """The SHA-256 of the RomFS image in folder (romfs.bin): its extraction index's (index.json, written while the image
    was hashed), with the image of the size the index names, as the ports' scripts/prepare_runtime.py checks before it
    binds the runtime to the image (the runtime checks the image against this SHA-256 at its first start). pin, when the
    game has one ({'size', 'sha256'}): the index must name it. Raises ValueError saying what differs."""
    folder = Path(folder)
    try:
        index = json.loads((folder / 'index.json').read_text())
        size = (folder / 'romfs.bin').stat().st_size
    except (OSError, ValueError) as error:
        raise ValueError(f'{folder}: no extracted RomFS with its index ({error.__class__.__name__})') from None
    if not isinstance(index, dict) or index.get('status') != 'pass':
        raise ValueError(f'{folder / "index.json"}: the extraction did not finish')
    sha, named = index.get('romfs_sha256'), index.get('romfs_size')
    if not (isinstance(sha, str) and len(sha) == 64 and all(c in '0123456789abcdef' for c in sha)):
        raise ValueError(f'{folder / "index.json"} names no SHA-256 of the image')
    if pin is not None and (sha != pin['sha256'] or named != pin['size']):
        raise ValueError(f'{folder}: the RomFS is not the pinned one (another version of the game?)')
    if size != named:
        raise ValueError(f'{folder / "romfs.bin"} is not the size its index names')
    return sha


def stamp_of(image, sha256):
    """What a GameData bundle was made from: the image's size and modification time, and the SHA-256 it was verified with.
    Not its inode, which an APFS clone of the work folder changes (build_app.data_bundle: a clone signed all 16 GB again)."""
    s = os.stat(image)
    return {'format': FORMAT, 'size': s.st_size, 'mtime_ns': s.st_mtime_ns, 'sha256': sha256}


def why_again(helper, have, want):
    """The reason a GameData bundle is made again, as the packaging says it."""
    if not helper.exists():
        return 'there is none in this work folder'
    if have is None:
        return 'the bundle there is of another app or version, or its record cannot be read'
    if have.get('format') != want['format']:
        return 'its record is of another format'
    if have.get('sha256') != want['sha256']:
        return 'the game data is another version (its SHA-256 differs)'
    return 'the image was written again since it was signed (another size or modification time)'


def data_bundle(image, sha256, folder, version, bundle_id, logs):
    """The GameData bundle of the image (whose SHA-256 the packaging has verified), signed, at
    <folder>/GameData-<version>.bundle: kept when the stamp beside it names the same image, otherwise made and signed
    again (the image hashed once, a minute or two for 12 GB), the reason said."""
    if not isinstance(sha256, str) or len(sha256) != 64:
        raise ValueError(f'game data: no verified SHA-256 for {image}')
    helper = Path(folder) / f'GameData-{version}.bundle'
    stamp = helper.with_name(helper.name + '.json')
    want, plist = stamp_of(image, sha256), info(bundle_id, version)
    try:
        signed = (helper / 'Contents/_CodeSignature/CodeResources').is_file() and \
            (helper / 'Contents/Info.plist').read_bytes() == plist
        have = json.loads(stamp.read_text()) if signed else None
    except (OSError, ValueError):
        have = None
    if have == want:
        say('   game data: the signed bundle of the last packaging is kept (the same image)')
        return helper
    say(f'   game data: signed once in a bundle of its own (a minute or two; later packagings keep it): '
        f'{why_again(helper, have, want)}')
    stamp.unlink(missing_ok=True)
    seal(helper, image, plist, logs)
    tmp = stamp.with_name(f'{stamp.name}.{os.getpid()}.tmp')
    tmp.write_text(json.dumps(want) + '\n')
    tmp.replace(stamp)
    return helper


def seal(helper, image, plist, logs):
    """A GameData bundle at helper holding a clone of the image, signed and checked once here, where the image is hashed
    anyway (build_app.data_bundle); an app carrying it checks only its own seal."""
    helper, logs = Path(helper), Path(logs)
    helper.parent.mkdir(parents=True, exist_ok=True)
    for old in helper.parent.glob(helper.name + '.partial-*'):   # a stopped packaging's
        shutil.rmtree(old)
    tmp = helper.with_name(f'{helper.name}.partial-{os.getpid()}')
    bundle.clone_file(image, tmp / IMAGE)
    (tmp / 'Contents/Info.plist').write_bytes(plist)
    run_logged(['codesign', '--force', '--sign', '-', tmp], logs / 'sign-data.log')   # nested: not the app
    run_logged(['codesign', '--verify', '--strict', tmp], logs / 'verify-data.log')
    if helper.exists():
        shutil.rmtree(helper)
    tmp.rename(helper)
    return helper


def place(helper, app, link):
    """The GameData bundle in the app being assembled (Contents/Helpers, a clone) and the link the game opens the image by,
    at its usual place in the app (relative: the app moves; build_app's extracted/<version>/romfs/romfs.bin). The app is
    then signed without --deep, so the bundle keeps its own signature."""
    target = Path(app) / 'Contents/Helpers' / Path(helper).name
    if target.exists():
        shutil.rmtree(target)
    bundle.clone_tree(helper, target)
    link = Path(link)
    link.parent.mkdir(parents=True, exist_ok=True)
    if link.is_symlink() or link.is_file():
        link.unlink()
    link.symlink_to(os.path.relpath(target / IMAGE, link.parent))
    return target


def carry(app, romfs, link, version, bundle_id, work, pin=None, logs=None):
    """The image of the RomFS folder romfs (romfs.bin with its index.json) carried by the app being assembled as Tears of
    the Kingdom's is: its SHA-256 its index's, the pinned one when the game has a pin (index_sha256); its bundle made or
    kept in <work>/build/data-bundles (data_bundle, its codesign logs in logs, else <work>/logs); the bundle and the link
    at link, the image's place in the app, which replaces a clone make app put there (place). Returns the bundle in the
    work folder."""
    romfs, work = Path(romfs), Path(work)
    helper = data_bundle(romfs / 'romfs.bin', index_sha256(romfs, pin), work / 'build/data-bundles', version, bundle_id,
                         Path(logs) if logs else work / 'logs')
    place(helper, app, link)
    return helper
