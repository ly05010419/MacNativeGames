"""games/totk/scripts/prepare_nro.py: the NRO modules a game loads through nn::ro, taken from its RomFS and checked against
its NRR before they are rewritten (Tears of the Kingdom, Nintendo Switch 2 Edition: .nro/libPorterDll.Nin_Ounce_NVN2.nro.zs,
which main loads at boot and without which the game stops at its first call into it). Synthetic files only: no game data."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
SCRIPTS = REPO / 'games/totk/scripts'
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location('prepare_nro', SCRIPTS / 'prepare_nro.py')
nro_tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nro_tool)

try:
    from compression import zstd
except ImportError:   # Python before 3.14: the build's Python is 3.14 (tests/test_tests_environment.py)
    zstd = None

PROGRAM = 0x0400F2C0115B6001


def fake_nro(text=0x1000, ro=0x1000, data=0x1000, bss=0x2000, fill=b'\x11'):
    """An NRO image: text at 0 with the 0x80-byte header inside it, then rodata and data, bss after."""
    size = text + ro + data
    image = bytearray(fill * size)
    image[0:16] = bytes(16)
    struct.pack_into('<II', image, 0, 0, 0x80)                         # unused, MOD0 offset
    image[0x10:0x14] = b'NRO0'
    struct.pack_into('<III', image, 0x14, 0, size, 0)                  # version, size, flags
    struct.pack_into('<6I', image, 0x20, 0, text, text, ro, text + ro, data)
    struct.pack_into('<I', image, 0x38, bss)
    image[0x40:0x60] = bytes(range(0x20))                              # build id
    struct.pack_into('<6I', image, 0x68, 1, 2, 3, 4, 5, 6)             # api info, dynstr, dynsym
    return bytes(image)


def fake_nrr(digests, *, program=PROGRAM, switch2=True, size=0x1000):
    """An NRR listing digests: the Switch 2 layout (header fields at 0x4b0) or the Switch 1 one (at 0x330)."""
    nrr = bytearray(size)
    nrr[0:4] = b'NRR0'
    base = 0x4b0 if switch2 else 0x330
    hashes = base + 0x20
    struct.pack_into('<QI', nrr, base, program, size)
    struct.pack_into('<II', nrr, base + 0x10, hashes, len(digests))
    for i, d in enumerate(digests):
        nrr[hashes + 32 * i:hashes + 32 * i + 32] = d
    return bytes(nrr)


def fake_sarc(members):
    """A little-endian SARC holding members (name -> bytes), as prepare_shader_seed.sarc reads it."""
    names, nodes, body = bytearray(), [], bytearray()
    for name, data in members.items():
        offset = len(names)
        names += name.encode() + b'\0'
        names += bytes(-len(names) % 4)
        start = len(body)
        body += data + bytes(-len(data) % 16)
        nodes.append((0, 1 << 24 | offset // 4, start, start + len(data)))
    header, sfat = 0x14, 0x0c
    start = header + sfat + 16 * len(nodes) + 8 + len(names)
    start += -start % 16
    out = bytearray(start)
    out[0:4] = b'SARC'
    struct.pack_into('<H', out, 4, header)
    out[6:8] = b'\xff\xfe'
    struct.pack_into('<I', out, 12, start)
    out[header:header + 4] = b'SFAT'
    struct.pack_into('<HHI', out, header + 4, sfat, len(nodes), 0x65)
    for i, node in enumerate(nodes):
        struct.pack_into('<4I', out, header + 12 + 16 * i, *node)
    at = header + 12 + 16 * len(nodes)
    out[at:at + 4] = b'SFNT'
    struct.pack_into('<H', out, at + 4, 8)
    out[at + 8:at + 8 + len(names)] = names
    out += body
    struct.pack_into('<I', out, 8, len(out))
    return bytes(out)


def romfs_folder(root, files):
    """A work folder's imported RomFS: index.json (status pass) and the packed romfs.bin."""
    blob, entries = bytearray(), []
    for path, data in files.items():
        blob += bytes(-len(blob) % 16)
        entries.append(dict(path=path, offset=len(blob), size=len(data)))
        blob += data
    (root / 'romfs.bin').write_bytes(blob)
    (root / 'index.json').write_text(json.dumps(dict(status='pass', romfs_sha256=hashlib.sha256(blob).hexdigest(),
                                                     romfs_size=len(blob), files=entries)))
    return root


