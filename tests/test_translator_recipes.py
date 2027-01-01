"""Each game's shader translator is its own (user 2026-12-11: "翻译器 能不能 每个游戏独立，这样 ns1的游戏 不用重新更新全部
着色器重翻").

games/totk/tools/totk_xlate holds one source (vendor/ryujinx, the patches, the service) and publish_native.sh builds a
translator with the patches its folder's totk_xlate.patches names. A Switch 2 game with its own translator
(build_app.py NS2 own_translator) has it in its repository folder, and build_app.game_translator gives the program its
seed is made with (step_shaders_ns2, prepare_ns2_seed.py --translator) and its app runs (place_runtime). A fix only its
shaders need (Tears of the Kingdom NS2 Edition, Donkey Kong Bananza: patches 0017, 0018) then changes no other game's
translator, so the players of Tears of the Kingdom, Breath of the Wild and Pokopia translate nothing again; and the update
makes the seed of a game whose translator changed again (update_runtime.check_seed_chain), so its fix reaches its seed.
"""
import hashlib
import inspect
import json
from pathlib import Path
import platform
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'games/totk/tools/totk_xlate'
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402
import update_runtime  # noqa: E402
import tools.translator_code as translator_code  # noqa: E402

SHARED = ROOT / 'games/totk/prebuilt/macos-arm64'
DEPTH_FIX = '0017-depth-register-after-a-partly-written-target.patch'
DOUBLE_FIX = '0018-ampere-64-bit-float-arithmetic.patch'
GUARD_FIX = '0020-ampere-guard-band-cull.patch'
WIDE_FIX = '0021-ampere-movie-upscaler-networks.patch'


def recipe(folder, name='totk_xlate.patches'):
    """The patch files a translator folder's recipe (totk_xlate.patches; libtotk_xlate.patches for the device library)
    names, in order (comments and blank lines skipped), as publish_native.sh and publish_ios_lib.sh read them."""
    lines = (folder / name).read_text().splitlines()
    return [line.strip() for line in lines if line.strip() and not line.lstrip().startswith('#')]


def built_here():
    """The translator folders publish_native.sh builds: games/totk's and every Switch 2 game's own."""
    own = [g['folder'] / 'prebuilt/macos-arm64' for g in build_app.NS2.values() if g.get('own_translator')]
    return [SHARED] + own


