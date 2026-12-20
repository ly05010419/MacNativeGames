"""Build tools/tkmm/prebuilt/macos-arm64/tkmm_merge (and its .sha256) from Program.cs, MngRom.cs and TkSharp at the commit
tools/deps/pins.py pins ('tksharp', DEV_SOURCES), with NativeAOT: one arm64 program, no .NET runtime, carried by the repository so a
player's Mac (and a Launcher, offline) needs no .NET. Run it only after changing those; it needs the .NET SDK
(tools/deps program dotnet) and the network the first time (TkSharp, NuGet packages).

TkSharp's embedded tables (made from the game's files) are left out (no_game_data.targets); the build checks that the
program holds none of their names. A copy of TkSharp gets MngTables.cs, and its five reads of those tables go through it
(TABLE_READ, checked by count), so tkmm_merge --tables reads the ones the builder downloaded on the player's Mac.
The program built is run once with --check-enums: every [Flags] enum the model libraries check strictly must list its
values (MngEnumArrays.cs, #2551), or the program is not copied.

    python3 tools/tkmm/build.py
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
OUT = HERE / 'prebuilt/macos-arm64/tkmm_merge'
# the delta tables are named GameDataDelta.<from>-<to>.gdldelta; the bare word is also in the code that would load one
GAME_TABLES = (b'RsdbCache.bpcc', b'RsdbIndex.bpcc', b'GameDataIndex.bpclt', b'GameDataDelta.100-', b'Checksums.bpclt',
               b'PackFileLookup.pkcache', b'o_expression_pre_normal": [')   # MaterialDiff.json is carried empty
# TkSharp.Merging's reads of its embedded tables (RsdbIndex, RsdbCache, GameDataIndex, GameDataDelta, MaterialDiff)
TABLE_READ = re.compile(r'typeof\((\w+)\)\.Assembly\s*\.GetManifestResourceStream\(')
TABLE_READS = 5


def tksharp_copy(source, copy):
    """A copy of TkSharp whose table reads go through MngTables (MngTables.cs added to TkSharp.Merging)."""
    shutil.copytree(source, copy, ignore=shutil.ignore_patterns('.git', 'bin', 'obj'))
    merging = Path(copy) / 'TkSharp.Merging'
    shutil.copy2(HERE / 'MngTables.cs', merging / 'MngTables.cs')
    found = 0
    for path in sorted(merging.rglob('*.cs')):
        text = path.read_text(encoding='utf-8')
        new, n = TABLE_READ.subn(r'global::TkSharp.Merging.MngTables.Open(typeof(\1).Assembly, ', text)
        if n:
            path.write_text(new, encoding='utf-8')
            found += n
    if found != TABLE_READS:
        sys.exit(f'TkSharp has {found} table reads, {TABLE_READS} expected: check MngTables against this commit')
    return Path(copy)


def main():
    sys.path.insert(0, str(REPO))
    from tools.deps import cache, program
    from tools.deps.core import git_fetch
    from tools.deps.pins import DEV_SOURCES
    _, url, commit = DEV_SOURCES['tksharp']
    tksharp = git_fetch(url, commit, cache() / 'src' / f'tksharp-{commit[:12]}')
    dotnet = program('dotnet')
    with tempfile.TemporaryDirectory() as work:
        work = os.path.realpath(work)   # /var is /private/var: project references are made relative to the real folder
        tksharp = tksharp_copy(tksharp, Path(work) / 'tksharp')
        project = Path(work) / 'tkmm'
        project.mkdir()
        for name in ('Program.cs', 'MngRom.cs', 'MngMals.cs', 'MngEnumArrays.cs', 'TkmmMerge.csproj'):
            shutil.copy2(HERE / name, project / name)
        env = dict(os.environ, DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_NOLOGO='1')
        subprocess.run([str(dotnet), 'publish', str(project / 'TkmmMerge.csproj'), '-c', 'Release', '-o', str(Path(work) / 'out'),
                        f'-p:TkSharp={tksharp}', f'-p:CustomAfterMicrosoftCommonTargets={HERE / "no_game_data.targets"}',
                        '-p:TrimmerSingleWarn=false'],   # each AOT warning of the libraries, not one line per library
                       check=True, env=env)
        built = Path(work) / 'out' / 'tkmm_merge'
        enums = subprocess.run([str(built), '--check-enums'], capture_output=True, text=True)
        if enums.returncode:
            sys.exit(f'tkmm_merge cannot list the values of every [Flags] enum (MngEnumArrays.cs Kept): {enums.stdout.strip()}'
                     f'{enums.stderr.strip()}')
        print(f'enum check: {enums.stdout.strip()}')
        data = built.read_bytes()
        found = [name.decode() for name in GAME_TABLES if name in data]
        if found:
            sys.exit(f'tkmm_merge holds TkSharp tables made from the game ({", ".join(found)}): not copied')
        OUT.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(built, OUT)
    digest = hashlib.sha256(OUT.read_bytes()).hexdigest()
    (OUT.parent / 'tkmm_merge.sha256').write_text(digest + '\n')
    print(f'{OUT} ({OUT.stat().st_size:,} bytes) {digest}')


if __name__ == '__main__':
    main()
