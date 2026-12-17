"""ns2_carry_list.py: Tears of the Kingdom's Switch 1 shader list carried over to its Nintendo Switch 2 Edition, each
shader by where it sits in the game files, each bind state, vertex attribute and argument id as the NS2 Edition's runtime
names and places them."""
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

SCRIPTS = Path(__file__).resolve().parents[1] / 'games/totk/scripts'
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location('ns2_carry_list', SCRIPTS / 'ns2_carry_list.py')
carry = importlib.util.module_from_spec(spec)
spec.loader.exec_module(carry)
import shader_list as sl   # noqa: E402

DEF = sl.DEFAULT_SUFFIX
NAME = sl.NAME


TABLE = 0x40 + 0x150   # the header's start + 0x150, as in every package of 1.4.3, the NS2 Edition and Bananza


def bahs(sizes, total=None):
    """An agl package whose binary table, at its start + 0x150, holds entries of these sizes."""
    d = bytearray(0x400)
    d[:4] = b'BAHS'
    struct.pack_into('<3I', d, 20, 0x40, 0x40, 0x3c0)   # start, code pool size, code pool
    at = TABLE + 8
    for size in sizes:
        struct.pack_into('<I', d, at, size)
        at += size
    struct.pack_into('<II', d, TABLE, at - TABLE if total is None else total, len(sizes))
    return bytes(d)


def reflected_program(inputs):
    """A BNSH-like buffer with a program at 0x100 whose vertex reflection names these inputs."""
    b = bytearray(0x600)
    struct.pack_into('<Q', b, 0x100 + 8, 0x500)   # its vertex stage
    struct.pack_into('<Q', b, 0x100 + 0x78, 0x200)   # its reflection
    struct.pack_into('<Q', b, 0x200, 0x240)          # the vertex stage's
    struct.pack_into('<Q', b, 0x240, 0x300)          # input dictionary
    struct.pack_into('<Q', b, 0x240 + 0x38, 0x380)   # slot array
    b[0x300:0x304] = b'_DIC'
    struct.pack_into('<i', b, 0x304, len(inputs))
    at = 0x400
    for i, (name, slot) in enumerate(inputs.items()):
        struct.pack_into('<Q', b, 0x308 + (i + 1) * 16 + 8, at)
        struct.pack_into('<H', b, at, len(name))
        b[at + 2:at + 2 + len(name)] = name.encode()
        at += 2 + len(name) + 1
        struct.pack_into('<i', b, 0x380 + 4 * i, slot)
    return bytes(b)


def translation(folder, key, slots, kinds, args, fout=None):
    """A default translation: texture slots of these kinds; args {(kind, slot): argument id}."""
    tex = {str(s): '*' for s in slots}
    bindings = [{'msl_name': f'fp_t_tcb_{2 * (s + 4):X}', 'msl_type': f'{k}<float>', 'arg_id': args[('tex', s)],
                 'kind': 'tex', 'reg': s} for s, k in zip(slots, kinds)]
    bindings += [{'msl_name': f'fp_t_tcb_{2 * (s + 4):X}Smplr', 'msl_type': 'sampler', 'arg_id': a, 'kind': 'samp_tex',
                  'reg': s} for (kind, s), a in args.items() if kind == 'samp_tex']
    deps = {'tex': tex, 'img': {}, 'attr': {}, 'fout': fout or {}}
    (Path(folder) / f'{key}-{DEF}_b.json').write_text(json.dumps({'deps': deps, 'bindings': bindings}))


def state(attrs):
    """The bytes of a pipeline key after its two names, with these vertex attributes {location: word}."""
    s = bytearray(sl.SKEY_SIZE - 2 * NAME)
    for loc, word in attrs.items():
        struct.pack_into('<I', s, carry.ATTR - 2 * NAME + 4 * loc, word)
    return bytes(s)


def attrs_of(key):
    b = bytes.fromhex(key)
    return {i: w for i in range(16) if (w := struct.unpack_from('<I', b, carry.ATTR + 4 * i)[0])}


def pipeline(vs, fs, attrs):
    return sl.pipeline_key((vs.encode().ljust(NAME, b'\0') + fs.encode().ljust(NAME, b'\0') + state(attrs)).hex())


