"""Build tools/tkmm/prebuilt/macos-arm64/tkmm_merge (and its .sha256) from Program.cs, MngRom.cs and TkSharp at the commit
tools/deps/pins.py pins ('tksharp', DEV_SOURCES), with NativeAOT: one arm64 program, no .NET runtime, carried by the repository so a
player's Mac (and a Launcher, offline) needs no .NET. Run it only after changing those; it needs the .NET SDK
(tools/deps program dotnet) and the network the first time (TkSharp, NuGet packages).

TkSharp's embedded tables (made from the game's files) are left out (no_game_data.targets); the build checks that the
program holds none of their names.

    python3 tools/tkmm/build.py
"""
import hashlib
import os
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
        project = Path(work) / 'tkmm'
        project.mkdir()
        for name in ('Program.cs', 'MngRom.cs', 'TkmmMerge.csproj'):
            shutil.copy2(HERE / name, project / name)
        env = dict(os.environ, DOTNET_CLI_TELEMETRY_OPTOUT='1', DOTNET_NOLOGO='1')
        subprocess.run([str(dotnet), 'publish', str(project / 'TkmmMerge.csproj'), '-c', 'Release', '-o', str(Path(work) / 'out'),
                        f'-p:TkSharp={tksharp}', f'-p:CustomAfterMicrosoftCommonTargets={HERE / "no_game_data.targets"}'],
                       check=True, env=env)
        built = Path(work) / 'out' / 'tkmm_merge'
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