class NsoFromNro(unittest.TestCase):
    def test_segments_keep_their_memory_offsets(self):
        nro = fake_nro()
        nso = nro_tool.nso_from_nro(nro)
        self.assertEqual(nso[:4], b'NSO0')
        self.assertEqual(nso[0x100:], nro, 'the NSO body is the NRO image itself')
        for i, (mem, length) in enumerate([(0, 0x1000), (0x1000, 0x1000), (0x2000, 0x1000)]):
            self.assertEqual(struct.unpack_from('<III', nso, 0x10 + 0x10 * i), (0x100 + mem, mem, length))
            self.assertEqual(struct.unpack_from('<I', nso, 0x60 + 4 * i)[0], length, 'stored uncompressed')
        self.assertEqual(struct.unpack_from('<I', nso, 0x0c)[0], 0, 'no segment is compressed')
        self.assertEqual(struct.unpack_from('<I', nso, 0x3c)[0], 0x2000, 'bss size')
        self.assertEqual(nso[0x40:0x60], nro[0x40:0x60], 'build id')
        self.assertEqual(nso[0x88:0xa0], nro[0x68:0x80], 'api info, dynstr and dynsym extents')

    def test_refuses_what_is_not_a_plain_nro(self):
        nro = bytearray(fake_nro())
        with self.assertRaises(ValueError):
            nro_tool.nso_from_nro(b'XXXX' + bytes(nro[4:0x10]) + b'NRO1' + bytes(nro[0x14:]))
        with self.assertRaises(ValueError):
            nro_tool.nso_from_nro(bytes(nro) + b'\0' * 16)                 # size field differs from the file
        gap = bytearray(nro)
        struct.pack_into('<I', gap, 0x28, 0x1800)                          # rodata not right after text
        with self.assertRaises(ValueError):
            nro_tool.nso_from_nro(bytes(gap))


class NrrDigests(unittest.TestCase):
    def test_both_layouts(self):
        digests = [hashlib.sha256(b'a').digest(), hashlib.sha256(b'b').digest()]
        self.assertEqual(nro_tool.nrr_digests(fake_nrr(digests), PROGRAM), set(digests))
        self.assertEqual(nro_tool.nrr_digests(fake_nrr(digests, switch2=False), PROGRAM), set(digests))

    def test_another_program_or_a_broken_list_is_refused(self):
        digests = [hashlib.sha256(b'a').digest()]
        with self.assertRaises(ValueError):
            nro_tool.nrr_digests(fake_nrr(digests, program=PROGRAM + 1), PROGRAM)
        with self.assertRaises(ValueError):
            nro_tool.nrr_digests(b'NRR1' + fake_nrr(digests)[4:], PROGRAM)
        broken = bytearray(fake_nrr(digests))
        struct.pack_into('<I', broken, 0x4c4, 0x10000)                     # more hashes than the file holds
        with self.assertRaises(ValueError):
            nro_tool.nrr_digests(bytes(broken), PROGRAM)


@unittest.skipIf(zstd is None, 'needs Python 3.14 (compression.zstd)')
class ModulesFromRomfs(unittest.TestCase):
    def setUp(self):
        import random
        rng = random.Random(7)
        samples = [bytes(rng.choice(b'NRO0porter') for _ in range(64)) + b'grpc_core::ExecCtx' * 3 for _ in range(300)]
        self.dictionary = zstd.train_dict(samples, 4096)
        self.nro = fake_nro(fill=b'porter::global::Environment ')[:0x3000]
        self.digest = hashlib.sha256(self.nro).hexdigest()
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def spec(self, **change):
        module = dict(path='.nro/libPorter.nro.zs', size=len(self.nro), rewritten_sha256={})
        module.update(change)
        return dict(program=f'{PROGRAM:016X}', nrr='.nrr/All.nrr', modules={self.digest: module})

    def romfs(self, nrr_digests=None, nro=None):
        packed = zstd.compress(nro or self.nro, zstd_dict=self.dictionary)
        listed = nrr_digests if nrr_digests is not None else [bytes.fromhex(self.digest)]
        return romfs_folder(self.root, {
            'Pack/ZsDic.pack.zs': zstd.compress(fake_sarc({'zs.zsdic': self.dictionary.dict_content})),
            '.nrr/All.nrr': fake_nrr(listed),
            '.nro/libPorter.nro.zs': packed})

    def test_the_registered_module_is_decompressed_and_checked(self):
        modules = nro_tool.modules(self.romfs(), self.spec())
        self.assertEqual(modules, {self.digest: self.nro})

    def test_a_module_the_nrr_does_not_list_is_refused(self):
        with self.assertRaisesRegex(ValueError, 'NRR'):
            nro_tool.modules(self.romfs(nrr_digests=[hashlib.sha256(b'other').digest()]), self.spec())

    def test_an_nrr_digest_with_no_module_named_is_refused(self):
        extra = hashlib.sha256(b'another module').digest()
        with self.assertRaisesRegex(ValueError, 'NRR'):
            nro_tool.modules(self.romfs(nrr_digests=[bytes.fromhex(self.digest), extra]), self.spec())

    def test_bytes_that_differ_from_the_verified_ones_are_refused(self):
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            nro_tool.modules(self.romfs(nro=self.nro[:-16] + b'\x22' * 16), self.spec())
        with self.assertRaisesRegex(ValueError, 'size'):
            nro_tool.modules(self.romfs(), self.spec(size=len(self.nro) + 16))


