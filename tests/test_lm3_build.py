"""Luigi's Mansion 3's one-command build for MNG Launcher (games/lm3/build.py), without game files: the launcher's
arguments become the README's steps in order (extract_exefs.py on the update, prepare_modules.py, make rewrite,
extract_update_romfs.py, the shared fonts, make shader tools / runtime / app), run in a copy of games/lm3 in the work folder
and each skipped when its verified output is there; a missing update, an add-on, a swapped NSP, an NSP without fonts and
an update that is neither 1.2.0 nor 1.4.0 are refused with one ERROR line (the version is told by main, PR #2353); the stage lines are the ones the Launcher reads ('N/6 name:
…'); the app is made as <name>.app.partial and takes the old app's place only when complete, signed with its bundle ID as
the designated requirement and recording its work folder; nothing is written into games/lm3; and the app carries its game
(Contents/Resources/game) instead of naming the source folder (the real Makefile's app target, run on stand-in files)."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
from pathlib import Path
import plistlib
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
GAME_DIR = ROOT / 'games/lm3'
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases, update_runtime  # noqa: E402

FONT_NAMES = ('standard', 'chinese-simplified', 'chinese-simplified-extension', 'chinese-traditional', 'korean',
              'nintendo-extension')
MAIN = b'stand-in main 1.2.0'
MAIN_140 = b'stand-in main 1.4.0'
MAC = sys.platform == 'darwin' and all(shutil.which(t) for t in ('make', 'codesign', 'rsync', 'zsh'))


def load_build():
    spec = importlib.util.spec_from_file_location('lm3_build_test', GAME_DIR / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def font_folder(folder, broken=False):
    """Six fonts and their manifest, as scripts/extract_shared_fonts.py and tools/deps/open_fonts.py write them."""
    folder.mkdir(parents=True)
    rows = []
    for kind, name in enumerate(FONT_NAMES):
        data = bytes(8 + 16 + kind)
        (folder / f'{kind}-{name}.bfttf').write_bytes(data)
        rows.append(dict(type=kind, name=name, bfttf_bytes=len(data), font_bytes=len(data) - 8 - (1 if broken else 0),
                         sha256=hashlib.sha256(data).hexdigest()))
    (folder / 'manifest.json').write_text(json.dumps(dict(status='pass', fonts=rows)))
    return folder


def nsp_with_ticket(path, title):
    """A PFS0 package holding one ticket (RSA-2048 with SHA-256, body at 0x140) whose rights ID names title."""
    ticket = bytearray(0x140 + 0x180)
    struct.pack_into('<I', ticket, 0, 0x10004)
    ticket[0x140 + 0x160:0x140 + 0x168] = bytes.fromhex(title)
    names = b'x.tik\0'
    head = b'PFS0' + struct.pack('<II', 1, len(names)) + bytes(4) + struct.pack('<QQII', 0, len(ticket), 0, 0)
    path.write_bytes(head + names + bytes(ticket))
    return path


def tree_state(folder):
    """Every file of folder (bytecode caches left out) with its size and modification time."""
    return {p.relative_to(folder).as_posix(): (p.stat().st_size, p.stat().st_mtime_ns)
            for p in sorted(folder.rglob('*')) if p.is_file() and '__pycache__' not in p.parts}


def executable(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return path


# --- stand-ins for the scripts and make (each logs its call to FAKE_LOG: one JSON line) -------------------------------

LOG = 'import json, os, sys\nfrom pathlib import Path\n' \
      'def log(*what):\n' \
      '    with open(os.environ["FAKE_LOG"], "a") as f: f.write(json.dumps([*what, os.getcwd()]) + "\\n")\n'

SCRIPTS = {
    'scripts/extract_exefs.py': '''
a = sys.argv; out = Path(a[a.index("--output") + 1]); log("extract_exefs", a[1:])
assert "--update" in a and not out.exists()
out.mkdir(parents=True)
for n in ("rtld", "main", "subsdk0", "subsdk1", "sdk"):
    (out / n).write_bytes(os.environ.get("FAKE_MAIN", "stand-in main 1.2.0").encode() if n == "main" else n.encode())
src = Path(a[1]).resolve()
(out.parent / "extraction-manifest.json").write_text(json.dumps({"source": str(src), "source_size": src.stat().st_size}))
''',
    'scripts/prepare_modules.py': '''
a = sys.argv; out = Path(a[a.index("--output") + 1]); log("prepare_modules", a[1:])
out.mkdir(parents=True, exist_ok=True); (out / "modules.json").write_text("[]")
''',
    'scripts/extract_update_romfs.py': '''
a = sys.argv; out = Path(a[a.index("--output") + 1]); log("extract_update_romfs", a[1:])
assert not out.exists(); out.mkdir(parents=True)
(out / "romfs.bin").write_bytes(b"R" * 10)
import hashlib   # the index as scripts/extract_update_romfs.py writes it: the GameData bundle checks its SHA-256
(out / "index.json").write_text(json.dumps({"status": "pass", "romfs_size": 10,
                                            "romfs_sha256": hashlib.sha256(b"R" * 10).hexdigest(), "files": []}))
''',
    'scripts/extract_shared_fonts.py': '''
a = sys.argv; out = Path(a[a.index("--output") + 1]); log("extract_shared_fonts", a[1:])
import hashlib
out.mkdir(parents=True); rows = []
names = ("standard", "chinese-simplified", "chinese-simplified-extension", "chinese-traditional", "korean", "nintendo-extension")
for k, n in enumerate(names):
    d = bytes(8 + 16 + k); (out / f"{k}-{n}.bfttf").write_bytes(d)
    rows.append(dict(type=k, name=n, bfttf_bytes=len(d), font_bytes=len(d) - 8, sha256=hashlib.sha256(d).hexdigest()))
(out / "manifest.json").write_text(json.dumps(dict(status="pass", fonts=rows)))
''',
    'scripts/prepare_runtime.py': '''
log("prepare_runtime"); root = Path(__file__).resolve().parents[1]
(root / "build").mkdir(exist_ok=True); (root / "build/runtime_tables.h").write_text("// tables\\n")
''',
    'scripts/prepare_romfs_backend.py': '''
log("prepare_romfs_backend"); root = Path(__file__).resolve().parents[1]
(root / "build").mkdir(exist_ok=True); (root / "build/romfs_config.h").write_text("// romfs\\n")
v = "v" + os.environ.get("LM3_VERSION", "1.2.0").replace(".", "")
(root / f"extracted/{v}/romfs/runtime-index.bin").write_bytes(b"TOTKRFS1")
''',
    'scripts/prepare_shared_fonts.py': '''
log("prepare_shared_fonts"); root = Path(__file__).resolve().parents[1]
(root / "build").mkdir(exist_ok=True); (root / "build/shared_fonts_config.h").write_text("// fonts\\n")
''',
}

FAKE_MAKE = '''
a = sys.argv[1:]; log("make", a)
values = dict(x.split("=", 1) for x in a if "=" in x); targets = [x for x in a if "=" not in x and not x.startswith("-")]
assert values.get("PY") and values.get("OPUS_PREFIX") == "/opus" and values.get("VPX_PREFIX") == "/vpx", values
assert values.get("LM3_VERSION") in ("1.2.0", "1.4.0"), values   # build.py names the version main told
for t in targets:
    if t == "rewrite":
        out = Path("rewritten/v" + values["LM3_VERSION"].replace(".", "")); out.mkdir(parents=True, exist_ok=True)
        for m in ("main", "subsdk0", "subsdk1", "sdk"):
            (out / f"{m}.patched.bin").write_bytes(m.encode()); (out / f"{m}.fixups.tsv").write_text("")
    elif t in ("build/shader-service/totk_xlate", "build/spirv-cross/spirv-cross"):
        Path(t).parent.mkdir(parents=True, exist_ok=True); Path(t).write_text(t)
    elif t == "runtime":
        Path("build").mkdir(exist_ok=True); Path("build/lm3-native").write_text("runtime")
    elif t == "app":
        if os.environ.get("FAIL_APP"):
            print("make: *** [app] Error 1"); sys.exit(2)
        import plistlib
        app = Path(values["APP"]); assert not app.exists() or app.name.endswith(".partial")
        (app / "Contents/MacOS").mkdir(parents=True); (app / "Contents/Resources/game/build").mkdir(parents=True)
        (app / "Contents/MacOS/LM3").write_text("#!/bin/zsh\\n"); (app / "Contents/Resources/game/build/lm3-native").write_text("x")
        (app / "Contents/MacOS/LM3").chmod(0o755)
        (app / "Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "org.macnativegames.lm3", "CFBundleExecutable": "LM3",
                                                                   "CFBundleShortVersionString": values["LM3_VERSION"]}))
    else:
        raise SystemExit(f"fake make: unknown target {t}")
'''


def fake_source(folder):
    """A stand-in for games/lm3: the scripts above, a rewriter, requirements.txt."""
    for name, body in SCRIPTS.items():
        executable(folder / name, LOG + textwrap.dedent(body))
    (folder / 'third_party/d2r').mkdir(parents=True)
    (folder / 'third_party/d2r/patch_nso.py').write_text('# rewriter v1\n')
    (folder / 'requirements.txt').write_text('lz4==4.4.5\n')
    (folder / 'Makefile').write_text('# stand-in\n')
    return folder


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = load_build()
        self.game, self.update = self.tmp / 'base.nsp', self.tmp / 'update.nsp'
        nsp_with_ticket(self.game, '0100DCA0064A6000')
        nsp_with_ticket(self.update, '0100DCA0064A6800')
        self.keys = self.tmp / 'prod.keys'
        self.keys.write_text('header_key = ' + '0' * 64 + '\n')
        self.work = self.tmp / 'work'
        self.out = self.tmp / "apps/Luigi's Mansion 3.app"

    def run_build(self, *extra, base=None):
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(base or self.game), '-k', str(self.keys), *map(str, extra)])
        return code, text.getvalue()


class Refusals(Case):
    def test_a_build_without_the_update_or_with_add_ons_is_refused(self):
        code, text = self.run_build('--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn("ERROR: Luigi's Mansion 3 is built as 1.2.0", text)
        self.assertIn('--update', text)
        code, text = self.run_build('--update', self.update, '--dlc', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn("ERROR: Luigi's Mansion 3 takes no add-on packages", text)
        self.assertEqual(text.count('ERROR:'), 1)

    def test_swapped_or_foreign_packages_are_refused_before_any_step(self):
        code, text = self.run_build('--update', self.game, '--work', self.work, '-o', self.out, base=self.update)
        self.assertEqual(code, 1)
        self.assertIn("ERROR: update.nsp is the update of Luigi's Mansion 3, not the base game: give it with --update", text)
        other = nsp_with_ticket(self.tmp / 'other.nsp', '0100F2C0115B6000')
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out, base=other)
        self.assertEqual(code, 1)
        self.assertIn("ERROR: other.nsp is not Luigi's Mansion 3 (0100DCA0064A6000): its tickets name 0100F2C0115B6000", text)
        self.assertFalse(self.work.exists())   # refused before the work folder was made

    def test_an_nsp_without_fonts_or_a_bad_font_folder_is_refused(self):
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn("ERROR: Luigi's Mansion 3 loads the system shared fonts", text)
        self.assertIn('--firmware', text)
        broken = font_folder(self.tmp / 'broken', broken=True)
        code, text = self.run_build('--update', self.update, '--shared-fonts', broken, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('expected the six shared fonts with their manifest.json', text)
        damaged = font_folder(self.tmp / 'damaged')
        (damaged / '0-standard.bfttf').write_bytes(bytes(23) + b'\1')   # same size, another font
        code, text = self.run_build('--update', self.update, '--shared-fonts', damaged, '--work', self.work, '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('expected the six shared fonts', text)
        code, text = self.run_build('--update', self.update, '--firmware', self.tmp / 'nowhere', '--work', self.work,
                                    '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('ERROR: no such folder', text)

    def test_the_work_folder_may_not_be_in_the_checkout(self):
        code, text = self.run_build('--update', self.update, '--firmware', self.tmp, '--work', GAME_DIR / 'work', '-o', self.out)
        self.assertEqual(code, 1)
        self.assertIn('the work folder must be outside the checkout', text)

    def test_help(self):
        done = subprocess.run([sys.executable, '-B', str(GAME_DIR / 'build.py'), '--help'], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        for word in ('--keys', '--update', '--dlc', '--firmware', '--shared-fonts', '--work', '--out'):
            self.assertIn(word, done.stdout)


class Identity(unittest.TestCase):
    def test_names_versions_and_packages(self):
        build = load_build()
        self.assertEqual((build.APP_NAME, build.BUNDLE_ID), ("Luigi's Mansion 3", 'org.macnativegames.lm3'))
        make = (GAME_DIR / 'Makefile').read_text()
        self.assertIn('CFBundleIdentifier</key><string>org.macnativegames.lm3<', make)
        self.assertIn('-r=\'designated => identifier "org.macnativegames.lm3"\'', make)
        self.assertIn("APP ?= Luigi's Mansion 3.app", make)
        version = (GAME_DIR / 'runtime/game_version.h').read_text()
        self.assertIn('#define TOTK_GAME_DIR LM3_GAME_DIR', version)   # the Makefile passes -DLM3_GAME_DIR='"$(VER)"'
        self.assertIn("-DLM3_GAME_DIR='\"$(VER)\"'", make)
        self.assertEqual(set(build.MAINS), {'1.2.0', '1.4.0'})
        for shown, digest in build.MAINS.items():
            self.assertRegex(digest, '^[0-9a-f]{64}$')
            self.assertIn(f"'{shown}': '{digest}'", (GAME_DIR / 'scripts/prepare_runtime.py').read_text())
        exefs = (GAME_DIR / 'scripts/extract_exefs.py').read_text()
        self.assertIn(f"BASE_TITLE, UPDATE_TITLE, GAME_NAME = '{build.TITLE}', '{build.UPDATE_TITLE}'", exefs)

    def test_the_build_installs_only_what_the_offline_store_carries(self):
        """requirements.txt holds the pins the other Launcher games install (so their wheels are in the store); unicorn,
        which no Launcher game installs, is only in requirements-dev.txt."""
        def pins(path):
            return {line.split('#')[0].strip() for line in path.read_text().splitlines()
                    if line.split('#')[0].strip() and not line.startswith('-r')}
        mine = pins(GAME_DIR / 'requirements.txt')
        self.assertEqual(mine, {'cryptography==50.0.2', 'lz4==4.4.5', 'capstone==5.0.9'})
        from tools.deps import offline_pack
        carried = set().union(*(pins(ROOT / g / 'requirements.txt') for g in offline_pack.REQUIREMENTS))
        self.assertLessEqual(mine, carried)
        self.assertIn('unicorn==2.1.4', pins(GAME_DIR / 'requirements-dev.txt'))
        self.assertIn('-r requirements.txt', (GAME_DIR / 'requirements-dev.txt').read_text())

    def test_one_hactool_for_every_game(self):
        """This folder's tools/hactool.patch is the same change build_app.build_hactool makes at the same commit (checked
        byte for byte on the patched main.c and nca.c, 2026-12-01): build.py uses build_app's, so the Launcher carries one."""
        import build_app
        make = (GAME_DIR / 'Makefile').read_text()
        self.assertIn(f'HACTOOL_COMMIT := {build_app.HACTOOL[1]}', make)
        self.assertIn(build_app.HACTOOL[0], make)
        source = Path(build_app.__file__).read_text()
        for line in (GAME_DIR / 'tools/hactool.patch').read_text().splitlines():
            if not line.startswith('+') or line.startswith('+++') or not line[1:].strip():
                continue
            core = line[1:].strip().removeprefix('if ((').split(') == NULL')[0].removesuffix(' {').removesuffix(')')
            self.assertIn(core, source, line)
        self.assertIn('build_app.build_hactool(', (GAME_DIR / 'build.py').read_text())

    def test_spirv_cross_is_the_pinned_one(self):
        import build_app
        make = (GAME_DIR / 'Makefile').read_text()
        self.assertIn(f'SPIRV_CROSS_COMMIT := {build_app.SPIRV_CROSS[1]}', make)
        self.assertIn(build_app.SPIRV_CROSS[0], make)

    def test_no_metal_compiler_is_needed(self):
        """The shaders are translated by the game at run time: no step compiles a Metal library (no adapter.metal_env)."""
        for path in (GAME_DIR / 'Makefile', GAME_DIR / 'build.py'):
            self.assertNotIn('xcrun metal', path.read_text())
            self.assertNotIn('-sdk macosx metal', path.read_text())


