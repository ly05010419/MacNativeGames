"""What this Mac still needs before a build, each with the command that fixes it (build_app.py prerequisites()).

Contract: checks(work_root) returns every check, passed or not, in the order a player fixes them; it never raises.
A check build_app.py makes is restated here so the window says it before the build; test_builder_jobs keeps the two
in step (it reads prerequisites() and fails when a tool named there is missing here)."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

from tools.builder_jobs.text import t

# No game's build takes a library or tool from Homebrew: opus, libvpx and dav1d are built from pinned sources by
# build_app.py (codec_libraries), and Ocarina of Time needs no llvm or ffmpeg since 2026-11-12.
FREE_GB = 60                            # warn below this; the measured sizes are in docs/builder-app.md


def _ok(cmd, **kw):
    try:
        return subprocess.run(cmd, capture_output=True, timeout=60, **kw).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def _out(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        return r.stdout.strip() if r.returncode == 0 else ''
    except (OSError, subprocess.TimeoutExpired):
        return ''


def _free_gb(path):
    path = Path(path).expanduser()
    while not path.exists() and path != path.parent:
        path = path.parent
    try:
        return shutil.disk_usage(path).free / 2**30
    except OSError:
        return None


def checks(work_root):
    out = []
    add = lambda id, ok, text, fix=None, action=None: out.append(dict(id=id, ok=bool(ok), text=text, fix=fix, action=action))
    major = int((platform.mac_ver()[0] or '0').split('.')[0])
    add('mac', platform.machine() == 'arm64' and major >= 26,
        t(f'a Mac with Apple silicon and macOS 26 or later (this one: {platform.machine()}, macOS {platform.mac_ver()[0]})',
          f'Apple 芯片的 Mac，macOS 26 或更新（这台：{platform.machine()}，macOS {platform.mac_ver()[0]}）'))
    if compile_free():   # build_app.compile_free: the Launcher's source has the release's prebuilt programs
        # a game it does not cover says so at its build (classify.PREBUILT_GAMES, tool_blocks)
        add('tools', True, t('developer tools: not needed for Zelda, Donkey Kong Bananza and Pokopia, this Launcher brings '
                             'the programs their build compiles (a game that needs them says so at the build)',
                             '开发工具：塞尔达、大金刚、Pokopia 不需要，这个 Launcher 自带打包要编的程序（需要的游戏在第三步会说明）'))
    else:
        developer_tools(add)
    add('python', sys.version_info >= (3, 14), t(f'Python 3.14 (running {platform.python_version()})', f'Python 3.14（现在是 {platform.python_version()}）'), t('install it from https://www.python.org/downloads/macos/', '从 https://www.python.org/downloads/macos/ 安装'))
    free = _free_gb(work_root)
    add('disk', free is not None and free >= FREE_GB,
        t(f'{FREE_GB} GB free for the work folder ({"unknown" if free is None else f"{free:.0f} GB"} free at {work_root})',
          f'工作目录要 {FREE_GB} GB 空间（{work_root} 剩 {"未知" if free is None else f"{free:.0f} GB"}）'),
        t('choose a work folder on a disk with more space', '换一个空间更大的盘放工作目录'))
    return out


def compile_free():
    """Every program a Mac build compiles is the release's (tools/prebuilt.py): no developer tools are checked, and
    none of xcrun, git or make is run, since on a Mac without them each opens Apple's install dialog."""
    from tools import prebuilt
    from tools.builder_jobs import repo
    return prebuilt.complete(repo.REPO)


