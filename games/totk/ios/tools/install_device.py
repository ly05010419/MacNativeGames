#!/usr/bin/env python3
"""Sign the unsigned TOTK (or Breath of the Wild) app with your own Xcode team and install it on an iPhone / iPad / Vision Pro.

A free (Personal Team) Apple ID signs for 7 days, a paid membership for a year: run this again to renew. Reinstalling
with the same team and bundle identifier keeps the saves and the shader cache (they are in the app's Documents).

  python3 games/totk/ios/tools/install_device.py "Tears of the Kingdom.ipa" --device "Jack iPhone"

Animal Crossing's app (games/acnh/ios/tools/build_ipa.py) is built from the same sources as TOTK.app and installs the same
way, its game data with --game-data <work>/prepared/update/romfs/romfs.bin.

An IPA built with --ios-game-data documents carries no 17 GB game image: pass --game-data <work>/totk/extracted/v143/
romfs/romfs.bin and it is copied once into the app's Documents/GameData in 1 GiB parts (devicectl drops the connection on
one file that size); a later install skips it while the device holds the same image (romfs.sha256 there).

Xcode needs your Apple ID (Xcode > Settings > Accounts). The provisioning profile comes from a throwaway Xcode project
built with the same bundle identifier and entitlements (-allowProvisioningUpdates registers the device and the App ID).
"""
import argparse, time, hashlib, json, os, plistlib, re, shutil, subprocess, sys, tempfile, threading, zipfile
from datetime import timezone
from pathlib import Path

ENTITLEMENT = 'com.apple.developer.kernel.increased-memory-limit'
CACHE = Path.home()/'Library/Caches/MacNativeGames/ios-signing'

def xcodegen():
    """The pinned XcodeGen of the repository's tools/deps (downloaded once per Mac; no Homebrew)."""
    sys.path.insert(0, os.environ.get('MNG_REPO') or str(Path(__file__).resolve().parents[4]))
    from tools.deps import program
    return program('xcodegen')

def run(cmd, **kw): return subprocess.run([str(x) for x in cmd], check=True, **kw)

def profile_plist(prov):
    """The provisioning profile's plist. Not `security cms -D`: it imports the signer's certificates into the login
    keychain, a write to the system disk that the confined install refuses ("cert import failed: Operation not
    permitted", 2026-11-16). openssl checks the CMS signature over the content and writes nothing."""
    return subprocess.run(['openssl','smime','-inform','der','-verify','-noverify','-in',str(prov)],
                          check=True, capture_output=True).stdout
def out(cmd): return subprocess.run([str(x) for x in cmd], check=True, capture_output=True, text=True).stdout

def teams():
    pems = out(['security','find-certificate','-a','-c','Apple Development','-p'])
    found = set()
    for pem in re.findall(r'-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----', pems, re.S):
        subject = subprocess.run(['openssl','x509','-noout','-subject'], input=pem, capture_output=True, text=True).stdout
        if m := re.search(r'OU\s*=\s*([A-Z0-9]{10})', subject): found.add(m.group(1))
    return sorted(found)

def devices():
    with tempfile.NamedTemporaryFile(suffix='.json') as f:
        run(['xcrun','devicectl','list','devices','--json-output',f.name], capture_output=True)
        return [d for d in json.load(open(f.name))['result']['devices']
                if d.get('hardwareProperties',{}).get('platform') in ('iOS', 'visionOS')]

def pick_device(name):
    devs = devices()
    match = [d for d in devs if name in (d['deviceProperties'].get('name'), d['identifier'], d['hardwareProperties'].get('udid'))] if name else devs
    if len(match) != 1:
        listed = '\n'.join(f"  {d['deviceProperties'].get('name')} ({d['hardwareProperties'].get('marketingName')})" for d in devs)
        sys.exit(f"choose the device with --device <name>:\n{listed}" if devs else 'no paired iPhone / iPad / Vision Pro found: pair it with this Mac and enable Developer Mode')
    return match[0]

# What xcodebuild says when the team has no device to make a development profile for (a free Apple ID before its first
# device is registered, #2268)
NO_DEVICE = ('has no devices from which to generate a provisioning profile', 'Your team has no devices',
             'No profiles for')