class Copy(Case):
    def test_the_copy_leaves_the_build_outputs_and_takes_changes(self):
        source = self.tmp / 'src'
        (source / 'scripts').mkdir(parents=True)
        (source / 'scripts/a.py').write_text('v1')
        (source / 'scripts/gone.py').write_text('old')
        for name in ('build/stale', 'extracted/x', 'tooling/y', 'base.xci', 'prod.keys', 'local.mk', 'X.app/Contents/z'):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_text('not copied')
        tree = self.build.copy_tree(self.work, source)
        self.assertEqual(tree, self.work / 'lm3')
        self.assertEqual((tree / 'scripts/a.py').read_text(), 'v1')
        for name in ('build', 'extracted', 'tooling', 'base.xci', 'prod.keys', 'local.mk', 'X.app'):
            self.assertFalse((tree / name).exists(), name)
        (tree / 'extracted').mkdir()
        (tree / 'extracted/kept').write_text('a finished step')
        (source / 'scripts/a.py').write_text('v2')
        (source / 'scripts/gone.py').unlink()
        self.build.copy_tree(self.work, source)
        self.assertEqual((tree / 'scripts/a.py').read_text(), 'v2')
        self.assertFalse((tree / 'scripts/gone.py').exists())
        self.assertTrue((tree / 'extracted/kept').is_file())   # the last build's outputs stay for reuse

    @unittest.skipUnless(MAC, 'rsync')
    def test_copying_the_real_folder_writes_nothing_into_it(self):
        before = tree_state(GAME_DIR)
        tree = self.build.copy_tree(self.work)
        self.assertEqual(tree_state(GAME_DIR), before)
        self.assertTrue((tree / 'Makefile').is_file() and (tree / 'scripts/prepare_runtime.py').is_file())
        self.assertFalse((tree / 'build').exists() or (tree / 'extracted').exists())
        # the links to the repository's shared/ folder become the files they name (in the copy they would dangle)
        for name in ('runtime/movie_pace.h', 'third_party/d2r_gfx/gfx/nvn/compute_shared.h'):
            copy = tree / name
            self.assertFalse(copy.is_symlink(), name)
            self.assertEqual(copy.read_bytes(), (GAME_DIR / name).read_bytes(), name)
        kept = tree_state(tree)
        self.build.copy_tree(self.work)   # again: nothing changes, so make rebuilds nothing
        self.assertEqual(tree_state(tree), kept)