def stored_yaz0(data):
    """data as Yaz0 with literal bytes only."""
    out = bytearray(b'Yaz0' + struct.pack('>I', len(data)) + bytes(8))
    for at in range(0, len(data), 8):
        out += b'\xff' + data[at:at + 8]
    return bytes(out)


class ModulesFromAnAddOn(unittest.TestCase):
    """Breath of the Wild NS2: its module is Yaz0-compressed in the upgrade pack (add-on content 3), and its .nup holds no
    NRR, so the build writes one that lists the verified module."""
    NRO = fake_nro(fill=b'porter::global::Environment ')[:0x3000]
    DIGEST = hashlib.sha256(NRO).hexdigest()

    def spec(self, **change):
        module = dict(aoc=3, path='.nro/libPorter.snro', size=len(self.NRO), rewritten_sha256={})
        return dict(dict(program=f'{PROGRAM:016X}', nrr='.nrr/All.nrr', nrr_absent=True, modules={self.DIGEST: module}), **change)

    def folders(self, t, romfs=None):
        base, packs = Path(t) / 'romfs', Path(t) / 'aoc'
        (packs / '3').mkdir(parents=True)
        base.mkdir()
        romfs_folder(packs / '3', {'.nro/libPorter.snro': stored_yaz0(self.NRO)})
        return romfs_folder(base, romfs or {'System/Version.txt': b'1.9.0'}), packs

    def test_the_module_comes_from_the_pack(self):
        with tempfile.TemporaryDirectory() as t:
            romfs, packs = self.folders(t)
            self.assertEqual(nro_tool.modules(romfs, self.spec(), aoc=packs), {self.DIGEST: self.NRO})

    def test_a_missing_nrr_is_accepted_only_where_the_verified_values_say_so(self):
        with tempfile.TemporaryDirectory() as t:
            romfs, packs = self.folders(t)
            with self.assertRaisesRegex(ValueError, 'not in the RomFS'):
                nro_tool.modules(romfs, self.spec(nrr_absent=False), aoc=packs)

    def test_the_written_nrr_lists_the_module_as_an_added_file(self):
        with tempfile.TemporaryDirectory() as t:
            nro_tool.add_nrr(t, self.spec())
            nrr = (Path(t) / '.nrr/All.nrr').read_bytes()
            self.assertEqual(nro_tool.nrr_digests(nrr, PROGRAM), {bytes.fromhex(self.DIGEST)})
            self.assertEqual(len(nrr) % 0x1000, 0)
            line = (Path(t) / 'manifest.tsv').read_text().splitlines()[1]
            self.assertEqual(line.split('\t'), ['.nrr/All.nrr', str(len(nrr)), hashlib.sha256(nrr).hexdigest(), '-'])


class RewriteOutputs(unittest.TestCase):
    def test_outputs_are_checked_against_the_verified_rewrite(self):
        with tempfile.TemporaryDirectory() as t:
            folder = Path(t)
            digest = 'ab' * 32
            (folder / f'{digest}.patched.bin').write_bytes(b'image')
            (folder / f'{digest}.gates.tsv').write_bytes(b'')
            want = {'patched.bin': hashlib.sha256(b'image').hexdigest(), 'gates.tsv': hashlib.sha256(b'').hexdigest()}
            self.assertEqual(nro_tool.output_mismatches(folder, digest, want), [])
            self.assertEqual(nro_tool.output_mismatches(folder, digest, dict(want, **{'patched.bin': '00' * 32})),
                             ['patched.bin'])
            (folder / f'{digest}.gates.tsv').unlink()
            self.assertEqual(nro_tool.output_mismatches(folder, digest, want), ['gates.tsv'])

    def test_a_rewrite_with_host_gates_is_refused(self):
        """runtime/ro_host.c maps an NRO with no svc / timer gate only: patch_nso.py's gate table must be empty."""
        with tempfile.TemporaryDirectory() as t:
            gates = Path(t) / 'x.gates.tsv'
            gates.write_text('0x100 svc 6 0xd4000c01\n')
            with self.assertRaises(ValueError):
                nro_tool.check_no_gates(gates)
            gates.write_text('')
            nro_tool.check_no_gates(gates)