def same_or_write(path, data):
    if not path.is_file() or path.read_bytes() != data: path.write_bytes(data)

def profile(team, bundle_id, udid, platform='ios', extra=()):
    """Build an empty app with the game's bundle identifier and entitlements; Xcode makes the profile for it."""
    vision = platform == 'visionos'
    project_platform = 'visionOS' if vision else 'iOS'
    sdk = 'xros' if vision else 'iphoneos'
    proj = CACHE/(bundle_id + ('.visionos' if vision else '')); proj.mkdir(parents=True, exist_ok=True)
    # written only when they change: Xcode refuses an entitlements file newer than its last build of it (2026-11-20)
    same_or_write(proj/'main.m', b'int main(void) { return 0; }\n')
    same_or_write(proj/'TOTK.entitlements', plistlib.dumps({ENTITLEMENT: True, **{k: True for k in extra}}))
    same_or_write(proj/'project.yml', f'''name: TOTKSigning
options: {{deploymentTarget: {{{project_platform}: "26.0"}}}}
targets:
  TOTK:
    type: application
    platform: {project_platform}
    sources: [main.m]
    settings:
      GENERATE_INFOPLIST_FILE: YES
      PRODUCT_BUNDLE_IDENTIFIER: {bundle_id}
      DEVELOPMENT_TEAM: {team}
      CODE_SIGN_STYLE: Automatic
      CODE_SIGN_ENTITLEMENTS: TOTK.entitlements
      CODE_SIGN_ALLOW_ENTITLEMENTS_MODIFICATION: YES   # only this empty app; a rebuild saw the file as modified (2026-11-20)
'''.encode())
    run([xcodegen(),'generate','--quiet'], cwd=proj)
    derived = proj/'derived'
    log = proj/'xcodebuild.log'

    def build(destination, *extra):
        with log.open('w') as f:
            return subprocess.run(['xcodebuild','-project','TOTKSigning.xcodeproj','-scheme','TOTK','-configuration','Debug',
                                   '-destination',destination,'-derivedDataPath',str(derived),
                                   '-allowProvisioningUpdates',*extra,'build'],
                                  cwd=proj, stdout=f, stderr=subprocess.STDOUT)
    # A generic destination first (3b1aef95): naming the device makes Xcode copy its system symbols into
    # ~/Library/Developer/Xcode/iOS DeviceSupport, several GB a device on the system disk. Only a team without this
    # device (a free Apple ID's first install, #2268: "Your team has no devices from which to generate a provisioning
    # profile") needs the device named, with -allowProvisioningDeviceRegistration so Xcode registers it.
    r = build(f'generic/platform={project_platform}')
    if r.returncode and 'is not installed' in log.read_text(errors='replace'):
        # A destination asks for Xcode's platform component (Xcode › Settings › Components: "iOS 26.2 is not installed",
        # 2026-11-20); the SDK alone builds the empty app, and automatic signing makes the profile for the team's devices
        with log.open('w') as f:
            r = subprocess.run(['xcodebuild','-project','TOTKSigning.xcodeproj','-target','TOTK','-configuration','Debug',
                                '-sdk',sdk,f'SYMROOT={derived/"Build/Products"}',f'OBJROOT={derived/"obj"}',
                                '-allowProvisioningUpdates','-allowProvisioningDeviceRegistration','build'],
                               cwd=proj, stdout=f, stderr=subprocess.STDOUT)
    if r.returncode and any(m in log.read_text(errors='replace') for m in NO_DEVICE):
        print(f'Your team has no {project_platform} device yet: registering this one ({udid}). Xcode copies its system '
              'symbols to ~/Library/Developer/Xcode/iOS DeviceSupport (several GB); they can be deleted afterwards.', flush=True)
        r = build(f'platform={project_platform},id={udid}', '-allowProvisioningDeviceRegistration')
    if r.returncode:
        errors = [l for l in log.read_text(errors='replace').splitlines() if 'error:' in l]
        sys.exit('Xcode could not make a provisioning profile:\n' + '\n'.join(errors[-8:]) + f'\nfull log: {log}')
    app = derived/f'Build/Products/Debug-{sdk}/TOTK.app'
    return app/'embedded.mobileprovision', app