class Layouts(unittest.TestCase):
    def test_platform_tags_are_left_out_of_a_files_name(self):
        self.assertEqual(carry.neutral('Effect/static.Nin_NX_NVN.esetb.byml.zs'), 'Effect/static.@.esetb.byml.zs')
        self.assertEqual(carry.neutral('Effect/static.Nin_Ounce_NVN2.esetb.byml.zs'), 'Effect/static.@.esetb.byml.zs')

    def test_an_agl_packages_binary_table_is_walked_entry_by_entry(self):
        self.assertEqual(carry.bahs_entries(bahs([0x30, 0x28])), [TABLE + 0x18, TABLE + 0x48])

    def test_a_table_that_does_not_walk_to_its_size_is_refused(self):
        with self.assertRaises(ValueError):
            carry.bahs_entries(bahs([0x30, 0x28], total=0x50))

    def test_a_vertex_programs_inputs_are_read_by_name(self):
        b = reflected_program({'sysPosAttr': 3, 'sysTexCoordAttr': 1})
        self.assertEqual(carry.vertex_inputs(b, 0x100), {'sysPosAttr': 3, 'sysTexCoordAttr': 1})

    def test_a_program_without_a_reflection_names_none(self):
        self.assertIsNone(carry.vertex_inputs(bytes(0x600), 0x100))


