#!/usr/bin/env python3
"""Runs a game's build with packages it can read: compressed ones (.nsz, .xcz) decompressed first, and a combined card image
("1G+1U+1D", the base game with its update and add-ons) split into one package per title for the builds that take one title
per file. MNG Launcher and tools/mng.py start every build that needs it through this (tools/builder_jobs/build_job.py).

    open_packages.py --game <game> --work <work folder> -- <build script> <base> -k <keys> [--update <file>] [--dlc <file> ...] …

Before 2026-12-16 each build said no to them in its own words, or copied the compressed entries on and stopped later with
"Expected exactly one … Program NCA" (the website's reports 343, 344, 352, 354-357, 367, 433).

The packages go to <work>/containers with the source file's modification time, so that a build keeps what it extracted from
them (it tells its source by path, size and time) even when they are made again; they are deleted once the build is done, kept
when it stops, so that the next try starts with them. nsz verifies every content's SHA-256."""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
from tools.failure_reason import failure_reason  # noqa: E402  the last error of a failed step, on its ERROR line

COMPRESSED = {'.nsz': '.nsp', '.xcz': '.xci'}
# What a build decompresses itself, kept as it is (its work folders know those files by their own records): 'update', or 'all'
OWN = {'totk': ('update',), 'botw': ('update',), 'unicorn': ('base', 'update', 'dlc')}
# The builds that take one title per file: a card image holding more is split for them. What each has an option for besides
# the base game; the rest of the card is left out (TMNT builds its base game only). Smash and the six after Jamboree since
# issue #2629 (2026-12-23): MNG Launcher asked for the update their card already held, or the build stopped at the card.
ONE_TITLE = {**dict.fromkeys(('mk8dx', 'unicorn', 'ssbu'), ('update', 'dlc')),
             **dict.fromkeys(('lm3', 'by3', 'pokesv', 'p5r', 'jamboree', 'mvdk', 'ot0', 'eow', 'dread'), ('update',)), 'tmnt': ()}
REQUIREMENTS = REPO / 'games/totk/requirements.txt'     # nsz and cryptography, the versions every build uses


def packages(argv):
    """[(role, index in argv)] of the game files of a build's arguments: the base game first, then --update and --dlc."""
    found = [('base', 0)]
    for i, arg in enumerate(argv[:-1]):
        if arg in ('--update', '--dlc'):
            found.append((arg[2:], i + 1))
    return found


def compressed(game, argv):
    """The packages of these arguments to decompress before the build."""
    return [(role, i) for role, i in packages(argv)
            if Path(argv[i]).suffix.lower() in COMPRESSED and role not in OWN.get(game, ())]


def combined(game, argv):
    """Whether the base is a card image with more titles than its game, for a build that takes one title per file. A
    compressed one is told once it is decompressed."""
    from tools.builder_jobs.classify import card_titles
    return game in ONE_TITLE and Path(argv[0]).suffix.lower() == '.xci' and (card_titles(argv[0]) or 0) > 1


def needed(game, argv):
    return bool(compressed(game, argv)) or combined(game, argv)


def python():
    """A Python with nsz and cryptography, made once per Mac beside the other tools (tools/deps)."""
    from tools import deps
    from tools.port_app import adapter
    folder = deps.cache() / f'packages-{hashlib.sha256(REQUIREMENTS.read_bytes()).hexdigest()[:12]}'
    folder.mkdir(parents=True, exist_ok=True)
    return adapter.python_for(folder, requirements=REQUIREMENTS)


def stamp(path):
    st = Path(path).stat()
    return [str(Path(path).resolve()), st.st_size, st.st_mtime_ns]


def same_time(made, source):
    st = Path(source).stat()
    os.utime(made, ns=(st.st_atime_ns, st.st_mtime_ns))


def run(cmd, log, words):
    """A tool's output into its log; a failure with its last lines (the Launcher shows the ERROR line and sends the log)."""
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open('w') as out:
        code = subprocess.run([str(c) for c in cmd], stdout=out, stderr=subprocess.STDOUT, cwd=REPO).returncode
    if code:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-6:])
        raise ValueError(f'{words}{failure_reason(tail.splitlines())} (full output: {log})\n{tail}')


def decompress(source, folder, keys, interpreter, logs):
    """source's NSP / XCI in folder, kept while source is the same file."""
    source = Path(source).resolve()
    output = folder / (source.stem + COMPRESSED[source.suffix.lower()])
    record = folder / f'{source.stem}.json'
    try:
        if output.is_file() and json.loads(record.read_text()) == stamp(source):
            return output
    except (OSError, ValueError):
        pass
    record.unlink(missing_ok=True)
    output.unlink(missing_ok=True)
    folder.mkdir(parents=True, exist_ok=True)
    print(f'decompressing {source.name} ({source.stat().st_size / 1e9:.1f} GB; every content is checked against its SHA-256)', flush=True)
    run([Path(interpreter).parent / 'nsz', '-D', '--keys', keys, '-o', folder, source], logs / f'nsz-{folder.name}.log',
        f'{source.name} could not be decompressed')
    if not output.is_file():
        raise ValueError(f'nsz made no {output.name} from {source.name}')
    same_time(output, source)
    record.write_text(json.dumps(stamp(source)) + '\n')
    return output


