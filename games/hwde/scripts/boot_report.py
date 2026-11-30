#!/usr/bin/env python3
"""What the first boot needs, and what it said. Starts nothing.

    boot_report.py --check <work-dir>     is everything a first boot needs in place? (nothing is started)
    boot_report.py --read  <session-dir>  the first-failure report out of host.log and run.json

The first boot of this port is one event the owner watches once, and a 60-second run writes a log nobody
reads line by line. These two modes exist so that event is not spent discovering a missing path, and so
what comes out of it is a page instead of a file:

  --check  reports every input scripts/run_hwde.py will reach for, present or missing, and says which of
           the two locks in assets/first-boot.json are held. It never starts the host and never takes the
           diagnostic lock: running it while a diagnostic is in flight is safe.
  --read   names the ending -- exit code, signal, or the time limit, which it takes from run.json's own
           `timed_out`/`stopped_by` because a run we stopped ourselves exits at -SIGTERM and reading that
           as a death would report the ordinary good outcome as a crash -- the first FATAL, every UNIMPL import
           the game actually called -- which for this port is the answer everyone is waiting for, since
           the host is still the donor's and shaped for SDK 16 -- the first [RED] lines, and the tail.

The host's own vocabulary is what this anchors on, not a guess at it (runtime/host/dm.h):
    [dm] FATAL ...     die(): the host gave up here, and the process aborted
    [dm] [RED] ...      something the host wants read, with the run continuing
    [dm] UNIMPL <sym>  an import with no host implementation, logged once per symbol (runtime/host/hle.c)

A SUBSYSTEM PUTS ITS OWN TAG BETWEEN THE TWO. nvn_mtl.m's MLOG writes "[dm] [nvn-mtl] ", and the nvn,
aoc-timing, mem and bootprof layers write their tag inside the LOG format string, so the same words come
out as "[dm] [nvn-mtl] [RED] ..." and, through MDIE, as "[dm] [nvn-mtl] FATAL ...". These patterns used to
require the keyword immediately after "[dm] ", so every one of those was invisible: boot-3-audren-lock's
six "shader ... is not in the shader map" lines were reported as "[RED] lines: 0" (2026-11-30, caught in
review, not here). The tag is now optional, and it is PRINTED, so the reader can see which layer spoke.
"""
import argparse
import json
import re
import signal
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'scripts'))

# One tag chain for every anchor. Non-greedy before [RED] so the chain cannot swallow [RED] itself.
TAG = r'((?:\[[^\]]+\] )*?)'
FATAL = re.compile(r'^\[dm\] ' + TAG + r'FATAL (.*)$')
# The host catches its own fatal signals and _exit(128 + sig)s (runtime/host/crash.c), so a segfault
# arrives as a POSITIVE exit code with a dump in the log, not as a negative returncode. Until 2026-11-29
# this report had neither anchor: the first boot came back as a bare 'exit 139' with 'FATAL: 0, UNIMPL: 0,
# [RED]: 0' under it, which reads as nothing having happened. It was a null dereference in the SDK.
CRASH = re.compile(r'^\[dm\] ' + TAG + r'CRASH sig=(\d+)\s*(.*)$')
BT = re.compile(r'^\[dm\] ' + TAG + r'bt: (.*)$')
RED = re.compile(r'^\[dm\] ' + TAG + r'\[RED\] (.*)$')
UNIMPL = re.compile(r'^\[dm\] ' + TAG + r'UNIMPL (\S+)')


def locks():
    """[(name, held reason or '')] for the two locks, read through build_hwde so there is one reader."""
    import build_hwde
    return [('build', build_hwde.build_hold()), ('run (the boot)', build_hwde.first_boot_hold())]


def inputs(work, package=None):
    """[(what, path, present)] for everything run_hwde.py reaches for, in the order it needs them."""
    import build_hwde
    work = Path(work).expanduser().resolve()
    build = work / 'build'
    extract = build / 'extract'
    tags = sorted(p.name for p in extract.iterdir() if (p / 'RomFS').is_dir()) if extract.is_dir() else []
    tag = package or (tags[0] if len(tags) == 1 else None)
    rows = [('the built host', build / 'tools/dmhost'),
            ('the game profile to copy', work / f'source/dm/games/{build_hwde.TITLE}'),
            ('the shader cache', build / 'shader/cache'),
            ('the fonts', build / 'font')]
    if tag:
        rows += [(f'the rewritten outputs ({tag})', build / f'patched_{tag}'),
                 (f'the extracted RomFS ({tag})', extract / tag / 'RomFS'),
                 (f'the extracted ExeFS ({tag})', extract / tag / 'ExeFS')]
    return tag, tags, [(what, path, path.exists()) for what, path in rows]


def running():
    """The dmhost processes already running; one diagnostic at a time is run_hwde.py's own rule."""
    found = subprocess.run(['pgrep', '-x', 'dmhost'], capture_output=True, text=True)
    return [line for line in found.stdout.split() if line.strip()]


