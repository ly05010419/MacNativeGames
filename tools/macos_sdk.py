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
import subprocess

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
    compile with that SDK (empty when env is right as it is). changes is None when no folder has an SDK of 26 or later;
    version is then the SDK of env's folder ('' when xcrun names none). folders: those tried after env's own,
    DEVELOPER_FOLDERS when None; () for a build for iPhone or iPad, which needs the folder xcode-select names (its iOS
    SDK)."""
    version, changes = _in_folder(env)
    if major(version) >= NEEDED:
        return version, changes
    for folder in DEVELOPER_FOLDERS if folders is None else folders:
        if str(folder) != env.get('DEVELOPER_DIR') and (Path(folder) / 'usr/bin').is_dir():
            other, extra = _in_folder({**env, 'DEVELOPER_DIR': str(folder)})
            if major(other) >= NEEDED:
                return other, {'DEVELOPER_DIR': str(folder), **extra}
    return version, None