@unittest.skipUnless(MAC, 'make, codesign and zsh of macOS')
class RealMakefile(Case):
    """The real Makefile in a copy, on stand-in outputs: what make writes stays in the copy, and the app carries the game
    and finds it beside its launcher (no build folder named)."""

    def tree(self):
        tree = self.build.copy_tree(self.tmp / 'work dir')   # a space, as MNG Launcher's default work folder has
        for name in ('build/lm3-native', 'build/shader-service/totk_xlate', 'build/spirv-cross/spirv-cross',
                     'rewritten/v120/main.patched.bin', 'extracted/v120/romfs/romfs.bin',
                     'extracted/v120/romfs/runtime-index.bin', 'extracted/v120/romfs/index.json',
                     'extracted/firmware/shared-fonts/manifest.json'):
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            (tree / name).write_text('stand-in')
        return tree

    def make(self, tree, *args):
        return subprocess.run(['make', *args, 'OPUS_PREFIX=/opus', 'VPX_PREFIX=/vpx', 'PY=/py'], cwd=tree,
                              capture_output=True, text=True)

    def test_the_app_carries_the_game_and_names_no_build_folder(self):
        tree = self.tree()
        app = self.tmp / "apps/Luigi's Mansion 3.app.partial"
        app.parent.mkdir()
        done = self.make(tree, '-o', 'runtime', '-o', 'build/AppIcon.icns', 'app', f'APP={app}')
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        game = app / 'Contents/Resources/game'
        for name in ('build/lm3-native', 'build/shader-service/totk_xlate', 'build/spirv-cross/spirv-cross',
                     'rewritten/v120/main.patched.bin', 'extracted/v120/romfs/romfs.bin',
                     'extracted/v120/romfs/runtime-index.bin', 'extracted/firmware/shared-fonts/manifest.json'):
            self.assertTrue((game / name).is_file(), name)
        launcher = (app / 'Contents/MacOS/LM3').read_text()
        for folder in (str(GAME_DIR), str(tree), str(self.tmp)):
            self.assertNotIn(folder, launcher)   # nothing but its own folder
        self.assertIn('cd "${0:A:h}/../Resources/game" || exit 1', launcher)
        for name in ('TOTK_ROMFS="$PWD/extracted/v120/romfs"', 'TOTK_SHARED_FONTS="$PWD/extracted/firmware/shared-fonts"',
                     'TOTK_PROFILE_DIR="$D/profile"', 'TOTK_SHADER_CACHE="$D/shader-cache"', 'TOTK_GAME_SLOT_DIR="$D/game-slot"',
                     'TOTK_ROMFS_PROOF_DIR="$D"', 'exec build/lm3-native rewritten/v120 boot'):
            self.assertIn(name, launcher)   # the game writes nothing inside the app
        self.assertIn('D="$HOME/Library/Application Support/MacNativeGames/LM3"', launcher)
        info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
        self.assertEqual((info['CFBundleIdentifier'], info['CFBundleExecutable']), ('org.macnativegames.lm3', 'LM3'))
        signed = subprocess.run(['codesign', '-d', '-r-', str(app)], capture_output=True, text=True)
        self.assertIn('designated => identifier "org.macnativegames.lm3"', signed.stdout + signed.stderr)

    def test_make_writes_only_in_the_copy(self):
        tree = self.tree()
        done = self.make(tree, '-n', 'rewrite', 'runtime')
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn('third_party/d2r/patch_nso.py extracted/v120/exefs/$m rewritten/v120 $m', done.stdout)
        self.assertIn('-o "build/lm3-native"', done.stdout)
        self.assertNotIn(str(GAME_DIR), done.stdout)
        self.assertNotIn('../../tools/deps', done.stdout)