def split(card, folder, keys, interpreter, logs):
    """{'base', 'update', 'update_version', 'dlc'} of a combined card, one NSP per title (games/acnh/tools/split_card.py)."""
    print(f'{Path(card).name} also holds the update or add-ons: one package per title is made from it', flush=True)
    log = logs / 'split-card.log'
    run([interpreter, '-B', '-m', 'games.acnh.tools.split_card', card, '--keys', keys, '--output', folder, '--title-id', 'card'],
        log, f'{Path(card).name} could not be split into its titles')
    found = json.loads((folder / 'split.json').read_text())
    for name in found['files']:
        same_time(folder / name, card)
    roles = {'base': None, 'update': None, 'update_version': None, 'dlc': []}
    for title in found['titles']:
        path = str(folder / title['file'])
        roles['dlc'].append(path) if title['role'] == 'dlc' else roles.update({title['role']: path})
        if title['role'] == 'update':
            roles['update_version'] = title['version']
    return roles


def of_the_card(game, argv, folder, keys, interpreter, logs):
    """argv with the titles of its combined card as files: the base game, and what the build has an option for unless it was
    given separately. An update of a version the build does not take is left out: the card's base game is whole, and a build
    that needs an update says which."""
    from tools.builder_jobs.classify import _supported
    card, takes, supported = argv[0], ONE_TITLE[game], _supported(game)
    titles = split(card, folder / 'card', keys, interpreter, logs)
    argv = [titles['base'], *argv[1:]]
    if titles['update'] and 'update' in takes and '--update' not in argv:
        if supported is None or titles['update_version'] in supported:
            argv += ['--update', titles['update']]
        else:
            print(f'the update on the card (v{titles["update_version"]}) is not one this builds: left out', flush=True)
    if 'dlc' in takes and '--dlc' not in argv:
        argv += [part for path in titles['dlc'] for part in ('--dlc', path)]
    return argv + card_fonts(game, card, argv, folder / 'fonts', keys, interpreter, logs)


def card_fonts(game, card, argv, folder, keys, interpreter, logs):
    """--shared-fonts with the system fonts of the card that was split: the build would take them from a card image, and its
    base game is an NSP now, which holds none. Nothing for fonts given, a game that reads none, or a card without them (one
    merged by a tool has an empty system update partition: MNG Launcher gives the open-source fonts). Fonts that cannot be
    read are said, and the build decides: Super Mario Party Jamboree has open-source ones, the others say what they need."""
    from tools.builder_jobs.classify import NO_SYSTEM_FONTS, card_update_ncas
    if '--firmware' in argv or '--shared-fonts' in argv or game in NO_SYSTEM_FONTS or not card_update_ncas(card):
        return []
    shutil.rmtree(folder, ignore_errors=True)
    try:
        run([interpreter, '-B', REPO / 'games/totk/scripts/extract_shared_fonts.py', '--keys', keys, '--xci', card, '--output', folder],
            logs / 'card-fonts.log', f'the system fonts of {Path(card).name} could not be read')
    except ValueError as problem:
        print(problem, flush=True)
        return []
    return ['--shared-fonts', str(folder)]


def opened(game, argv, work, interpreter=python):
    """The build's arguments with packages it can read."""
    argv, folder, logs = list(argv), Path(work) / 'containers', Path(work) / 'logs'
    keys = argv[argv.index('-k') + 1]
    interpreter = interpreter()
    for n, (role, i) in enumerate(compressed(game, argv)):
        argv[i] = str(decompress(argv[i], folder / (role if role != 'dlc' else f'dlc-{n}'), keys, interpreter, logs))
    return of_the_card(game, argv, folder, keys, interpreter, logs) if combined(game, argv) else argv


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', required=True)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('build', nargs=argparse.REMAINDER, help='-- the build script and its arguments')
    args = ap.parse_args(argv)
    script, *rest = args.build[1:] if args.build[:1] == ['--'] else args.build
    try:
        rest = opened(args.game, rest, args.work)
    except (ValueError, OSError, subprocess.CalledProcessError) as e:
        print(f'ERROR: {e}', file=sys.stderr, flush=True)
        return 1
    code = subprocess.run([sys.executable, '-u', script, *rest]).returncode
    if not code:
        shutil.rmtree(args.work / 'containers', ignore_errors=True)
    return code


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
