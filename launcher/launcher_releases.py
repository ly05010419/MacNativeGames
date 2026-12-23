"""MNG Launcher's own releases (tag launcher-v*) on GitHub: the newest one, for the window's version label and the
Launcher's self-update (launcher_update.py), and the system curl every download of the Launcher goes through.

A new Launcher is for what is the Launcher's own: a new game's case, the window, the tools it carries. New code reaches
players without one (code_updates.py; user 2026-12-22). The window reads the release list at most once in ten minutes and
keeps the newest Launcher release it names in sources/update-check.json (Model.newerLauncher), which offers the update.
GitHub is asked with a generic User-Agent and nothing about the player.
"""
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import time
import urllib.parse
import urllib.request

LAUNCHER_TAG = 'launcher-v'      # MNG Launcher's own releases (launcher-v1.0.6)
RELEASES_REPO = 'ly05010419/MacNativeGames'   # where they are published (the website's Download button too)
# Where the version label's click may take a player (user 2026-11-18, "直接下载 DMG"): the release's disk image on GitHub,
# the same file the website's Download button links to, or the website. Any other address in the list opens nothing.
LAUNCHER_HOSTS = ('github.com', 'mac-native-games.com', 'www.mac-native-games.com')
CHECK_EVERY = 600                 # seconds between two release-list reads by the home page
CURL = '/usr/bin/curl'            # python.org's Python has no CA certificates until its installer step ran (CLAUDE.md)
USER_AGENT = 'MNG-Launcher'
# Each release's update notes (make_app.py WHATS_NEW, published beside its disk image; user 2026-11-21: "新版本 必须提交一个
# 更新说明文件，这个弹出 就变成 新版本里的 更新说明文件 内容"): read only when that release is newer than this Launcher
NOTES = 'whats-new.json'
MAX_NOTES = 1 << 16


class ReleaseError(ValueError):
    pass


def zh():
    return os.environ.get('MNG_LANG') == 'zh'


def text(en, cn):
    return cn if zh() else en


def version_tuple(value):
    if not isinstance(value, str) or not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', value):
        raise ReleaseError(f'not a major.minor.patch version: {value!r}')
    return tuple(int(part) for part in value.split('.'))


def settings(resources):
    """The release list a released Launcher reads, and its own version; None for a Launcher built from a checkout (its
    Info.plist names no release list: make_app.py writes MNGLauncherReleases into a release only)."""
    info = plistlib.loads((Path(resources).parent / 'Info.plist').read_bytes())
    repo = info.get('MNGLauncherReleases')
    if not repo:
        return None
    # MNGLauncherReleasesAPI: the tests' local server only; a release names none
    return {'api': info.get('MNGLauncherReleasesAPI') or f'https://api.github.com/repos/{repo}/releases?per_page=30',
            'launcher': info.get('CFBundleShortVersionString', '0.0.0')}


def system_proxy(url):
    """The proxy System Settings gives for url (Network > Details > Proxies), as curl takes it, or None. curl reads only the
    environment, which an app opened from the Finder does not have: behind such a proxy, the usual way to GitHub from
    China, the browser reached it and the Launcher did not."""
    if any(os.environ.get(name) for name in ('https_proxy', 'HTTPS_PROXY', 'all_proxy', 'ALL_PROXY')):
        return None   # curl takes that one itself
    try:
        if urllib.request.proxy_bypass_macosx_sysconf(urllib.parse.urlsplit(url).hostname or ''):
            return None
        found = urllib.request.getproxies_macosx_sysconf()
    except (AttributeError, OSError, ValueError):   # not a Mac's Python
        return None
    if found.get('https'):
        return found['https']
    return 'socks5h://' + found['socks'].split('://', 1)[-1] if found.get('socks') else None


def command(url, connect=None):
    """The system curl, ready for url: HTTPS only, also after redirects; plain HTTP only to this Mac (the tests' local
    server, never through a proxy). connect: the seconds the address has to answer."""
    local = url.startswith(('http://127.0.0.1:', 'http://localhost:'))
    protocols, proxy = '=https,http' if local else '=https', None if local else system_proxy(url)
    return [CURL, '-fsSL', '--proto', protocols, '--proto-redir', protocols, '-A', USER_AGENT,
            *(['--proxy', proxy] if proxy else []), *(['--connect-timeout', str(connect)] if connect else [])]


