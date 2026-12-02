#!/usr/bin/env python3
"""MNG Launcher's build of Hyrule Warriors: Definitive Edition: the launcher's arguments in, this game's own two
scripts run in the work folder, the app where the launcher asked for it.

    python3 games/hwde/build.py <card.xci> -k <prod.keys> [--work <folder>] [-o <app>] [--language <tag>]

The launcher hands every port the same arguments, and two of them do not fit this game, so each is refused with its
reason rather than ignored:

  --update   the owner's dump is a merged "1G+1U" card: the base game and update v65536 are in the SAME image, and
             scripts/extract_hwde.py hands that one image to both of nx_extract's slots on purpose. A separate update
             NSP has nowhere to go here, and passing "-" instead would silently extract 1.0.0, whose main has another
             build ID. Refused instead of dropped, because dropping it would build a different game than was asked for.
  --firmware / --shared-fonts
             this game's build reads no fonts of the player's: it writes build/font/nintendo_ext.ttf itself. hwde is in
             build_job.NO_FONTS_PASSED for that reason and should never receive either, so receiving one means the two
             sides have drifted apart and the build says so.

The work is split the way this port splits it, and the adapter does not merge the halves: scripts/extract_hwde.py takes
the card and the keys and writes an extraction verified against assets/expected-1.0.1.json, and scripts/build_hwde.py
takes that extraction and writes the app. Keys are passed as a path and never read here.

The extraction is the expensive half (about 12.75 GB) and is kept in <work>/extract so a rebuild reuses it; the build's
own work folder is <work>/build. Both are inside the work folder the launcher names, and nothing is written in the
checkout.
"""
import argparse
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parent


class Refused(SystemExit):
    pass


def main(argv=None):
    p = argparse.ArgumentParser(add_help=True)
    p.add_argument('card', help='your own cartridge dump (.xci), base + update v65536')
    p.add_argument('-k', '--keys', help='prod.keys dumped from your own Switch')
    p.add_argument('--update', help='not used by this game; see the module docstring')
    p.add_argument('--dlc', action='append', default=[], help='add-on content, read from the card')
    p.add_argument('--firmware', help='not used by this game')
    p.add_argument('--shared-fonts', dest='fonts', help='not used by this game')
    p.add_argument('--work', required=True, type=Path)
    p.add_argument('-o', '--output', required=True, type=Path)
    p.add_argument('--language', default='en-US')
    a = p.parse_args(argv)

    if a.update:
        raise Refused('error: this game is built from one merged card that already holds update v65536; a separate '
                      'update file has nowhere to go (games/hwde/scripts/extract_hwde.py)')
    if a.firmware or a.fonts:
        raise Refused('error: this game\'s build reads no fonts of yours, so none should be passed; hwde belongs in '
                      'build_job.NO_FONTS_PASSED and receiving one means the launcher and the port disagree')
    if not a.keys:
        raise Refused('error: extracting this card needs your own prod.keys (-k)')

    work = a.work.expanduser().resolve()
    extract, build = work / 'extract', work / 'build'
    if not (extract / 'ExeFS').is_dir():
        subprocess.run([sys.executable, str(GAME / 'scripts/extract_hwde.py'), '--keys', a.keys,
                        '--out', str(extract), '--romfs', a.card], check=True)
    argv2 = [sys.executable, str(GAME / 'scripts/build_hwde.py'), '--work-dir', str(build),
             '--phase', 'all', '--output', str(a.output), '--language', a.language, str(extract)]
    subprocess.run(argv2, check=True)
    return 0


if __name__ == '__main__':
    try: sys.exit(main())
    except subprocess.CalledProcessError as error: sys.exit(error.returncode or 1)
