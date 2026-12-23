"""Data-free checks. All program and archive records below are synthetic."""
from compression import zstd
from hashlib import sha256
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

GAME = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(GAME / 'scripts'))
import build_jamboree as build
import inputs
import prepare_shaders as seed
import rewrite_nros
import shader_inventory as shaders
import vertex_compaction as compaction


class Workspace(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()

    def test_copy_rejects_links_and_tampering(self):
        src = self.root / 'src'
        dst = self.root / 'dst'
        src.write_bytes(b'clean')
        digest = inputs.sha(src)
        inputs.verified_copy(src, dst, digest)
        src.write_bytes(b'other')
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            inputs.verified_copy(src, dst, digest)
        link = self.root / 'link'
        link.symlink_to(src)
        with self.assertRaises(ValueError):
            inputs.verified_copy(link, dst, inputs.sha(src))

    def test_image_order_and_integrity(self):
        src = self.root / 'source'
        src.mkdir()
        for name, value in [('z', b'2'), ('a', b'1'), ('.DS_Store', b'discard')]:
            (src / name).write_bytes(value)
        with patch.dict(inputs.EXPECTED, romfs_files=2, romfs_size=2, romfs_sha256=sha256(b'12').hexdigest()):
            output = self.root / 'image'
            rows = inputs.pack(inputs.loose(src), output)
            self.assertEqual([(r['path'], r['offset']) for r in rows], [('a', 0), ('z', 1)])
            self.assertEqual((output / 'romfs.bin').read_bytes(), b'12')
            (src / 'a').write_bytes(b'3')
            with self.assertRaisesRegex(ValueError, 'digest mismatch'):
                inputs.pack(inputs.loose(src), self.root / 'bad')
            (src / 'new').symlink_to(src / 'z')
            with self.assertRaisesRegex(ValueError, 'links'):
                inputs.files(src)

    def test_work_is_empty_and_separate(self):
        work = self.root / 'work'
        work.mkdir()
        (work / 'keep').touch()
        with self.assertRaises((ValueError, SystemExit)):
            build.preflight(work, self.root, self.root, self.root, None, 2)
        self.assertTrue((work / 'keep').exists())
        with self.assertRaises((ValueError, SystemExit)):
            build.preflight(GAME / 'generated', self.root, self.root, self.root, None, 2)

    def test_preflight_protects_inputs_and_staging(self):
        source, work, app = self.root / 'input', self.root / 'build', self.root / 'New.app'
        source.mkdir()
        (source / 'ExeFS').mkdir()
        (source / 'RomFS').symlink_to(self.root, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'real RomFS'):
            build.preflight(work, source, source, source, app, 1)
        stage = self.root / 'New.app.partial'
        with self.assertRaisesRegex(ValueError, 'partial'):
            build.preflight(stage / 'work', source, source, source, app, 1)
        stage.symlink_to(work)
        with self.assertRaisesRegex(ValueError, 'partial'):
            build.preflight(work, source, source, source, app, 1)
        self.assertTrue(stage.is_symlink())

    def test_translator_integrity_and_shared_sources(self):
        self.assertTrue(build.TRANSLATOR.is_symlink())
        build.check_translator(build.TRANSLATOR)
        ledger = json.loads((GAME.parents[1] / 'tools/translator_changes.json').read_text())['translators']
        self.assertEqual(inputs.EXPECTED['translator_code_sha256'],
                         ledger['games/totk/prebuilt/macos-arm64/totk_xlate']['code_sha256'])
        for file in ('runtime/loader.c', 'runtime/settings_game.h', 'third_party/d2r/patch_nso.py',
                     'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', 'app/app_launcher.h'):
            self.assertEqual((GAME / file).resolve(strict=True), GAME.parents[1] / 'shared' / file)

    @unittest.skipUnless(shutil.which('codesign'), 'requires macOS')
    def test_a_translator_signed_again_is_the_same_translator(self):
        """Every MNG Launcher signs it with its own time stamp and writes the new digest beside it: named by its file, no
        release could build this game ("unverified translator", 1.3.0; #2628)."""
        copy, digest = self.root / 'totk_xlate', self.root / 'totk_xlate.sha256'
        shutil.copyfile(build.TRANSLATOR, copy)
        subprocess.run(['codesign', '--force', '--sign', '-', '--identifier', 'org.example.release', copy], check=True,
                       capture_output=True)
        self.assertNotEqual(inputs.sha(copy), inputs.sha(build.TRANSLATOR))
        digest.write_text(f'{inputs.sha(copy)}  {copy.name}\n')
        build.check_translator(copy)
        digest.write_text('0' * 64 + f'  {copy.name}\n')   # not the file its digest is of
        with self.assertRaisesRegex(ValueError, 'unverified translator'):
            build.check_translator(copy)
        program = bytearray(copy.read_bytes())
        program[0x8000] ^= 1                               # another program, its digest beside it
        copy.write_bytes(program)
        digest.write_text(f'{inputs.sha(copy)}  {copy.name}\n')
        with self.assertRaisesRegex(ValueError, 'unverified translator'):
            build.check_translator(copy)

    def test_no_step_asks_for_the_translators_file(self):
        for script in sorted((GAME / 'scripts').glob('*.py')):
            self.assertNotIn("'translator_sha256'", script.read_text(), script.name)

    def test_bind_nro_products(self):
        key = sha256(b'module').hexdigest()
        rows = []
        for part in inputs.NRO_PARTS:
            path = self.root / (key + '.' + part)
            path.write_bytes(b'' if part == 'gates.tsv' else b'artifact')
            rows.append(f'nro/{path.name} {inputs.sha(path)}\n')
        with patch.dict(inputs.EXPECTED, nro_count=1, nro_table_sha256=sha256(''.join(rows).encode()).hexdigest()):
            self.assertEqual(len(inputs.nro_digests(self.root)), 3)
            path.write_bytes(b'modified')
            with self.assertRaisesRegex(ValueError, 'rewrites'):
                inputs.nro_digests(self.root)
            (self.root / (key + '.gates.tsv')).write_bytes(b'not empty')
            with self.assertRaisesRegex(ValueError, 'gates'):
                inputs.nro_digests(self.root)

    def test_registry_title_count_range_and_duplicates(self):
        blob = bytearray(0x390)
        blob[:4] = b'NRR0'
        struct.pack_into('<QI', blob, 0x330, int(inputs.EXPECTED['title_id'], 16), len(blob))
        struct.pack_into('<II', blob, 0x340, 0x350, 2)
        blob[-32:] = sha256(b'second').digest()
        with patch.dict(inputs.EXPECTED, nro_count=2):
            self.assertEqual(len(inputs.registered_modules(blob)), 2)
            for where in (0, 0x330, 0x338, 0x340, 0x344):
                altered = bytearray(blob)
                altered[where] ^= 1
                with self.subTest(offset=where), self.assertRaises(ValueError):
                    inputs.registered_modules(altered)
            blob[-32:] = bytes(32)
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                inputs.registered_modules(blob)

    def test_rewrite_preserves_the_nro_load_image(self):
        blob = bytearray(0x300)
        blob[16:20] = b'NRO0'
        struct.pack_into('<I', blob, 0x18, len(blob))
        struct.pack_into('<7I', blob, 0x20, 0, 256, 256, 256, 512, 256, 128)
        blob[0x40:0x60] = bytes(range(32))
        result = rewrite_nros.nso_from_nro(bytes(blob))
        self.assertEqual(result[0x100:], blob)
        self.assertEqual(result[0x40:0x60], blob[0x40:0x60])
        self.assertEqual(struct.unpack_from('<4I', result, 0x30), (768, 512, 256, 128))
        for where in (16, 0x18, 0x28, 0x34):
            altered = bytearray(blob)
            altered[where] ^= 1
            with self.assertRaises(ValueError):
                rewrite_nros.nso_from_nro(bytes(altered))
        with self.assertRaises(ValueError):
            rewrite_nros.nso_from_nro(blob[:20])


class Shaders(unittest.TestCase):
    def test_zstd_and_bounds(self):
        raw = b'sample' * 100
        for payload in (raw, zstd.compress(raw)):
            blob = bytearray(120)
            blob[:4] = b'SCNE'
            struct.pack_into('<QQ', blob, 32, 1, 48)
            blob[48:52] = b'ASST'
            struct.pack_into('<II', blob, 68, len(payload), len(raw))
            struct.pack_into('<Q', blob, 104, len(blob))
            blob.extend(payload)
            self.assertEqual(list(shaders.assets(blob)), [raw])
            with self.assertRaises(ValueError):
                list(shaders.assets(blob[:-1]))
            struct.pack_into('<I', blob, 72, len(raw) - 1)
            with self.assertRaises(ValueError):
                list(shaders.assets(blob))
            struct.pack_into('<Q', blob, 32, 2**64-1)
            with self.assertRaises(ValueError):
                list(shaders.assets(blob))

    def test_key_uses_only_nvns_control_and_code_ranges(self):
        start, size = 0x180, 0x7cc
        blob = bytearray(start + size + 128)
        blob[:4] = b'BNSH'
        blob[12:14] = b'\xff\xfe'
        struct.pack_into('<I', blob, 28, len(blob))
        blob[96:100] = b'grsc'
        struct.pack_into('<IQ', blob, 124, 1, 0xa0)
        struct.pack_into('<Q', blob, 0xb0, 0xe0)
        struct.pack_into('<Q', blob, 0xe8, 0x120)
        struct.pack_into('<QQII', blob, 0x128, start, start + size, 128, size)
        struct.pack_into('<I', blob, start + 0x20, size)
        struct.pack_into('<II', blob, start + 0x700, 48, 64)
        key, (stage, control, code) = next(shaders.programs(bytes(blob)))
        self.assertEqual((stage, len(control), len(code)), ('vs', size, 64))
        self.assertEqual(key, sha256(blob[start:-64]).hexdigest())
        struct.pack_into('<I', blob, start + 0x714, 1)
        with self.assertRaisesRegex(ValueError, 'bounds or stage'):
            list(shaders.programs(bytes(blob)))
        struct.pack_into('<Q', blob, 0xe8, len(blob))
        with self.assertRaisesRegex(ValueError, 'range'):
            list(shaders.programs(bytes(blob)))

    def test_startup_list_references_exact_variants(self):
        jobs, pipelines = seed.read_list()
        self.assertTrue(jobs and all(jobs.values()))
        self.assertEqual(set(k for k, _ in pipelines), {'R', 'C'})
        self.assertEqual(len(pipelines), len(set(pipelines)))

    def test_vertex_allocations_are_present_and_binding_independent(self):
        jobs, _ = seed.read_list()
        self.assertEqual(len(compaction.PASSES), 3)
        answers = seed.answers_for({})
        for key, digest in compaction.PASSES.items():
            self.assertRegex(digest, '^[0-9a-f]{64}$')
            self.assertEqual(jobs[key], {seed.variant(key, answers): answers})
        key = next(iter(compaction.PASSES))
        with self.assertRaisesRegex(ValueError, 'missing vertex'):
            seed.prepare_compaction({}, {}, None, None)
        with self.assertRaisesRegex(ValueError, 'unbound'):
            seed.prepare_compaction({key: {}}, {key: ('vs',)}, None, None)

    def test_vertex_compaction_checks_both_fingerprints(self):
        key = next(iter(compaction.PASSES))
        with self.assertRaisesRegex(ValueError, 'unexpected vertex'):
            compaction.lower(key, b'changed')
        with self.assertRaisesRegex(ValueError, 'unexpected vertex'):
            compaction.lower('a' * 64, b'unknown')
        with self.assertRaisesRegex(ValueError, 'invalid SPIR-V'):
            list(compaction.instructions([0] * 6))
        with self.assertRaisesRegex(ValueError, 'invalid SPIR-V'):
            list(compaction.instructions([0] * 5 + [5 << 16]))

    def test_single_lane_allocator_keeps_the_atomic_and_its_result(self):
        # A synthetic instruction stream exercises the transformation without a game image.
        words = [0x07230203, 0x10300, 0, 50, 0]

        def emit(op, *args):
            words.append((len(args) + 1) << 16 | op)
            words.extend(args)

        emit(15, 0, 17, 0)
        emit(71, 10, 11, 41)
        emit(71, 11, 11, 4420)
        emit(21, 1, 32, 0)
        emit(41, 2, 3)
        emit(54, 16, 17, 0, 18)
        emit(61, 1, 20, 10)
        emit(65, 4, 21, 11, 5)
        emit(61, 1, 22, 21)
        emit(61, 1, 23, 10)
        emit(339, 6, 24, 7, 3)
        emit(334, 2, 25, 7, 26)
        emit(234, 1, 27, 28, 7, 8, 29)
        emit(345, 1, 30, 7, 27, 20)
        emit(62, 31, 30)
        data = struct.pack(f'<{len(words)}I', *words)
        with patch.dict(compaction.PASSES, {'test': sha256(data).hexdigest()}, clear=True):
            result = compaction.lower('test', data)
        raw = struct.unpack(f'<{len(result) // 4}I', result)
        self.assertEqual(raw[3], 53)
        ops = list(compaction.instructions(raw))
        self.assertIn((44, (6, 52, 51, 50, 50, 50)), ops)
        self.assertEqual([a for op, a in ops if op == 83],
                         [(1, 20, 50), (1, 22, 50), (1, 23, 50), (6, 24, 52), (2, 25, 26), (1, 30, 27)])
        self.assertFalse(any(op in (334, 339, 345) for op, _ in ops))
        self.assertIn((234, (1, 27, 28, 7, 8, 29)), ops)
        self.assertEqual(ops[-1], (62, (31, 30)))

    def test_pipeline_key_has_no_pointers_or_unknown_variants(self):
        key = 'a' * 64
        name = seed.variant(key, seed.answers_for({})) + '_b'
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'bindings'
            blob = bytearray(544)
            blob[:len(name)] = name.encode()
            def parse():
                path.write_text(f'V\t{key}\t{{}}\nR\t{blob.hex()}\tm\n')
                return seed.read_list(path)
            self.assertEqual(len(parse()[1]), 1)
            for offset in (200, 215, 536, 543):
                blob[offset] = 1
                with self.assertRaisesRegex(ValueError, 'pointer'):
                    parse()
                blob[offset] = 0
            blob[0] = ord('b')
            with self.assertRaisesRegex(ValueError, 'unknown pipeline'):
                parse()

    def test_reject_unknown_bind_state_and_invalid_compute_group(self):
        self.assertEqual(seed.answers_for({'tex': {'2': '*'}})['tex'], {'2': '2d'})
        for deps in ({'path': {}}, {'img': {'../': 'depth'}}, {'tex': {'0': '../private'}},
                     {'attr': {'02': 'float'}}, {'tex': {'256': '*'}}, {'fout': {'1': {'a': 'b'}}}, []):
            with self.assertRaises(ValueError):
                seed.answers_for(deps)
        ctl = bytearray(0x800)
        struct.pack_into('<II', ctl, 0x700, 8, 16)
        struct.pack_into('<4I', ctl, 0x748, 32, 32, 2, 0)
        with tempfile.TemporaryDirectory() as temp:
            with self.assertRaisesRegex(ValueError, 'compute group'):
                seed.request('probe', ('cs', ctl, bytes(16)), seed.answers_for({}), Path(temp) / 'code')


class Seed(unittest.TestCase):
    """prepare_shaders.prepare with stand-ins for the game and the translator: an update keeps the startup shaders while they
    are what would be made, and makes them again from the first thing that is not the same."""
    KEY = 'a' * 64

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name).resolve()
        (self.work / 'build').mkdir()
        self.out, self.made, self.broken = self.work / 'build/shader-seed', 0, False
        answers = seed.answers_for({})
        self.name = seed.variant(self.KEY, answers)
        for what, stand_in in (('read_list', lambda: ({self.KEY: {self.name: answers}}, [('C', self.name + '_b', 't')])),
                               ('inventory', lambda work, wanted: {self.KEY: ('ps', b'', b'')}),
                               ('prepare_compaction', lambda *_: []), ('translate', self.translate)):
            self.swap(seed, what, stand_in)

    def swap(self, where, name, value):
        patcher = patch.object(where, name, value)
        patcher.start()
        self.addCleanup(patcher.stop)

    def translate(self, batch, programs, root, tools, **_):
        self.made += 1
        if self.broken:
            raise ValueError('translation failed')
        rows = []
        for key, group in batch:
            for name in group:
                (root / (name + '_b.metal')).write_text(f'// made {self.made}')
                (root / (name + '_b.json')).write_text('{}')
                rows.append(('S', name + '_b', '1'))
            (root / (key + '.variants')).write_text('[]')
        return rows

    def shader(self):
        return self.out / (self.name + '_b.metal')

    def test_a_seed_stays_while_it_is_what_would_be_made(self):
        seed.prepare(self.work, 2)
        before = [(p.name, p.stat().st_ino, p.stat().st_ctime_ns) for p in sorted(self.out.iterdir())]
        seed.prepare(self.work, 5)   # the number of workers is no part of it
        self.assertEqual(self.made, 1)
        self.assertEqual([(p.name, p.stat().st_ino, p.stat().st_ctime_ns) for p in sorted(self.out.iterdir())], before)

    def test_whatever_it_is_made_from_makes_it_again(self):
        listed = self.work / 'shader_list.tsv'
        listed.write_text('another list')
        script = self.work / 'shader_inventory.py'
        script.write_text('# another way to read the programs')
        changes = {'the translation chain': lambda: patch.object(seed, 'CHAIN', seed.CHAIN + '-next'),
                   'the shader list': lambda: patch.object(seed, 'LIST', listed),
                   'the translator': lambda: patch.dict(inputs.EXPECTED, translator_code_sha256='0' * 64),
                   'the game': lambda: patch.dict(inputs.EXPECTED, romfs_sha256='0' * 64),
                   'SPIRV-Cross': lambda: patch.object(seed, 'CROSS', '0' * 40),
                   'a script that makes it': lambda: patch.object(shaders, '__file__', str(script))}
        for what, change in changes.items():
            with self.subTest(what):
                seed.prepare(self.work, 1)
                made = self.made
                with change():
                    seed.prepare(self.work, 1)
                    self.assertEqual(self.made, made + 1)
                    seed.prepare(self.work, 1)
                    self.assertEqual(self.made, made + 1)

    def test_a_damaged_seed_is_made_again(self):
        for damage in (lambda: self.shader().write_text('// cut'), lambda: self.shader().unlink(),
                       lambda: (self.out / 'seed-manifest.json').write_text('{')):
            seed.prepare(self.work, 1)
            damage()
            made = self.made
            seed.prepare(self.work, 1)
            self.assertEqual(self.made, made + 1)
            self.assertEqual(self.shader().read_text(), f'// made {self.made}')

    def test_a_seed_of_an_older_build_does_not_say_what_it_is_made_from(self):
        seed.prepare(self.work, 1)
        manifest = json.loads((self.out / 'seed-manifest.json').read_text())
        del manifest['made_from']
        (self.out / 'seed-manifest.json').write_text(json.dumps(manifest))
        seed.prepare(self.work, 1)
        self.assertEqual(self.made, 2)

    def test_one_that_cannot_be_made_leaves_the_last(self):
        seed.prepare(self.work, 1)
        self.broken = True
        with patch.object(seed, 'CROSS', '0' * 40), self.assertRaisesRegex(ValueError, 'translation failed'):
            seed.prepare(self.work, 1)
        self.assertEqual(self.shader().read_text(), '// made 1')
        self.assertEqual([p.name for p in (self.work / 'build').iterdir() if p.is_dir()], ['shader-seed'])