def developer_tools(add):
    """A source without the prebuilt programs (a checkout) compiles them: the command line tools and their SDK."""
    clang = _ok(['xcrun', '--find', 'clang'])
    add('clt', clang, t('Xcode command line tools', 'Xcode 命令行工具'), 'xcode-select --install', 'install-clt')
    sdk = _out(['xcrun', '--show-sdk-version']) if clang else ''
    cxx_env = None
    if clang and not sdk:
        sdk = _out(['xcrun', '--sdk', 'macosx', '--show-sdk-version'])
        if sdk and not os.environ.get('SDKROOT'):
            sdk_path = _out(['xcrun', '--sdk', 'macosx', '--show-sdk-path'])
            if sdk_path:
                cxx_env = {**os.environ, 'SDKROOT': sdk_path}
    head = sdk.split('.')[0]
    add('sdk', head.isdigit() and int(head) >= 26,
        t(f'the macOS 26 SDK or later, with Metal 4 (the developer tools use: {sdk or "?"})',
          f'macOS 26 或更新的 SDK，带 Metal 4（开发工具现在用的是：{sdk or "?"}）'),
        t('update Xcode from the App Store, or use the command line tools: sudo xcode-select -s /Library/Developer/CommandLineTools',
          '在 App Store 更新 Xcode，或改用命令行工具：sudo xcode-select -s /Library/Developer/CommandLineTools'))
    cxx = clang and _ok(['xcrun', 'clang++', '-std=c++11', '-x', 'c++', '-fsyntax-only', '-'], input=b'#include <string>\n',
                        **({'env': cxx_env} if cxx_env else {}))
    add('cxx', cxx, t('C++ headers of the developer tools', '开发工具里的 C++ 头文件'),
        'sudo rm -rf /Library/Developer/CommandLineTools && xcode-select --install')
    add('git', shutil.which('git', path=os.pathsep.join(['/opt/homebrew/bin', '/usr/bin'])), 'git', 'xcode-select --install')


# The developer folders a compiling build takes when the one xcode-select names has an older SDK (build_sdk)
DEVELOPER_FOLDERS = (Path('/Applications/Xcode.app/Contents/Developer'), Path('/Library/Developer/CommandLineTools'))


def _sdk_version(env):
    """The macOS SDK version xcrun gives with env ('' when it gives none)."""
    try:
        done = subprocess.run(['xcrun', '--show-sdk-version'], capture_output=True, text=True, env=env, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return ''
    return done.stdout.strip() if done.returncode == 0 else ''


def _sdk_major(version):
    """26 for '26.1'; 0 when it says nothing readable (build_app.sdk_major)."""
    head = version.split('.')[0]
    return int(head) if head.isdigit() else 0


def build_sdk(env):
    """(DEVELOPER_DIR for the build or None, what to do or None) for a build that compiles on this Mac, a game the
    release's programs do not cover (build_job.py with_build_sdk). Metal 4 and MetalFX frame interpolation come with the
    macOS 26 SDK: the folder env names (DEVELOPER_DIR, else the one xcode-select names) when its SDK is 26 or later, else
    Xcode's or the command line tools' that is, else what to do. 2026-12-14: a player's Mario Kart 8 Deluxe build
    (Launcher 1.2.5, macOS 26.1) ran five steps, then stopped at "cannot find protocol declaration for
    'MTL4CommandBuffer'" with the command line tools' older SDK, which nothing had checked."""
    sdk = _sdk_version(env)
    if _sdk_major(sdk) >= 26:
        return None, None
    for folder in DEVELOPER_FOLDERS:
        if str(folder) != env.get('DEVELOPER_DIR') and (folder / 'usr/bin').is_dir() \
                and _sdk_major(_sdk_version({**env, 'DEVELOPER_DIR': str(folder)})) >= 26:
            return str(folder), None
    return None, t(
        f'this game is compiled on this Mac, and the developer tools have the macOS {sdk or "?"} SDK, which has no Metal 4 '
        '(the build needs the macOS 26 SDK or later): install Xcode 26 from the App Store, or the command line tools for '
        'macOS 26 (sudo rm -rf /Library/Developer/CommandLineTools && xcode-select --install). xcode-select -p and xcrun '
        '--show-sdk-version show what is used',
        f'这个游戏要在这台 Mac 上编译，但开发工具里是 macOS {sdk or "?"} 的 SDK，没有 Metal 4（打包要 macOS 26 或更新的 SDK）：'
        '请从 App Store 安装 Xcode 26，或者装 macOS 26 的命令行工具（sudo rm -rf /Library/Developer/CommandLineTools && '
        'xcode-select --install）。xcode-select -p 和 xcrun --show-sdk-version 能看到现在用的是哪个')
