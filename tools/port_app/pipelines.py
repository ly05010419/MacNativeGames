"""The Mac pipeline archive of a port's app, made while packaging from the warm-up lists the app carries: Tears of the
Kingdom's build_app.py resolve_lists, mac_pipelines, mac_pipeline_files, pipeline_bundle and link_pipelines, for the ports
packed through tools/port_app (user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"). Mario Kart 8 Deluxe's first
start on a new data folder warmed 0 render pipelines (its app carried no list of them) and its first race compiled 2,000
on the spot ("建管线 2000 次，从存档取 0 次，现编 2000 次"), while Tears of the Kingdom's app carries both the list and the
archive made from it.

    build = <the app being assembled>/Contents/Resources/<game>/build
    pipelines.warm_lists(game_list, seed, build, logs)          # build/pso_title.tsv, build/pso_manifest.tsv
    helper = pipelines.mac_archive(program, rewritten, build, seed, work, bundle_id, logs, cwd=work)
    if helper: pipelines.place(helper, app, build)              # Contents/Helpers/Pipelines.bundle, build/pipelines

The program is the game binary of the work folder, which the app carries a clone of, with the precompiled libraries the
app carries beside it (build/shader-libs): its pipeline-archive mode with TOTK_PIPELINE_ARCHIVE_HOST=1
(totk_pipeline_archive_port_fill.h) makes every pipeline of the lists from the libraries the Mac game loads, on this Mac's
GPU, into a cache folder of the work folder; the app takes them from build/pipelines at its first start
(totk_pipeline_archive.h par_load_prebuilt) instead of compiling them in play. Nothing runs inside the app being
assembled (bundle.py, build_app.run_outside_bundle). When the lists, the seed, the libraries or the program changed, the
last packaging's pipelines are checked against them (TOTK_PAR_RECHECK=1: only those described otherwise now are compiled
again), not thrown away. Another Mac's GPU fills its own archive at its first start, as before; nothing here stops the
packaging. build_app.py is not imported (bundle.py says why); tests/test_port_pipelines.py checks the two make the same
files and run the tool the same way."""
from hashlib import sha256
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import time

from . import bundle

REPO = Path(__file__).resolve().parents[2]
LIST_TOOL = REPO / 'games/totk/scripts/shader_list.py'   # the shader inbox's merge writes every game's list with it
PAR_SCHEMA = 6   # shared/third_party/d2r_gfx/gfx/nvn/totk_pipeline_archive.h PAR_SCHEMA (tests/test_port_pipelines.py)
BUNDLE = 'Pipelines.bundle'   # Contents/Helpers/<this>: the ports' apps hold one game version


def say(message):
    print(message, flush=True)


def run_logged(cmd, log, *, cwd=None, env=None):
    """A step with its whole output in log (build_app.run); on failure CalledProcessError carrying the log's last lines."""
    log = Path(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(c) for c in cmd]
    with open(log, 'w') as out:
        done = subprocess.run(cmd, cwd=cwd, env=env, stdout=out, stderr=subprocess.STDOUT)
    if done.returncode:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-20:])
        raise subprocess.CalledProcessError(done.returncode, cmd, output=tail)


def rows(path):
    """The rows of a list file: its lines that are not comments (0 when it cannot be read)."""
    try:
        return sum(1 for line in Path(path).read_text().splitlines() if line and not line.startswith('#'))
    except OSError:
        return 0


def last_json(log):
    """The tool's report: the last line of its log that is a JSON object (build_app.last_json)."""
    try:
        lines = Path(log).read_text(errors='replace').splitlines()
    except OSError:
        return None
    for line in reversed(lines):
        if line.startswith('{'):
            try:
                return json.loads(line)
            except ValueError:
                pass
    return None


