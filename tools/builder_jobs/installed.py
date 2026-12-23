"""The game apps this Mac already has, for MNG Launcher's list (user 2026-11-12: "目录规范要和 launcher 统一 这样用launcher的
时候 就可以极速打包了"): every Mac app of a game this repository builds that macOS knows (LaunchServices) and that is still
there, plus those in the Launcher's apps folder, each with the update it needs (update_runtime.py --plan): an installed
game is updated in place, with the work folder it records, by the fastest update that fits. An app taken off the list
(forget, user 2026-12-13) stays off whatever finds it, until a build into it.

Contract: apps(apps_dir) returns a list of dicts {app, name, game, version, kind, reason, work, commit, current, shaders};
it never raises. shaders is the App's MNGShaders: 'title' for a quick App (only the title's shaders), else 'full'.
kind is express, fast, full or error (update_runtime.plan). current: an update would bring nothing new, because the App
is of the newest code or of one that makes the same App of its game (current(); tools/game_code.py)."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
import plistlib
import re
import subprocess
import sys
from pathlib import Path

from tools import game_code
from tools.builder_jobs import repo

LSREGISTER = ('/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister')
OOT_BUNDLE = 'org.macnativegames.oot'   # games/oot/build.py
FEFW_BUNDLE = 'org.macnativegames.fortunesweave'   # games/fefw/build.py
ACNH_BUNDLE = 'org.macnativegames.acnh'   # games/acnh/build.py
EOW_BUNDLE = 'org.macnativegames.eow'     # games/eow/build.py
ODYSSEY_BUNDLE = 'org.macnativegames.odyssey'   # games/odyssey/build.py
MK8DX_BUNDLE = 'org.macnativegames.mk8dx'       # games/mk8dx/build.py (scripts/package_app.py BUNDLE_ID), 2026-12-09
# The ports added 2026-12-01: games/xc3/game.json, games/kirby/scripts/package_native_app.py,
# games/mvdk/scripts/build_mvdk.py, games/wonder/scripts/build_wonder.py
PORT_BUNDLES = ('org.macnativegames.xc3', 'org.macnativegames.kirby', 'org.macnativegames.mvdk', 'org.macnativegames.wonder',
                # the second batch: games/ssbu/scripts/build_ssbu.py, games/ot0/Makefile app, games/ori/scripts/build_ori.py
                'org.macnativegames.ssbu', 'org.macnativegames.ot0', 'org.macnativegames.ori',
                # the third batch: games/pokesv/Makefile app, games/pla/Makefile app, games/unicorn/app/Info.plist,
                # games/by3/Makefile app, games/alc/Makefile app, games/lm3/Makefile app, games/p5r/scripts/package_app.py
                'org.macnativegames.pokesv', 'org.macnativegames.pla', 'org.macnativegames.unicorn', 'org.macnativegames.by3',
                'org.macnativegames.alc', 'org.macnativegames.lm3', 'org.macnativegames.p5r', 'org.macnativegames.ark',
                'org.macnativegames.jamboree')   # games/jamboree/scripts/package_app.py


def bundle_ids():
    """The Mac bundle IDs of the games the Launcher builds (build_app.APPS, and standalone ports)."""
    return {bundle for _, bundle, _ in repo.build_app().APPS.values()} | {OOT_BUNDLE, FEFW_BUNDLE, 'org.macnativegames.dread', 'org.macnativegames.tmnt.private', ACNH_BUNDLE, EOW_BUNDLE, ODYSSEY_BUNDLE, MK8DX_BUNDLE, *PORT_BUNDLES}


# LaunchServices asked by bundle ID (NSWorkspace URLsForApplicationsWithBundleIdentifier, macOS 12+) through osascript's
# Objective-C bridge: about 0.05 s, where `lsregister -dump` writes out every app this Mac knows (4.9 s, 2026-11-12).
BY_BUNDLE_ID = """ObjC.import("AppKit");
function run(argv) {
  var out = [];
  argv.forEach(function (id) {
    var urls = $.NSWorkspace.sharedWorkspace.URLsForApplicationsWithBundleIdentifier(id);
    for (var i = 0; i < urls.count; i++) out.push(ObjC.unwrap(urls.objectAtIndex(i).path));
  });
  return out.join("\\n");
}"""


def registered(ids):
    """Paths LaunchServices has for these bundle IDs; the full dump only when the quick question cannot be asked."""
    try:
        done = subprocess.run(['/usr/bin/osascript', '-l', 'JavaScript', '-e', BY_BUNDLE_ID, *sorted(ids)],
                              capture_output=True, text=True, errors='replace', timeout=30)
        if done.returncode == 0:
            return [line for line in done.stdout.splitlines() if line]
    except (OSError, subprocess.TimeoutExpired):
        pass
    return dumped(ids)


def dumped(ids):
    """Paths LaunchServices has for these bundle IDs (lsregister -dump), as it lists them."""
    try:
        dump = subprocess.run([LSREGISTER, '-dump'], capture_output=True, text=True, errors='replace', timeout=60).stdout
    except (OSError, subprocess.TimeoutExpired):
        return []
    found = []
    for block in re.split(r'\n-{10,}\n', dump):
        ident = re.search(r'^identifier:\s+(\S+)', block, re.M)
        path = re.search(r'^path:\s+(.+?)(?: \(0x[0-9a-f]+\))?$', block, re.M)
        if ident and path and ident.group(1) in ids:
            found.append(path.group(1))
    return found


def usable(path):
    """An installed Mac app, not a half-made or replaced copy (build_app.install_app's .partial / .replaced-N) or one in
    the Trash."""
    p = Path(path)
    return (p.suffix == '.app' and '.partial' not in p.name and '.replaced-' not in p.name and '/.Trash' not in str(p)
            and (p / 'Contents/Info.plist').is_file())


def source_commit():
    """The commit of the source this Launcher's jobs run from (build_app.source_commit: the release's .mng-source-commit,
    else the checkout's HEAD), '' when it cannot be told."""
    try:
        return repo.build_app().source_commit()
    except Exception:   # a source without git or marker: nothing is called current
        return ''


def newest_code():
    """The code an update of a game would bring: {commit, number, games}. A released Launcher says it (MNG_NEWEST_CODE,
    launcher/bundled_job.py: what is published, or what is here); else the source this job runs from."""
    try:
        said = json.loads(os.environ['MNG_NEWEST_CODE'])
        if said['commit']:
            return said
    except (KeyError, ValueError, TypeError):
        pass
    return {'commit': source_commit()}


def current(info, game, newest):
    """True when an update would bring this App (its Info.plist, its game) nothing (user 2026-12-08: "极速更新 这个按钮 总是蓝色，
    要求 只有需要更新的时候 显示蓝色"): the newest code made it, or its own code makes the same App of this game, or is a newer
    one than this Launcher knows. A commit is told by its first 7 digits (build_app.source_commit). An App that names
    none, or whose code is no longer here to be compared, is not current."""
    made = str(info.get('MNGSourceCommit') or '')[:7]
    if len(made) < 7:
        return False
    if made == str(newest.get('commit') or '')[:7]:
        return True
    code = game_code.read(info.get('MNGSourceRepo') or '')
    if code is None or code['commit'][:7] != made:
        return False
    if (code.get('number') or 0) > (newest.get('number') or float('inf')):
        return True
    ours = (newest.get('games') or {}).get(game)
    return bool(ours) and ours == code['games'].get(game)


def plan(app, python=sys.executable, work=None, env=None):
    """update_runtime.py --plan for one app (with --work when given, in env when given: a quick start asks with
    OOT_SHADERS=title), or an 'error' plan saying why it could not be asked."""
    try:
        done = subprocess.run([python, str(repo.UPDATE_RUNTIME), str(app), '--plan'] + (['--work', str(work)] if work else []),
                              cwd=repo.REPO, capture_output=True, env=env,
                              text=True, timeout=300)
        return json.loads(done.stdout.strip().splitlines()[-1])
    except (OSError, subprocess.TimeoutExpired, ValueError, IndexError) as e:
        return {'app': str(app), 'kind': 'error', 'reason': f'update_runtime.py --plan failed: {e}'}


# The Launcher's own list of the game apps it has found or built (user 2026-11-18: "launcher 要自己 记住 不是靠 macOS 的
# 应用索引 ... 优先自己记住，然后 靠 macOS 的应用索引"): read first; macOS only adds apps the list does not have yet.
BUILDER = Path.home() / 'Library/Application Support/MacNativeGames/Builder'
KNOWN = BUILDER / 'known-apps.json'
LAST_LIST = BUILDER / 'installed.json'   # the window's last list (Model.rememberedInstalled): seeds a first known-apps.json
# The apps taken off the list (forget), next to known-apps.json: a file of its own, as an older Launcher writes
# known-apps.json with its apps only
REMOVED_NAME = 'removed-apps.json'


def app_key(path):
    """One app folder however its path is spelled: a case-insensitive volume takes TotK-smoke.app for totk-smoke.app, and
    APFS takes é composed or not (2026-12-13: the window listed both spellings of each, one card apiece). The path itself
    when it cannot be read (a disk not connected)."""
    try:
        s = os.stat(path)
        return (s.st_dev, s.st_ino)
    except OSError:
        return str(path)


def removed_apps(known_file=KNOWN):
    """The apps taken off the Launcher's list (forget); [] when there are none."""
    try:
        return [str(p) for p in json.loads(Path(known_file).with_name(REMOVED_NAME).read_text())['apps'] if p]
    except (OSError, ValueError, KeyError, TypeError):
        return []


def write_list(path, apps):
    """{'apps': apps} written whole: a temporary file renamed."""
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    part = Path(path).with_suffix('.partial')
    part.write_text(json.dumps({'apps': apps}, indent=1, ensure_ascii=False) + '\n')
    os.replace(part, path)


def forget(paths, known_file=KNOWN):
    """Take these apps off the Launcher's list (user 2026-12-13 "去掉": the other copies of a game, which share one user
    data folder with the copy played). The app files stay; whatever finds one again (macOS, the folder next to a
    listed app) leaves it off, until a build into it puts it back (remember). Returns the apps taken off; raises
    ValueError for a path that is not an app folder and OSError when the list cannot be written."""
    apps = []
    for p in paths:
        if not (str(p).endswith('.app') and Path(p).is_dir()):
            raise ValueError(f'{p}: not an app folder')
        apps.append(os.path.realpath(p))
    off = removed_apps(known_file)
    keys = {app_key(a) for a in off}
    write_list(Path(known_file).with_name(REMOVED_NAME), off + [a for a in apps if app_key(a) not in keys])
    gone_keys = {app_key(a) for a in apps}
    write_list(known_file, [a for a in known_apps(known_file) if app_key(a) not in gone_keys])
    return apps


def known_apps(path=KNOWN, last_list=LAST_LIST):
    """The app paths the Launcher remembers; the apps of its last list when it has kept none yet; [] when neither reads."""
    try:
        return [str(p) for p in json.loads(Path(path).read_text())['apps'] if p]
    except (OSError, ValueError, KeyError, TypeError):
        pass
    try:
        return [str(a['app']) for a in json.loads(Path(last_list).read_text())['apps'] if a.get('app')]
    except (OSError, ValueError, KeyError, TypeError):
        return []


def disk_connected(path):
    """The disk the path is on is connected: one under /Volumes/<name> is when that volume is mounted; any other path is
    on this Mac's own disk."""
    parts = Path(os.path.realpath(path)).parts
    if len(parts) > 2 and parts[:2] == ('/', 'Volumes'):
        return os.path.ismount(os.path.join('/Volumes', parts[2]))
    return True


def gone(path):
    """The app was deleted or moved: its disk is connected and it is not there, even when its folder went too
    (2026-12-13: a test copy deleted with its folder stayed listed as if its disk were not connected). An app on a disk
    that is not connected stays remembered for when the disk is back."""
    return disk_connected(path) and not usable(path)


def remember(paths, path=KNOWN):
    """Add these apps to the Launcher's list, each folder once, and drop the remembered ones that are gone or taken off
    (forget); these apps come off the taken-off list (a build into one puts it back). Written whole, never raises: a
    list that cannot be written is looked for again at the next look."""
    try:
        back = {app_key(p) for p in paths}
        off = removed_apps(path)
        if any(app_key(a) in back for a in off):
            off = [a for a in off if app_key(a) not in back]
            write_list(Path(path).with_name(REMOVED_NAME), off)
        skip = {app_key(a) for a in off}
        kept = []
        for app in known_apps(path) + [str(p) for p in paths]:
            key = app_key(app)
            if key not in skip and not gone(app):
                kept.append(app)
                skip.add(key)
        write_list(path, kept)
    except OSError:
        pass


def neighbours(paths):
    """The apps in the folders these apps are in: games built into one folder are found together (2026-11-18:
    LaunchServices named Tears of the Kingdom but not the Odyssey, Animal Crossing and Echoes of Wisdom next to it)."""
    out = []
    for folder in sorted({str(Path(p).parent) for p in paths}):
        try:
            out += [str(p) for p in sorted(Path(folder).glob('*.app'))]
        except OSError:
            continue
    return out


def apps(apps_dir=None, python=sys.executable, known_file=KNOWN):
    """The Launcher's own list first, then its apps folder, then what macOS knows (LaunchServices), then the apps next
    to any of those; what is found is remembered."""
    ids = bundle_ids()
    candidates = known_apps(known_file)
    if apps_dir and Path(apps_dir).expanduser().is_dir():
        candidates += [str(p) for p in sorted(Path(apps_dir).expanduser().glob('*.app'))]
    candidates += registered(ids)
    candidates += neighbours([c for c in candidates if usable(c)])
    found = {}   # real path: Info.plist, each app folder once (app_key), none taken off the list (forget)
    seen = {app_key(a) for a in removed_apps(known_file)}
    for path in candidates:
        if not usable(path):
            continue
        real = os.path.realpath(path)
        key = app_key(real)
        if key in seen:
            continue
        try:
            info = plistlib.loads((Path(real) / 'Contents/Info.plist').read_bytes())
        except Exception:   # unreadable or not a property list (plistlib raises expat's errors too)
            continue
        if info.get('CFBundleIdentifier') in ids:
            found[real] = info
            seen.add(key)
    # each app's plan is its own process and reads only its own app: asked at the same time
    with ThreadPoolExecutor(max_workers=max(1, min(8, len(found)))) as pool:
        plans = dict(zip(found, pool.map(lambda real: plan(real, python), found)))
    newest = newest_code()
    out = [{'app': real, 'name': info.get('CFBundleDisplayName') or info.get('CFBundleName') or Path(real).stem,
            'game': plans[real].get('game'),
            'version': plans[real].get('display_version') or info.get('CFBundleShortVersionString'),
            'kind': plans[real].get('kind', 'error'), 'reason': plans[real].get('reason', ''), 'work': plans[real].get('work'),
            'commit': info.get('MNGSourceCommit'),
            'current': current(info, plans[real].get('game'), newest),
            # 'title': a quick App (games/oot/build.py shader_mode), offered 补全着色器 on its card
            'shaders': info.get('MNGShaders') or 'full'} for real, info in found.items()]
    remember(list(found), known_file)
    from tools.builder_jobs import old_sources
    old_sources.note(found)
    return sorted(out, key=lambda a: (a['name'], a['app']))