class StandIns(Case):
    """build.py end to end with stand-in scripts and a stand-in make on PATH."""

    def setUp(self):
        super().setUp()
        self.source = fake_source(self.tmp / 'src')
        self.calls = self.tmp / 'calls.log'
        self.bin = self.tmp / 'bin'
        executable(self.bin / 'make', f'#!{sys.executable}\n' + LOG + FAKE_MAKE)
        self.card = self.tmp / 'base.xci'
        self.card.write_bytes(b'HEAD' * 64)   # a card image: its fonts come from its update partition
        real_copy = self.build.copy_tree
        patches = [
            mock.patch.object(self.build, 'copy_tree', side_effect=lambda w: real_copy(w, self.source)),
            mock.patch.object(self.build, 'python_env', return_value=Path(sys.executable)),
            mock.patch.object(self.build, 'deps', return_value={'OPUS_PREFIX': '/opus', 'VPX_PREFIX': '/vpx'}),
            mock.patch.object(self.build, 'toolchain'),
            mock.patch.object(self.build, 'hactool', return_value=Path('/fake/hactool')),
            mock.patch.object(self.build, 'spirv_cross_placed', return_value=False),
            mock.patch.object(self.build, 'free_gb', return_value=1000),
            mock.patch.object(self.build, 'MAINS', {'1.2.0': hashlib.sha256(MAIN).hexdigest(),
                                                     '1.4.0': hashlib.sha256(MAIN_140).hexdigest()}),
            mock.patch.object(self.build.bundle, 'register'),
            mock.patch.object(self.build.bundle, 'sign'),
            mock.patch.dict(os.environ, {'PATH': f'{self.bin}:{os.environ["PATH"]}', 'FAKE_LOG': str(self.calls)}),
        ]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)

    def logged(self):
        rows = [json.loads(line) for line in self.calls.read_text().splitlines()] if self.calls.exists() else []
        self.calls.unlink(missing_ok=True)
        return rows

    def go(self, *extra):
        return self.run_build('--update', self.update, '--work', self.work, '-o', self.out, *extra, base=self.card)


