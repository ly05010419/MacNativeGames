"""A failed build's error log, sent to the site for us to improve the build scripts (user 2026-12-13: "编译错误log 用户在
launcher上 打包出错了 自动上传到网站 我们自动收集编译错误 改进优化我们的 打包脚本"). On by default, one switch in the
Launcher's settings (the file build-errors-off, next to usage-stats-off; MacNativeGamesWeb lib/builderrors.js keeps it).

What is sent, once per failed build (not a cancel, not a busy Mac): the game, the kind of build, the error lines
build_job.py shows, the name of the step that failed with the end of its log and the end of the build's own log, the
Launcher's version, macOS, the chip, the memory and the free space where the build works. Before it leaves the Mac the
text is cleaned (clean()): home folders become ~, volume names <volume>, and every run of 32 or more hex digits (the
length of keys; SHA-256 sums too) <hex>; nothing of the player's keys or game files beyond their names in the logs.
The install id is the one the usage report uses (install-id.txt), which the site keeps only as a salted hash.

These fields keep the logs' ends for the site's list; error_reports.py adds the build's whole log, saves the report to
~/Library/Logs/MacNativeGames/build-errors and sends it (at once, and again at the Launcher's next start or within ten
minutes when there was no network). It never holds the build up."""
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess

URL = 'https://mac-native-games.com/v1/builderror'
OFF_FILE = 'build-errors-off'
STEP_TAIL = 48_000     # characters of the failed step's log, from its end
BUILD_TAIL = 24_000    # of the build's own log
DETAIL_MAX = 6_000
MESSAGE_MAX = 2_000


def data_dir():
    """~/Library/Application Support/MacNativeGames, the folder the Launcher and the games share (UsageStats.dir)."""
    return Path.home() / 'Library/Application Support/MacNativeGames'


def on(folder=None):
    return not (Path(folder or data_dir()) / OFF_FILE).exists()


# A path's slashes may come escaped (macOS's crash reports, .ips, are JSON: "\/Users\/<name>\/...") or turned into
# dashes (a tool's folder named after a path: "/private/tmp/claude-501/-Users-<name>-Library-..."). Eight reports on the
# site (2026-12-14: 17, 56, 57, 77, 81, 97, 105, 106) kept the player's name in those two forms.
_HOME = re.compile(r'\\?/(?:Users|home)\\?/[^/\\\s"\']+')
_DASHED_HOME = re.compile(r'(?<![A-Za-z0-9])-(Users|home)-[^-/\\\s"\']+')
_VOLUME = re.compile(r'(\\?/)Volumes(\\?/)[^/\\\n"\']+')
_HEX = re.compile(r'(?i)(?<![0-9a-f])[0-9a-f]{32,}(?![0-9a-f])')


def _names():
    """This Mac's user: the login name and the account's full name, and each word of it of three letters or more."""
    names = {Path.home().name, os.environ.get('USER', ''), os.environ.get('LOGNAME', '')}
    try:
        import pwd
        entry = pwd.getpwuid(os.getuid())
        names |= {entry.pw_name, entry.pw_gecos, *(w for w in entry.pw_gecos.split() if len(w) >= 3)}
    except (ImportError, KeyError):
        pass
    return sorted((n for n in names if len(n) >= 2 and n not in ('root', 'Shared')), key=len, reverse=True)


def clean(text, names=None):
    """The text without the player's name (in a home folder's path, written plainly, escaped or with dashes, and the
    login and full name wherever they stand as a word), their volumes' names or anything as long as a key."""
    text = _HOME.sub('~', text)
    text = _DASHED_HOME.sub(r'-\1-<user>', text)
    text = _VOLUME.sub(r'\1Volumes\2<volume>', text)
    for name in (_names() if names is None else names):
        text = re.sub(rf'(?<![A-Za-z0-9]){re.escape(name)}(?![A-Za-z0-9])', '<user>', text)
    return _HEX.sub('<hex>', text)


def tail(path, n):
    """The last n characters of a file ('' when it cannot be read), from a line's start when it was cut."""
    try:
        with open(path, 'rb') as f:
            f.seek(0, os.SEEK_END)
            size = f.tell()
            f.seek(max(0, size - n * 2))
            text = f.read().decode('utf-8', 'replace')
    except (OSError, TypeError):
        return ''
    if len(text) <= n:
        return text
    text = text[-n:]
    return text[text.find('\n') + 1:] if '\n' in text[:200] else text


def install_id(folder=None):
    try:
        v = (Path(folder or data_dir()) / 'install-id.txt').read_text().strip()
    except OSError:
        return None
    return v if re.fullmatch(r'[0-9a-f]{32}', v) else None


def _sysctl(name):
    try:
        return subprocess.run(['/usr/sbin/sysctl', '-n', name], capture_output=True, text=True, timeout=5).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ''


def machine(work):
    """macOS, the chip, the memory (GB) and the free space (GB) of the disk the build works on."""
    memory = _sysctl('hw.memsize')
    free = None
    for folder in (Path(work), *Path(work).parents):
        try:
            free = round(shutil.disk_usage(folder).free / 1e9)
            break
        except OSError:
            continue
    return {'os': platform.mac_ver()[0] or platform.platform(), 'chip': _sysctl('machdep.cpu.brand_string')[:60],
            'memory_gb': round(int(memory) / 2**30) if memory.isdigit() else None, 'free_gb': free}


def report(*, game, kind, message, detail, step_log, build_log, work, source, folder=None):
    """The report's fields (cleaned), or None when the player turned it off."""
    if not on(folder):
        return None
    step = Path(step_log).stem if step_log else ''
    return {
        'install': install_id(folder),
        'game': game, 'kind': kind, 'source': 'launcher' if source == 'MNG Launcher' else 'cli',
        'launcher': os.environ.get('MNG_LAUNCHER_VERSION', '')[:32],
        **machine(work),
        'message': clean(message or '')[:MESSAGE_MAX], 'detail': clean(detail or '')[-DETAIL_MAX:],
        'step': re.sub(r'[^0-9A-Za-z._-]', '_', step)[:80],
        'step_log': clean(tail(step_log, STEP_TAIL)) if step_log else '',
        'build_log': clean(tail(build_log, BUILD_TAIL)) if build_log else '',
    }

