#!/usr/bin/env python3
"""Build the isolated Hyrule Warriors: Definitive Edition macOS target from original local inputs.

Every phase that produces or runs host code is held behind the ABI gate (scripts/abi_gate.py): this
game is SDK 3.5.1 / NVN API 53 while the donor host's nvn.h was shaped for SDK 16, so until the NVN
object sizes this game reserves are confirmed, the host could write past the end of the game's own
objects with nothing but a passing static assertion to show for it. `inspect` runs without the gate;
nothing else does.

Behind a second lock too: assets/first-boot.json, whose `build` section authorises building and whose
`run` section authorises the boot. They are separate (build_hold() and first_boot_hold()) because a
build starts nothing of the owner's -- it writes a host and a package, and what comes out is something
to read.

That separation held until 2026-12-02, and the exact wording has to change with it: the shaders phase
now BOOTS THE GAME ONCE, headless and silent, in a disposable profile of its own, to capture the seven
shaders this game compiles at run time through its own GLSLC (build_ipa_from_nsp.py capture_glslc). No
game file holds them, so without that run a clean build is seven shaders short and says so only in
build/logs/shader_split.log. It is bounded (GLSLC_SECS) and stops as soon as the seven are there, it
writes nothing outside the work folder, and it is announced on the console while it runs. The boot the
`run` lock guards is still a different thing -- a session the owner watches and plays, through
scripts/run_hwde.py -- but this script can no longer be described as never running the game.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys

GAME = Path(__file__).resolve().parents[1]
REPO = Path(os.environ.get('MNG_REPO') or GAME.parents[1])   # the MacNativeGames checkout (games/hwde/scripts/build_hwde.py → parents[3]; MNG_REPO when a process that imported tools/deps started this one): its tools/deps makes the build tools
BUILD_TOOLS = ('zstd', 'spirv-cross')   # what the build runs from PATH; xcodegen and glslangValidator only an iPhone build or an OpenGL game need
# 'dotnet' was here until 2026-12-04 (S11). Nothing this build runs needs the .NET SDK any more: the extractor is
# the repository's prebuilt NativeAOT program (scripts/extract_hwde.py) and so is the shader translator, and the
# --extracted path of build_ipa_from_nsp.py never calls build_nx_extract. The released Launcher carries no .NET SDK
# and no .NET runtime (tools/deps/offline.py NOT_CARRIED), so a build that needed either could not run from it.
TITLE = '0100AE00096EA000'
APP_NAME = 'Hyrule Warriors: Definitive Edition'
PROFILE_NAME = 'Hyrule Warriors Definitive Edition'


def copy_tree(source, destination):
    """Copy source files without removing generated tables in the build workspace."""
    for src in sorted(source.rglob('*')):
        if (not src.is_file() or any(part in ('__pycache__', 'gen', 'obj', 'bin')
                                     or part.endswith('.dSYM') for part in src.relative_to(source).parts)):
            continue
        dst = destination / src.relative_to(source)
        dst.parent.mkdir(parents=True, exist_ok=True)
        if not dst.is_file() or src.read_bytes() != dst.read_bytes():
            shutil.copy2(src, dst)


def verify_prebuilt():
    root = GAME / 'prebuilt/macos-arm64'
    expected = set()
    for line in (root / 'SHA256SUMS').read_text().splitlines():
        digest, rel = line.split('  ', 1)
        expected.add(rel)
        if hashlib.sha256((root / rel).read_bytes()).hexdigest() != digest:
            raise ValueError(f'shader translator checksum mismatch: {rel}')
    # Every line of SHA256SUMS has been verified above, including the ones outside dmsh_xlate/ (nx_extract since
    # S11). What is left to catch is a STRAY file inside the translator's folder, so only that folder's lines are
    # compared with that folder's contents. Comparing the whole file against dmsh_xlate/ alone was wrong, and the
    # first full build after S11 added nx_extract to SHA256SUMS is what found it (2026-12-04): expected held
    # 'nx_extract', actual never could, so the check failed on a correct tree.
    listed = {rel for rel in expected if rel.startswith('dmsh_xlate/')}
    actual = {str(p.relative_to(root)) for p in (root / 'dmsh_xlate').rglob('*') if p.is_file()}
    if actual != listed:
        raise ValueError('shader translator file set differs from SHA256SUMS: '
                         f'{sorted(actual ^ listed)}')


def _hold(which):
    """The reason the `which` lock is held, or '' when the owner has authorised it.

    assets/first-boot.json carries one section per lock. A file holding a single flat authorisation is
    read as that lock, which is the shape the tests' own fixtures hand over.
    """
    hold = json.loads((GAME / 'assets/first-boot.json').read_text())
    section = hold.get(which, hold)
    return '' if section['authorised'] else section['why']


def first_boot_hold():
    """The reason the first BOOT is held, or '' when the owner has lifted it.

    A second lock, deliberately not the ABI gate. The gate answers one question — can the host overflow
    this game's NVN objects — and once its sizes are confirmed it answers "no". That is not permission to
    boot: the host is still the donor's, shaped for SDK 16 service and object layouts, while this game is
    SDK 3.5.1. Reading an open gate as a green light is exactly the mistake the gate exists to prevent, so
    the go-ahead is recorded separately, by hand, in assets/first-boot.json. run_hwde.py reads this one.
    """
    return _hold('run')


def build_hold():
    """The reason BUILDING is held, or '' when the owner has authorised it.

    Separate from the boot since 2026-11-29, because the two are not the same risk: a build produces a
    host and a package and starts nothing, while a boot runs the donor's host over this game. Held in one
    flag, the only way to get anything readable out of this port -- which services it asks for that the
    donor's host does not answer, and where it stops -- was to authorise the boot as well. Lifting this
    one does not lift the other: this script never starts the game, and run_hwde.py reads the other.
    """
    return _hold('build')


def stage(work):
    """Keep all generated code, tables and caches outside the checkout."""
    source = work / 'source'
    verify_prebuilt()
    # Prune only obsolete managed tooling when upgrading an existing workspace.
    # Otherwise copy_tree would retain removed translator sources/resources.
    for rel in ('dm/third_party/ryujinx', 'dm/gfx/tools/dmsh_xlate', 'dm/gfx/tools/dmsh_xlate_bin'):
        old = source / rel
        if old.exists():
            shutil.rmtree(old)
    copy_tree(GAME / 'runtime', source / 'dm')
    copy_tree(GAME / 'prebuilt/macos-arm64/dmsh_xlate', source / 'dm/gfx/tools/dmsh_xlate_bin')
    copy_tree(GAME / 'assets', source / 'assets')
    target = source / 'scripts/build_ipa_from_nsp.py'
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(GAME / 'third_party/nxnative/build_ipa_from_nsp.py', target)
    shutil.copy2(GAME / 'scripts/inspect_inputs.py', source / 'scripts/inspect_inputs.py')
    # The ABI gate's assertions are regenerated for the staged tree, never taken from the checkout: a stale
    # header would assert against sizes that are no longer the confirmed ones. hle_nvn.c includes it.
    subprocess.run([sys.executable, str(GAME / 'scripts/abi_gate.py'), '--emit-header',
                    str(source / 'dm/gfx/nvn/nvn_abi_assert.h')], check=True)
    return source


def verify_originals(build, version=None):
    from inspect_inputs import VERSIONS, pins_of
    version = version or VERSIONS['1.0.1']
    pins = json.loads(pins_of(version).read_text())
    for name, pin in pins['modules'].items():
        data = (build / 'extract' / version['tag'] / 'ExeFS' / name).read_bytes()
        if len(data) != pin['size'] or hashlib.sha256(data).hexdigest() != pin['sha256']:
            raise ValueError(f'original ExeFS hash mismatch: {name}')
    return pins


def package_notices(resources):
    """Retain runtime copyright/license texts without bundling build tools."""
    paths = [GAME / 'THIRD_PARTY_NOTICES.md', GAME / 'third_party/COPIES.md',
             GAME / 'third_party/nxnative/LICENSE', GAME / 'runtime/gfx/nvn/include/nvn.h']
    paths += [p for p in (GAME / 'third_party/licenses').rglob('*') if p.is_file()]
    paths += [p for p in (GAME / 'runtime/third_party').rglob('*')
              if p.is_file() and (p.name.startswith('LICENSE') or p.name in ('PATENTS', 'README.md'))]
    for path in paths:
        destination = resources / path.relative_to(GAME)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, destination)


def package(source, build, output, language, version=None, dlc=None):
    """Package only after the source build succeeds. Never rewrite a patched binary.

    A package short of the run-time shaders is refused here as well as after the shaders phase, and on
    purpose: --phase package runs on its own, over a work folder built earlier, and every library the
    incomplete map names can be present while the map itself is missing seven shaders. Complete libraries
    for an incomplete map is exactly the state that signed a package and exited 0 on 2026-12-02.
    """
    check_captures_reached_the_map(source, build)
    if output.suffix != '.app':
        raise ValueError('--output must end in .app')
    if output.exists():
        raise ValueError(f'output exists; choose a new path or move it aside: {output}')
    from inspect_inputs import VERSIONS, inspect, pins_of
    version = version or VERSIONS['1.0.1']
    tag = version['tag']
    pins = verify_originals(build, version)
    inspect(build / 'extract' / tag, pins_of(version))
    rewrite = verify_rewrite(source, build / f'patched_{tag}', pins)
    profile = source / f'dm/games/{TITLE}'
    # Prevent packaging a cache from a different chain or profile.
    env = dict(os.environ, DM_GAME=TITLE)
    chain_tool = source / 'dm/gfx/tools/dmsh_chain.py'
    chain = subprocess.check_output([sys.executable, str(chain_tool)], env=env, text=True).strip()
    inputs = subprocess.check_output([sys.executable, str(chain_tool), '--inputs'], env=env, text=True).strip()
    libraries = build / 'shader/cache' / f'b-{chain}'
    stamp = dict(line.split('\t', 1) for line in (libraries / 'inputs.tsv').read_text().splitlines() if '\t' in line and not line.startswith('#'))
    if stamp != {'game': TITLE, 'inputs': inputs}:
        raise ValueError('shader library stamp differs from the source profile')
    shader_stats = verify_libraries(libraries, profile / 'shader_map.tsv')
    required = [build / 'tools/dmhost', build / f'patched_{tag}/build_src.sha256',
                build / 'font/nintendo_ext.ttf', profile / 'c1_full.tsv', profile / 'cb_extent.tsv']
    for path in required:
        if not path.is_file():
            raise ValueError(f'incomplete build: {path}')
    verify_binary(build/'tools/dmhost')
    for name in ('c1_full.tsv', 'cb_extent.tsv'):
        if not (profile / name).read_text().splitlines()[0].startswith(f'# chain b-{chain} inputs {inputs} '):
            raise ValueError(f'stale shader table: {name}')
    partial = output.with_name(output.stem + '.partial.app')
    if partial.exists():
        raise ValueError(f'partial output exists; inspect or remove it first: {partial}')
    resources = partial / 'Contents/Resources/game'
    macos = partial / 'Contents/MacOS'
    resources.mkdir(parents=True)
    macos.mkdir(parents=True)
    try:
        for src, name in [(build / 'extract' / tag / 'RomFS', 'RomFS'),
                          (build / f'patched_{tag}', 'patched'), (build / 'font', 'font'),
                          (profile, 'profile')]:
            shutil.copytree(src, resources / name)
        if dlc:
            raise ValueError('this game accepts no add-on packages')
        (resources / 'shader-cache').mkdir()
        shutil.copytree(libraries, resources / 'shader-cache' / libraries.name)
        shutil.copy2(build / 'tools/dmhost', resources / 'dmhost')
        (resources / 'language.txt').write_text(language + '\n')
        package_notices(resources)
        with (partial / 'Contents/Info.plist').open('wb') as stream:
            plistlib.dump({'CFBundleExecutable': 'HyruleWarriorsDefinitiveEdition', 'CFBundleIdentifier': 'org.macnativegames.hwde',
                          'CFBundleName': APP_NAME, 'CFBundleDisplayName': APP_NAME,
                          'CFBundlePackageType': 'APPL', 'CFBundleShortVersionString': version['name'],
                          'CFBundleVersion': str(version['code']), 'LSMinimumSystemVersion': '26.0',
                          'NSHighResolutionCapable': True, 'LSApplicationCategoryType': 'public.app-category.games',
                          # The work folder this build used, recorded as every other port records it
                          # (build_app.recorded_work_folder): `build` is <work>/build, so this is <work>, the
                          # folder games/hwde/build.py gives it. Run by hand with --work-dir X it records
                          # X.parent, which is what a hand build asked for and not what the Launcher uses.
                          # The Launcher's Storage page finds the build's folder through this and nothing
                          # else, so an app without it would show a folder beside the app that no build of
                          # this game ever wrote.
                          'MNGWorkFolder': str(build.parent.resolve())}, stream)
        subprocess.run(['clang', '-arch', 'arm64', '-mmacosx-version-min=26.0', '-O2', '-Wall', '-Wextra', '-Werror', str(GAME / 'app/launcher.c'),
                        '-o', str(macos / 'HyruleWarriorsDefinitiveEdition')], check=True)
        verify_binary(macos/'HyruleWarriorsDefinitiveEdition')
        # Sign the nested executable before recording its final content hash.
        subprocess.run(['codesign', '--force', '--sign', '-', str(resources / 'dmhost')], check=True)
        # Preserve the rewriter's rule hashes; add portable build provenance for reviewers.
        report = {'game': pins, 'chain': chain, 'shader_inputs': inputs, 'language': language,
                  'host_sha256': hashlib.sha256((resources / 'dmhost').read_bytes()).hexdigest(),
                  'compiler': subprocess.check_output(['xcrun','-sdk','macosx','metal','--version'],text=True).strip(),
                  'rewrite_rules': (build / f'patched_{tag}/build_src.sha256').read_text()}
        report['repository_head'] = subprocess.check_output(['git','rev-parse','HEAD'],cwd=GAME,text=True).strip()
        # Identify the actual isolated sources including uncommitted HWDE changes.
        report['source_files'] = {p.relative_to(GAME).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()
                                  for p in sorted(GAME.rglob('*')) if p.is_file()
                                  and '__pycache__' not in p.parts and p.name != '.DS_Store'}
        report['rewrite'] = rewrite
        report['shader_inventory'] = shader_stats
        report['dlc'] = dlc[1] if dlc else {}
        from inspect_inputs import sha256
        report['outputs'] = {p.relative_to(resources).as_posix():sha256(p)
                             for p in sorted(resources.rglob('*')) if p.is_file()}
        (resources / 'build-info.json').write_text(json.dumps(report, indent=2) + '\n')
        # Sign nested Mach-O files explicitly, then the bundle, without touching game data.
        subprocess.run(['codesign', '--force', '--sign', '-', str(partial)], check=True)
        subprocess.run(['codesign', '--verify', '--deep', '--strict', str(partial)], check=True)
        publish(partial, output)
    except Exception:
        # Retain a failed package for inspection; never overwrite a working app.
        raise
    print(f'Built {output}\nSave: ~/Library/Application Support/{PROFILE_NAME}/save')


def publish(partial, output):
    """Atomic publication that cannot replace an app created during the build."""
    rename = ctypes.CDLL(None,use_errno=True).renamex_np
    rename.argtypes = [ctypes.c_char_p,ctypes.c_char_p,ctypes.c_uint]
    rename.restype = ctypes.c_int
    if rename(os.fsencode(partial),os.fsencode(output),4):  # RENAME_EXCL
        error=ctypes.get_errno()
        raise OSError(error,os.strerror(error),str(output))


def verify_binary(binary):
    if subprocess.check_output(['lipo','-archs',str(binary)],text=True).strip() != 'arm64':
        raise ValueError(f'expected an arm64 executable: {binary.name}')
    dependencies=subprocess.check_output(['otool','-L',str(binary)],text=True).splitlines()[1:]
    for line in dependencies:
        path=line.strip().split(' (',1)[0]
        if not path.startswith(('/System/Library/','/usr/lib/')):
            raise ValueError(f'external runtime dependency: {path}')


def verify_rewrite(source, patched, pins):
    from inspect_inputs import sha256
    for line in (patched/'build_src.sha256').read_text().splitlines():
        digest, rel = line.split('  ',1)
        if sha256(source/'dm/tools'/rel) != digest:
            raise ValueError(f'stale rewrite rule: {rel}')
    proof = json.loads((patched/'rewrite-info.json').read_text())
    for name,digest in proof['originals'].items():
        if digest != pins['modules'][name]['sha256']:
            raise ValueError(f'rewrite input mismatch: {name}')
    for name,digest in proof['outputs'].items():
        if sha256(patched/name) != digest:
            raise ValueError(f'rewrite output changed: {name}')
    return proof


def verify_libraries(libraries, shader_map):
    """An offline package requires a real library and reflection for every key."""
    keys = {c[3] for line in shader_map.read_text().splitlines()
            if len(c := line.split('\t')) == 4 and c[0].endswith('.bin')}
    if not keys:
        raise ValueError('empty shader map')
    for library in libraries.glob('*.metallib'):
        with library.open('rb') as stream:
            if stream.read(4) != b'MTLB':
                raise ValueError(f'not an offline Metal library: {library.name}')
    folded = []
    for key in sorted(keys):
        if not (libraries / f'{key}_b.json').is_file():
            raise ValueError(f'incomplete offline shader key: {key}')
        reflection = json.loads((libraries/f'{key}_b.json').read_text())
        if reflection.get('chain') != libraries.name.removeprefix('b-') or reflection.get('dm_ctl') != key:
            raise ValueError(f'stale shader reflection: {key}')
        slot_kinds = {'cbuf', 'samp', 'samp_tex', 'tex', 'img', 'tbuf', 'sbuf',
                      'ubo_ptr', 'sbuf_ubo', 'tex_ubo', 'samp_ubo', 'samp_id'}
        for binding in reflection.get('bindings', []):
            if binding.get('kind') not in slot_kinds | {'geometry', 'support', 'c1', 'drvcb', 'tex_c2a', 'samp_c2a'}:
                raise ValueError(f'unknown shader binding: {key} {binding.get("msl_name")}')
            if binding.get('kind') in slot_kinds and (type(binding.get('reg')) is not int or binding['reg'] < 0):
                raise ValueError(f'unresolved shader binding: {key} {binding.get("msl_name")}')
        if reflection.get('drv_unfillable'):
            raise ValueError(f'unfillable driver reads: {key}')
        if reflection.get('stage') == 'gs' and reflection.get('gs_slice'):
            # Exact layer-only geometry lowering runs in the paired vertex
            # library; it has no standalone Metal geometry function/library.
            layer = reflection['gs_slice']
            if layer.get('loc') not in range(32) or layer.get('comp') not in ('x','y','z','w'):
                raise ValueError(f'invalid folded geometry reflection: {key}')
            folded.append(key)
            continue
        if not (libraries / f'{key}_b.metallib').is_file():
            raise ValueError(f'incomplete offline shader key: {key}')
        for field,suffix in (('fetch','_bf'),('vin','_bv')):
            if reflection.get(field) and not (libraries/f'{key}{suffix}.metallib').is_file():
                raise ValueError(f'missing {field} library: {key}')
        if reflection.get('stage') == 'gs':
            for suffix in ('_bg0','_bg1','_bg2','_bg3','_bg4','_bgv'):
                if not (libraries/f'{key}{suffix}.metallib').is_file():
                    raise ValueError(f'missing geometry variant: {key}{suffix}')
    return {'keys':len(keys),'folded_layer_geometry':folded,
            'metallib_files':sum(1 for _ in libraries.glob('*.metallib'))}


def pinned_tools(inherited):
    """PATH with the folders of BUILD_TOOLS first: MacNativeGames' tools/deps makes them once per Mac from pinned sources
    (~/Library/Caches/MacNativeGames/deps), so the build needs no Homebrew and every Mac builds with the same tools.
    It used to add DOTNET_ROOT as well, because the shader translator and nx_extract were framework-dependent apphosts
    that found the runtime through it; both are compiled ahead of time now, so the build names no .NET at all."""
    if str(REPO) not in sys.path:
        sys.path.insert(0, str(REPO))
    from tools.deps import DepsError, env, path
    try:
        return {'PATH': os.pathsep.join([*path(*BUILD_TOOLS), inherited])}
    except DepsError as error:
        raise ValueError(f'a build tool could not be made from its pinned source: {error}') from error


def required_captures(source):
    """The capture file names the profile demands, from runtime/games/<id>/glslc_capture.tsv (empty: none)."""
    table = source / f'dm/games/{TITLE}/glslc_capture.tsv'
    if not table.is_file(): return set()
    return {l.strip() for l in table.read_text().splitlines() if l.strip() and not l.startswith('#')}


def split_reader(source):
    """The build's own shader_split, loaded from the work folder's copy: the keys have to be read with the
    code that wrote the map, not with a second implementation that could drift from it."""
    import importlib.util
    path = source / 'dm/gfx/tools/shader_split.py'
    if not path.is_file():
        raise ValueError(f'the build left no shader reader at {path}')
    spec = importlib.util.spec_from_file_location('hwde_shader_split', path)
    module = importlib.util.module_from_spec(spec)
    os.environ.setdefault('DM_GAME', TITLE)   # the reader picks its game profile from the environment at import
    spec.loader.exec_module(module)
    return module


def check_captures_reached_the_map(source, build=None):
    """Every run-time shader the profile demands was captured, and each one's own key is IN the map.

    Three questions, and the third is the one that matters. Names on the capture folder decide "the seven
    we know". Reading each file decides that it is a GLSLC output and not an empty file with the right
    name. And the key the split computes from its control section and code -- sha256(ctl[:ctl_len] +
    code)[:16], shader_split.skey -- has to appear in the map of the version being packaged.

    The first two alone are not a guard, which is how the earlier version of this function passed seven
    empty files against a map holding seven wrong keys (found in audit, 2026-12-02). The map names shaders
    by that key and by nothing else, so the key is the only thing that ties a capture to a row.

    Counting rows is kept, but as the secondary check it is: a map can reach a number with the wrong
    shaders in it, and that is exactly what the count alone let through.
    """
    want = required_captures(source)
    if not want: return
    path = source / f'dm/games/{TITLE}/shader_map.tsv'
    if not path.is_file():
        raise ValueError(f'the shaders phase wrote no shader map at {path}')
    rows = [l.split('\t') for l in path.read_text(errors='replace').splitlines()
            if l.strip() and not l.startswith('#')]
    in_map = {r[3] for r in rows if len(r) > 3}
    if build is None: build = source.parent / 'build'
    folders = sorted((build / 'extract').glob('*/glslc_capture'))
    got = {n for d in folders for n in os.listdir(d)} if folders else set()
    missing = sorted(want - got)
    if missing:
        raise ValueError(
            f'{len(missing)} of the {len(want)} run-time shaders this game compiles were not captured: '
            f'{", ".join(missing)}. The shaders phase boots the game once to write them to '
            'build/extract/<tag>/glslc_capture (build_ipa_from_nsp.py capture_glslc); see '
            'build/logs/glslc_capture.log for what the run did.')
    split = split_reader(source)
    keys, empty = {}, []
    for name in sorted(want):
        f = next(d / name for d in folders if (d / name).is_file())
        found = split.glslc_shaders(f.read_bytes(), f'/glslc_capture/{name}', need=False)
        if not found: empty.append(name); continue
        keys[name] = {split.skey(ctl, code) for _, _, ctl, code in found}
    if empty:
        raise ValueError(
            f'{len(empty)} captured files hold no GLSLC output at all: {", ".join(empty)}. A file with the '
            'right name and the wrong contents is not a capture; see build/logs/glslc_capture.log.')
    astray = sorted(f'{n} ({", ".join(sorted(k - in_map))})' for n, k in keys.items() if k - in_map)
    if astray:
        raise ValueError(
            f'{len(astray)} of the {len(want)} run-time shaders were captured but their keys are not in the '
            f'shader map: {"; ".join(astray)}. The key is sha256(control + code)[:16], the only thing that '
            f'ties a capture to a row of {path}; a map that does not hold it was built from other shaders.')
    reached = sum(1 for r in rows if r[0].endswith('_other.bin'))
    total = sum(len(k) for k in keys.values())
    if reached != total:
        raise ValueError(
            f'the shader map carries {reached} shaders from the run-time capture and the capture holds '
            f'{total}. They enter the map as the split\'s *_other.bin packages; see '
            'build/logs/shader_split.log for what the split said.')


def select_developer_dir():
    """Name the Xcode that owns the Metal compiler, rather than leaving it to xcode-select (2026-12-04).

    `xcode-select -p` on this Mac answers /Library/Developer/CommandLineTools, which has no `metal` at all, so
    `xcrun -sdk macosx metal` fails and build_ipa_from_nsp.py's check reports it as a missing Metal toolchain and
    tells you to download one -- when the toolchain is installed and the only thing wrong is which Developer
    directory is active. A build that depends on the caller having exported DEVELOPER_DIR is a build that fails
    differently for each person, so it is set here when the caller has not set it and an Xcode is there to point
    at. Nothing is overridden: DEVELOPER_DIR from the environment wins, which is how a second Xcode is selected.

    It is written into os.environ, not only into environment()'s dictionary, because this process runs `xcrun`
    itself: package() asks the Metal compiler for its version line for build-info.json without passing an
    environment. Setting it in one place would have left that call reading the caller's environment and failing
    after the shaders were already built.
    """
    if 'DEVELOPER_DIR' not in os.environ:
        xcode = Path('/Applications/Xcode.app/Contents/Developer')
        if xcode.is_dir():
            os.environ['DEVELOPER_DIR'] = str(xcode)
    return os.environ.get('DEVELOPER_DIR')


def environment(work):
    # The NUGET_* / DOTNET_* entries and DM_NUGET_SOURCE went with the SDK on 2026-12-04 (S11): they pointed the
    # SDK's caches and its offline LibHac feed inside the work folder, and no step runs the SDK any more.
    select_developer_dir()
    env = dict(os.environ, DM_GAME=TITLE, DM_METAL_RUNTIME='0',
               TMPDIR=str(work / 'tmp'), PYTHONDONTWRITEBYTECODE='1',
               MACOSX_DEPLOYMENT_TARGET='26.0')
    env.update(pinned_tools(env.get('PATH', '/usr/bin:/bin:/usr/sbin:/sbin')))
    for key in ('TMPDIR',):
        Path(env[key]).mkdir(parents=True, exist_ok=True)
    return env


def main():
    import fcntl
    from inspect_inputs import inspect, inspect_dlc, pins_of, version_of_input, write_report
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path, help='extracted root containing ExeFS/ and RomFS/; no keys needed')
    parser.add_argument('--work-dir', required=True, type=Path)
    parser.add_argument('--output', type=Path, help='new .app output path (required for package/all)')
    parser.add_argument('--phase', choices=('inspect','rewrite','host','shaders','package','all'), default='all')
    parser.add_argument('--language', default='en-US', choices=('en-US','en-GB','ja','fr','de','es-419','es','it','nl','fr-CA','ru','ko','zh-Hant','zh-Hans','pt-BR'))
    args = parser.parse_args()
    work = args.work_dir.expanduser().resolve()
    original = args.inputs.expanduser().resolve()
    addons = None                      # this game accepts no add-on packages
    output = args.output.expanduser().resolve() if args.output else None
    checkout = GAME.parents[1]
    for path in (work, output):
        if path and (path == checkout or checkout in path.parents or any(
                path == source or source in path.parents or path in source.parents for source in filter(None, (original, addons)))):
            parser.error('work/output must be outside the checkout and original inputs')
    if work in checkout.parents:
        parser.error('work must not contain the checkout')
    if args.phase in ('all','package') and not output:
        parser.error('--output is required for package/all')
    if output and (output.exists() or output.suffix != '.app' or work == output or output in work.parents):
        parser.error('--output must be a new .app path outside source inputs')
    work.mkdir(parents=True, exist_ok=True)
    with (work / 'build.lock').open('a') as lock:
        try: fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError: raise ValueError('another build owns this work directory')
        version = version_of_input(original)
        tag, pins = version['tag'], pins_of(version)
        report = inspect(original, pins)
        write_report(report, work / 'input-report.json')
        print(f"Verified {version['name']}: {report['romfs']['files']} RomFS files; container integrity unavailable", flush=True)
        dlc = (addons, inspect_dlc(addons, version)) if addons else None
        if dlc: print(f"Verified DLC: {' '.join(dlc[1])}", flush=True)
        if args.phase == 'inspect': return
        gate = subprocess.run([sys.executable, str(GAME / 'scripts/abi_gate.py'),
                               '--main', str(original / 'ExeFS/main')], capture_output=True, text=True)
        print(gate.stdout, end='', flush=True)
        held = build_hold()
        if held:
            raise ValueError('building is held: ' + held + ' (assets/first-boot.json). '
                             'Only --phase inspect runs while it is held.')
        if gate.returncode:
            raise ValueError('the ABI gate is closed: confirm this game\'s NVN object sizes in '
                             'assets/nvn-abi.json before building or running host code '
                             '(scripts/abi_gate.py explains how). Only --phase inspect runs while it is closed.')
        source = stage(work)
        build = work / 'build'
        destination = build / 'extract' / tag
        # APFS clones preserve originals and avoid hard links to writable game files.
        if not destination.exists():
            partial = destination.with_name(f'{tag}.partial')
            if partial.exists(): raise ValueError(f'inspect/remove interrupted input copy: {partial}')
            partial.mkdir(parents=True)
            for name in ('ExeFS','RomFS'):
                subprocess.run(['cp','-cR',str(original/name),str(partial/name)],check=True)
            # The manifest travels with the tree. An unpacked RomFS is verified through nx_extract's
            # manifest of the same card (inspect_inputs.tree_against_manifest), so a staged copy without
            # it is a copy nothing can check: the inspect() below refuses it outright, and that refusal
            # would arrive here -- after cloning 12.75 GB -- rather than at the extraction (2026-11-29).
            if (original/'romfs_manifest.tsv').is_file():
                shutil.copy2(original/'romfs_manifest.tsv', partial/'romfs_manifest.tsv')
            inspect(partial, pins)
            partial.rename(destination)
        else:
            inspect(destination, pins)
        env = environment(work)
        if args.phase != 'package':
            subprocess.run([sys.executable, str(source/'scripts/build_ipa_from_nsp.py'),
                            '--extracted', str(destination), '--work-dir', str(build),
                            '--phase', args.phase, '--platform','mac','--package',tag,
                            '--language',args.language,'--progress','lines'],env=env,check=True)
            if args.phase in ('all','shaders'):
                check_captures_reached_the_map(source, build)
        if args.phase in ('all','package'):
            package(source,build,output,args.language,version,dlc)


if __name__ == '__main__':
    try: main()
    except (ValueError,OSError,subprocess.CalledProcessError) as error: sys.exit(f'error: {error}')