class Update(UpdateCases, StandIns):
    """The two versions a work folder may hold: an update keeps the installed app's."""
    GAME, VERSION = 'lm3', 'v120'
    STEPS = ('make build/shader-service/totk_xlate build/spirv-cross/spirv-cross', 'prepare_runtime',
             'prepare_romfs_backend', 'prepare_shared_fonts', f'make -j{os.cpu_count() or 4} runtime', 'make app')
    IMAGE = 'lm3/extracted/v120/romfs/romfs.bin'
    PINNED = ('lm3/extracted/v120/exefs/main', 'lm3/extracted/v120/extraction-manifest.json', IMAGE,
              'lm3/extracted/v120/romfs/index.json', 'lm3/extracted/v120/romfs-source.json',
              'lm3/extracted/firmware/shared-fonts/manifest.json')
    NEEDED = ('lm3/extracted/v120/exefs/sdk', *PINNED)
    REWRITE = 'make rewrite'

    def full_build(self):
        return self.go()

    def game_files(self):
        return self.card, self.update, self.keys

    def rows(self):
        return [json.loads(line) for line in self.calls.read_text().splitlines()] if self.calls.exists() else []

    def step_names(self):
        return [r[0] if r[0] != 'make' else 'make ' + ' '.join(t for t in r[1] if '=' not in t) for r in self.rows()]

    def step_words(self):
        return [word for r in self.rows() if len(r) > 2 for word in r[1]]

    def forget(self):
        self.calls.unlink(missing_ok=True)
        self.build.bundle.register.reset_mock()
        self.build.bundle.sign.reset_mock()

    def fail_at(self, step):
        patch = mock.patch.dict(os.environ, {'FAIL_APP': '1'})
        patch.start()
        self.addCleanup(patch.stop)

    def new_rewriter(self):
        (self.source / 'third_party/d2r/patch_nso.py').write_text('# rewriter v2\n')

    def check_signature(self):
        signed, bundle_id = self.build.bundle.sign.call_args.args
        self.assertEqual((signed.name, bundle_id), (self.out.name + '.partial', self.build.BUNDLE_ID))

    def test_a_work_folder_with_both_versions_updates_the_one_installed(self):
        self.assertEqual(self.go()[0], 0)
        with mock.patch.dict(os.environ, {'FAKE_MAIN': MAIN_140.decode()}):
            self.update.write_bytes(self.update.read_bytes() + b'another file')
            code, text = self.go()
        self.assertEqual(code, 0, text)
        for version in ('v120', 'v140'):
            self.assertTrue((self.work / f'lm3/extracted/{version}/romfs/romfs.bin').is_file(), version)
        plist = self.out / 'Contents/Info.plist'
        for shown in ('1.4.0', '1.2.0'):
            plist.write_bytes(plistlib.dumps({**plistlib.loads(plist.read_bytes()), 'CFBundleShortVersionString': shown}))
            self.forget()
            code, text = self.make_again()
            self.assertEqual(code, 0, text)
            made = [dict(a.split('=', 1) for a in r[1] if '=' in a)['LM3_VERSION'] for r in self.rows() if r[0] == 'make']
            self.assertEqual(set(made), {shown})
            self.assertEqual(plistlib.loads(plist.read_bytes())['CFBundleShortVersionString'], shown)
            self.assertEqual(update_runtime.plan(self.out)['version'], 'v' + shown.replace('.', ''))

    def test_a_version_this_port_does_not_run_is_refused(self):
        self.installed()
        plist = self.out / 'Contents/Info.plist'
        plist.write_bytes(plistlib.dumps({**plistlib.loads(plist.read_bytes()), 'CFBundleShortVersionString': '1.0.0'}))
        self.assertIn('a full build is required', self.build.blocker(self.out, self.work))