def warm_lists(game_list, seed, build, logs, python=None):
    """build/pso_title.tsv and build/pso_manifest.tsv beside the shader map, where the runtime's warm-up, its contribution
    filter and the launcher read them: the rows of the game's shader list (assets/shader_list.tsv, which the shader inbox
    grows), each variant named as the app's seed serves its bind state (shader_list.py resolve, as build_app.resolve_lists).
    A row naming a variant the seed cannot build is left out: the game makes that pipeline when it meets it, and a seed
    made with the list carries it. Without a list or a seed the app has neither file, as before. Returns the two files."""
    build, seed, logs = Path(build), Path(seed) if seed else None, Path(logs)
    title, manifest = build / 'pso_title.tsv', build / 'pso_manifest.tsv'
    for old in (title, manifest):
        old.unlink(missing_ok=True)
    if not Path(game_list).is_file() or not seed or not (seed / 'seed-manifest.json').is_file():
        say('   warm-up lists: ' + ('the game has no shader list yet' if not Path(game_list).is_file() else 'no shader seed')
            + ': the first start warms what the seed names')
        return []
    build.mkdir(parents=True, exist_ok=True)
    log = logs / 'shader-list-resolve.log'
    run_logged([python or sys.executable, '-B', LIST_TOOL, 'resolve', seed, game_list, manifest, title], log)
    for line in log.read_text(errors='replace').splitlines():
        if ': ' in line and ' rows;' in line:   # "<file>: N rows; left out ..." for each list
            say(f'   warm-up list {Path(line.split(": ")[0]).name}: {line.split(": ", 1)[1]}')
    return [title, manifest]


def mac_archive(program, rewritten, build, seed, work, bundle_id, logs, *, cwd):
    """The Mac's pipeline archive of the app's warm-up lists (build_app.mac_pipelines), as a signed bundle in the work folder
    (pipeline_bundle), or None when there is none: no lists, no seed, the tool failed or made nothing (the app then fills
    its archive at its first start, as before).
      program    the game binary of the work folder, run as it is (build/shader-libs beside it: the app's libraries)
      rewritten  its first argument, the game's rewritten modules (relative to cwd)
      build      the app's build folder being assembled, holding the lists warm_lists wrote
      seed       the seed folder the app's is cloned from (its seed-manifest.json names the translation chain)
    The pipelines stay in <work>/build/mac-pipelines between packagings (the stamp inputs.txt says what they were made
    for); the tool's log is <logs>/mac-pipelines.log."""
    program, build, seed, work, logs = Path(program), Path(build), Path(seed) if seed else None, Path(work), Path(logs)
    manifest = seed / 'seed-manifest.json' if seed else None
    lists = [p for p in (build / 'pso_title.tsv', build / 'pso_manifest.tsv', seed / 'pso_manifest.tsv') if p.is_file()] if seed else []
    if not any(rows(p) for p in lists) or not manifest.is_file():
        say('   pipeline archive: no warm-up lists or no seed, so the first start fills it itself')
        return None
    folder = work / 'build/mac-pipelines'
    # The compiled libraries the tool loads (named by their source's SHA-256) are inputs too: a pipeline made while a
    # shader was compiled from source may not match the function its library holds (build_app.mac_pipelines).
    libs = ''.join(f'{p.name}\n' for p in sorted((program.parent / 'shader-libs').glob('*.metallib'))).encode()
    want = sha256(b''.join(p.read_bytes() for p in [manifest, *lists, program]) + libs).hexdigest()
    stamp = folder / 'inputs.txt'
    was = stamp.read_text().split() if stamp.is_file() else []
    kept = was == [want]
    recheck = was[:1] != [want]   # other shaders, lists, libraries or binary: checked against the archive, not thrown away
    folder.mkdir(parents=True, exist_ok=True)
    say("   pipeline archive: making it for this Mac's GPU, so the first start compiles none of the lists' pipelines" + (
        ' (kept from the last packaging)' if kept else " (checking the last packaging's against this one)"
        if (folder / 'cache/pipelines').is_dir() else ' (a few minutes the first time)'))
    started = time.monotonic()
    log = logs / 'mac-pipelines.log'
    env = dict(os.environ, TOTK_SHADER_CACHE=str(folder / 'cache'), TOTK_SHADER_SEED_DIR=str(seed),
               TOTK_PIPELINE_ARCHIVE_HOST='1', TOTK_DEBUG_LOG='1', TOTK_PAR_RECHECK='1' if recheck else '0')
    try:
        run_logged([program, rewritten, 'pipeline-archive', *lists], log, cwd=cwd, env=env)
    except (subprocess.CalledProcessError, OSError) as error:
        report = last_json(log) or {}
        if not any(report.get(k) for k in ('render', 'compute', 'mesh', 'kept')):
            why = f'the tool stopped (exit {error.returncode})' if isinstance(error, subprocess.CalledProcessError) else str(error)
            say(f'   not made, the first start fills it instead: {why} (see {log})')
            return None
        # Some files could not be written, or some pipelines not made (report 2334: 30,614 good ones were dropped): the
        # rest go in, the first start makes the missing ones, the next packaging retries them (the stamp says partial).
        say(f"   {report.get('write_failed', 0)} archive files not written and {report.get('failed', 0)} pipelines not made: "
            'the first start makes those')
        stamp.write_text(want + ' partial\n')
    else:
        stamp.write_text(want + '\n')
        report = last_json(log) or {}
    arch, chain = report.get('arch'), json.loads(manifest.read_text()).get('chain')
    if not arch or not chain:
        say(f'   no GPU architecture or chain in the report, the first start fills it instead (see {log})')
        return None
    files = folder / 'files'
    n = pipeline_files(folder / 'cache/pipelines', files, arch, chain)
    say(f"   {n:,} pipelines for {arch} in {time.monotonic() - started:.0f} s ({report.get('failed', 0)} failed, "
        f"{report.get('missing', 0)} naming a shader the seed lacks); another Mac's GPU fills its own at its first start")
    return pipeline_bundle(files, work / 'build/pipeline-bundles' / BUNDLE, f'{bundle_id}.pipelines', logs) if n else None