def check(work, package=None):
    tag, tags, rows = inputs(work, package)
    print(f'what a first boot needs, under {Path(work).expanduser().resolve()}')
    missing = [what for what, _path, present in rows if not present]
    for what, path, present in rows:
        print(f'  {"present" if present else "MISSING"}  {what}: {path}')
    if not tags:
        print('  MISSING  an extraction: build/extract/<package>/RomFS (scripts/build_hwde.py stages it)')
        missing.append('an extraction')
    elif tag is None:
        print(f'  CHOOSE   --package, one of: {" ".join(tags)}')
        missing.append('a package choice')
    alive = running()
    print(f'  {"clear" if not alive else "BUSY"}    no dmhost already running'
          + (f': pids {" ".join(alive)}' if alive else ''))
    for name, held in locks():
        print(f'  {"HELD" if held else "lifted"}    the {name} lock'
              + (f': {held.split(".")[0]}.' if held else ''))
    print()
    if missing:
        print('not ready: ' + ', '.join(missing))
        print('nothing was started, and nothing here lifts a lock.')
        return 1
    held = [name for name, reason in locks() if reason]
    print('every input is in place.' + (f' Still held: the {" and the ".join(held)} lock.' if held else ''))
    print('nothing was started.')
    return 0


def read(session):
    session = Path(session).expanduser().resolve()
    record = session / 'run.json'
    log = session / 'host.log'
    if not record.is_file():
        raise SystemExit(f'no run.json in {session}: that folder is not a run of scripts/run_hwde.py')
    run = json.loads(record.read_text())
    lines = log.read_text(errors='replace').splitlines() if log.is_file() else []
    code, elapsed, limit = run.get('exit'), run.get('elapsed'), run.get('duration_limit')
    how = run.get('stopped_by')
    if code is None:
        ending = 'the run never finished: run.json has no exit code, so the diagnostic was interrupted'
    elif run.get('timed_out'):
        # The bounded run's own shutdown, read off run_hwde.py's record of it rather than guessed. It
        # exits at -SIGTERM like a process killed from outside, and a report that called that a death
        # would turn the ordinary good outcome -- it ran the whole minute -- into a crash (2026-11-29).
        # Never inferred from elapsed >= limit either: that reads a crash in the final second as clean.
        ending = (f'reached the {limit:g} s limit and we shut it down'
                  + (', and it ignored SIGTERM, so SIGKILL' if how == 'kill' else ' (SIGTERM)')
                  + ': it did not fall over by itself')
    elif code >= 128 and code - 128 in set(int(s) for s in signal.Signals):
        # The host's own crash handler ran: it printed the dump below and exited 128 + the signal
        name = signal.Signals(code - 128).name
        ending = (f'crashed on {name} and the host dumped itself (exit {code})'
                  + (' — that is die(), the host gave up' if name == 'SIGABRT' else ''))
    elif code < 0:
        name = signal.Signals(-code).name
        ending = (f'killed by {name} before the host could dump itself'
                  + (' — that is die(), the host gave up' if name == 'SIGABRT' else '')
                  + (', and run.json does not record a deadline, so this came from outside the run'
                     if name == 'SIGTERM' else ''))
    else:
        ending = f'exit {code}' + (' — clean' if code == 0 else '')
    print(f'{session.name}: {ending}')
    if elapsed is not None:
        print(f'  ran {elapsed:.1f} s of the {limit:g} s allowed, {len(lines)} log lines')
    if run.get('host_sha256'):
        print(f'  host {run["host_sha256"][:16]}…, source {run.get("source_revision", "?")[:12]}')

    crash = [(m.group(2), m.group(3)) for m in (CRASH.match(line) for line in lines) if m]
    for sig, where in crash:
        name = signal.Signals(int(sig)).name if int(sig) in set(int(s) for s in signal.Signals) else f'signal {sig}'
        print(f'\nCRASH {name}: {where}')
        for line in lines:
            match = BT.match(line)
            if match:
                print(f'  bt: {match.group(2)}')
                break
    # (tag, message): the tag is kept so a fatal from the Metal layer (MDIE) is not printed as if die() had said it
    fatal = [(m.group(1).strip(), m.group(2)) for m in (FATAL.match(line) for line in lines) if m]
    unimpl, seen = [], set()
    for line in lines:
        match = UNIMPL.match(line)
        if match and match.group(2) not in seen:
            seen.add(match.group(2))
            unimpl.append(match.group(2))
    red = [(m.group(1).strip(), m.group(2)) for m in (RED.match(line) for line in lines) if m]
    print(f'\nFATAL: {len(fatal)}')
    for tag, one in fatal[:3]:
        print(f'  {tag + " " if tag else ""}{one}')
    print(f'\nimports the game called that this host does not implement: {len(unimpl)}')
    for one in unimpl[:25]:
        print(f'  {one}')
    if len(unimpl) > 25:
        print(f'  … and {len(unimpl) - 25} more (grep UNIMPL {log})')
    print(f'\n[RED] lines: {len(red)}')
    for tag, one in red[:8]:
        print(f'  {tag + " " if tag else ""}{one}')
    if len(red) > 8:
        print(f'  … and {len(red) - 8} more (grep "\\[RED\\]" {log})')
    if lines:
        print('\nthe last lines:')
        for line in lines[-12:]:
            print(f'  {line}')
    print(f'\nthe whole log: {log}')
    return 0 if code == 0 else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--check', type=Path, metavar='WORK', help='is everything a first boot needs in place?')
    group.add_argument('--read', type=Path, metavar='SESSION', help='report on a finished run')
    parser.add_argument('--package', help='which version to check, e.g. v65536, when the work folder holds several')
    args = parser.parse_args()
    return check(args.check, args.package) if args.check else read(args.read)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, json.JSONDecodeError) as error:
        sys.exit(f'error: {error}')