def curl(url, output=None, max_time=20, max_size=None, api=False, connect=None):
    """Bytes of url (or the file written), through command(); raises ReleaseError on any failure."""
    cmd = command(url, connect) + ['--max-time', str(max_time)]
    if api:
        cmd += ['-H', 'Accept: application/vnd.github+json']
    if max_size:
        cmd += ['--max-filesize', str(max_size)]
    if output:
        cmd += ['--speed-limit', '1024', '--speed-time', '60', '-o', str(output)]
    try:
        done = subprocess.run(cmd + [url], capture_output=True, timeout=max_time + 10)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ReleaseError(f'{url}: {error}') from None
    if done.returncode:
        raise ReleaseError(f'{url}: curl {done.returncode} {done.stderr.decode(errors="replace").strip()}')
    return output if output else done.stdout


def newest_launcher(listing):
    """The highest MNG Launcher release in the list, {'version', 'url'}, or None: the window's version label turns blue
    when it is newer than this Launcher (a player had no other way to know one was out), and its click downloads the
    url: the release's disk image, as the website's Download button does (its page when it has none). Only an https
    address on LAUNCHER_HOSTS is kept; a release with none is left out."""
    def ours(url):
        parts = urllib.parse.urlsplit(str(url or ''))
        return parts.scheme == 'https' and parts.hostname in LAUNCHER_HOSTS

    best = None
    for r in listing if isinstance(listing, list) else []:
        tag = str(r.get('tag_name', '')) if isinstance(r, dict) else ''
        if not tag.startswith(LAUNCHER_TAG) or r.get('draft'):
            continue
        try:
            version = version_tuple(tag[len(LAUNCHER_TAG):])
        except ReleaseError:
            continue
        if best is None or version > best[0]:
            assets = [a for a in r.get('assets') or [] if isinstance(a, dict)]
            dmg = [a.get('browser_download_url') for a in assets if str(a.get('name', '')).endswith('-macOS-arm64.dmg')]
            url = next((u for u in (*dmg, r.get('html_url')) if ours(u)), None)
            if url:
                found = {'version': tag[len(LAUNCHER_TAG):], 'url': str(url)}
                notes = next((a.get('browser_download_url') for a in assets if a.get('name') == NOTES), None)
                if ours(notes):
                    found['notes_url'] = str(notes)
                best = (version, found)
    return best[1] if best else None


def parse_notes(data, version):
    """A release's update notes as make_app.read_whats_new checks them, for that version: [{'zh', 'en'}, …]. Raises
    ReleaseError otherwise."""
    try:
        notes = json.loads(data)
    except (ValueError, UnicodeDecodeError) as error:
        raise ReleaseError(f'{NOTES} is not JSON: {error}') from None
    if not isinstance(notes, dict) or set(notes) != {'version', 'items'} or notes['version'] != version:
        raise ReleaseError(f'{NOTES} is not the notes of {version}')
    items = notes['items']
    if not isinstance(items, list) or not items or not all(
            isinstance(i, dict) and set(i) == {'zh', 'en'} and all(isinstance(i[k], str) and i[k].strip() for k in i)
            for i in items):
        raise ReleaseError(f'{NOTES}: items must be a non-empty list of {{"zh": …, "en": …}}')
    return items


def state_path(support):
    return Path(support) / 'sources' / 'update-check.json'


def check(support, conf, now=None):
    """Reads the release list once and keeps the newest Launcher release it names (or None) with the time, for the
    window's version label. Returns that release. Raises ReleaseError when the list cannot be read."""
    now = time.time() if now is None else now
    try:
        listing = json.loads(curl(conf['api'], max_time=15, api=True))
    except ValueError as error:   # ReleaseError is one too, and passes as it is
        raise error if isinstance(error, ReleaseError) else ReleaseError(f'the release list is not JSON: {error}') from None
    launcher = newest_launcher(listing)
    notes_url = launcher.pop('notes_url', None) if launcher else None
    # a newer Launcher than this one: its update notes too, for the 新功能 sheet with its 更新 button (one more request,
    # only then); a release without them, or with bad ones, is still offered, its sheet saying it has none
    try:
        newer = launcher is not None and version_tuple(launcher['version']) > version_tuple(conf['launcher'])
    except ReleaseError:
        newer = False
    if newer and notes_url:
        try:
            launcher['notes'] = parse_notes(curl(notes_url, max_time=15, max_size=MAX_NOTES), launcher['version'])
        except ReleaseError as error:
            print(f'Launcher releases: {error}', file=sys.stderr)
    path = state_path(support)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps({'checked_at': now, 'launcher': launcher}))
    os.replace(tmp, path)
    return launcher


def checked_recently(support, now=None):
    now = time.time() if now is None else now
    try:
        state = json.loads(state_path(support).read_text())
        return 0 <= now - float(state['checked_at']) < CHECK_EVERY
    except (OSError, ValueError, KeyError, TypeError):
        return False