def pipeline_files(made, files, arch, chain):
    """The pipeline-archive mode's files (<name>.metalarchive + <name>.keys in `made`) into `files` as the runtime reads
    them (par_load_prebuilt): pipelines-<arch>-<name>.metalarchive, the index pipelines-<arch>.tsv ("<key>\\t<name>", each
    key once, in the file the tool itself takes for it: the newest that lists it) and pipelines-<arch>.json (schema, chain,
    arch). build_app.mac_pipeline_files, which also reads Ocarina of Time's Metal 4 files (none here). Returns how many."""
    made, files = Path(made), Path(files)
    files.mkdir(parents=True, exist_ok=True)
    for old in files.glob('pipelines-*'):
        old.unlink()
    def kind(folder, ext, prefix):
        return [(k, ext, prefix + k.stem) for k in (p.with_suffix('.keys') for p in folder.glob(f'*.{ext}')) if k.is_file()]
    batches = sorted(kind(made, 'metalarchive', '') + kind(made.parent / 'pipelines-mtl4', 'mtl4a', 'm4-'),
                     key=lambda b: (b[0].stat().st_mtime, b[2]))
    owner = {}
    for keys, _, name in batches:
        for key in keys.read_text().split('\n'):
            if key:
                owner[key] = name
    index = []
    for keys, ext, name in batches:
        mine = list(dict.fromkeys(key for key in keys.read_text().split('\n') if key and owner.get(key) == name))
        if not mine:
            continue   # every key it lists was written again later: the app does not carry it
        clone_with_time(keys.with_suffix('.' + ext), files / f'pipelines-{arch}-{name}.{ext}')
        index += [f'{key}\t{name}' for key in mine]
    if not index:
        return 0
    lowered = made / 'float-rmw-lowered.txt'
    keys = sorted({c[1] for c in (line.split('\t') for line in lowered.read_text().splitlines()) if len(c) == 2 and c[0] == arch and c[1]}
                  ) if lowered.is_file() else []
    if keys:
        (files / f'pipelines-{arch}-lowered.txt').write_text('\n'.join(keys) + '\n')
    (files / f'pipelines-{arch}.tsv').write_text('\n'.join(index) + '\n')
    (files / f'pipelines-{arch}.json').write_text(json.dumps({'schema': PAR_SCHEMA, 'chain': chain, 'arch': arch,
                                                              'pipelines': len(index)}, indent=1) + '\n')
    return len(index)


