#!/usr/bin/env python3
"""Extract Hyrule Warriors: Definitive Edition 1.0.1 from your own cartridge dump, with its update applied.

The owner's dump is a merged "1G+1U" card: the base game and update v65536 live in the same image, and its
system update partition is empty, so the card carries no system fonts. nx_extract takes a base and an
update separately, and with a merged card the SAME image has to be handed to both slots. Passing "-" as
the update silently extracts the base, 1.0.0, whose main carries a different build ID; this script makes
that impossible to do by accident and verifies the result against assets/expected-1.0.1.json.

Keys stay in memory in nx_extract. Nothing is written inside the checkout.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
CHECKOUT = GAME.parents[1]
LIBHAC_SHA256 = '1431267861db5ff68216315b164f10c0edab4df162cedf5429bf8a143b76de19'


def run(command, env=None, log=None):
    result = subprocess.run([str(c) for c in command], env=env, capture_output=True, text=True)
    if log:
        log.write_text((result.stdout or '') + (result.stderr or ''))
    if result.returncode:
        tail = (result.stderr or result.stdout or '').strip().splitlines()[-12:]
        raise ValueError(f'{command[0]} failed:\n' + '\n'.join(tail))
    return result.stdout


def dotnet_root():
    root = os.environ.get('DOTNET_ROOT')
    if root and (Path(root) / 'dotnet').is_file():
        return Path(root)
    found = shutil.which('dotnet')
    if not found:
        raise ValueError('the .NET SDK is required to build nx_extract: set DOTNET_ROOT or put dotnet on PATH')
    return Path(found).resolve().parent


def build_nx_extract(work, package):
    """Build nx_extract from this game's own copy of the sources into <work>/tools/nx_extract/.

    Its NuGet.Config clears every online feed on purpose, so LibHac 0.19.0 has to be handed over as a
    local .nupkg through an explicit feed. Built in a temporary folder and copied over, as the donor's
    upstream script does: with an apostrophe in the output path MSBuild's conditions break, LibHac.dll
    and the executable are not copied, and the build still reports success.
    """
    import hashlib
    package = package.expanduser().resolve()
    if not package.is_file():
        raise ValueError(f'local LibHac 0.19.0 package is missing: {package}')
    if hashlib.sha256(package.read_bytes()).hexdigest() != LIBHAC_SHA256:
        raise ValueError('LibHac 0.19.0 package SHA-256 mismatch')
    feed = work / 'dependencies/nuget'
    feed.mkdir(parents=True, exist_ok=True)
    shutil.copy2(package, feed / 'libhac.0.19.0.nupkg')
    # Build from a copy outside the checkout: `dotnet restore`/`build` write obj/ and bin/ beside the
    # project, and this script promises to write nothing inside the repository.
    project = work / 'tools/nx_extract-src'
    if project.exists():
        shutil.rmtree(project)
    project.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(GAME / 'runtime/tools/nx_extract', project)
    logs = work / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DOTNET_ROOT=str(dotnet_root()),
               NUGET_PACKAGES=str(work / 'cache/nuget'),
               DOTNET_CLI_HOME=str(work / 'cache/dotnet'),
               TMPDIR=str(work / 'tmp'))
    for key in ('NUGET_PACKAGES', 'DOTNET_CLI_HOME', 'TMPDIR'):
        Path(env[key]).mkdir(parents=True, exist_ok=True)
    out = work / 'tools/nx_extract'
    with tempfile.TemporaryDirectory(prefix='nx_extract_', dir=env['TMPDIR']) as temporary:
        run(['dotnet', 'restore', project, '--configfile', project / 'NuGet.Config', '--source', feed,
             '-p:NuGetAudit=false', '-p:RestoreIgnoreFailedSources=false', '--force', '-v', 'minimal', '-nologo'],
            env=env, log=logs / 'nx_extract_restore.log')
        run(['dotnet', 'build', project, '--no-restore', '-c', 'Release', '-o', temporary, '-v', 'quiet', '-nologo'],
            env=env, log=logs / 'nx_extract_build.log')
        if not (Path(temporary) / 'nx_extract').is_file():
            raise ValueError(f'nx_extract built without an executable (see {logs / "nx_extract_build.log"})')
        if out.exists():
            shutil.rmtree(out)
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(temporary, out)
    return out / 'nx_extract'


def extract(nx, keys, card, destination, romfs):
    """The card in BOTH slots, which is what applies a merged card's own update.

    Unpacking the RomFS runs the manifest pass over the same card as well, into the same destination.
    That is not a belt-and-braces extra: assets/expected-1.0.1.json pins the MANIFEST's own SHA-256, so
    with no manifest beside the tree there is nothing the tree can be checked against, and
    inspect_inputs.tree_against_manifest refuses instead of pinning whatever was unpacked.
    """
    env = dict(os.environ, DOTNET_ROOT=str(dotnet_root()))
    command = [nx, keys, card, card, destination]
    out = run(command, env=env) if romfs else ''
    return out + run(command + ['--manifest'], env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('card', type=Path, help='your own cartridge dump (.xci), base + update v65536')
    parser.add_argument('--keys', required=True, type=Path, help='prod.keys dumped from your own Switch')
    parser.add_argument('--out', required=True, type=Path, help='a new folder for the extraction, outside the checkout')
    parser.add_argument('--libhac', type=Path,
                        default=Path(os.environ.get('HWDE_LIBHAC', '')) if os.environ.get('HWDE_LIBHAC') else None,
                        help='LibHac 0.19.0 .nupkg (or set HWDE_LIBHAC)')
    parser.add_argument('--nx-extract', type=Path, help='an already built nx_extract; otherwise it is built')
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

    nx = args.nx_extract.expanduser().resolve() if args.nx_extract else None
    if nx is None:
        if args.libhac is None:
            raise SystemExit('--libhac (or HWDE_LIBHAC) is needed to build nx_extract; '
                             'nx_extract takes no online NuGet feed')
        nx = build_nx_extract(out / 'work', args.libhac)
        print(f'built nx_extract: {nx}', flush=True)
    if not (nx.is_file() and os.access(nx, os.X_OK)):
        raise SystemExit(f'not an executable nx_extract: {nx}')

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
