#!/usr/bin/env python3
"""Re-pins OUR content for the copies this game has adapted (third_party/COPIES.md's table).

Every entry in `third_party/aoc-import.json` is pinned by exactly one hash. `sha256` is the donor's bytes
at the pinned commit and is never touched here. `ours_sha256` is OUR content, and only the files COPIES.md
declares adapted carry one: before story E-COPIES-1 those files had no pin at all and were simply exempted
from the integrity check, so inside them an accidental edit was invisible. Closing that costs exactly this
command, run by the story that changes one of them.

    repin_copies.py                 say what would change, change nothing (exit 1 if anything would)
    repin_copies.py --write         write the new pins

It deliberately does NOT write by default. A tool that re-pins whatever is on disk the moment the check
goes red would bless an accidental edit as readily as a deliberate change — the point of the check is that
a person reads the diff first. So this prints the files whose pin is stale and stops; `--write` is the
deliberate act.

A file COPIES.md does not declare is never given a pin of ours here: declaring the adaptation in the
document comes first, and tests/test_s1_gate.py is what keeps the two lists the same.

And a file the document DOES declare which is not in the checkout is refused outright (exit 2), because a
pin can only be written from the file it pins. Until 2026-11-29 that case was announced as a DROP and then
quietly skipped by apply(), so --write said it had written the pin and left the stale one in place -- the
one outcome a tool like this must never produce.
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
MANIFEST = GAME / 'third_party/aoc-import.json'
sys.path.insert(0, str(GAME / 'tests'))


def adapted():
    """The copies COPIES.md declares adapted, read out of the document's own table.

    The same reading tests/test_s1_gate.py does, imported from there rather than written twice: two
    readings of one document drift, and then the tool and the check disagree about what is adapted.
    """
    import test_s1_gate
    return test_s1_gate.adapted()


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def missing(declared):
    """The copies COPIES.md declares adapted that are not in the checkout.

    A pin is the file's own bytes, so for these there is nothing to write and the tool refuses: either the
    file comes back, or the document stops declaring it. Kept apart from stale() because the two have
    opposite answers -- one is work to do, this one is work that cannot be done.
    """
    return sorted(d for d in declared if not (GAME / d).is_file())


def stale(manifest, declared):
    """[(destination, pin now or None, the file's bytes now)] for every pin that needs writing.

    `now` is None only for a pin to DROP: the file is no longer declared adapted. A declared file that is
    missing is not in here at all -- missing() answers for it, and main() refuses before writing anything.
    """
    out = []
    for entry in manifest['files']:
        if entry['destination'] not in declared:
            if 'ours_sha256' in entry:
                out.append((entry['destination'], entry['ours_sha256'], None))   # not declared any more
            continue
        copy = GAME / entry['destination']
        if not copy.is_file():
            continue
        now = digest(copy)
        if entry.get('ours_sha256') != now:
            out.append((entry['destination'], entry.get('ours_sha256'), now))
    return out


def apply(manifest, declared):
    for entry in manifest['files']:
        if entry['destination'] in declared:
            copy = GAME / entry['destination']
            if not copy.is_file():
                # main() refuses before reaching here. Raising rather than skipping is the point: skipping
                # kept the old pin and reported success, so this is the shape that cannot come back
                raise FileNotFoundError(
                    f'{entry["destination"]} is declared adapted in third_party/COPIES.md and is not in '
                    'the checkout: its pin cannot be written')
            entry['ours_sha256'] = digest(copy)
        else:
            entry.pop('ours_sha256', None)
    return manifest


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--write', action='store_true', help='write the new pins into the manifest')
    args = ap.parse_args()

    manifest = json.loads(MANIFEST.read_text())
    declared = adapted()
    todo = stale(manifest, declared)
    print(f'{len(declared)} copies declared adapted in third_party/COPIES.md')
    gone = missing(declared)
    if gone:
        for destination in gone:
            print(f'  MISSING {destination}')
        print('\nnothing written. COPIES.md declares these adapted and they are not in the checkout, so '
              'there are no bytes to pin them by.\nEither the file comes back, or the document stops '
              'declaring it. Fix that first')
        return 2
    if not todo:
        print('every one of them is pinned by its own bytes already: nothing to do')
        return 0
    for destination, was, now in todo:
        if now is None:
            print(f'  DROP  {destination}  (COPIES.md no longer declares it adapted)')
        elif was is None:
            print(f'  PIN   {destination}  {now[:16]}')
        else:
            print(f'  REPIN {destination}  {was[:16]} -> {now[:16]}')
    if not args.write:
        print('\nnothing written. Read the diff of these files first, then run again with --write')
        return 1
    MANIFEST.write_text(json.dumps(apply(manifest, declared), indent=2) + '\n')
    print(f'\n{len(todo)} pin(s) written to {MANIFEST.relative_to(GAME)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
