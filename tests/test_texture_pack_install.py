"""Version fitting and resolution heaps of optional texture packs, using synthetic resources only."""
import hashlib
import struct
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from compression import zstd

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'games/totk/scripts'))
from install_texture_pack import prepare, resolution_heap, keep_pack_budgets
from make_mod_manifest import HEAPDEF, heap_sizes
from texture_pack_tables import HEAPDEF_OUNCE, RESTBL_TK2, fit_heapdef, restbl_for
from test_mod_manifest import fake_romfs


def heap(values):
    keys = sorted({'Heaps', 'Size', *values})
    strings = bytearray()
    offsets = []
    for key in keys:
        offsets.append(4 + 4 * (len(keys) + 1) + len(strings))
        strings += key.encode() + b'\0'
    offsets.append(4 + 4 * (len(keys) + 1) + len(strings))
    data = bytearray(b'YB\x07\0' + struct.pack('<III', 16, 0, 0))
    data += struct.pack('<I', len(keys) << 8 | 0xc2) + struct.pack(f'<{len(offsets)}I', *offsets) + strings
    while len(data) % 4:
        data += b'\0'

    def node(fields):
        at = len(data)
        data.extend(struct.pack('<I', len(fields) << 8 | 0xc1))
        for key, kind, value in sorted(fields):
            data.extend(struct.pack('<II', keys.index(key) | kind << 24, value))
        return at

    children = [(key, 0xc1, node([('Size', 0xd1, value)])) for key, value in values.items()]
    heaps = node(children)
    root = node([('Heaps', 0xc1, heaps)])
    struct.pack_into('<I', data, 12, root)
    return bytes(data)


