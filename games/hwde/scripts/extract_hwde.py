#!/usr/bin/env python3
"""Extract Hyrule Warriors: Definitive Edition 1.0.1 from your own cartridge dump, with its update applied.

The owner's dump is a merged "1G+1U" card: the base game and update v65536 live in the same image, and its
system update partition is empty, so the card carries no system fonts. nx_extract takes a base and an
update separately, and with a merged card the SAME image has to be handed to both slots. Passing "-" as
the update silently extracts the base, 1.0.0, whose main carries a different build ID; this script makes
that impossible to do by accident and verifies the result against assets/expected-1.0.1.json.

Keys stay in memory in nx_extract. Nothing is written inside the checkout.

The extractor itself is the program this repository carries (prebuilt/macos-arm64/nx_extract), verified
by its recorded SHA-256 and never built here: a released Launcher carries no .NET SDK, no .NET runtime
and no LibHac package, so a fallback that compiled it would keep that dependency alive. Rebuilding it is
a developer's job (tools/nx_extract/publish_native.sh).
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
CHECKOUT = GAME.parents[1]


def run(command, env=None, log=None):
    result = subprocess.run([str(c) for c in command], env=env, capture_output=True, text=True)
    if log:
        log.write_text((result.stdout or '') + (result.stderr or ''))
    if result.returncode:
        tail = (result.stderr or result.stdout or '').strip().splitlines()[-12:]
        raise ValueError(f'{command[0]} failed:\n' + '\n'.join(tail))
    return result.stdout


PREBUILT = GAME / 'prebuilt/macos-arm64/nx_extract'


def recorded_digest(binary):
    """The SHA-256 this repository records for a prebuilt tool: `<tool>.sha256` beside it, as games/xc3
    records its totk_xlate, or the line naming it in SHA256SUMS, as this folder's dmsh_xlate is recorded."""
    texts = []
    beside = binary.with_name(binary.name + '.sha256')
    if beside.is_file():
        texts.append(beside.read_text(errors='replace'))
    sums = binary.parent / 'SHA256SUMS'
    if sums.is_file():
        texts += [line for line in sums.read_text(errors='replace').splitlines() if binary.name in line]
    for text in texts:
        found = re.search(r'\b[0-9a-f]{64}\b', text)
        if found:
            return found.group(0)
    return None


def prebuilt_nx_extract(binary=PREBUILT):
    """The extractor an extraction runs: the program this repository carries, verified by its recorded hash.

    It is never built here, and there is no fallback that builds it. A released Launcher carries no .NET
    SDK, no .NET runtime and no LibHac package (tools/deps/offline.py NOT_CARRIED), so a path that could
    compile this tool when it is missing would keep exactly the dependency that is forbidden: the build
    would work on this Mac and stop on a player's. Rebuilding is a developer's job, with its own script,
    and a missing or altered binary is an error with a diagnostic, not something to repair silently.
    """
    rebuild = 'games/hwde/tools/nx_extract/publish_native.sh'
    if not binary.is_file():
        raise SystemExit(f'the extractor this repository carries is missing: {binary}\n'
                         f'it is not built here: restore the file, or rebuild it on a Mac that has the .NET '
                         f'SDK with {rebuild} and record its new SHA-256')
    if not os.access(binary, os.X_OK):
        raise SystemExit(f'{binary} is not executable: restore the file, its mode included')
    digest = recorded_digest(binary)
    if digest is None:
        raise SystemExit(f'no SHA-256 is recorded for {binary.name} beside it or in SHA256SUMS: an unverified '
                         f'extractor is not run')
    actual = hashlib.sha256(binary.read_bytes()).hexdigest()
    if actual != digest:
        raise SystemExit(f'{binary.name} is not the program this repository records:\n'
                         f'  recorded {digest}\n  on disk  {actual}\n'
                         f'restore the file, or rebuild it with {rebuild} and record the new hash')
    return binary


def extract(nx, keys, card, destination, romfs):
    """The card in BOTH slots, which is what applies a merged card's own update.

    Unpacking the RomFS runs the manifest pass over the same card as well, into the same destination.
    That is not a belt-and-braces extra: assets/expected-1.0.1.json pins the MANIFEST's own SHA-256, so
    with no manifest beside the tree there is nothing the tree can be checked against, and
    inspect_inputs.tree_against_manifest refuses instead of pinning whatever was unpacked.
    """
    # No DOTNET_ROOT: the extractor this repository carries needs no .NET runtime, and asking for one here
    # would make the extraction fail on the very Macs this change is for (auditor, 2026-12-03).
    command = [nx, keys, card, card, destination]
    out = run(command) if romfs else ''
    return out + run(command + ['--manifest'])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('card', type=Path, help='your own cartridge dump (.xci), base + update v65536')
    parser.add_argument('--keys', required=True, type=Path, help='prod.keys dumped from your own Switch')
    parser.add_argument('--out', required=True, type=Path, help='a new folder for the extraction, outside the checkout')
    parser.add_argument('--nx-extract', type=Path,
                        help='another nx_extract to run (a developer testing a new build); by default the one '
                             'this repository carries, verified by its recorded SHA-256')
    parser.add_argument('--romfs', action='store_true',
                        help='unpack the whole 12.75 GB RomFS instead of writing only its manifest')
    args = parser.parse_args()

    card = args.card.expanduser().resolve()
    keys = args.keys.expanduser().resolve()
    out = args.out.expanduser().resolve()
    for path, what in ((card, 'the card'), (keys, 'prod.keys')):
        if not path.is_file():
            raise SystemExit(f'no such file: {what}: {path}')
    if out == CHECKOUT or CHECKOUT in out.parents or out in CHECKOUT.parents:
        raise SystemExit(f'--out must be outside the checkout: {out}')
    if out.exists() and any(out.iterdir()):
        raise SystemExit(f'--out exists and is not empty; choose a new folder: {out}')
    out.mkdir(parents=True, exist_ok=True)

    if args.nx_extract:
        nx = args.nx_extract.expanduser().resolve()
        if not (nx.is_file() and os.access(nx, os.X_OK)):
            raise SystemExit(f'not an executable nx_extract: {nx}')
        print(f'running the nx_extract handed in: {nx}', flush=True)
    else:
        nx = prebuilt_nx_extract()

    destination = out / 'extract'
    print(f'extracting with the update applied (the card in both slots) → {destination}', flush=True)
    print(extract(nx, keys, card, destination, args.romfs), end='', flush=True)

    sys.path.insert(0, str(GAME / 'scripts'))
    import inspect_inputs as ii
    version = ii.version_of_input(destination)        # raises, naming 1.0.0, if the update is missing
    report = ii.inspect(destination, ii.pins_of(version))
    (out / 'input-report.json').write_text(json.dumps(report, indent=1) + '\n')
    print(f"verified {report['version']}: {report['romfs']['files']} RomFS files "
          f"({report['romfs']['form']}), main {report['modules']['main']['build_id'][:16]}…", flush=True)
    print(f"report: {out / 'input-report.json'}", flush=True)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, SystemExit) as error:
        raise SystemExit(f'extract_hwde: {error}' if isinstance(error, ValueError) else error)