class Recipes(unittest.TestCase):
    def test_every_translator_built_from_this_source_has_its_recipe(self):
        folders = built_here()
        self.assertGreater(len(folders), 1, 'the Switch 2 games with their own translator are in build_app.NS2')
        for folder in folders:
            with self.subTest(folder=str(folder.relative_to(ROOT))):
                program = folder / 'totk_xlate'
                self.assertTrue(program.is_file() and not program.is_symlink())
                self.assertEqual(hashlib.sha256(program.read_bytes()).hexdigest(),
                                 (folder / 'totk_xlate.sha256').read_text().split()[0], 'build_app.check_translator')
                for notice in ('SPIRV-Cross.LICENSE', 'dotnet-runtime.LICENSE'):
                    self.assertTrue((folder / notice).is_file(), f'{notice}: it is compiled in')
                names = recipe(folder)
                self.assertTrue(names)
                self.assertEqual(names, sorted(set(names)), 'in order, each once')
                for name in names:
                    self.assertTrue((SOURCE / 'patches' / name).is_file(), name)

    def test_every_patch_is_in_a_recipe(self):
        used = {name for folder in built_here() for name in recipe(folder)}
        unused = sorted(p.name for p in (SOURCE / 'patches').glob('*.patch') if p.name not in used)
        self.assertEqual(unused, [], 'a patch no translator is built with')

    def test_publish_native_builds_the_recipe(self):
        script = (SOURCE / 'publish_native.sh').read_text()
        self.assertIn('totk_xlate.patches', script)
        self.assertNotIn('"$HERE"/patches/*.patch', script, 'every patch into every translator: the games would share one again')
        self.assertIn('OUT=${${2:-$REPO/games/totk/prebuilt/macos-arm64}:A}', script)

    def test_the_device_translator_has_its_recipe(self):
        """Each iPhone / iPad translator (games/totk/prebuilt/ios-arm64 for shared games and each NS2 own_device_translator
        folder) is built with its folder's libtotk_xlate.patches, matching that game's Mac translator recipe."""
        script = (SOURCE / 'publish_ios_lib.sh').read_text()
        self.assertIn('libtotk_xlate.patches', script)
        self.assertNotIn('"$HERE"/patches/*.patch', script)
        pairs = [(ROOT / 'games/totk/prebuilt/ios-arm64', SHARED)] + [
            (g['folder'] / 'prebuilt/ios-arm64', g['folder'] / 'prebuilt/macos-arm64')
            for g in build_app.NS2.values() if g.get('own_device_translator')]
        for device, mac in pairs:
            with self.subTest(folder=str(device.relative_to(ROOT))):
                self.assertEqual(recipe(device, 'libtotk_xlate.patches'), recipe(mac))
                for name in recipe(device, 'libtotk_xlate.patches'):
                    self.assertTrue((SOURCE / 'patches' / name).is_file(), name)

    def test_the_shared_translator_has_not_the_switch_2_fixes(self):
        """0017 and 0018 change none of the shaders of the games that share games/totk's translator (2026-12-11): putting
        them there would only make those players translate every shader again. Lift this when a change of that
        translator is answered in tools/translator_changes.json."""
        names = recipe(SHARED)
        for fix in (GUARD_FIX, WIDE_FIX):   # what Breath of the Wild NS2's shaders need (2026-12-16)
            self.assertEqual([g['version'] for g in build_app.NS2.values()
                              if fix in recipe(build_app.game_translator(build_app.GAME, g['version']).parent)], ['bw2'])
        for fix in (DEPTH_FIX, DOUBLE_FIX):
            self.assertNotIn(fix, names)
            for g in build_app.NS2.values():
                if g.get('own_translator'):
                    self.assertIn(fix, recipe(g['folder'] / 'prebuilt/macos-arm64'), g['version'])


class GameTranslator(unittest.TestCase):
    def test_own_or_shared(self):
        for g in build_app.NS2.values():
            want = (g['folder'] if g.get('own_translator') else build_app.GAME) / 'prebuilt/macos-arm64/totk_xlate'
            self.assertEqual(build_app.game_translator(build_app.GAME, g['version']), want, g['version'])
        for version in ('v143', 'botw160', None):
            self.assertEqual(build_app.game_translator(build_app.GAME, version), SHARED / 'totk_xlate')
        self.assertEqual({g['version'] for g in build_app.NS2.values() if g.get('own_translator')}, {'tk2', 'dkb', 'bw2', 'splr'})

    def test_a_work_folder_copy(self):
        """In a work folder the game's folder is next to the games/totk copy (build_app.prepare_work)."""
        work = Path('/nowhere/work')
        self.assertEqual(build_app.game_translator(work / 'totk', 'tk2'), work / 'totk2/prebuilt/macos-arm64/totk_xlate')
        self.assertEqual(build_app.game_translator(work / 'totk', 'pkp'), work / 'totk/prebuilt/macos-arm64/totk_xlate')

    def test_the_build_uses_it(self):
        """The app runs the game's translator, its seed is made with it, and the device build records it."""
        place = inspect.getsource(build_app.place_runtime)
        self.assertIn("clone(game_translator(tree, version), res / 'build/shader-service/totk_xlate')", place)
        self.assertNotIn("tree / 'prebuilt/macos-arm64/totk_xlate'", place)
        seed = inspect.getsource(build_app.step_shaders_ns2)
        self.assertIn('translator = check_translator(tree, v)', seed)
        self.assertIn("'--translator', translator", seed)
        self.assertIn('game_translator(tree, v)', inspect.getsource(build_app.record_ns2_device_build))
        self.assertIn('build_app.check_translator(tree, version)', inspect.getsource(update_runtime.main))
        script = (ROOT / 'games/totk/scripts/prepare_ns2_seed.py').read_text()
        self.assertIn("p.add_argument('--translator'", script)
        self.assertIn('prebuilt = a.translator', script)
        self.assertNotIn("prebuilt = Path('prebuilt/macos-arm64/totk_xlate')", script)

    def test_check_translator_is_the_games(self):
        for g in build_app.NS2.values():
            self.assertEqual(build_app.check_translator(build_app.GAME, g['version']),
                             build_app.game_translator(build_app.GAME, g['version']))
        with tempfile.TemporaryDirectory() as tmp:
            tree = Path(tmp) / 'totk'
            own = Path(tmp) / 'totk2/prebuilt/macos-arm64'
            own.mkdir(parents=True)
            (own / 'totk_xlate').write_bytes(b'not the recorded program')
            (own / 'totk_xlate.sha256').write_text(hashlib.sha256(b'the recorded program').hexdigest() + '\n')
            with self.assertRaisesRegex(build_app.BuildError, 'totk2/prebuilt/macos-arm64/totk_xlate: not the shader translator'):
                build_app.check_translator(tree, 'tk2')