class Steps(StandIns):
    def test_every_step_in_order_then_reuse_then_a_failed_app_keeps_the_old_one(self):
        code, text = self.go()
        self.assertEqual(code, 0, text)
        # the stage lines tools/builder/progress.py reads: '[HH:MM:SS] N/6 name: …' (adapter.say stamps them)
        stages = re.findall(r'(?m)^\[[0-9]{2}:[0-9]{2}:[0-9]{2}\] ([0-9]/6 [a-z]+): ', text)
        self.assertEqual(sorted(set(stages), key=stages.index),
                         ['1/6 tools', '2/6 code', '3/6 data', '4/6 shaders', '5/6 runtime', '6/6 app'])
        from tools.builder import progress
        parsed = [progress.parse_line(line) for line in text.splitlines() if re.match(r'\[[0-9:]{8}\] [0-9]/6 ', line)]
        self.assertTrue(parsed and all(type(e).__name__ == 'Stage' and e.total == 6 for e in parsed), parsed[:2])
        rows = self.logged()
        names = [r[0] if r[0] != 'make' else 'make ' + ' '.join(t for t in r[1] if '=' not in t) for r in rows]
        cpus = f'-j{os.cpu_count() or 4}'
        self.assertEqual(names, ['extract_exefs', 'prepare_modules', 'make rewrite', 'extract_update_romfs',
                                 'extract_shared_fonts',
                                 'make build/shader-service/totk_xlate build/spirv-cross/spirv-cross',
                                 'prepare_runtime', 'prepare_romfs_backend', 'prepare_shared_fonts',
                                 f'make {cpus} runtime', 'make app'])
        tree = (self.work / 'lm3').resolve()
        self.assertTrue(all(Path(r[-1]).resolve() == tree for r in rows), rows)   # every step in the copy
        args = {r[0]: r[1] for r in rows}
        self.assertEqual(args['extract_exefs'], [str(self.update), '--update', '--keys', str(self.keys), '--output',
                                                 'extracted/update-probe/exefs'])   # main tells the version first
        self.assertTrue((tree / 'extracted/v120/exefs/main').is_file() and not (tree / 'extracted/update-probe').exists())
        self.assertIn('2/6 code: update.nsp is the 1.2.0 update', text)
        self.assertEqual(args['extract_update_romfs'], [str(self.card), str(self.update), '--keys', str(self.keys),
                                                        '--hactool', '/fake/hactool', '--output', 'extracted/v120/romfs'])
        self.assertEqual(args['extract_shared_fonts'], ['--keys', str(self.keys), '--xci', str(self.card), '--output',
                                                        'extracted/firmware/shared-fonts'])
        app_args = dict(a.split('=', 1) for a in rows[-1][1] if '=' in a)
        self.assertEqual(Path(app_args['APP']), self.out.with_name(self.out.name + '.partial'))
        self.assertEqual((app_args['ROM'], app_args['KEYS']), (str(self.card), str(self.keys)))
        self.assertEqual(app_args['PY'], sys.executable)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        self.assertEqual((info['MNGWorkFolder'], info['MNGSourceRepo']), (str(self.work.resolve()), str(ROOT)))
        self.assertEqual(info['MNGBuildPython'], sys.executable)
        self.build.bundle.sign.assert_called_once()
        signed, bundle_id = self.build.bundle.sign.call_args.args
        self.assertEqual((signed.name, bundle_id, self.build.bundle.sign.call_args.kwargs), (
            self.out.name + '.partial', 'org.macnativegames.lm3', {'deep': False}))
        self.build.bundle.register.assert_called_once_with(self.out.resolve())
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])   # no .partial left
        self.assertIn(f'Built: {self.out.resolve()}', text)

        # again: every verified output is reused; the headers are made again but keep their time when unchanged
        header = tree / 'build/runtime_tables.h'
        os.utime(header, ns=(1, 1))
        code, text = self.go()
        self.assertEqual(code, 0, text)
        names = [r[0] if r[0] != 'make' else 'make ' + ' '.join(t for t in r[1] if '=' not in t) for r in self.logged()]
        self.assertEqual(names, ['make build/shader-service/totk_xlate build/spirv-cross/spirv-cross', 'prepare_runtime',
                                 'prepare_romfs_backend', 'prepare_shared_fonts', f'make {cpus} runtime', 'make app'])
        self.assertIn('2/6 code: the 1.2.0 code is already extracted and verified', text)
        self.assertIn('3/6 data: the RomFS is already merged and verified', text)
        self.assertIn('3/6 data: the shared fonts are already in the work folder', text)
        self.assertEqual(header.stat().st_mtime_ns, 1)

        # a rewriter change makes the rewrite again, nothing else of the code
        (self.source / 'third_party/d2r/patch_nso.py').write_text('# rewriter v2\n')
        with mock.patch.dict(os.environ, {'FAIL_APP': '1'}):
            code, text = self.go()
        names = [r[0] if r[0] != 'make' else 'make ' + ' '.join(t for t in r[1] if '=' not in t) for r in self.logged()]
        self.assertEqual(names[0], 'make rewrite')
        self.assertEqual(code, 1)
        self.assertEqual(text.count('ERROR:'), 1)
        self.assertIn('ERROR: app failed', text)
        self.assertTrue((self.out / 'Contents/Info.plist').is_file())   # the installed app is left as it was
        self.assertEqual(sorted(p.name for p in self.out.parent.iterdir()), [self.out.name])

    def test_an_update_that_is_not_120_stops_at_the_code(self):
        with mock.patch.dict(os.environ, {'FAKE_MAIN': 'another version'}):
            code, text = self.go()
        self.assertEqual(code, 1)
        self.assertIn('ERROR: update.nsp is not the 1.2.0 or 1.4.0 update', text)
        self.assertFalse(self.out.exists())
        self.assertFalse((self.work / 'lm3/extracted/update-probe').exists())

    def test_a_140_update_is_built_as_140(self):
        """PR #2353: an owner can only dump 1.4.0; its main names it, and every later step takes v140."""
        with mock.patch.dict(os.environ, {'FAKE_MAIN': MAIN_140.decode()}):
            code, text = self.go()
        self.assertEqual(code, 0, text)
        self.assertIn('2/6 code: update.nsp is the 1.4.0 update', text)
        tree = (self.work / 'lm3').resolve()
        for name in ('extracted/v140/exefs/main', 'rewritten/v140/main.patched.bin', 'extracted/v140/romfs/romfs.bin',
                     'extracted/v140/romfs/runtime-index.bin'):
            self.assertTrue((tree / name).is_file(), name)
        self.assertFalse((tree / 'extracted/v120').exists())
        rows = self.logged()
        makes = [dict(a.split('=', 1) for a in r[1] if '=' in a) for r in rows if r[0] == 'make']
        self.assertTrue(makes and all(m.get('LM3_VERSION') == '1.4.0' for m in makes), makes)
        args = {r[0]: r[1] for r in rows}
        self.assertEqual(args['extract_update_romfs'][-2:], ['--output', 'extracted/v140/romfs'])

    def test_fonts_from_a_folder_or_a_firmware(self):
        given = font_folder(self.tmp / 'open-fonts')
        code, text = self.go('--shared-fonts', given)
        self.assertEqual(code, 0, text)
        self.assertNotIn('extract_shared_fonts', [r[0] for r in self.logged()])
        fonts = self.work / 'lm3/extracted/firmware/shared-fonts'
        self.assertEqual(json.loads((fonts / 'manifest.json').read_text()), json.loads((given / 'manifest.json').read_text()))
        shutil.rmtree(fonts)
        firmware = self.tmp / 'firmware'
        firmware.mkdir()
        code, text = self.go('--firmware', firmware)
        self.assertEqual(code, 0, text)
        fonts_call = [r[1] for r in self.logged() if r[0] == 'extract_shared_fonts']
        self.assertEqual(fonts_call, [['--keys', str(self.keys), '--firmware', str(firmware), '--output',
                                       'extracted/firmware/shared-fonts']])

    def test_nothing_is_written_into_the_checkout(self):
        before = tree_state(GAME_DIR)
        code, text = self.go()
        self.assertEqual(code, 0, text)
        self.assertEqual(tree_state(GAME_DIR), before)


if __name__ == '__main__':
    unittest.main()