class TexturePackInstall(unittest.TestCase):
    def test_installed_tables_match_game_version_and_both_resolution_heaps(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app, pack, output = root / 'App.app', root / 'pack', root / 'installed'
            stock = heap(dict(TextureHeap=100, Graphics=200, DynamicTextureAllocatorMem=110, Other=300))
            mod = heap(dict(TextureHeap=1000, Graphics=150, DynamicTextureAllocatorMem=100, Other=100))
            canvas = heap(dict(TextureHeap=100, Graphics=250, DynamicTextureAllocatorMem=160, Other=300))
            name = 'TexToGo/Test.txtg'
            table_name = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
            table = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', zlib.crc32(name.encode()), 200)
            romfs = app / 'Contents/Resources/totk/extracted/v143/romfs'
            fake_romfs(romfs, {HEAPDEF: zstd.compress(stock), name: b'original', table_name: zstd.compress(table)})
            for rel, raw in {HEAPDEF: zstd.compress(mod), name: b'larger texture data'}.items():
                target = pack / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(raw)
            overlay = romfs.parent / 'romfs-patches-out/2560x1440'
            target = overlay / HEAPDEF
            target.parent.mkdir(parents=True)
            raw = zstd.compress(canvas)
            target.write_bytes(raw)
            (overlay / 'manifest.tsv').write_text(f'{HEAPDEF}\t{len(raw)}\t{hashlib.sha256(raw).hexdigest()}\t{hashlib.sha256(zstd.compress(stock)).hexdigest()}\n')
            report = prepare(pack, app, 'v143', output)
            self.assertEqual(report['textures'], 1)
            self.assertEqual(report['resource_entries_grown'], 1)
            fitted = heap_sizes(zstd.decompress((output / 'heap-default' / HEAPDEF).read_bytes()))
            self.assertEqual(fitted, dict(TextureHeap=1000, Graphics=200, DynamicTextureAllocatorMem=110, Other=300))
            canvas_sizes = heap_sizes(zstd.decompress((output / 'romfs-patches-out/2560x1440' / HEAPDEF).read_bytes()))
            self.assertEqual(canvas_sizes, dict(TextureHeap=1000, Graphics=250, DynamicTextureAllocatorMem=160, Other=300))
            adjusted = zstd.decompress((output / table_name).read_bytes())
            self.assertEqual(struct.unpack_from('<I', adjusted, 26)[0], 200 + len(b'larger texture data') - len(b'original'))
            self.assertEqual(zstd.decompress((pack / HEAPDEF).read_bytes()), mod)
            self.assertNotIn(HEAPDEF, (output / 'manifest.tsv').read_text())
            with self.assertRaisesRegex(ValueError, 'already exists'):
                prepare(pack, app, 'v143', output)

    def test_foreign_canvas_changes_are_rejected(self):
        base = heap(dict(TextureHeap=100, Graphics=200, DynamicTextureAllocatorMem=110))
        foreign = heap(dict(TextureHeap=1000, Graphics=250, DynamicTextureAllocatorMem=160))
        with self.assertRaisesRegex(ValueError, 'unrelated heap TextureHeap'):
            resolution_heap(base, base, foreign)

    def test_pack_allocation_budgets_are_preserved_without_importing_other_version_records(self):
        crc = zlib.crc32(b'TexToGo/Test.txtg')
        def table(size, other):
            return b'RESTBL' + struct.pack('<IIII', 1, 160, 2, 0) + struct.pack('<IIII', crc, size, 99, other)
        current, pack = table(200, 50), table(500, 900)
        result, count = keep_pack_budgets(current, [pack], ['TexToGo/Test.txtg'])
        self.assertEqual(count, 1)
        self.assertEqual(struct.unpack_from('<I', result, 26)[0], 500)
        self.assertEqual(struct.unpack_from('<I', result, 34)[0], 50)

    def test_tk2_switch1_pack_folder_and_zip_preserve_ounce_defaults_and_canvas_overlays(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app = root / 'Tears of the Kingdom NS2.app'
            nx_stock = heap(dict(TextureHeap=506880, Graphics=201728, DynamicTextureAllocatorMem=113664,
                                 NvInitializeGraphics=16384, ReservedByFramework=43008, **{'草': 9318}))
            ounce_stock = heap(dict(TextureHeap=4587520, Graphics=403456, DynamicTextureAllocatorMem=212992,
                                    NvInitializeGraphics=0, ReservedByFramework=34816, **{'草': 9318}))
            pack_nx = heap(dict(TextureHeap=3925880, Graphics=201728, DynamicTextureAllocatorMem=113664,
                                NvInitializeGraphics=16384, ReservedByFramework=43008, **{'草': 19318}))
            name = 'TexToGo/Test.txtg'
            nx_table = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
            ounce_table = 'System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs'
            pack_budget_table = 'System/Resource/ResourceSizeTable.Product.142.Nin_NX_NVN.rsizetable.zs'
            crc = zlib.crc32(name.encode())
            stock_restbl = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', crc, 200)
            pack_restbl = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', crc, 900)
            romfs = app / 'Contents/Resources/totk/extracted/tk2/romfs'
            ounce_stock_zs = zstd.compress(ounce_stock)
            fake_romfs(romfs, {
                HEAPDEF: zstd.compress(nx_stock),
                HEAPDEF_OUNCE: ounce_stock_zs,
                nx_table: zstd.compress(stock_restbl),
                ounce_table: zstd.compress(stock_restbl),
                name: b'original',
            })
            for mode, extra in (('3840x2160', 536576), ('5120x2880', 1126400)):
                overlay = romfs.parent / 'romfs-patches-out' / mode
                canvas = heap(dict(TextureHeap=4587520, Graphics=403456 + extra,
                                   DynamicTextureAllocatorMem=212992 + extra,
                                   NvInitializeGraphics=0, ReservedByFramework=34816, **{'草': 9318}))
                raw = zstd.compress(canvas)
                (overlay / HEAPDEF_OUNCE).parent.mkdir(parents=True)
                (overlay / HEAPDEF_OUNCE).write_bytes(raw)
                (overlay / 'manifest.tsv').write_text(
                    f'{HEAPDEF_OUNCE}\t{len(raw)}\t{hashlib.sha256(raw).hexdigest()}\t'
                    f'{hashlib.sha256(ounce_stock_zs).hexdigest()}\n')

            pack_dir = root / 'pack-dir'
            pack_files = {
                HEAPDEF: zstd.compress(pack_nx),
                pack_budget_table: zstd.compress(pack_restbl),
                name: b'larger hd texture bytes',
            }
            for rel, raw in pack_files.items():
                target = pack_dir / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(raw)
            (pack_dir / 'TexToGo/._Test.txtg').write_bytes(b'appledouble')

            pack_zip = root / 'HDPacks.zip'
            with zipfile.ZipFile(pack_zip, 'w') as zf:
                zf.writestr('PackRoot/4kTextures/RomFS/TexToGo/._Test.txtg', b'appledouble')
                zf.writestr('__MACOSX/PackRoot/4kTextures/RomFS/TexToGo/._Test.txtg', b'appledouble')
                for rel, raw in pack_files.items():
                    zf.writestr(f'PackRoot/4kTextures/RomFS/{rel}', raw)

            for label, source in (('dir', pack_dir), ('zip', pack_zip)):
                with self.subTest(source=label):
                    output = root / f'installed-{label}'
                    report = prepare(source, app, 'tk2', output)
                    self.assertEqual(report['version'], 'tk2')
                    self.assertEqual(report['heapdef'], HEAPDEF_OUNCE)
                    self.assertEqual(report['pack_heapdef'], HEAPDEF)
                    self.assertEqual(report['restbl'], ounce_table)
                    self.assertEqual(report['textures'], 1)
                    self.assertEqual(report['resource_entries_grown'], 1)
                    self.assertEqual(report['pack_budget_entries_raised'], 1)
                    self.assertEqual(report['raised_heaps'], [('草', 9318, 19318)])
                    self.assertEqual(report['canvas_modes'], ['3840x2160', '5120x2880'])
                    fitted = heap_sizes(zstd.decompress((output / 'heap-default' / HEAPDEF_OUNCE).read_bytes()))
                    self.assertEqual(fitted, dict(TextureHeap=4587520, Graphics=403456,
                                                  DynamicTextureAllocatorMem=212992,
                                                  NvInitializeGraphics=0, ReservedByFramework=34816, **{'草': 19318}))
                    for mode, extra in (('3840x2160', 536576), ('5120x2880', 1126400)):
                        canvas_sizes = heap_sizes(zstd.decompress(
                            (output / 'romfs-patches-out' / mode / HEAPDEF_OUNCE).read_bytes()))
                        self.assertEqual(canvas_sizes, dict(TextureHeap=4587520, Graphics=403456 + extra,
                                                            DynamicTextureAllocatorMem=212992 + extra,
                                                            NvInitializeGraphics=0, ReservedByFramework=34816,
                                                            **{'草': 19318}))
                    self.assertTrue((output / ounce_table).is_file())
                    self.assertFalse((output / nx_table).exists())
                    adjusted = zstd.decompress((output / ounce_table).read_bytes())
                    self.assertEqual(struct.unpack_from('<I', adjusted, 26)[0], 900)

    def test_tk2_native_ounce_pack(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app, pack, output = root / 'NS2.app', root / 'pack', root / 'installed'
            ounce_stock = heap(dict(TextureHeap=4587520, Graphics=403456, DynamicTextureAllocatorMem=212992))
            ounce_pack = heap(dict(TextureHeap=5500000, Graphics=403456, DynamicTextureAllocatorMem=212992))
            name = 'TexToGo/Test.txtg'
            ounce_table = 'System/Resource/ResourceSizeTable.Product.143.Nin_Ounce_NVN2.rsizetable.zs'
            restbl = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', zlib.crc32(name.encode()), 200)
            romfs = app / 'Contents/Resources/totk/extracted/tk2/romfs'
            fake_romfs(romfs, {HEAPDEF_OUNCE: zstd.compress(ounce_stock), ounce_table: zstd.compress(restbl), name: b'orig'})
            for rel, raw in {HEAPDEF_OUNCE: zstd.compress(ounce_pack), name: b'bigger texture'}.items():
                target = pack / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(raw)
            report = prepare(pack, app, 'tk2', output)
            self.assertEqual(report['pack_heapdef'], HEAPDEF_OUNCE)
            self.assertEqual(report['raised_heaps'], [('TextureHeap', 4587520, 5500000)])
            fitted = heap_sizes(zstd.decompress((output / 'heap-default' / HEAPDEF_OUNCE).read_bytes()))
            self.assertEqual(fitted['TextureHeap'], 5500000)

    def test_restbl_for_tk2_requires_exact_143_ounce_table(self):
        nx143 = 'System/Resource/ResourceSizeTable.Product.143.Nin_NX_NVN.rsizetable.zs'
        ounce142 = 'System/Resource/ResourceSizeTable.Product.142.Nin_Ounce_NVN2.rsizetable.zs'
        self.assertEqual(restbl_for({nx143: (0, 1), ounce142: (0, 1), RESTBL_TK2: (0, 1)}, 'tk2'), RESTBL_TK2)
        with self.assertRaisesRegex(ValueError, 'missing required'):
            restbl_for({nx143: (0, 1)}, 'tk2')
        with self.assertRaisesRegex(ValueError, 'missing required'):
            restbl_for({nx143: (0, 1), ounce142: (0, 1)}, 'tk2')

    def test_cross_platform_heapdef_contract_and_strict_baseline_checks(self):
        baseline = heap(dict(Small=100, TextureHeap=506880, NvInitializeGraphics=16384))
        pack = heap(dict(Small=130, TextureHeap=3925880, NvInitializeGraphics=16384))
        ounce = heap(dict(Small=120, TextureHeap=4587520, NvInitializeGraphics=0))
        fitted, raised = fit_heapdef(ounce, pack, baseline=baseline)
        self.assertEqual(raised, [('Small', 120, 130)])
        self.assertEqual(heap_sizes(fitted), dict(Small=130, TextureHeap=4587520, NvInitializeGraphics=0))

        # Missing target heap for a pack-raised key fails explicitly instead of silently dropping
        ounce_missing = heap(dict(TextureHeap=4587520, NvInitializeGraphics=0))
        with self.assertRaisesRegex(ValueError, 'target HeapDef is missing pack-raised heap.*Small'):
            fit_heapdef(ounce_missing, pack, baseline=baseline)

        # Missing baseline heap for a pack key fails explicitly
        baseline_missing = heap(dict(TextureHeap=506880, NvInitializeGraphics=16384))
        with self.assertRaisesRegex(ValueError, 'baseline HeapDef is missing pack heap.*Small'):
            fit_heapdef(ounce, pack, baseline=baseline_missing)

        # prepare() on tk2 with an NX pack fails if RomFS lacks the NX baseline HeapDef
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app, pack_dir, output = root / 'NS2.app', root / 'pack', root / 'installed'
            name = 'TexToGo/Test.txtg'
            restbl = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', zlib.crc32(name.encode()), 200)
            romfs = app / 'Contents/Resources/totk/extracted/tk2/romfs'
            fake_romfs(romfs, {HEAPDEF_OUNCE: zstd.compress(ounce), RESTBL_TK2: zstd.compress(restbl), name: b'orig'})
            for rel, raw in {HEAPDEF: zstd.compress(pack), name: b'bigger texture'}.items():
                target = pack_dir / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(raw)
            with self.assertRaisesRegex(ValueError, 'missing baseline'):
                prepare(pack_dir, app, 'tk2', output)

    def test_duplicate_zip_entries_are_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app = root / 'NS2.app'
            stock = heap(dict(TextureHeap=100, Graphics=200, DynamicTextureAllocatorMem=110))
            name = 'TexToGo/Test.txtg'
            restbl = b'RESTBL' + struct.pack('<IIII', 1, 160, 1, 0) + struct.pack('<II', zlib.crc32(name.encode()), 200)
            romfs = app / 'Contents/Resources/totk/extracted/tk2/romfs'
            fake_romfs(romfs, {HEAPDEF_OUNCE: zstd.compress(stock), RESTBL_TK2: zstd.compress(restbl), name: b'orig'})
            for label, names in (('literal', ('Pack/TexToGo/Test.txtg', 'Pack/TexToGo/Test.txtg')),
                                 ('normalized', ('Pack/TexToGo/Test.txtg', './Pack/TexToGo/Test.txtg'))):
                with self.subTest(kind=label):
                    archive = root / f'dup-{label}.zip'
                    with zipfile.ZipFile(archive, 'w') as zf:
                        zf.writestr(f'Pack/{HEAPDEF_OUNCE}', zstd.compress(stock))
                        for entry in names:
                            zf.writestr(entry, b'texture')
                    with self.assertRaisesRegex(ValueError, 'duplicate entry'):
                        prepare(archive, app, 'tk2', root / f'out-{label}')


if __name__ == '__main__':
    unittest.main()