class SeedOfAnotherTranslator(unittest.TestCase):
    """A Switch 2 seed made by another translator than the game's is made again (update_runtime.check_seed_chain), so a
    fix of the game's translator reaches its seed; one made by the game's translator is kept."""

    def seed(self, root, **manifest):
        (root / 'build/shader-seed').mkdir(parents=True, exist_ok=True)
        (root / 'build/shader-seed/seed-manifest.json').write_text(json.dumps(manifest))
        return root

    def test_each_switch_2_game(self):
        chain, rule = update_runtime.runtime_chain(), update_runtime.runtime_key_rule()
        for g in build_app.NS2.values():
            v = g['version']
            code = translator_code.code_sha256(build_app.game_translator(build_app.GAME, v))
            self.assertEqual(build_app.game_translator_code(v), code)
            with self.subTest(game=v), tempfile.TemporaryDirectory() as tmp:
                for recorded in (None, '0' * 64):
                    res = self.seed(Path(tmp), chain=chain, version=v, shader_key_rule=rule,
                                    **({'translator_code_sha256': recorded} if recorded else {}))
                    with self.assertRaisesRegex(build_app.BuildError, 'translated by translator.*Pass --seed'):
                        update_runtime.check_seed_chain(res, chain)
                    self.assertTrue(update_runtime.check_seed_chain(res, chain, remake=True))
                res = self.seed(Path(tmp), chain=chain, version=v, shader_key_rule=rule,
                                translator_code_sha256=code, nvn_depth_mode=g['depth_mode'])
                self.assertFalse(update_runtime.check_seed_chain(res, chain, remake=True))
                update_runtime.check_seed_chain(res, chain)

    def test_splr_rebuilds_a_seed_with_the_wrong_or_unknown_depth_mode(self):
        chain = update_runtime.runtime_chain()
        with tempfile.TemporaryDirectory() as tmp:
            for depth in ('zero', None):
                with self.subTest(depth=depth):
                    res = self.seed(Path(tmp), chain=chain, version='splr', shader_key_rule=update_runtime.runtime_key_rule(),
                                    translator_code_sha256=build_app.game_translator_code('splr'),
                                    **({'nvn_depth_mode': depth} if depth else {}))
                    self.assertTrue(update_runtime.check_seed_chain(res, chain, remake=True))
                    with self.assertRaisesRegex(build_app.BuildError, 'NVN depth mode.*--seed'):
                        update_runtime.check_seed_chain(res, chain)

    def test_the_new_translators_make_tk2_and_dkb_seeds_again_only(self):
        """The seeds made before the games had their own translator (games/totk's, recorded in the ledger) are made again
        for the games that took a new one, and kept for the others."""
        ledger = json.loads((ROOT / 'tools/translator_changes.json').read_text())['translators']
        shared = ledger['games/totk/prebuilt/macos-arm64/totk_xlate']['code_sha256']
        self.assertEqual(translator_code.code_sha256(SHARED / 'totk_xlate'), shared)
        chain, rule = update_runtime.runtime_chain(), update_runtime.runtime_key_rule()
        for g in build_app.NS2.values():
            with tempfile.TemporaryDirectory() as tmp:
                res = self.seed(Path(tmp), chain=chain, version=g['version'], shader_key_rule=rule, translator_code_sha256=shared)
                self.assertEqual(update_runtime.check_seed_chain(res, chain, remake=True), bool(g.get('own_translator')), g['version'])

    def test_a_switch_1_seed_is_not_asked_for_one(self):
        chain = update_runtime.runtime_chain()
        with tempfile.TemporaryDirectory() as tmp:
            res = self.seed(Path(tmp), chain=chain, version='v143')
            self.assertFalse(update_runtime.check_seed_chain(res, chain, remake=True))


