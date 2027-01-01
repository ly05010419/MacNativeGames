"""The macOS SDK a build that compiles on this Mac uses: one answer for every caller (2026-12-14). They are
build_app.developer_tools (a build or update from the command line), the Launcher's check page
(tools/builder_jobs/checks.py developer_tools) and its build job (checks.build_sdk, build_job.with_build_sdk).

Metal 4 and MetalFX frame interpolation come with the macOS 26 SDK. The Makefiles compile with a bare `xcrun clang`, so
the SDK is the one a bare `xcrun --show-sdk-version` names: SDKROOT, else the default SDK of the developer folder
(DEVELOPER_DIR, else the one xcode-select names). When that query answers nothing, `xcrun --sdk macosx` is asked, and
the build gets that SDK as SDKROOT. PR #2555: with Xcode and the command line tools both installed, the bare query can
fail. When the folder's SDK is older than 26, Xcode's and the command line tools' folders are tried with DEVELOPER_DIR.
A player's Mario Kart 8 Deluxe build (Launcher 1.2.5, macOS 26.1) stopped at "cannot find protocol declaration for
'MTL4CommandBuffer'" with the command line tools' older SDK."""
from pathlib import Path
import re
import subprocess
import tempfile

NEEDED = 26   # the first macOS SDK with Metal 4
# The developer folders tried when the one in use has an older SDK, Xcode's first: it also has the iOS SDK
DEVELOPER_FOLDERS = (Path('/Applications/Xcode.app/Contents/Developer'), Path('/Library/Developer/CommandLineTools'))


def major(version):
    """26 for '26.1'; 0 when it says nothing readable."""
    head = version.split('.')[0]
    return int(head) if head.isdigit() else 0


def _xcrun(env, *args):
    """What xcrun answers with env ('' when it answers nothing)."""
    try:
        done = subprocess.run(['xcrun', *args], capture_output=True, text=True, env=env, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return ''
    return done.stdout.strip() if done.returncode == 0 else ''


def links(env):
    """False when the linker the build gets cannot read its SDK's libraries: a new SDK beside an older compiler, which an
    interrupted update of the command line tools leaves. Report 1999 (2026-12-27, SDK 27.3): ten minutes of compiling, then
    "libobjc.A.tbd:4:54: error: unknown architecture". Any other failure of this small program is not judged here."""
    with tempfile.TemporaryDirectory() as folder:
        try:
            done = subprocess.run(['xcrun', 'clang', '-arch', 'arm64', '-x', 'c', '-', '-framework', 'Metal', '-framework', 'Foundation',
                                   '-o', str(Path(folder) / 'a')], input='int main(void) { return 0; }\n', capture_output=True,
                                  text=True, errors='replace', env=env, timeout=120)
        except (OSError, subprocess.TimeoutExpired):
            return True
    return not (done.returncode and re.search(r'tapi error|\.tbd:\d+:\d+: error', done.stderr or ''))


def headers(env):
    """False when clang++ finds no C++ standard library with env: developer tools that are not whole. Report 2426 (2027-01-01,
    Persona 5 Royal): "'string' file not found", minutes into the build. Any other failure is not judged here."""
    try:
        done = subprocess.run(['xcrun', 'clang++', '-std=c++11', '-x', 'c++', '-fsyntax-only', '-'], input='#include <string>\n',
                              capture_output=True, text=True, errors='replace', env=env, timeout=120)
    except (OSError, subprocess.TimeoutExpired):
        return True
    return not (done.returncode and "'string' file not found" in (done.stderr or ''))


def whole(env):
    """Whether the developer tools the build gets with env can compile and link with their SDK."""
    return links(env) and headers(env)


def unusable(version):
    """What is wrong with the SDK sdk() refused, in English and Chinese."""
    if major(version) >= NEEDED:
        return (f'have the macOS {version} SDK, but are not whole: their linker is older than it and cannot read it, or the C++ headers '
                'are missing (an update of the tools that did not finish)',
                f'里是 macOS {version} 的 SDK，但没有装完整：链接器比它旧、读不了它，或者缺 C++ 头文件（开发工具的更新没有装完）')
    return (f'have the macOS {version or "?"} SDK, which has no Metal 4 (the build needs the macOS 26 SDK or later)',
            f'里是 macOS {version or "?"} 的 SDK，没有 Metal 4（打包要 macOS 26 或更新的 SDK）')


def _in_folder(env):
    """(version, changes) for the developer folder env names: the bare query's SDK; when it answers nothing, the one
    `xcrun --sdk macosx` names, which the build gets as SDKROOT unless env sets SDKROOT already."""
    version = _xcrun(env, '--show-sdk-version')
    if version:
        return version, {}
    version = _xcrun(env, '--sdk', 'macosx', '--show-sdk-version')
    path = _xcrun(env, '--sdk', 'macosx', '--show-sdk-path') if version and not env.get('SDKROOT') else ''
    return version, ({'SDKROOT': path} if path else {})


def sdk(env, folders=None):
    """(version, changes): the macOS SDK a build run with env compiles with, and the environment entries it needs to
    compile with that SDK (empty when env is right as it is). changes is None when no folder has an SDK of 26 or later
    that its tools can use (whole(); unusable() says which);
    version is then the SDK of env's folder ('' when xcrun names none). folders: those tried after env's own,
    DEVELOPER_FOLDERS when None; () for a build for iPhone or iPad, which needs the folder xcode-select names (its iOS
    SDK)."""
    version, changes = _in_folder(env)
    if major(version) >= NEEDED and whole({**env, **changes}):
        return version, changes
    for folder in DEVELOPER_FOLDERS if folders is None else folders:
        if str(folder) != env.get('DEVELOPER_DIR') and (Path(folder) / 'usr/bin').is_dir():
            other, extra = _in_folder({**env, 'DEVELOPER_DIR': str(folder)})
            if major(other) >= NEEDED and whole({**env, 'DEVELOPER_DIR': str(folder), **extra}):
                return other, {'DEVELOPER_DIR': str(folder), **extra}
    return version, None