def archive(files):
    """A little-endian SARC of these files, in the order given."""
    names, table, data = b'', b'', b''
    for name, body in files.items():
        at = len(data) + -len(data) % 0x100
        data = data.ljust(at, b'\0') + body
        table += struct.pack('<4I', 0, 0x1000000 | len(names) // 4, at, at + len(body))
        names += (name.encode() + b'\0').ljust(len(name) // 4 * 4 + 4, b'\0')
    head = b'SFAT' + struct.pack('<HHI', 12, len(files), 0x65) + table + b'SFNT' + struct.pack('<HH', 8, 0) + names
    start = 0x14 + len(head) + -(0x14 + len(head)) % 0x100
    return (b'SARC' + struct.pack('<HHIII', 0x14, 0xfeff, start + len(data), start, 0x100) + head).ljust(start, b'\0') + data


def yaz0(data):
    """data as a Yaz0 file of literal bytes."""
    items = b''.join(b'\xff' + data[i:i + 8] for i in range(0, len(data), 8))
    return b'Yaz0' + struct.pack('>I', len(data)) + bytes(8) + items


class Archives(unittest.TestCase):
    def test_archives_inside_compressed_archives_are_opened(self):
        # Breath of the Wild: Pack/TitleBG.pack holds Yaz0 archives, which hold the shader files
        inner = yaz0(archive({'Shader/a.bnsh': b'one', 'Shader/b.bnsh': b'two'}))
        pack = archive({'Model/x.sbfres': inner, 'plain.bin': b'three'})
        self.assertEqual(dict(carry.bodies('Pack/T.pack', pack, None)),
                         {'Pack/T.pack/Model/x.sbfres/Shader/a.bnsh': b'one', 'Pack/T.pack/Model/x.sbfres/Shader/b.bnsh': b'two',
                          'Pack/T.pack/plain.bin': b'three'})

    def test_a_plain_file_is_itself(self):
        self.assertEqual(list(carry.bodies('Effect/x.bin', b'BNSH....', None)), [('Effect/x.bin', b'BNSH....')])

    def test_each_games_lists_are_in_the_repository(self):
        repo = SCRIPTS.parents[2]
        for name, game in carry.GAMES.items():
            with self.subTest(name):
                self.assertEqual(name, game.key)
                self.assertTrue((repo / game.switch1_list).is_file())
                self.assertEqual(carry.corpus.list_key_rule(repo / game.ns2_list), carry.corpus.KEY_RULE)


BNSH_AT = 0x3000


def material_file(options, programs, others=(), order=None):
    """A material shader file (FSHA 3.1): a shading model of these options [(name, choices, default index)], one key word
    each, and programs [[choice index of each option]], its BNSH file at BNSH_AT; then models without options, of one
    program each, at these BNSH offsets. order: the BNSH program of each program (default: as they come)."""
    d = bytearray(0x4000)
    d[:4] = b'FSHA'
    struct.pack_into('<I', d, 8, 0x30001)
    struct.pack_into('<Q', d, 0x48, 0x78)
    struct.pack_into('<H', d, 0x70, 1 + len(others))
    for m, bnsh in enumerate((BNSH_AT, *others)):
        struct.pack_into('<Q', d, 0x78 + m * carry.FSHA_MODEL + 0x80, bnsh)
        struct.pack_into('<I', d, 0x78 + m * carry.FSHA_MODEL + 0xac, 1)
        bound = (order or list(range(len(programs)))) if m == 0 else [0]   # the model's programs, each to its BNSH one
        struct.pack_into('<Q', d, 0x78 + m * carry.FSHA_MODEL + 0x60, 0x800 + 0x200 * m)
        struct.pack_into('<IQ', d, bnsh + 0x7c, len(bound), 0xc0)
        for i, program in enumerate(bound):
            struct.pack_into('<Q', d, 0x800 + 0x200 * m + i * carry.FSHA_PROGRAM + 0x10, bnsh + 0xc0 + 64 * program)
    table, keys, at = 0x400, 0x1000, 0x2000

    def text(value):
        nonlocal at
        start, at = at, at + 2 + len(value) + 1 + (len(value) + 1) % 2
        struct.pack_into('<H', d, start, len(value))
        d[start + 2:start + 2 + len(value)] = value.encode()
        return start
    for i, (name, choices, default) in enumerate(options):
        names = [text(c) for c in choices]
        choices_at, at = at, at + 8 + 16 * (len(choices) + 1)
        d[choices_at:choices_at + 4] = b'_DIC'
        struct.pack_into('<i', d, choices_at + 4, len(choices))
        for c, name_at in enumerate(names):
            struct.pack_into('<Q', d, choices_at + 8 + 16 * (c + 1) + 8, name_at)
        struct.pack_into('<3Q4BBBBBI', d, table + i * carry.FSHA_OPTION, text(name), choices_at, 0, len(choices), default,
                         0, 0, 2, 0, i, 4, 0xf0)
    struct.pack_into('<3Q', d, 0x80, table, 0, table + len(options) * carry.FSHA_OPTION)
    struct.pack_into('<Q', d, 0xe0, keys)
    struct.pack_into('<HHI', d, 0x120, len(options), 0, len(programs))
    for i, program in enumerate(programs):
        struct.pack_into(f'<{len(options)}I', d, keys + i * 4 * len(options), *(v << 4 for v in program))
    return bytes(d)


class MaterialPrograms(unittest.TestCase):
    """Breath of the Wild's uking_mat: the NS2 Edition's has one option more, so its programs sit at other indices."""
    WEIGHT, ALPHA, SOFTEN = ('weight', ['-1', '0', '1'], 0), ('alpha', ['0', '1'], 0), ('soften', ['0', '1', '2'], 0)

    def test_a_program_is_found_by_its_options_not_its_index(self):
        s1 = carry.shader_options(material_file([self.WEIGHT, self.ALPHA], [[0, 0], [1, 0], [1, 1]]))[BNSH_AT]
        ns2 = carry.shader_options(material_file([self.SOFTEN, self.WEIGHT, self.ALPHA],
                                                 [[0, 0, 0], [1, 0, 0], [0, 1, 0], [2, 1, 1], [0, 1, 1]]))[BNSH_AT]
        self.assertEqual(s1, ['', 'weight=0', 'alpha=1,weight=0'])
        self.assertEqual([ns2.index(name) for name in s1], [0, 2, 4])
        self.assertEqual(ns2[3], 'alpha=1,soften=2,weight=0')   # a program the Switch 1 game has none of

    def test_a_program_is_the_bnsh_program_its_record_points_at(self):
        """uking_mat's first option key is its BNSH program 11,628: the two orders are not one (2026-12-17)."""
        names = carry.shader_options(material_file([self.WEIGHT], [[0], [1], [2]], order=[2, 0, 1]))[BNSH_AT]
        self.assertEqual(names, ['weight=0', 'weight=1', ''])

    def test_options_of_another_program_stop_the_carry(self):
        """Skinning is in a program's options and in its inputs: they must agree (2026-12-17, they did not in 750 of 1,750)."""
        carry.check_skinning('alpha=1,gsys_weight=4', {'aPosition': 0, 'aBlendIndex0': 6})
        carry.check_skinning('gsys_weight=0', {'aPosition': 0})
        carry.check_skinning('', {'aPosition': 0, 'aBlendIndex0': 6})   # -1, the default: the game's own choice
        for program, read in (('gsys_weight=4', {'aPosition': 0}), ('gsys_weight=0', {'aBlendIndex0': 6})):
            with self.subTest(program), self.assertRaisesRegex(ValueError, "another program's"):
                carry.check_skinning(program, read)

    def test_a_program_outside_the_bnsh_file_is_refused(self):
        for order in ([0, 2], [1, 1]):
            with self.subTest(order), self.assertRaisesRegex(ValueError, 'outside its BNSH file'):
                carry.shader_options(material_file([self.WEIGHT], [[0], [1]], order=order))

    def test_each_shading_model_names_its_own_bnsh_files_programs(self):
        names = carry.shader_options(material_file([self.WEIGHT], [[0], [2]], others=(0x3800, 0x3c00)))
        self.assertEqual(names, {BNSH_AT: ['', 'weight=1'], 0x3800: [''], 0x3c00: ['']})

    def test_other_files_keep_their_index(self):
        self.assertIsNone(carry.shader_options(b'BNSH' + bytes(0x100)))
        other = bytearray(material_file([self.WEIGHT], [[0]]))
        struct.pack_into('<I', other, 8, 0x80000)   # another version of the format (Tears of the Kingdom's)
        self.assertIsNone(carry.shader_options(bytes(other)))

    def test_two_programs_of_the_same_options_are_refused(self):
        with self.assertRaisesRegex(ValueError, 'two programs of the same options'):
            carry.shader_options(material_file([self.WEIGHT], [[1], [1]]))

    def test_a_key_table_of_another_length_is_refused(self):
        b = bytearray(0x200)
        struct.pack_into('<IQ', b, 0x7c, 2, 0x100)
        with self.assertRaisesRegex(ValueError, '2 programs, option keys for 1'):
            carry.program_positions(bytes(b), 'f', None, {}, {}, ['only'])


class BindStates(unittest.TestCase):
    S1 = carry.Translation([0, 2, 6], ['texture2d', 'texturecube', 'texture2d_array'], {}, {})
    NS2 = carry.Translation([0, 1, 5], ['texture2d', 'texturecube', 'texture2d_array'],
                            {'tex': {'0': '*', '1': '*', '5': '*'}, 'img': {}, 'attr': {}, 'fout': {'0': 'float'}}, {})

    def test_a_depth_slot_is_carried_by_its_rank(self):
        deps = carry.carry_bind_state({'tex': {'0': '2d', '2': 'cube', '6': '2darray_depth'}}, self.S1, self.NS2)
        self.assertEqual(deps, sl.canonical({'tex': {'0': '*', '1': '*', '5': '*_depth'}, 'img': {}, 'attr': {},
                                             'fout': {'0': 'float'}}))

    def test_a_shadow_map_variant_names_only_its_depth_slots(self):
        # the Switch 1 seed names such a variant after its depth slots only (prepare_shader_seed.builtin_variants)
        deps = carry.carry_bind_state({'tex': {'6': '2d_depth'}}, self.S1, self.NS2)
        self.assertEqual(json.loads(deps)['tex'], {'0': '*', '1': '*', '5': '*_depth'})

    def test_no_depth_texture_is_the_default_variant(self):
        # the NS2 runtime takes a texture's kind from the sampling instruction: a cube or 3D one is no other variant there
        self.assertIsNone(carry.carry_bind_state({'tex': {'0': '2d', '2': 'cube'}, 'attr': {'0': 'float'}}, self.S1, self.NS2))

    def test_other_texture_counts_or_kinds_are_not_carried(self):
        other = carry.Translation([0, 1, 5, 7], ['texture2d'] * 4, self.NS2.deps, {})
        with self.assertRaisesRegex(carry.Uncarried, 'slot counts differ'):
            carry.carry_bind_state({'tex': {'6': '2d_depth'}}, self.S1, other)
        other = carry.Translation([0, 1, 5], ['texture2d'] * 3, self.NS2.deps, {})
        with self.assertRaisesRegex(carry.Uncarried, 'kinds differ'):
            carry.carry_bind_state({'tex': {'6': '2d_depth'}}, self.S1, other)

    def test_storage_images_are_not_carried(self):
        with self.assertRaises(carry.Uncarried):
            carry.carry_bind_state({'tex': {'6': '2d_depth'}, 'img': {'0': {'type': 'r32ui', 'fmt': '1'}}}, self.S1, self.NS2)


class Attributes(unittest.TestCase):
    def test_attributes_move_to_their_inputs_locations(self):
        moved = carry.move_attributes(state({0: 0x29, 3: 0x25}), {0: 8, 3: 12}, {0, 3})
        self.assertEqual(moved, state({8: 0x29, 12: 0x25}))

    def test_an_attribute_the_shader_does_not_read_stays(self):
        self.assertEqual(carry.move_attributes(state({0: 0x29, 5: 0x2e}), {0: 8}, {0}), state({8: 0x29, 5: 0x2e}))

    def test_an_input_the_ns2_program_lacks_is_not_carried(self):
        with self.assertRaises(carry.Uncarried):
            carry.move_attributes(state({0: 0x29, 3: 0x25}), {0: 8}, {0, 3})

    def test_two_attributes_on_one_location_are_not_carried(self):
        with self.assertRaises(carry.Uncarried):
            carry.move_attributes(state({0: 0x29, 5: 0x2e}), {0: 5}, {0})


class Rows(unittest.TestCase):
    VS1, FS1, VS2, FS2 = 'a' * 64, 'b' * 64, 'c' * 64, 'd' * 64
    DEPTH = '0123456789ab'   # a Switch 1 bind state with its slot 6 bound to a depth texture

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        (root / 's1').mkdir()
        (root / 'ns2').mkdir()
        translation(root / 's1', self.FS1, [0, 6], ['texture2d', 'texture2d'],
                    {('tex', 0): 1, ('samp_tex', 0): 2, ('tex', 6): 3, ('samp_tex', 6): 4}, {'0': 'float'})
        translation(root / 'ns2', self.FS2, [0, 4], ['texture2d', 'texture2d'],
                    {('tex', 0): 5, ('samp_tex', 0): 6, ('tex', 4): 7, ('samp_tex', 4): 8}, {'0': 'float'})
        s1 = carry.Side({'f|0|0|0': self.VS1, 'f|0|0|4': self.FS1}, {'f|0|0|0': {'aPos': 0, 'aUv': 1}})
        ns2 = carry.Side({'f|0|0|0': self.VS2, 'f|0|0|4': self.FS2}, {'f|0|0|0': {'aPos': 2, 'aUv': 0, 'aNrm': 1}})
        answers = {self.DEPTH: '{"attr":{},"fout":{"0":"float"},"img":{},"tex":{"0":"2d","6":"2d_depth"}}'}
        self.carrier = carry.Carrier(s1, ns2, carry.Seed(root / 's1'), carry.Seed(root / 'ns2'), answers)
        self.ns2_deps = sl.canonical({'tex': {'0': '*', '4': '*_depth'}, 'img': {}, 'attr': {}, 'fout': {'0': 'float'}})
        self.fs2 = f'{self.FS2}-{sl.answers_suffix(sl.listed_answers(self.ns2_deps))}_b'
        self.key1 = pipeline(f'{self.VS1}-{DEF}_b', f'{self.FS1}-{self.DEPTH}_b', {0: 0x29, 1: 0x100d})
        self.key2 = pipeline(f'{self.VS2}-{DEF}_b', self.fs2, {2: 0x29, 0: 0x100d})

    def tearDown(self):
        self.tmp.cleanup()

    def test_a_render_pipeline_is_named_and_laid_out_as_the_ns2_runtime_does(self):
        rows = self.carrier.rows({('R', self.key1): 'm'})
        self.assertEqual(rows, {('R', self.key2): 'm'})
        self.assertEqual(attrs_of(self.key2), {0: 0x100d, 2: 0x29})
        self.assertEqual(self.carrier.v_rows, {(self.FS2, self.ns2_deps)})

    def test_tile_reads_and_border_colours_take_the_ns2_argument_ids(self):
        rows = self.carrier.rows({('T', self.key1, '3:1;'): 't',
                                  ('B', self.key1, '-', '4:7:0x1p-1,0x1p-1,0x1p-1,0x1p-1;'): 'm'})
        self.assertEqual(rows, {('T', self.key2, '7:1;'): 't', ('B', self.key2, '-', '8:7:0x1p-1,0x1p-1,0x1p-1,0x1p-1;'): 'm'})

    def test_an_argument_id_without_a_counterpart_leaves_the_row_out(self):
        self.assertEqual(self.carrier.rows({('T', self.key1, '9:1;'): 't'}), {})

    def test_compute_and_shader_rows_name_the_ns2_shader(self):
        rows = self.carrier.rows({('C', f'{self.FS1}-{DEF}_b'): 'm', ('S', f'{self.FS1}-{self.DEPTH}_b', '1'): 't'})
        self.assertEqual(rows, {('C', f'{self.FS2}-{DEF}_b'): 'm', ('S', self.fs2, '1'): 't'})

    def test_a_shader_with_no_ns2_counterpart_leaves_the_row_out(self):
        key = pipeline(f'{"e" * 64}-{DEF}_b', f'{self.FS1}-{DEF}_b', {})
        self.assertEqual(self.carrier.rows({('R', key): 'm'}), {})

    def test_a_programs_shaders_go_to_the_ns2_program_at_its_position(self):
        # the Switch 1 fragment shader FS1 is also in program h, whose NS2 counterpart is another binary (FS4): the row of
        # program f's pair is carried to NS2 program f only (2026-12-10: 25,195 of 60,926 rows first carried were pairs of
        # BNSH shaders no NS2 program binds together; the game binds a BNSH program whole)
        vs3, vs4, fs4 = 'e' * 64, '1' * 64, '2' * 64
        c = self.programs({'f|0|0|0': self.VS1, 'f|0|0|4': self.FS1, 'h|0|0|0': vs3, 'h|0|0|4': self.FS1},
                          {'f|0|0|0': self.VS2, 'f|0|0|4': self.FS2, 'h|0|0|0': vs4, 'h|0|0|4': fs4})
        row = ('R', pipeline(f'{self.VS1}-{DEF}_b', f'{self.FS1}-{DEF}_b', {0: 0x29}))
        self.assertEqual(c.rows({row: 'm'}), {('R', pipeline(f'{self.VS2}-{DEF}_b', f'{self.FS2}-{DEF}_b', {0: 0x29})): 'm'})

    def test_shaders_no_program_binds_together_pair_by_their_counterparts(self):
        # agl's BAHS entries: one stage each, made into programs at run time
        c = self.programs({'x|bahs|0|0': self.VS1, 'x|bahs|1|0': self.FS1}, {'x|bahs|0|0': self.VS2, 'x|bahs|1|0': self.FS2})
        row = ('R', pipeline(f'{self.VS1}-{DEF}_b', f'{self.FS1}-{DEF}_b', {0: 0x29}))
        self.assertEqual(c.rows({row: 'm'}), {('R', pipeline(f'{self.VS2}-{DEF}_b', f'{self.FS2}-{DEF}_b', {0: 0x29})): 'm'})

    def programs(self, s1, ns2):
        """A carrier for these positions, every vertex shader reading one input at location 0 in both games."""
        inputs = {p: {'aPos': 0} for p, k in s1.items() if p.endswith('|0') and k != self.FS1}
        root = Path(self.tmp.name)
        return carry.Carrier(carry.Side(s1, inputs), carry.Side(ns2, dict(inputs)), carry.Seed(root / 's1'),
                             carry.Seed(root / 'ns2'), {})

    def test_the_written_list_keeps_its_key_rule_and_the_bind_states_it_names(self):
        import ns2_shader_corpus as corpus
        path = Path(self.tmp.name) / 'games/totk2/assets/shader_list.tsv'
        path.parent.mkdir(parents=True)
        path.write_text('# a header\n' + f'{corpus.KEY_RULE_HEADER}{corpus.KEY_RULE}\n')
        rows = self.carrier.rows({('R', self.key1): 'm'})
        carry.write_list(path, rows, self.carrier.v_rows)
        self.assertEqual(corpus.list_key_rule(path), corpus.KEY_RULE)
        lst = sl.ShaderList.load(path)
        self.assertEqual(lst.warm, {('R', self.key2): 'm'})
        self.assertTrue(all(lst.knows(row) for row in lst.warm))
        self.assertTrue(path.read_text().startswith('# a header\n'))


if __name__ == '__main__':
    unittest.main()