class Patches(unittest.TestCase):
    def test_0017_reads_the_depth_where_the_colours_end(self):
        """The colours are read four registers per target with any component (vendor EmitterContext: regIndexBase += 4);
        the depth after them and the sample mask register."""
        emitter = (ROOT / 'vendor/ryujinx/src/Ryujinx.Graphics.Shader/Translation/EmitterContext.cs').read_text()
        self.assertIn('regIndexBase += 4;', emitter)
        patch = (SOURCE / 'patches/0017-depth-register-after-a-partly-written-target.patch').read_text()
        self.assertIn('-            return BitOperations.PopCount((uint)Definitions.OmapTargets) + 1;', patch)
        self.assertIn('+            return targets * 4 + 1;', patch)

    def test_0018_registers_the_double_instructions(self):
        patch = (SOURCE / 'patches/0018-ampere-64-bit-float-arithmetic.patch').read_text()
        for line in ('alu(0x029, InstName.Dadd, ADadd);', 'alu(0x028, InstName.Dmul, ADmul);',
                     'alu(0x02b, InstName.Dfma, ADfma);', 'alu(0x110, InstName.F2f, AF2f);'):
            self.assertIn('+            ' + line, patch)
        self.assertRegex(patch, re.compile(r'ADadd.*?\(ASrc a, _, ASrc c\) = AAluSrcs', re.S), 'the addend in the C slot')


# Tiny Ampere (sm86) pixel shaders, as Ocarina of Time's translator tests make them (games/oot/tests/ampere_depth_register.py,
# ampere_scoreboard_gpu.py): the 0x50-byte program header, three empty instructions, the code.
def inst(op, rd=0, ra=0, b=0, c=0, pred=7, write=7, wait=0):
    control = (0x000fe200 & ~(7 << 14)) | (write << 14) | (wait << 20)
    return struct.pack('<IIII', op | pred << 12 | rd << 16 | ra << 24, b, c, control)


def mov(rd, value):
    return inst(0x802, rd, b=value, c=0xf00)


def f32(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]


def f64_words(value):
    bits = struct.unpack('<Q', struct.pack('<d', value))[0]
    return bits & 0xffffffff, bits >> 32


def pixel_shader(omap_targets, omap_flags, body):
    header = bytearray(0x50)
    struct.pack_into('<I', header, 0x00, 0x000c5482)       # pixel shader, version 3
    struct.pack_into('<I', header, 0x14, 0x80000000)
    struct.pack_into('<I', header, 0x18, 0x0000000a)
    struct.pack_into('<I', header, 0x48, omap_targets)     # four bits per colour target
    struct.pack_into('<I', header, 0x4c, omap_flags)       # bit 0 sample mask, bit 1 depth
    return bytes(header) + bytes(0x30) + body + inst(0x94d, c=0x03800000)   # ... EXIT


def depth_fixture():
    """Target 0 RGBA (R0-R3) and target 2 red (R4): the depth is R(4 x 2 + 1) = R9 = 0.75; counting components reads
    R6 = 0.25 (Tears of the Kingdom NS2 Edition's terrain ff7089b556abd505 read a constant 0.25 that way)."""
    body = b''.join(mov(r, f32(1.0)) for r in range(5)) + mov(6, f32(.25)) + mov(9, f32(.75))
    return pixel_shader(0x10f, 2, body)


