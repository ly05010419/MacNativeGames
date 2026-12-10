"""tools/prepare_shader_seed.py: shaders found in game containers (BNSH files, agl's shader packages) keyed as the
runtime keys them, and translation requests and variant names the runtime would make (totk_shader_rt.m totk_rt_variant);
the shared list's rows translated as Tears of the Kingdom's seed translates them, each translation kept by its variant
name (2026-12-10, user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"). Synthetic data and a stand-in
translator only."""
import hashlib
import inspect
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest import mock

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
sys.path.insert(0, str(GAME / "tools"))
import prepare_shader_seed as seed  # noqa: E402


def control(stage, c1=0x40, length=0x80, key_size=0):
    c = bytearray(0x88c)   # some archives carry 0x88c bytes; the key hashes 0x880 of them
    struct.pack_into("<I", c, 0x20, key_size)
    struct.pack_into("<II", c, 0x700, c1, length)
    struct.pack_into("<I", c, 0x714, seed.STAGES[stage])
    struct.pack_into("<III", c, 0x748, 8, 4, 1)
    c[0x100] = 0x5a   # something to tell programs apart
    return bytes(c)


def bnsh(programs):
    """A BNSH file with one program per (stage, control, code): header, variation table, programs, stage records, data."""
    out = bytearray(0x200)
    out[0:8] = seed.BNSH; out[12:14] = b"\xff\xfe"; out[96:100] = b"grsc"
    variations = len(out); out += bytes(64 * len(programs))
    struct.pack_into("<IQ", out, 124, len(programs), variations)
    for i, (stage, ctl, code) in enumerate(programs):
        program = len(out); out += bytes(56)
        struct.pack_into("<Q", out, variations + i * 64 + 16, program)
        record = len(out); out += bytes(32)
        struct.pack_into("<Q", out, program + {"vs": 8, "ps": 40, "cs": 48}[stage], record)
        ctl_at = len(out); out += ctl
        code_at = len(out); out += code
        struct.pack_into("<QQII", out, record + 8, ctl_at, code_at, len(code), len(ctl))
    struct.pack_into("<I", out, 28, len(out))
    return bytes(out)