class RuntimePins(unittest.TestCase):
    """build/game-data/<version>/nro.txt (prepare_runtime.py): what runtime/ro_host.c checks an NRO's rewrite against."""
    def test_pins_name_every_verified_nro_file(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            folder = root / 'rewritten/tk2/nro'
            folder.mkdir(parents=True)
            digest = 'cd' * 32
            (folder / f'{digest}.patched.bin').write_bytes(b'image')
            (folder / f'{digest}.gates.tsv').write_bytes(b'')
            image, empty = hashlib.sha256(b'image').hexdigest(), hashlib.sha256(b'').hexdigest()
            report = {'module_file_sha256': {'rewritten/tk2/main.patched.bin': '00' * 32,
                                             f'rewritten/tk2/nro/{digest}.patched.bin': image,
                                             f'rewritten/tk2/nro/{digest}.gates.tsv': empty}}
            lines = [line for line in nro_tool.pins_text(report, 'tk2', root).splitlines() if line and line[0] != '#']
            self.assertEqual(lines, [f'nro/{digest}.gates.tsv {empty}', f'nro/{digest}.patched.bin {image}'])
            (folder / f'{digest}.patched.bin').write_bytes(b'another image')
            with self.assertRaises(ValueError):
                nro_tool.pins_text(report, 'tk2', root)

    def test_a_version_without_nro_has_no_pins(self):
        report = {'module_file_sha256': {'rewritten/dkb/main.patched.bin': '00' * 32}}
        self.assertIsNone(nro_tool.pins_text(report, 'dkb', '/nonexistent'))


class Tk2Wiring(unittest.TestCase):
    """Tears of the Kingdom, Nintendo Switch 2 Edition: its verified values name the module, the build rewrites it and the
    app carries it; no other game changes."""
    def test_its_verified_values_name_the_porter_module(self):
        values = json.loads((REPO / 'games/totk2/assets/expected-v1.4.3.json').read_text())['nro']
        self.assertEqual(values['program'], '0400F2C0115B6001')
        self.assertEqual(values['nrr'], '.nrr/AllDll.Nin_Ounce_NVN2.nrr')
        self.assertEqual(len(values['modules']), 1)
        for digest, module in values['modules'].items():
            self.assertRegex(digest, '^[0-9a-f]{64}$')
            self.assertEqual(module['path'], '.nro/libPorterDll.Nin_Ounce_NVN2.nro.zs')
            self.assertEqual(set(module['rewritten_sha256']), {'patched.bin', 'fixups.tsv', 'gates.tsv'})
            self.assertEqual(module['rewritten_sha256']['gates.tsv'], hashlib.sha256(b'').hexdigest())

    def test_the_app_carries_the_rewrite_and_its_pins(self):
        sys.path.insert(0, str(REPO))
        import build_app
        modules = build_app.app_modules('tk2')
        for digest in build_app.VERSIONS['tk2']['nro']['modules']:
            for suffix in ('patched.bin', 'fixups.tsv', 'gates.tsv'):
                self.assertIn(f'rewritten/tk2/nro/{digest}.{suffix}', modules)
        self.assertIn('nro.txt', build_app.game_data_files('tk2'))
        for other in ('dkb', 'pkp', 'v143', 'botw160'):
            self.assertNotIn('nro.txt', build_app.game_data_files(other))
            self.assertFalse([m for m in build_app.app_modules(other) if '/nro/' in m])

    def test_only_the_ns2_editions_compile_the_nro_loader(self):
        version = (REPO / 'games/totk/runtime/game_version.h').read_text()
        blocks = version.split('#elif defined(')
        owners = [b.split(')')[0] for b in blocks if 'define GAME_LOADS_NRO' in b]
        self.assertEqual(owners, ['GAME_TOTK2', 'GAME_BOTW2'])
        lines = [line for line in (REPO / 'games/totk/Makefile').read_text().splitlines()
                 if 'runtime/ro_host.c' in line and not line.lstrip().startswith('#')]
        self.assertEqual(len(lines), len(owners))
        for line, owner in zip(lines, owners):
            self.assertIn(f'-D{owner}=1', line)
            self.assertIn('runtime/lazy_bind.S', line)


if __name__ == '__main__':
    unittest.main()
