"""Build the port's local shader seed using the same service as live draws."""
from concurrent.futures import ThreadPoolExecutor
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

from inputs import CROSS, EXPECTED, GAME, check, sha
import shader_inventory
from shader_inventory import STAGES, inventory
import vertex_compaction

sys.path.insert(0, str(GAME.parents[1]))
from tools.port_app import shader_data

LIST = GAME / 'assets/shader_list.tsv'
CHAIN = re.search(r'#define DMSH_CHAIN "([^"]+)"',
                  (GAME / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text())[1]
KEY = re.compile('[0-9a-f]{64}')
VARIANT = re.compile('[0-9a-f]{64}-[0-9a-f]{12}_b')


def compact(obj):
    return json.dumps(obj, sort_keys=True, separators=(',', ':'))


def answers_for(deps):
    """The answers of a V row, as in the project's shader_list.py."""
    answers = dict(tex={}, img={}, attr={}, fout={})
    check(isinstance(deps, dict) and deps.keys() <= answers.keys(), 'invalid bind state')
    # Accept only the bind-state vocabulary observed in this version. Extend
    # this table, with tests, before merging a new kind of contributed state.
    types = {'tex': ('*', '*_depth'), 'img': (), 'attr': ('float', 'uint'), 'fout': ('float', 'uint')}
    for kind, slots in deps.items():
        check(isinstance(slots, dict), 'invalid bind slots')
        for slot, value in slots.items():
            check(isinstance(slot, str) and re.fullmatch('0|[1-9][0-9]{0,2}', slot) and int(slot) < 256
                  and value in types[kind], 'invalid slot or bind type')
        answers[kind] = slots
    answers['tex'] = {n: {'*': '2d', '*_depth': '2d_depth'}.get(v, v) for n, v in answers['tex'].items()}
    return answers


def variant(key, answers):
    return key + '-' + hashlib.sha256(compact(answers).encode()).hexdigest()[:12]


def read_list(path=LIST):
    """V rows for the translator, R/C rows for the common Metal warm-up."""
    jobs = defaultdict(dict)
    warm = []
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line or line.startswith('#'):
            continue
        parts = line.split('\t')
        if len(parts) != 3:
            raise ValueError(f'invalid shader list row {number}')
        kind, name, value = parts
        if kind == 'V' and KEY.fullmatch(name):
            deps = json.loads(value)
            check(value == compact(deps), 'non-canonical shader dependencies')
            answers = answers_for(deps)
            jobs[name][variant(name, answers)] = answers
        elif kind in ('C', 'R') and value in ('t', 'm', 'tm'):
            warm.append((kind, name))
        else:
            raise ValueError(f'invalid shader list row {number}')
    available = {v + '_b' for group in jobs.values() for v in group}
    for kind, key in warm:
        if kind == 'R':
            # pso_skey in nvn_pso_skey.h. The two shader names are fixed
            # size fields. The three pointers of pso_key must be cleared.
            check(re.fullmatch('[0-9a-f]{1088}', key), 'invalid pipeline key')
            blob = bytes.fromhex(key)
            check(not any(blob[200:216] + blob[-8:]), 'pipeline key contains a pointer')
            names = [blob[i:i + 80].rstrip(b'\0').decode('ascii') for i in (0, 80)]
            check(names[0], 'missing vertex stage')
        else:
            names = [key]
        check(all(VARIANT.fullmatch(n) and n in available for n in names if n), 'unknown pipeline stage')
        check(kind != 'C' or key, 'empty compute pipeline')
    return jobs, warm


def request(name, shader, answers, path):
    stage, control, code = shader
    c1, length = struct.unpack_from('<II', control, 0x700)
    skip = 0 if stage == 'cs' else 0x30
    check(skip <= c1 <= length == len(code), 'invalid shader constants')
    path.write_bytes(code[skip:])
    job = dict(variant=name, stage=stage, code=str(path.resolve()), c1=code[c1:].hex(),
               depth_minus_w=False, **answers)
    if stage == 'cs':
        x, y, z, size = struct.unpack_from('<4I', control, 0x748)
        check(x and y and z and z <= 64 and x*y*z <= 1024, 'invalid compute group')
        job['local'] = [x, y, z]
        if 4096 < size <= 32768:
            job['shared'] = (size + 15) & ~15
    return job


def translate(batch, programs, root, tools, *, compaction=False):
    """One process per worker. All variants of a key stay on the same worker."""
    translator, cross = tools
    command = [translator, '--service', '--spirv-cross', cross, '--out', root, '--chain', CHAIN]
    rows = []
    env = dict(os.environ, TOTK_XLATE_SPIRV_CROSS='process') if compaction else None
    with subprocess.Popen(command, text=True, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        for key, group in batch:
            shader = programs[key]
            stage = shader[0]
            entries = []
            for name, answers in group.items():
                code = root / (name + '.code')
                job = request(name, shader, answers, code)
                proc.stdin.write(compact(job) + '\n')
                proc.stdin.flush()
                response = json.loads(proc.stdout.readline() or '{}')
                if not response.get('ok'):
                    reason = response.get('error', 'service stopped')
                    raise ValueError(f'translation failed for {name}: {reason}')
                code.unlink()
                stem = name + '_b'
                data = json.loads((root / (stem + '.json')).read_text())
                check(data['chain'] == CHAIN and data['route'] == 'B' and data['stage'] == stage
                      and data['key'] == stem, 'shader identity mismatch')
                if compaction:
                    # No attributes, textures or images. This entry must serve every live binding.
                    check(stage == 'vs' and data['deps'] == answers_for({}) and not data['drv_unfillable']
                          and not data['vertex_inputs'] and data['msl_entry_kind'] == 'vertex',
                          'unexpected vertex compaction bindings')
                check((root / (stem + '.metal')).stat().st_size > 64, 'empty Metal source')
                entries.append(dict(variant=name, deps=data['deps'], depth_minus_w=False))
                rows.append(('S', stem, str(STAGES[stage])))
            (root / (key + '.variants')).write_text(compact(entries))
        proc.stdin.close()
        check(proc.wait() == 0, 'shader service exited with an error')
    return rows


def prepare_compaction(jobs, programs, root, tools):
    """Run the three allocation passes through the translator's external SPIRV-Cross interface."""
    batch = []
    empty = answers_for({})
    for key in vertex_compaction.PASSES:
        check(key in jobs and programs[key][0] == 'vs', 'missing vertex compaction pass')
        group = jobs[key]
        check(group == {variant(key, empty): empty}, 'expected one unbound compaction variant')
        batch.append((key, group))
    translator, cross = tools
    # The native service supports an external SPIRV-Cross program. Keep this helper out of the app.
    with TemporaryDirectory(dir=root.parent) as tmp:
        helper = Path(tmp) / 'cross'
        args = [sys.executable, vertex_compaction.__file__, str(cross)]
        helper.write_text('#!/bin/sh\nexec ' + shlex.join(args) + ' "$@"\n')
        helper.chmod(0o700)
        return translate(batch, programs, root, (translator, helper), compaction=True)


def made_from():
    """What a seed is made from, written in its manifest: one made from the same is not made again (reusable)."""
    scripts = [Path(module) for module in (__file__, shader_inventory.__file__, vertex_compaction.__file__)]
    return dict(chain=CHAIN, shader_list_sha256=sha(LIST), romfs_sha256=EXPECTED['romfs_sha256'], spirv_cross=CROSS,
                translator_code_sha256=EXPECTED['translator_code_sha256'], scripts=[sha(path) for path in scripts])


def reusable(output):
    """Whether the last build's seed is whole and what would be made now."""
    try:
        return shader_data.check_seed(output, CHAIN).get('made_from') == made_from()
    except shader_data.SeedProblem:
        return False


def prepare(work, workers):
    build = work / 'build'
    output = build / 'shader-seed'
    if reusable(output):
        return print('   the startup shaders of the last build are verified', flush=True)
    jobs, pipelines = read_list()
    programs = inventory(work, set(jobs))
    check(jobs and workers > 0, 'no shaders or workers')
    workers = min(workers, len(jobs), 8)
    tools = (build / 'shader-service/totk_xlate', build / 'spirv-cross/spirv-cross')
    with TemporaryDirectory(dir=build) as tmp:
        root = Path(tmp)
        rows = prepare_compaction(jobs, programs, root, tools)
        ordinary = [(k, v) for k, v in jobs.items() if k not in vertex_compaction.PASSES]
        batches = [ordinary[i::workers] for i in range(workers)]
        with ThreadPoolExecutor(workers) as pool:
            tasks = [pool.submit(translate, batch, programs, root, tools) for batch in batches if batch]
            rows.extend(row for task in tasks for row in task.result())
        rows.sort()
        for file in root.iterdir():
            if file.suffix in ('.spv', '.code') or file.name.endswith('.res.json'):
                file.unlink()
        (root / 'pso_manifest.tsv').write_text(''.join('\t'.join(r) + '\n' for r in rows + pipelines))
        files = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(root.iterdir())}
        check(len(files) == len(jobs) + 2 * len(rows) + 1, 'unexpected shader artifacts')
        manifest = dict(schema=1, chain=CHAIN, shaders=len(jobs), variants=len(rows), files=files,
                        shader_list_sha256=sha(LIST), made_from=made_from())
        (root / 'seed-manifest.json').write_text(compact(manifest) + '\n')
        shutil.rmtree(output, ignore_errors=True)   # the last build's, only now that this one is whole
        root.rename(output)
    print(f'Prepared {len(rows)} variants and {len(pipelines)} pipeline descriptors locally.', flush=True)
