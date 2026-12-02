#!/usr/bin/env python3
"""MNG Launcher's build of Hyrule Warriors: Definitive Edition: the launcher's arguments in, this game's own two
scripts run in the work folder, the app where the launcher asked for it.

    python3 games/hwde/build.py <card.xci> -k <prod.keys> [--work <folder>] [-o <app>] [--language <tag>]

The launcher hands every port the same arguments, and two of them do not fit this game, so each is refused with its
reason rather than ignored:

  --update   this PORT takes one merged "1G+1U" card that already holds update v65536, and hands that single image to
             both of nx_extract's slots (scripts/extract_hwde.py). That is a limitation of the port, not a property of
             the game: a base plus a separate update NSP is a perfectly normal dump, and this build has nowhere to put
             the second file. Refused instead of dropped, because dropping it would build 1.0.0 and say nothing.
  --dlc      the build does read add-on content, but from the card it extracted, not from a file handed in
             (build_hwde.main: `addons`, verified by inspect_dlc). Until that path is wired and tested, an add-on file
             is refused rather than quietly left out of the app somebody asked to include it in.
  --firmware / --shared-fonts
             this game's build reads no fonts of the player's: it writes build/font/nintendo_ext.ttf itself. hwde is in
             build_job.NO_FONTS_PASSED for that reason and should never receive either, so receiving one means the two
             sides have drifted apart and the build says so.

The work is split the way this port splits it, and the adapter does not merge the halves: scripts/extract_hwde.py takes
the card and the keys and writes an extraction verified against assets/expected-1.0.1.json, and scripts/build_hwde.py
takes that extraction and writes the app. Keys are passed as a path and never read here.

The extraction is the expensive half (about 12.75 GB) and is kept so a rebuild reuses it. Note where: extract_hwde.py
writes its result into a subfolder of what `--out` names (`destination = out / 'extract'`, line 144) and refuses an
`--out` that already holds anything, so this adapter gives it <work>/game and the extraction lands at
<work>/game/extract. Passing <work>/extract instead, as the first version of this file did, would have built
<work>/extract/extract and then handed build_hwde.py a path with no ExeFS in it.

LibHac is resolved here rather than expected in the environment. extract_hwde.py builds nx_extract and needs the
LibHac 0.19.0 package to do it, with no online NuGet feed of its own; a launcher-driven build has nobody to set
HWDE_LIBHAC first. The pin lives in tools/deps/pins.py PACKAGES, which is where the rest of this repository keeps such
things, and it is not in the offline pack (tools/deps/offline.py NOT_CARRIED, user 2026-11-21), so it is fetched once
into <work>/deps and checked against the pinned SHA-256 before it is used.
"""
import argparse
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parent


class Refused(SystemExit):
    pass


def libhac(work):
    """The pinned LibHac package, fetched once into <work>/deps and checked against its SHA-256.

    extract_hwde.py builds nx_extract and needs this to do it ("nx_extract takes no online NuGet feed"); a
    launcher-driven build has nobody to set HWDE_LIBHAC by hand first. The pin is the repository's own
    (tools/deps/pins.py PACKAGES), not a second copy of a URL and a digest living here.
    """
    import hashlib
    import urllib.request
    sys.path.insert(0, str(GAME.parents[1]))
    from tools.deps.pins import PACKAGES
    name, url, want = PACKAGES['libhac']
    have = (GAME.parents[1] / 'tools/deps/store' / name)
    path = work / 'deps' / name
    if path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() == want:
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    data = have.read_bytes() if have.is_file() else urllib.request.urlopen(url, timeout=120).read()
    got = hashlib.sha256(data).hexdigest()
    if got != want:
        raise Refused(f'error: the LibHac package does not match its pin in tools/deps/pins.py: {got} is not {want}')
    tmp = path.with_suffix('.partial')
    tmp.write_bytes(data); tmp.replace(path)
    return path


def main(argv=None):
    p = argparse.ArgumentParser(add_help=True)
    p.add_argument('card', help='your own cartridge dump (.xci), base + update v65536')
    p.add_argument('-k', '--keys', help='prod.keys dumped from your own Switch')
    p.add_argument('--update', help='not used by this game; see the module docstring')
    p.add_argument('--dlc', action='append', default=[], help='not taken as a file by this port; see the docstring')
    p.add_argument('--firmware', help='not used by this game')
    p.add_argument('--shared-fonts', dest='fonts', help='not used by this game')
    p.add_argument('--work', required=True, type=Path)
    p.add_argument('-o', '--output', required=True, type=Path)
    p.add_argument('--language', default='en-US')
    p.add_argument('--libhac', help='LibHac 0.19.0 .nupkg; fetched from the pin when not given')
    a = p.parse_args(argv)

    if a.update:
        raise Refused('error: this game is built from one merged card that already holds update v65536; a separate '
                      'update file has nowhere to go (games/hwde/scripts/extract_hwde.py)')
    if a.firmware or a.fonts:
        raise Refused('error: this game\'s build reads no fonts of yours, so none should be passed; hwde belongs in '
                      'build_job.NO_FONTS_PASSED and receiving one means the launcher and the port disagree')
    if a.dlc:
        raise Refused('error: this port reads add-on content from the card it extracts, not from a file handed in; '
                      'until that path is wired and tested an --dlc file is refused rather than silently left out')
    if not a.keys:
        raise Refused('error: extracting this card needs your own prod.keys (-k)')

    work = a.work.expanduser().resolve()
    game, build = work / 'game', work / 'build'
    extract = game / 'extract'          # extract_hwde.py writes <out>/extract, not <out>
    if not (extract / 'ExeFS').is_dir():
        if game.exists() and any(game.iterdir()):
            raise Refused(f'error: {game} holds a half-finished extraction (no {extract / "ExeFS"}); '
                          'move it aside and build again, so a broken extraction is never built on top of')
        subprocess.run([sys.executable, str(GAME / 'scripts/extract_hwde.py'), '--keys', a.keys,
                        '--libhac', str(a.libhac or libhac(work)), '--out', str(game), '--romfs', a.card], check=True)
        if not (extract / 'ExeFS').is_dir():
            raise Refused(f'error: the extraction finished without leaving {extract / "ExeFS"}')
    subprocess.run([sys.executable, str(GAME / 'scripts/build_hwde.py'), '--work-dir', str(build),
                    '--phase', 'all', '--output', str(a.output), '--language', a.language, str(extract)], check=True)
    return 0


if __name__ == '__main__':
    try: sys.exit(main())
    except subprocess.CalledProcessError as error: sys.exit(error.returncode or 1)