class ShaderSeedTests(unittest.TestCase):
    def test_keys_are_the_runtimes(self):
        vs, ps = control("vs"), control("ps", key_size=0x848)
        code = bytes(range(256)) * 2
        data = b"junk" * 9 + bnsh([("vs", vs, code), ("ps", ps, code)]) + b"tail"
        found = {}
        seed.scan(data, found, "Shader")
        self.assertEqual(found[hashlib.sha256(vs[:0x880] + code[:0x80]).hexdigest()][0], "vs")
        self.assertEqual(found[hashlib.sha256(ps[:0x848] + code[:0x80]).hexdigest()][0], "ps")   # the section's own size
        self.assertEqual(len(found), 2)

    def test_a_wrong_stage_is_not_a_shader(self):
        found = {}
        seed.scan(bnsh([("ps", control("vs"), bytes(256))]), found, "Shader")
        self.assertEqual(found, {})

    def test_variant_names_and_requests_follow_the_runtime(self):
        key = "ab" * 32
        default = json.dumps(dict(attr={}, fout={}, img={}, tex={}), separators=(",", ":"))
        vertex = json.dumps(dict(attr={}, depth_minus_w=True, fout={}, img={}, tex={}), separators=(",", ":"))
        self.assertEqual(seed.variant_name(key, "ps"), key + "-" + hashlib.sha256(default.encode()).hexdigest()[:12])
        self.assertEqual(seed.variant_name(key, "vs"), key + "-" + hashlib.sha256(vertex.encode()).hexdigest()[:12])
        self.assertRegex(seed.variant_name(key, "cs") + "_b.metal", seed.SEED_FILE)
        code = bytes(range(256))
        with tempfile.TemporaryDirectory() as tmp:
            rq = seed.request("v", "vs", control("vs"), code, Path(tmp) / "v.code")
            self.assertEqual(Path(rq["code"]).read_bytes(), code[0x30:0x80])   # graphics code without the NVN header
            self.assertEqual(rq["c1"], code[0x40:0x80].hex())
            self.assertIs(rq["depth_minus_w"], True)
            self.assertNotIn("local", rq)
            rq = seed.request("c", "cs", control("cs"), code, Path(tmp) / "c.code")
            self.assertEqual(Path(rq["code"]).read_bytes(), code[:0x80])   # compute keeps it
            self.assertEqual(rq["local"], [8, 4, 1])
            self.assertIs(rq["depth_minus_w"], False)

    def test_shadow_map_variant(self):
        answers = seed.depth_answers([16, 4])
        self.assertEqual(answers["tex"], {"16": "2d_depth", "4": "2d_depth"})
        self.assertEqual(seed.ANSWERS["tex"], {})   # the default is left alone
        named = json.dumps(dict(attr={}, fout={}, img={}, tex={"16": "2d_depth", "4": "2d_depth"}), sort_keys=True, separators=(",", ":"))
        self.assertEqual(seed.variant_name("cd" * 32, "ps", answers), "cd" * 32 + "-" + hashlib.sha256(named.encode()).hexdigest()[:12])
        with tempfile.TemporaryDirectory() as tmp:
            rq = seed.request("v", "ps", control("ps"), bytes(256), Path(tmp) / "v.code", answers)
            self.assertEqual(rq["tex"], {"16": "2d_depth", "4": "2d_depth"})

    def test_chain_is_the_runtimes(self):
        self.assertIn(f'"{seed.CHAIN}"', (GAME / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text())


def bahs(programs):
    """An agl shader package (.sharcb): the header (+20: start, pool size, pool), one 16-byte record per program <u64 code
    offset in the pool, u32 control size, i32 control offset from the record>, the controls, the code pool. programs:
    (control, code); control None reuses the previous record's control."""
    start = 0x20
    out = bytearray(start)
    out[0:4] = seed.BAHS
    records = len(out); out += bytes(16 * len(programs))
    placed, last = [], None
    for ctl, _ in programs:
        if ctl is not None:
            last = len(out); out += ctl[:0x880]
        placed.append(last)
    out += bytes(-len(out) % 16)
    pool, code_offs = len(out), []
    for _, code in programs:
        code_offs.append(len(out) - pool); out += code + bytes(-len(code) % 16)
    for i, (at, code_off) in enumerate(zip(placed, code_offs)):
        record = records + 16 * i
        struct.pack_into("<QIi", out, record, code_off, 0x880, at - record)
    struct.pack_into("<3I", out, 20, start, len(out) - pool, pool)
    return bytes(out)


class AglPackageTests(unittest.TestCase):
    """agl's shader packages hold the engine's own shaders (title screen, post effects, lighting); a seed that read BNSH
    files only lacked all 56 shaders a new player's first two minutes translated in play (2026-12-10)."""

    def test_records_are_keyed_as_the_runtime_keys_them(self):
        a, b = control("ps"), control("vs", c1=0x30, length=0x60)
        x, y, z = bytes(range(256)), bytes(range(255, -1, -1)), bytes(range(0, 256, 2)) * 2
        found = {}
        seed.scan(bahs([(a, x), (None, y), (b, z)]), found, "System")   # the second record reuses the first's control
        self.assertEqual(set(found), {hashlib.sha256(a[:0x880] + x[:0x80]).hexdigest(),
                                      hashlib.sha256(a[:0x880] + y[:0x80]).hexdigest(),
                                      hashlib.sha256(b[:0x880] + z[:0x60]).hexdigest()})
        self.assertEqual(sorted(v[0] for v in found.values()), ["ps", "ps", "vs"])
        self.assertEqual({v[3] for v in found.values()}, {"System"})

    def test_a_package_keeps_its_bnsh_files(self):
        found = {}
        ctl, code = control("vs"), bytes(range(256))
        seed.scan(bahs([(control("ps"), bytes(256))]) + bnsh([("vs", ctl, code)]), found, "System")
        self.assertIn(hashlib.sha256(ctl[:0x880] + code[:0x80]).hexdigest(), found)
        self.assertEqual(len(found), 2)

    def test_a_record_outside_the_package_is_not_a_shader(self):
        data = bytearray(bahs([(control("ps"), bytes(256))]))
        struct.pack_into("<i", data, 0x20 + 12, -0x10000)   # its control before the package's start
        found = {}
        seed.scan(bytes(data), found, "System")
        self.assertEqual(found, {})


def list_file(folder, rows):
    path = Path(folder) / "shader_list.tsv"
    path.write_text("# test list\n" + "".join(f"V\t{key}\t{json.dumps(deps, sort_keys=True, separators=(',', ':'))}\n"
                                             for key, deps in rows))
    return path


class ListRowTests(unittest.TestCase):
    """The shared list's rows as the seed translates them: named as every build names a list row, served as the runtime
    picks a variant."""

    def test_names_are_the_list_tools(self):
        cases = [{"tex": {"4": "2d_depth"}}, {"attr": {}, "fout": {"0": "float"}, "img": {}, "tex": {"0": "*", "4": "*_depth"}},
                 {"attr": {"1": "int"}}, {}, {"img": {"2": "r32ui"}, "tex": {"3": "cube"}}]
        script = ("import json, sys; sys.path.insert(0, sys.argv[1]); import shader_list as s; "
                  "print(json.dumps([s.answers_suffix(s.listed_answers(d)) for d in json.load(sys.stdin)]))")
        done = subprocess.run([sys.executable, "-I", "-B", "-c", script, str(REPO / "games/totk/scripts")], check=True,
                              capture_output=True, text=True,
                              input=json.dumps([json.dumps(d, sort_keys=True, separators=(",", ":")) for d in cases]))
        key = "ab" * 32
        self.assertEqual([seed.listed_name(key, seed.answers_for(d)) for d in cases],
                         [key + "-" + suffix for suffix in json.loads(done.stdout)])
        self.assertTrue(seed.listed_name(key, seed.answers_for(cases[1])).endswith("-2115dde98c60"))   # a 3.0.3 list row
        self.assertEqual(seed.answers_for({"tex": {"0": "*", "4": "*_depth"}})["tex"], {"0": "2d", "4": "2d_depth"})

    def test_deps_match_is_the_runtimes(self):
        plain, depth = dict(seed.ANSWERS), dict(seed.ANSWERS, tex={"4": "2d_depth"})
        cases = [({}, plain, True),
                 ({"tex": {"4": "*"}}, plain, True), ({"tex": {"4": "*"}}, depth, False),
                 ({"tex": {"4": "*_depth"}}, depth, True), ({"tex": {"4": "*_depth"}}, plain, False),
                 ({"tex": {"4": "2d"}}, plain, True), ({"tex": {"4": "2d_depth"}}, plain, False),
                 ({"attr": {"0": "int"}}, plain, True),   # an unanswered vertex input is not compared
                 ({"attr": {"0": "int"}}, dict(seed.ANSWERS, attr={"0": "float"}), False),
                 ({"fout": {"0": "float"}}, plain, True), ({"fout": {"0": "int"}}, plain, False),
                 ({"img": {"1": "r32ui"}}, plain, False), ({"img": {"1": "r32ui"}}, dict(seed.ANSWERS, img={"1": "r32ui"}), True)]
        for deps, answers, served in cases:
            self.assertIs(seed.deps_match(deps, answers), served, (deps, answers))
        rt = (GAME / "third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m").read_text()
        self.assertIn('NSDictionary *defaults = @{@"tex": @"2d", @"img": @{}, @"attr": @"float", @"fout": @"float"};', rt)
        self.assertIn('if (!h && [kind isEqualToString:@"attr"]) continue;', rt)

    def test_read_list(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "list.tsv"
            path.write_text("\n".join(["# comment", "V\t" + "a" * 64 + '\t{"tex":{"4":"2d_depth"}}',
                                       "V\t" + "a" * 64 + '\t{"tex": {"4": "2d_depth"}}',   # the same row
                                       "V\t" + "b" * 64 + "\t{not json", "V\t" + "c" * 64 + '\t{"weird":{}}',
                                       "V\tnothex\t{}", "R\t" + "d" * 64, "V\t" + "d" * 64 + '\t{"tex":"2d"}',
                                       "V\t" + "e" * 64 + "\t{}"]) + "\n")
            self.assertEqual(seed.read_list(path), [("a" * 64, {"tex": {"4": "2d_depth"}}), ("e" * 64, {})])
            self.assertEqual(seed.read_list(Path(tmp) / "none.tsv"), [])


FAKE_TRANSLATOR = r'''
import json, os, sys
args = sys.argv[1:]
out, chain = args[args.index("--out") + 1], args[args.index("--chain") + 1]
for line in sys.stdin:
    rq = json.loads(line)
    with open(os.environ["FAKE_XLATE_LOG"], "a") as log:
        log.write(rq["variant"] + "\n")
    code = open(rq["code"], "rb").read()
    if code.startswith(b"FAIL"):
        print(json.dumps(dict(ok=False, error="cannot")), flush=True)
        continue
    tex = rq.get("tex") or {}
    with open(os.path.join(out, rq["variant"] + "_b.metal"), "w") as f:
        f.write("// " + rq["variant"] + "\n")
    with open(os.path.join(out, rq["variant"] + "_b.json"), "w") as f:   # every shader reads texture slot 4
        json.dump(dict(chain=chain, stage=rq["stage"], deps=dict(tex={"4": tex.get("4", "*")}),
                       compare_slots=[4] if code.startswith(b"SHDW") and not tex else []), f)
    print(json.dumps(dict(ok=True)), flush=True)
'''


class SeedTranslationTests(unittest.TestCase):
    """prepare() with a stand-in translator: the list's rows translated once, each translation kept by its variant name
    (a grown list translates only its new rows), and the seed the file of 2026-11-22 made taken as it is."""
    K1, K2, K3, OTHER = "a1" * 32, "b2" * 32, "c3" * 32, "f0" * 32

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name)
        self.log = self.tmp / "requests.log"
        script = self.tmp / "xlate.py"
        script.write_text(FAKE_TRANSLATOR)
        self.translator = self.tmp / "service" / "totk_xlate"
        self.translator.parent.mkdir()
        self.translator.write_text(f'#!/bin/sh\nexec "{sys.executable}" -I -B "{script}" "$@"\n')
        self.translator.chmod(0o755)
        os.environ["FAKE_XLATE_LOG"] = str(self.log)
        self.addCleanup(os.environ.pop, "FAKE_XLATE_LOG", None)
        code = lambda mark: bytes(0x30) + mark + bytes(0x80)   # graphics code: the 0x30-byte NVN header first
        self.shaders = {self.K1: ("ps", control("ps"), code(b"PLAN"), "Shader"),
                        self.K2: ("ps", control("ps"), code(b"SHDW"), "Shader"),   # a shadow-compare slot: a depth variant
                        self.K3: ("vs", control("vs"), code(b"PLAN"), "System")}
        self.output = self.tmp / "shader-seed"

    def prepare(self, rows):
        shader_list = list_file(self.tmp, rows) if rows is not None else self.tmp / "no-list.tsv"
        before = self.requests()
        out = io.StringIO()
        with mock.patch.object(seed, "inventory", return_value=(self.shaders, "romfs-sha")), redirect_stdout(out):
            seed.prepare(self.tmp / "prepared", self.translator, self.output, 2, "3.0.3", shader_list)
        return self.requests()[len(before):], out.getvalue()

    def requests(self):
        return self.log.read_text().split() if self.log.exists() else []

    def manifest(self):
        return json.loads((self.output / "seed-manifest.json").read_text())

    def test_list_rows_translated_once_then_only_new_ones(self):
        depth_row = {"tex": {"4": "2d_depth"}}
        rows = [(self.K1, depth_row), (self.K1, {"tex": {"4": "*"}}),   # the default variant serves the second
                (self.K2, {"tex": {"4": "*_depth"}}),   # its depth variant serves it
                (self.OTHER, depth_row)]   # another version's shader
        asked, log = self.prepare(rows)
        k1_listed = seed.listed_name(self.K1, seed.answers_for(depth_row))
        self.assertEqual(sorted(asked), sorted([seed.variant_name(self.K1, "ps"), seed.variant_name(self.K2, "ps"),
                                                seed.variant_name(self.K3, "vs"), k1_listed,
                                                seed.variant_name(self.K2, "ps", seed.depth_answers([4]))]))
        m = self.manifest()
        self.assertEqual((m["listed_rows"], m["listed_elsewhere"], m["listed_variants"], m["depth_variants"]), (4, 1, 1, 1))
        index = json.loads((self.output / f"{self.K1}.variants").read_text())
        self.assertEqual([r["variant"] for r in index], [seed.variant_name(self.K1, "ps"), k1_listed])   # the default first
        self.assertEqual(index[1]["deps"], {"tex": {"4": "2d_depth"}})
        self.assertIn(f"S\t{k1_listed}_b\t1", (self.output / "pso_manifest.tsv").read_text())
        self.assertTrue((self.output / f"{k1_listed}_b.metal").is_file())
        self.assertEqual(self.prepare(rows)[0], [])   # the same inputs: the published seed is kept
        grown = rows + [(self.K3, {"attr": {"0": "int"}, "tex": {"4": "2d_depth"}})]
        k3_listed = seed.listed_name(self.K3, seed.answers_for(grown[-1][1]))
        asked, log = self.prepare(grown)
        self.assertEqual(asked, [k3_listed])   # only the new row
        self.assertIn("5 of 6 translations from the cache", log)
        self.assertEqual(self.manifest()["listed_variants"], 2)
        asked, _ = self.prepare(rows[:1])   # a row left the list: its variant leaves the seed and the cache
        self.assertEqual(asked, [])
        self.assertFalse((self.output / f"{k3_listed}_b.metal").exists())
        self.assertFalse((self.tmp / "shader-seed.translations" / f"{k3_listed}_b.metal").exists())

    def test_the_seed_of_the_file_before_is_taken(self):
        self.shaders[self.OTHER] = ("ps", control("ps"), bytes(0x30) + b"FAIL" + bytes(0x80), "Shader")
        first, _ = self.prepare(None)
        self.assertEqual(len(first), 5)   # four shaders and one depth variant; OTHER fails
        manifest = self.manifest()   # as the file of 2026-11-22 made it: no translation cache
        manifest["tool_sha256"] = "24223ae5646f9ee31a30169bbdeb034b7bbdea3f93de9e1bd4ab9d49cb228832"
        (self.output / "seed-manifest.json").write_text(json.dumps(manifest))
        shutil.rmtree(self.tmp / "shader-seed.translations")
        changed = self.output / f"{seed.variant_name(self.K3, 'vs')}_b.metal"
        changed.unlink(); changed.write_text("// changed since the manifest\n")
        asked, log = self.prepare([(self.K1, {"tex": {"4": "2d_depth"}})])
        self.assertIn("took the published seed's 3 translations", log)
        self.assertEqual(sorted(asked), sorted([seed.variant_name(self.K3, "vs"),   # changed: translated again
                                                seed.listed_name(self.K1, seed.answers_for({"tex": {"4": "2d_depth"}}))]))
        self.assertEqual([f["variant"] for f in self.manifest()["skipped"]], [seed.variant_name(self.OTHER, "ps")])   # not retried

    def test_another_translator_translates_again(self):
        self.prepare(None)
        self.translator.write_text(self.translator.read_text() + "# another build\n")
        asked, log = self.prepare([(self.K1, {"tex": {"4": "*"}})])
        self.assertEqual(len(asked), 4)
        self.assertIn("emptied, it was made with another translator_code_sha256", log)

    def test_requests_are_the_ones_the_published_seeds_were_made_with(self):
        """request() decides every translation. Changing it empties the translation cache and stops the published seeds
        being taken: every player's next update translates all of the game's shaders again (9,842 in 3.0.3). That is a
        translator change for players: ask the user first (CLAUDE.md, 翻译器每次改变), then name the requests in ADOPTABLE
        only for seeds whose requests are this file's."""
        self.assertEqual(hashlib.sha256(inspect.getsource(seed.request).encode()).hexdigest(),
                         seed.ADOPTABLE["24223ae5646f9ee31a30169bbdeb034b7bbdea3f93de9e1bd4ab9d49cb228832"],
                         "request() changed: every player's seed is translated again; ask the user first")


if __name__ == "__main__":
    unittest.main()