def identity_of(signed_app):
    """The SHA-1 of the certificate Xcode signed the empty app with: the same identity signs the game."""
    with tempfile.TemporaryDirectory() as d:
        run(['codesign','-d','--extract-certificates='+d+'/cert','-v',signed_app], capture_output=True)
        der = Path(d+'/cert0').read_bytes()
    return hashlib.sha1(der).hexdigest().upper()

PART = 1 << 30

class Progress:
    """What a copy to the device has done, for the player (user 2026-11-03: every iOS install shows its progress, the game
    data and the shaders alike): after each part, the GiB done of the total, the percentage, the speed and the time
    left; in a terminal also a line refreshed every second while a part is on its way (devicectl says nothing while it
    copies, so that line estimates from the speed measured so far). A log file gets the per-part lines only."""
    def __init__(self, label, total):
        self.label, self.total, self.done, self.t0, self.copied = label, max(total, 1), 0, time.time(), 0
        self.t_sent = self.t0   # when the last part sent finished: the speed is over whole parts, not one on its way
        self.live = sys.stdout.isatty()
    def _speed(self):   # bytes per second over the parts sent this run (parts already there do not count)
        el = self.t_sent - self.t0
        return self.copied / el if el > 1 and self.copied else 0
    def _left(self, done):
        s = self._speed()
        if not s: return '…'
        sec = int((self.total - done) / s); return f'{sec // 60} min {sec % 60:02d} s' if sec >= 60 else f'{sec} s'
    def line(self, done, note=''):
        return (f'  {self.label}: {done / 2**30:.1f} / {self.total / 2**30:.1f} GiB ({100 * done / self.total:.0f}%)'
                + (f', {self._speed() / 2**20:.0f} MB/s, about {self._left(done)} left' if self._speed() else '') + (f'  {note}' if note else ''))
    def part(self, what, nbytes, run):
        """run() copies one part of nbytes; in a terminal the line moves while it does."""
        stop = threading.Event(); start = time.time()
        def tick():
            while not stop.wait(1):
                guess = min(nbytes, int(self._speed() * (time.time() - start))) if self._speed() else 0
                print('\r' + self.line(self.done + guess, f'{what}: {time.time() - start:.0f} s') + '   ', end='', flush=True)
        ticker = threading.Thread(target=tick, daemon=True)
        if self.live: ticker.start()
        try: run()
        finally:
            stop.set()
            if self.live: ticker.join(); print('\r', end='')
        self.done += nbytes; self.copied += nbytes; self.t_sent = time.time()
        print(self.line(self.done, what) + '   ', flush=True)
    def skip(self, what, nbytes):
        self.done += nbytes; print(self.line(self.done, what + ' already there') + '   ', flush=True)
def device_files(dev, bundle_id, sub):
    """{name: size} of the app's Documents/<sub> on the device, {} when there is none. A device that cannot be reached is
    an error, not "nothing there": taken as empty, an install began copying the 16 GiB again and marked the copy on the
    device stale before failing (2026-10-23, the phone had locked)."""
    with tempfile.NamedTemporaryFile(suffix='.json') as f:
        r = subprocess.run(['xcrun','devicectl','device','info','files','--device',dev,'--domain-type','appDataContainer',
                            '--domain-identifier',bundle_id,'--subdirectory',sub,'--no-recurse','--json-output',f.name], capture_output=True)
        if r.returncode:
            # A readable Documents folder alone says nothing about an existing child's permissions or availability.
            # Only the immediate parent's successful listing can prove that this exact leaf is absent.
            if sub != 'Documents':
                folder = Path(sub)
                if folder.name not in device_files(dev, bundle_id, folder.parent.as_posix()): return {}
            sys.exit(f'cannot read {sub} on the device (is it connected by cable and unlocked?): {r.stderr.decode(errors="replace").strip()[-300:]}')
        try:
            report = json.loads(Path(f.name).read_text())
            files = report['result']['files']
            if report.get('error') or not isinstance(files, list): raise ValueError('not a successful file listing')
        except (OSError, ValueError, KeyError, TypeError):
            sys.exit(f'cannot read {sub} on the device: invalid file listing; no absence was confirmed')
    return {Path(x.get('relativePath', x.get('name', ''))).name: x.get('metadata', {}).get('size', 0) for x in files}   # devicectl's JSON