def clone_with_time(source, target):
    """A clone keeping the source's modification time (build_app.clone, clonefile): files_stamp knows an archive file the
    tool did not write again by it, so an unchanged archive is not signed again."""
    bundle.clone_file(source, target)
    st = os.stat(source)
    os.utime(target, ns=(st.st_atime_ns, st.st_mtime_ns))


def files_stamp(folder):
    """What a pipeline archive is (build_app.pipeline_files_stamp): each pipelines-* file's name and size, an archive file
    also by its modification time (clone_file keeps the time of the file the tool wrote), the small index files by their
    bytes."""
    h = sha256()
    for p in sorted(p for p in Path(folder).iterdir() if p.is_file() and p.name.startswith('pipelines-')):
        st = p.stat()
        h.update(f'{p.name} {st.st_size} {st.st_mtime_ns if p.suffix in (".metalarchive", ".mtl4a") else sha256(p.read_bytes()).hexdigest()}\n'.encode())
    return h.hexdigest()


def pipeline_bundle(files, helper, bundle_id, logs):
    """The archive's files as a signed bundle of their own at `helper` in the work folder (build_app.pipeline_bundle),
    signed again only when an archive file changed: the app's seal then records only its signature, and an unchanged one
    stays in the installed app (bundle.install_app keeps an entry whose seal is the same). The app reads it through
    build/pipelines (place)."""
    files, helper, logs = Path(files), Path(helper), Path(logs)
    stamp = helper.with_name(helper.name + '.json')
    want = {'format': 1, 'files': files_stamp(files)}
    try:
        have = json.loads(stamp.read_text()) if (helper / 'Contents/_CodeSignature/CodeResources').is_file() else None
    except (OSError, ValueError):
        have = None
    if have == want:
        return helper
    say('   the pipeline archive bundle is signed again (' + ('none in this work folder' if have is None else 'an archive file changed') + ')')
    tmp = helper.with_name(helper.name + f'.partial-{os.getpid()}')
    if tmp.exists():
        shutil.rmtree(tmp)
    dest = tmp / 'Contents/Resources/pipelines'
    dest.mkdir(parents=True)
    for p in sorted(files.iterdir()):
        if p.is_file() and p.name.startswith('pipelines-'):
            bundle.clone_file(p, dest / p.name)
    (tmp / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier=bundle_id, CFBundleName='Pipelines', CFBundlePackageType='BNDL',
        CFBundleShortVersionString='1', CFBundleVersion='1')))
    run_logged(['codesign', '--force', '--sign', '-', tmp], logs / 'sign-pipelines.log')   # nested: not the app
    run_logged(['codesign', '--verify', '--strict', tmp], logs / 'verify-pipelines.log')
    stamp.unlink(missing_ok=True)
    if helper.exists():
        shutil.rmtree(helper)
    tmp.rename(helper)
    stamp.write_text(json.dumps(want) + '\n')
    return helper


def place(helper, app, build):
    """The Pipelines bundle in the app being assembled (Contents/Helpers, as clones) and build/pipelines, the link the game
    reads its archive through (exe_rel("pipelines"); relative, the app moves: build_app.link_pipelines). The app is then
    signed without --deep, so the bundle keeps its own signature."""
    target = Path(app) / 'Contents/Helpers' / Path(helper).name
    if target.exists():
        shutil.rmtree(target)
    bundle.clone_tree(helper, target)
    link = Path(build) / 'pipelines'
    link.parent.mkdir(parents=True, exist_ok=True)
    if link.is_symlink() or link.is_file():
        link.unlink()
    elif link.is_dir():
        shutil.rmtree(link)
    link.symlink_to(os.path.relpath(target / 'Contents/Resources/pipelines', link.parent))
    return target