DOUBLE_RESULT = 15.40625   # ((1.5 + 2.25) x 2.25) x 1.5 + 2.25 + 0.5: every step exact in single precision as well


def double_fixture():
    """F2F.F64.F32, DADD, DMUL, DFMA and F2F.F32.F64 (opcodes 0x229, 0x228, 0x22b, 0x310: form 1, registers), the slots as
    patch 0018 reads them (DADD's addend in C, DMUL's factor in B); target 0 red = the result."""
    body = b''
    for r, value in ((4, 1.5), (6, 2.25)):
        low, high = f64_words(value)
        body += mov(r, low) + mov(r + 1, high)
    body += inst(0x229, 8, 4, c=6)                  # DADD R8 = R4 + R6
    body += inst(0x228, 10, 8, b=6)                 # DMUL R10 = R8 * R6
    body += inst(0x22b, 12, 10, b=4, c=6)           # DFMA R12 = R10 * R4 + R6
    body += mov(2, f32(.5))
    body += inst(0x310, 14, b=2, c=2 << 20 | 3 << 11)    # F2F.F64.F32 R14 = R2 (source size bits 84..86, destination 75..77)
    body += inst(0x229, 16, 12, c=14)               # DADD R16 = R12 + R14
    body += inst(0x310, 0, b=16, c=3 << 20 | 2 << 11)    # F2F.F32.F64 R0 = R16
    return pixel_shader(0x1, 0, body)


WIDE_RESULT = [2, 2048, 5, 9]


def wide_fixture():
    """What 0021 adds, one value per colour channel of target 0: the high and low word of 2 x 2^32 + 2078 after I2F.F32.U64
    and F2I.U64.TRUNC (a float has 2 x 2^32 + 2048), 4 plus the carry of IMAD.WIDE's 64-bit addition (IMAD.X), and IMAD.HI
    of 3 x 2^31 + {7, 2^31}, whose addend is a register pair."""
    no_carry = 7 << 23 | 1 << 26
    body = mov(4, 2078) + mov(5, 2)
    body += inst(0x312, 6, b=4, c=3 << 20 | 2 << 11)                         # I2F.F32.U64 R6 = R5:R4
    body += inst(0x311, 8, b=6, c=2 << 20 | 3 << 14 | 3 << 11)               # F2I.U64.F32.TRUNC R9:R8 = R6
    body += inst(0x245, 0, b=9) + inst(0x245, 1, b=8)                        # I2FP.F32.U32
    body += mov(10, 0xffffffff) + mov(12, 0xffffffff) + mov(13, 0xffffffff) + mov(15, 4)
    body += inst(0x225, 16, 10, b=10, c=12 | 0 << 17 | no_carry)             # IMAD.WIDE.U32 R17:R16, P0 = R10 * R10 + R13:R12
    body += inst(0x224, 14, 255, b=255, c=15 | 1 << 10 | 7 << 17 | 0 << 23)  # IMAD.X R14 = RZ * RZ + R15 + P0
    body += mov(18, 3) + mov(19, 0x80000000) + mov(20, 0x80000000) + mov(21, 7)
    body += inst(0x227, 22, 18, b=19, c=20 | 1 << 17 | no_carry)             # IMAD.HI.U32 R22, P1 = R18 * R19 + R21:R20
    body += inst(0x245, 2, b=14) + inst(0x245, 3, b=22)
    return pixel_shader(0xf, 0, body)


def guard_fixture():
    """0x80d with a predicate result guarding a write, as the game's vertex shaders guard an EXIT: never taken."""
    body = mov(0, f32(1.0)) + inst(0x80d, 0, c=7 << 17 | 7 << 20) + inst(0x80d, 0, b=0x80000000, c=2 << 17 | 7 << 20)
    return pixel_shader(0x1, 0, body + inst(0x802, 0, b=f32(100.0), c=0xf00, pred=2))


