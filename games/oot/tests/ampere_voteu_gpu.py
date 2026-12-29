#!/usr/bin/env python3
"""VOTEU writes a uniform predicate, and leaves the ordinary predicate of the same number alone (issue #2718).

VOTEU (0x886) is VOTE on the uniform datapath: its result (bits 81..84) is UP0-UP6, not P0-P6. The translator wrote it to
P0. Ocarina of Time's eye shaders (material Mt_Eye_Inner, Link and Malon) keep "this pixel is under water" in P0 across
VOTEU.ANY UP0, P1 and read the vote through PLOP3 P1 = UP0 right after it: the sun's red was then scaled by a light probe
value and its green and blue were not, so the whites of the eyes were cyan.
The fixture does the same with the game's encodings: P0 and P1 from two flags, the vote of P1 into UP0, UP0 into P2. Bit 0 of the
result is P0 after the vote, bit 1 is P2. With --runtime and --modules the game binary's probe-gpu-f2ip runs the cases.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess

from ampere_scoreboard_gpu import inst, mov


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--service', type=Path, required=True)
    ap.add_argument('--runtime', type=Path, help='the game binary: runs the cases on the GPU')
    ap.add_argument('--modules', type=Path, help='the rewritten modules folder, with --runtime')
    ap.add_argument('--game-data', type=Path, help='TOTK_GAME_DATA for the game binary (the folder with runtime-tables.bin)')
    a = ap.parse_args()
    work = a.work.resolve()
    root = Path(__file__).resolve().parents[3]
    if work == root or root in work.parents:
        raise ValueError('generated fixtures must remain outside the checkout')
    work.mkdir(parents=True, exist_ok=True)
    service = subprocess.Popen([str(a.service), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(work), '--chain', 'oot-voteu-regression'],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    cases = []
    for p0 in (0, 1):
        for p1 in (0, 1):
            key = f'voteu-{p0}{p1}'
            code = inst(0xa02, 0, b=0x310 << 6, c=0xf00) + inst(0xa02, 1, b=0x314 << 6, c=0xf00)   # the output's address
            code += mov(25, p0) + mov(26, p1) + mov(14, 0)
            code += inst(0x812, 255, 25, b=1, c=0x0780c0ff)            # LOP3 P0 = (R25 & 1) != 0
            code += inst(0x812, 255, 26, b=1, c=0x0782c0ff)            # LOP3 P1 = (R26 & 1) != 0
            code += inst(0x886, 63, c=0x00800100)                      # VOTEU.ANY UP0, P1 (eye shader f14f0f88 at 0x1c40)
            code += inst(0x81c, c=0x03f4f008)                          # PLOP3 P2 = UP0 (the same shader at 0x1c50, there P1)
            code += inst(0x812, 14, 14, b=1, c=0x078efcff, pred=0)     # @P0 R14 |= 1
            code += inst(0x812, 14, 14, b=2, c=0x078efcff, pred=2)     # @P2 R14 |= 2
            code += inst(0x386, ra=0, b=14, c=0x900)
            code += inst(0x94d, c=0x03800000)
            path = work / (key + '.code')
            path.write_bytes(code)
            service.stdin.write(json.dumps(dict(variant=key, stage='cs', arch='sm86', code=str(path), c1='', local=[1, 1, 1], depth_minus_w=False)) + '\n')
            service.stdin.flush()
            reply = json.loads(service.stdout.readline())
            if not reply['ok']:
                raise RuntimeError(reply)
            cases.append(dict(source=str(work / (key + '_b.metal')), reflection=str(work / (key + '_b.json')), expected=p0 | p1 << 1, label=f'P0={p0} P1={p1}'))
    service.stdin.close()
    if service.wait():
        raise RuntimeError('shader service failed')
    manifest = work / 'cases.json'
    manifest.write_text(json.dumps(cases, indent=2) + '\n')
    print(manifest, len(cases), 'cases')
    if a.runtime and a.modules:
        env = dict(os.environ, OOT_F2IP_CASES=str(manifest), TOTK_SLOT_OWNER='claude', TOTK_SLOT_PURPOSE='oot-voteu-gpu-regression',
                   DM_PSO_MANIFEST='off', DM_PSO_USER='/dev/null', MTL_DEBUG_LAYER='1', **({'TOTK_GAME_DATA': str(a.game_data.resolve())} if a.game_data else {}))
        subprocess.run([str(a.runtime.resolve()), str(a.modules.resolve()), 'probe-gpu-f2ip'], cwd=work, env=env, check=True)


if __name__ == '__main__':
    main()
