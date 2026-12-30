"""The number of the code in a source folder, as a code update and MNG Launcher's title name it (user 2026-12-29: "launcher标题
要求 显示 代码的 version，游戏设置页面也是"). Every build and update records it in the app (MNGCodeNumber in Info.plist), and the
game's settings panel shows it. tools/game_code.py makes the record; that file makes no game's app, this one does.
Python 3.9 safe."""
import json
from pathlib import Path
import subprocess

FILE = '.mng-code.json'   # tools/game_code.py FILE: in the source archive a Launcher carries, and in every code update


def git(source, *args):
    return subprocess.run(['git', '-C', str(source), *args], capture_output=True, text=True, check=True).stdout.strip()


def number_of(source):
    """Of the record the folder carries, else of a checkout: its commits. None where neither says (a source from before
    the record, a clone without the whole history, a folder inside somebody else's checkout)."""
    source = Path(source)
    try:
        if (source / FILE).is_file():
            number = json.loads((source / FILE).read_text())['number']
            return number if type(number) is int else None
        if not (source / '.git').exists() or git(source, 'rev-parse', '--is-shallow-repository') == 'true':
            return None
        return int(git(source, 'rev-list', '--count', 'HEAD'))
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError):
        return None