def translate(translator, out, shaders):
    """Each (name, code) through the translator's service, as the runtime asks it; {name: reply}."""
    service = subprocess.Popen([str(translator), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(out),
                                '--chain', 'translator-recipes-test'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    replies = {}
    try:
        for name, code in shaders:
            (out / (name + '.code')).write_bytes(code)
            request = dict(variant=name, stage='ps', arch='sm86', code=str(out / (name + '.code')), c1='', local=[1, 1, 1],
                           depth_minus_w=False)
            service.stdin.write(json.dumps(request) + '\n')
            service.stdin.flush()
            replies[name] = json.loads(service.stdout.readline())
    finally:
        service.stdin.close()
        service.wait(timeout=120)
        service.stdout.close()
    return replies


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the translators are macOS arm64 programs')
class Translated(unittest.TestCase):
    """What each translator built here makes of the fixtures: the games with 0017 and 0018 get the right depth and the
    64-bit float arithmetic, games/totk's makes what it always made (its players' shaders stay as they are)."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.results = {}
        for folder in built_here():
            out = Path(cls.tmp.name) / folder.relative_to(ROOT).parts[1]
            out.mkdir()
            cls.results[folder] = out, translate(folder / 'totk_xlate', out, (
                ('depth', depth_fixture()), ('double', double_fixture()), ('wide', wide_fixture()), ('guard', guard_fixture())))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_0017_depth_after_a_partly_written_target(self):
        for folder, (out, replies) in self.results.items():
            with self.subTest(translator=str(folder.relative_to(ROOT))):
                self.assertTrue(replies['depth']['ok'], replies['depth'])
                store = re.search(r'gl_FragDepth = ([^;]+);', (out / 'depth_b.metal').read_text())
                self.assertIsNotNone(store)
                self.assertEqual(float(store.group(1)), .75 if DEPTH_FIX in recipe(folder) else .25)

    def test_0018_double_arithmetic(self):
        for folder, (out, replies) in self.results.items():
            with self.subTest(translator=str(folder.relative_to(ROOT))):
                reply = replies['double']
                if DOUBLE_FIX in recipe(folder):
                    self.assertTrue(reply['ok'], reply)
                    self.assertTrue(json.loads((out / 'double_b.json').read_text())['softfloat64'], 'lowered for Metal')
                else:
                    self.assertFalse(reply['ok'])
                    self.assertIn('is not implemented', reply['error'])

    def test_0020_and_0021_are_one_games(self):
        """Breath of the Wild NS2's translator makes both; every other one stops at them, as before."""
        for name, fix in (('guard', GUARD_FIX), ('wide', WIDE_FIX)):
            for folder, (_, replies) in self.results.items():
                with self.subTest(translator=str(folder.relative_to(ROOT)), shader=name):
                    self.assertEqual(replies[name]['ok'], fix in recipe(folder), replies[name])

    def test_results_on_the_gpu(self):
        """The fixtures' results computed by the GPU from the MSL (tests/msl_fragment_probe.m: the runtime's compile options)."""
        probe = Path(self.tmp.name) / 'msl_fragment_probe'
        built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', str(ROOT / 'tests/msl_fragment_probe.m'),
                                '-framework', 'Foundation', '-framework', 'Metal', '-o', str(probe)],
                               capture_output=True, text=True, timeout=120)
        self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
        for name, fix, want in (('double', DOUBLE_FIX, [DOUBLE_RESULT, 0, 0, 0]), ('wide', WIDE_FIX, WIDE_RESULT), ('guard', GUARD_FIX, [1, 0, 0, 0])):
            ran = 0
            for folder, (out, _) in self.results.items():
                if fix not in recipe(folder):
                    continue
                with self.subTest(translator=str(folder.relative_to(ROOT)), shader=name):
                    result = subprocess.run([str(probe), str(out / f'{name}_b.metal')], capture_output=True, text=True, timeout=120)
                    if result.returncode == 3:
                        self.skipTest('no Metal device')
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual([float(v) for v in result.stdout.split()], want)
                    ran += 1
            self.assertGreater(ran, 0, name)


if __name__ == '__main__':
    unittest.main()