def _parse_tracked_done(marker, copying, parts):
    """Parse completed part indices from 'copying <sha> <size> done=<csv>'; None if not a valid tracked marker."""
    prefix = copying + ' done='
    if not marker or not marker.startswith(prefix):
        return None
    rest = marker[len(prefix):]
    if not rest:
        return set()
    done = set()
    for tok in rest.split(','):
        if not tok.isdigit():
            return None
        idx = int(tok)
        if idx < 0 or idx >= parts:
            return None
        done.add(idx)
    return done


def _format_tracked_marker(copying, done_parts):
    return f'{copying} done={",".join(str(i) for i in sorted(done_parts))}'


def push_split_image(dev, bundle_id, image, dest_sub, label):
    """Push a RomFS image (main or add-on content) into Documents/<dest_sub> as romfs.bin.000, .001, ..., then
    romfs.sha256 naming it, so the next install skips it. While copying, the marker says "copying <sha256> <size> done=..."
    recording each part completed for this SHA so an interrupted swap cannot reuse equal-sized parts from an older image."""
    sha = json.loads((image.parent/'index.json').read_text())['romfs_sha256']
    size = image.stat().st_size; parts = max(1, (size + PART - 1) // PART)
    have = device_files(dev, bundle_id, dest_sub)
    expected_sizes = {f'romfs.bin.{i:03d}': min(PART, size - i * PART) for i in range(parts)}
    # the size too, so the game's boot screen shows how far the copy is and starts when it is done (ios/Sources/main.m
    # game_data_ready; user 2026-11-19: "传输的时候 有进度")
    copying = f'copying {sha} {size}'
    marker = None
    marker_size = have.get('romfs.sha256')
    if marker_size and marker_size <= 4096:
        with tempfile.TemporaryDirectory() as d:
            got = Path(d)/'romfs.sha256'
            r = subprocess.run(['xcrun','devicectl','device','copy','from','--device',dev,'--domain-type','appDataContainer',
                                '--domain-identifier',bundle_id,'--source',f'{dest_sub}/romfs.sha256','--destination',got], capture_output=True)
            if r.returncode or not got.is_file():
                sys.exit(f'{label}: cannot read the existing image marker; keep the device unlocked and connected, then retry')
            marker = got.read_text().strip()
    if marker == sha and all(have.get(name) == length for name, length in expected_sizes.items()):
        print(f'{label}: the device already has this image'); return
    # Equal lengths alone cannot identify an image. Only a tracked marker ('copying <sha> <size> done=...') or an
    # already-committed marker (marker == sha) can skip complete parts; legacy untracked copying markers without done=
    # degrade safely to a full transfer so an interrupted package swap can never keep stale equal-sized parts.
    tracked_done = _parse_tracked_done(marker, copying, parts)
    if tracked_done is not None:
        done_parts = {i for i in tracked_done if have.get(f'romfs.bin.{i:03d}') == expected_sizes[f'romfs.bin.{i:03d}']}
        resume = bool(done_parts)
        initial_marker = None
    elif marker == sha:
        done_parts = {i for i in range(parts) if have.get(f'romfs.bin.{i:03d}') == expected_sizes[f'romfs.bin.{i:03d}']}
        resume = True
        initial_marker = copying
    else:
        done_parts = set()
        resume = False
        initial_marker = _format_tracked_marker(copying, done_parts)
    print(f'{label}: copying {size / 2**30:.1f} GiB in {parts} parts (once; later installs keep it)' +
          (', going on from the parts already there' if resume else ''), flush=True)
    with tempfile.TemporaryDirectory() as d, open(image, 'rb') as src:
        def copy(local, name):
            for attempt in range(3):
                r = subprocess.run(['xcrun','devicectl','device','copy','to','--device',dev,'--domain-type','appDataContainer',
                                    '--domain-identifier',bundle_id,'--source',str(local),'--destination',f'{dest_sub}/{name}'],
                                   capture_output=True, text=True)
                if r.returncode == 0: return
                print(f'  {name}: copy failed (attempt {attempt + 1} of 3): {(r.stderr or r.stdout).strip().splitlines()[-1:]}', flush=True)
                time.sleep(10)
            sys.exit(f'{label}: {name} could not be copied (keep the device unlocked and connected); run this again to go on from there')
        if initial_marker is not None:
            (Path(d)/'romfs.sha256').write_text(initial_marker + '\n'); copy(Path(d)/'romfs.sha256', 'romfs.sha256')   # until every part is there
        prog = Progress('game data', size) if label == 'game data' else Progress(label, size)
        for i in range(parts):
            part = Path(d)/f'romfs.bin.{i:03d}'; length = min(PART, size - i * PART)
            if i in done_parts and have.get(part.name) == length:
                src.seek(length, os.SEEK_CUR); prog.skip(f'part {i + 1}/{parts}', length); continue
            part.write_bytes(src.read(PART)); prog.part(f'part {i + 1}/{parts}', length, lambda: copy(part, part.name)); part.unlink()
            done_parts.add(i)
            if len(done_parts) < parts:
                (Path(d)/'romfs.sha256').write_text(_format_tracked_marker(copying, done_parts) + '\n')
                copy(Path(d)/'romfs.sha256', 'romfs.sha256')
        (Path(d)/'romfs.sha256').write_text(sha + '\n'); copy(Path(d)/'romfs.sha256', 'romfs.sha256')

def push_game_data(dev, bundle_id, image):
    """The RomFS image into Documents/GameData as romfs.bin.000, .001, ... (ios/Sources/main.m reads it there)."""
    push_split_image(dev, bundle_id, image, 'Documents/GameData', 'game data')

def external_aoc_packs(app):
    """Pack indices in GameData/aoc/ whose runtime-index.bin is bundled while romfs.bin stays outside in Documents."""
    aoc = app / 'GameData/aoc'
    if not aoc.is_dir(): return []
    return sorted(p.name for p in aoc.iterdir()
                  if p.is_dir() and (p / 'runtime-index.bin').is_file() and not (p / 'romfs.bin').is_file())

def push_aoc_data(dev, bundle_id, aoc_dir, packs):
    """Push external add-on content RomFS images into Documents/GameData/aoc/<index>/ as 1 GiB parts."""
    for idx in packs:
        img = aoc_dir / idx / 'romfs.bin'
        if not img.is_file():
            sys.exit(f'add-on content {idx}: missing {img}')
        push_split_image(dev, bundle_id, img, f'Documents/GameData/aoc/{idx}', f'add-on content {idx}')

def write_pack(seed, names, d, folder, size, done):
    """The files `names` of `seed` as one stream (ios/Sources/main.m seed_unpack: "TOTKPACK1", then per file a u16 name
    length, the name, a u64 size and the bytes, a zero name length last) in parts of `size` bytes, d/<folder>.pack.NNN;
    done(path) is called with each part once it is complete."""
    part, out, n = 0, None, 0
    def roll():
        nonlocal part, out, n
        if out:
            out.close(); done(d/f'{folder}.pack.{part:03d}'); part += 1
        out = open(d/f'{folder}.pack.{part:03d}', 'wb'); n = 0
    def write(b):
        nonlocal n
        while b:
            if n >= size: roll()
            k = min(len(b), size - n); out.write(b[:k]); n += k; b = b[k:]
    roll(); write(b'TOTKPACK1')
    for name in names:
        raw = name.encode()
        write(len(raw).to_bytes(2, 'little') + raw + (seed/name).stat().st_size.to_bytes(8, 'little'))
        write((seed/name).read_bytes())
    write((0).to_bytes(2, 'little'))
    out.close(); done(d/f'{folder}.pack.{part:03d}')

def check_pipelines(dev, seed, allow):
    """The app's pipelines against the device's GPU (device_pipelines.seed_check): stops on pipelines for other GPUs only
    (an iPhone got an iPad's on 2026-11-01 and filled its own for minutes), unless allow; says so when there are none."""
    if dev['hardwareProperties'].get('platform') != 'iOS' or not Path(seed).is_dir(): return
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from device_pipelines import GPU_BY_PRODUCT, seed_check
    product = dev['hardwareProperties'].get('productType', '?'); arch = GPU_BY_PRODUCT.get(product)
    if not arch: print(f'pipelines: {product} is not in device_pipelines.py GPU_BY_PRODUCT; not checked'); return
    state, line = seed_check(seed, arch)
    print(line if state != 'none' else 'warning: ' + line)
    if state == 'wrong' and not allow: sys.exit(line + ' (or pass --allow-device-fill)')

def seed_beside(ipa, app):
    """The startup shaders build_ipa.py --image-outside leaves beside the IPA or .app (<name>-shader-seed), when the app
    carries none of its own: an .ipa (the README's install) as well as an unsigned .app folder. None otherwise."""
    seed = ipa.with_name(ipa.stem + '-shader-seed')
    return seed if not (app/'GameData/shader-seed').is_dir() and (seed/'fingerprint.txt').is_file() else None

def push_seed(dev, bundle_id, seed):
    """The startup shaders of an app built with --ios-game-data documents (<app>-shader-seed beside it) into Documents/
    GameData as one stream in 1 GiB parts (<folder>.pack.000, ...), then shader-seed.txt naming the folder; the app unpacks
    them on its next start (ios/Sources/main.m seed_unpack). devicectl copying the folder itself stopped after ~25,000 of
    its 128,000 files over the cable (2026-10-23). Skipped while the device has this content (fingerprint.txt)."""
    fp = (seed/'fingerprint.txt').read_text().strip()
    with tempfile.TemporaryDirectory(dir=seed.parent) as d:   # beside the seed: 1 GiB parts, not on the system disk
        got = Path(d)/'shader-seed.txt'
        r = subprocess.run(['xcrun','devicectl','device','copy','from','--device',dev,'--domain-type','appDataContainer',
                            '--domain-identifier',bundle_id,'--source','Documents/GameData/shader-seed.txt','--destination',got], capture_output=True)
        lines = got.read_text().split('\n') if r.returncode == 0 and got.is_file() else []
        have = device_files(dev, bundle_id, 'Documents/GameData')
        if len(lines) >= 2 and lines[1].strip() == fp and (lines[0] in have or f'{lines[0]}.pack.000' in have):
            print('shaders: the device already has these'); return
        folder = f'shader-seed-{fp[:12]}-{int(time.time())}'
        names = sorted(p.name for p in seed.iterdir() if p.is_file())
        total = sum((seed/n).stat().st_size for n in names)
        # The shaders' own files go as image parts (<folder>.img.NNN, seed_image.py), read in place on the device
        # (totk_seed_image.h); the few others as the pack the app unpacks (2026-11-13: the device unpacked about 128,000
        # files after every update and removed the last seed's 128,000).
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from seed_image import image_names, write_parts
        imaged = image_names(names); loose = sorted(set(names) - set(imaged))
        image = sum((seed/n).stat().st_size + 16 + 24 + len(n.encode()) for n in imaged)   # write_parts' data, alignment, index
        pack = 9 + sum(2 + len(n.encode()) + 8 + (seed/n).stat().st_size for n in loose) + 2   # write_pack's stream
        parts = (pack + PART - 1) // PART + (image + PART - 1) // PART
        print(f'shaders: copying {len(names)} files, {total / 2**30:.1f} GiB: {len(imaged)} in image parts and {len(loose)} '
              f'in a pack, {parts} parts in all (once per shader list; later installs keep them)', flush=True)
        prog = Progress('shaders', pack + image); made = [0]
        print(f'  shaders: making part 1/{parts} from the shader files …', flush=True)
        def copy(local, name):
            run(['xcrun','devicectl','device','copy','to','--device',dev,'--domain-type','appDataContainer','--domain-identifier',
                 bundle_id,'--source',local,'--destination',f'Documents/GameData/{name}'], capture_output=True)
        # until every part is there; with the parts' size, for the game's boot screen (main.m game_data_ready)
        got.write_text(f'stale {pack + image}\n'); copy(got, 'shader-seed.txt')
        def push(local):   # each part as it is complete (making a part reads ~1 GiB of shader files first)
            made[0] += 1; n = local.stat().st_size
            prog.part(f'part {made[0]}/{parts}', n, lambda: copy(local, local.name)); local.unlink()
            if made[0] < parts: print(f'  shaders: making part {made[0] + 1}/{parts} from the shader files …', flush=True)
        write_parts(seed, imaged, Path(d)/folder, PART, push)
        write_pack(seed, loose, Path(d), folder, PART, push)
        got.write_text(f'{folder}\n{fp}\n'); copy(got, 'shader-seed.txt')

def wanted_entitlements(ipa):
    """The entitlements an app asks for beyond the increased memory limit (Info.plist MNGEntitlements, build_port_ipa.py
    Port.entitlements): Pokemon Legends: Arceus needs extended virtual addressing for its 32 GiB address region (2026-11-21)."""
    try:
        if ipa.is_dir(): raw = (ipa/'Info.plist').read_bytes()
        else:
            with zipfile.ZipFile(ipa) as z: raw = z.read('Payload/TOTK.app/Info.plist')
        want = plistlib.loads(raw).get('MNGEntitlements', [])
    except (OSError, KeyError, zipfile.BadZipFile, plistlib.InvalidFileException): want = []
    return tuple(k for k in want if isinstance(k, str) and k.startswith('com.apple.developer.kernel.'))


def built_bundle_id(ipa, team):
    """The identifier build_app.py gave the app (org.macnativegames.totk, or .botw for Breath of the Wild); a .app folder
    signed before carries it with the team suffix this script added."""
    try:
        if ipa.is_dir(): raw = (ipa/'Info.plist').read_bytes()
        else:
            with zipfile.ZipFile(ipa) as z: raw = z.read('Payload/TOTK.app/Info.plist')
        bid = plistlib.loads(raw).get('CFBundleIdentifier', '')
    except (OSError, KeyError, zipfile.BadZipFile, plistlib.InvalidFileException): bid = ''
    bid = bid.removesuffix('.' + team.lower())
    return bid if bid.startswith('org.macnativegames.') else 'org.macnativegames.totk'

def built_platform(ipa):
    """Choose signing from the app, so an iPad-compatible build on a Vision Pro still gets an iOS profile."""
    if ipa.is_dir(): raw = (ipa/'Info.plist').read_bytes()
    else:
        with zipfile.ZipFile(ipa) as z: raw = z.read('Payload/TOTK.app/Info.plist')
    info = plistlib.loads(raw)
    return 'visionos' if info.get('DTPlatformName') == 'xros' or 'XROS' in info.get('CFBundleSupportedPlatforms', []) else 'ios'

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('ipa', type=Path, help='the unsigned IPA (or .app folder) from build_app.py --platform ios or visionos')
    ap.add_argument('--device', help='device name (as in Finder) or identifier; needed when several are paired')
    ap.add_argument('--team', help='Apple team ID (default: the only team with an Apple Development certificate)')
    ap.add_argument('--bundle-id', help='default: the build\'s identifier (org.macnativegames.totk or .botw) + .<team>, so it is free to register on your team')
    ap.add_argument('--game-data', type=Path, help='romfs.bin (index.json beside it) for an IPA built with --ios-game-data documents')
    ap.add_argument('--aoc-data', type=Path, help='aoc/ folder holding <index>/romfs.bin (+ index.json) for external add-on content packs (defaults to ../aoc beside --game-data when needed)')
    ap.add_argument('--allow-device-fill', action='store_true', help='install although the app carries pipelines for other GPUs only (the first start then builds them on the device)')
    ap.add_argument('--wifi', action='store_true', help='install on an iPhone / iPad that is not on the cable (slow; 14 GiB of game data over Wi-Fi took about 2 minutes per GiB and dropped)')
    a = ap.parse_args()
    team = a.team or (lambda t: t[0] if len(t) == 1 else sys.exit(
        f'choose the team with --team: {", ".join(t)}' if t else 'no Apple Development certificate: add your Apple ID in Xcode > Settings > Accounts'))(teams())
    bundle_id = a.bundle_id or f'{built_bundle_id(a.ipa, team)}.{team.lower()}'
    dev = pick_device(a.device)
    udid = dev['hardwareProperties']['udid']
    if (dev['hardwareProperties'].get('platform') != 'visionOS' and not a.wifi
            and dev.get('connectionProperties', {}).get('transportType') == 'localNetwork'):
        sys.exit(f"{dev['deviceProperties'].get('name')} is connected over Wi-Fi: connect it with the cable (unlocked) and run "
                 "this again; --wifi installs over Wi-Fi anyway (slow, and a copy of the game data can drop)")
    print(f"team {team}, bundle {bundle_id}, device {dev['deviceProperties'].get('name')} ({udid})")

    print('provisioning profile: asking Xcode')
    platform = built_platform(a.ipa)
    if platform == 'visionos' and dev['hardwareProperties'].get('platform') != 'visionOS':
        sys.exit('this is a native Vision Pro app: choose a paired Vision Pro with --device')
    extra = wanted_entitlements(a.ipa)
    prov, signed = profile(team, bundle_id, udid, platform, extra)
    info = plistlib.loads(profile_plist(prov))
    if udid not in info.get('ProvisionedDevices', []) and not info.get('ProvisionsAllDevices'):
        sys.exit('this device is not registered in the provisioning profile; register it with your Apple developer team first')
    ents = info['Entitlements']
    if not ents.get(ENTITLEMENT):
        print(f'warning: your team cannot grant {ENTITLEMENT}; iOS may close the game when it runs out of memory')
    for k in extra:
        if not ents.get(k): print(f'warning: your team cannot grant {k}, which this game asks for')
    expires = info['ExpirationDate'].replace(tzinfo=timezone.utc).astimezone()  # plistlib returns naive UTC
    print(f"provisioning profile valid until {expires:%Y-%m-%d %H:%M} local time (run this again before then)")

    # Unpack once per IPA; later runs only re-sign. 16 GiB of game data is signed in place.
    work = a.ipa.with_suffix('.signed'); stamp = work/'.ipa-mtime'
    app = work/'Payload/TOTK.app'
    if a.ipa.is_dir():   # an unsigned .app (build_app.py -o X.app): signed where it is, a build's own output (no copy)
        app = a.ipa.resolve(); work.mkdir(exist_ok=True)
    elif not stamp.is_file() or stamp.read_text() != str(a.ipa.stat().st_mtime_ns):
        print(f'unpacking {a.ipa.name}')
        shutil.rmtree(work, ignore_errors=True); work.mkdir()
        run(['ditto','-x','-k',a.ipa,work])
        stamp.write_text(str(a.ipa.stat().st_mtime_ns))
    plist = app/'Info.plist'
    infoplist = plistlib.loads(plist.read_bytes()); infoplist['CFBundleIdentifier'] = bundle_id
    plist.write_bytes(plistlib.dumps(infoplist, fmt=plistlib.FMT_BINARY))
    shutil.copy2(prov, app/'embedded.mobileprovision')
    entfile = work/'entitlements.plist'
    entfile.write_bytes(plistlib.dumps({k: ents[k] for k in ('application-identifier','com.apple.developer.team-identifier',
                                                                'get-task-allow', ENTITLEMENT, *extra) if k in ents}))
    # Before the slow part: the shaders this install pushes carry this device's pipelines (device_pipelines.seed_check)
    check_pipelines(dev, seed_beside(a.ipa, app) or app/'GameData/shader-seed', a.allow_device_fill)
    print('signing (a few minutes: every game file is hashed)')
    run(['codesign','--force','--sign',identity_of(signed),'--entitlements',entfile,'--generate-entitlement-der',app])
    print('installing over Wi-Fi' if dev['hardwareProperties'].get('platform') == 'visionOS' else 'installing (a few minutes over the cable)')
    run(['xcrun','devicectl','device','install','app','--device',dev['identifier'],app])
    if a.game_data: push_game_data(dev['identifier'], bundle_id, a.game_data)
    needed_aoc = external_aoc_packs(app)
    aoc_dir = a.aoc_data or (a.game_data.parent.parent / 'aoc' if a.game_data and needed_aoc and (a.game_data.parent.parent / 'aoc').is_dir() else None)
    if aoc_dir and needed_aoc: push_aoc_data(dev['identifier'], bundle_id, aoc_dir, needed_aoc)
    if seed := seed_beside(a.ipa, app):
        push_seed(dev['identifier'], bundle_id, seed)
    management = 'Device Management' if dev['hardwareProperties'].get('platform') == 'visionOS' else 'VPN & Device Management'
    print(f'installed. First time on this device: Settings > General > {management} > trust your Apple ID.')

if __name__ == '__main__': main()
