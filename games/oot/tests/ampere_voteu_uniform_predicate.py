#!/usr/bin/env python3
"""VOTEU writes its result to a uniform predicate (patch 0034).

VOTE (0x806) writes the result of the vote to a predicate, VOTEU (0x886) to a uniform predicate of the same number. The
translator wrote both to the ordinary predicate, which breaks two things: the ordinary predicate loses its value, and the
uniform one never gets the vote. In Ocarina of Time's eye shader f14f0f8863871723 the lost value says whether the point is
under water, so the light on the white of an eye was scaled per colour by unrelated registers: teal, green or purple.
The fixture makes P0 false, votes into UP0, then stores 0.75 over 0.25 twice: in the green output where P0 holds (never),
in the blue output where UP0 holds (where the vote passed). Synthetic instructions only; no game files.
"""
import argparse
import json
from pathlib import Path
import re
import struct
import subprocess

from ampere_depth_register import f32, header
from ampere_scoreboard_gpu import inst, mov


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--service', type=Path, required=True)
    a = ap.parse_args()
    work = a.work.resolve()
    root = Path(__file__).resolve().parents[3]
    if work == root or root in work.parents:
        raise ValueError('generated fixtures must remain outside the checkout')
    work.mkdir(parents=True, exist_ok=True)
    low, high = f32(.25), f32(.75)
    code = header(0xf, 0) + struct.pack('<IIII', 0, 0, 0, 0) * 3
    code += mov(0, low) + mov(1, low) + mov(3, low) + mov(25, 0)
    code += inst(0x812, 255, 25, b=1, c=0x0780c0ff)           # LOP3 P0 = (R25 & 1) != 0: false
    code += inst(0x882, 4, b=low, c=0x0f000000)               # UMOV UR4 = 0.25
    code += inst(0x886, 63, c=7 << 23 | 1 << 8)               # VOTEU.ANY UP0, PT
    code += inst(0x802, 1, b=high, c=0xf00, pred=0)           # @P0 MOV R1 = 0.75
    code += inst(0x882, 4, b=high, c=0x0f000000, pred=0)      # @UP0 UMOV UR4 = 0.75
    code += inst(0xc02, 2, b=4, c=0x08000f00)                 # MOV R2 = UR4
    code += inst(0x94d, c=0x03800000)
    path = work / 'voteu.code'
    path.write_bytes(code)
    service = subprocess.Popen([str(a.service), '--service', '--spirv-cross', '/usr/bin/true', '--out', str(work),
                                '--chain', 'oot-voteu-regression'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    service.stdin.write(json.dumps(dict(variant='voteu', stage='ps', arch='sm86', code=str(path), c1='', local=[1, 1, 1],
                                        depth_minus_w=False)) + '\n')
    service.stdin.flush()
    reply = json.loads(service.stdout.readline())
    service.stdin.close()
    if service.wait() or not reply['ok']:
        raise RuntimeError(reply)
    msl = (work / 'voteu_b.metal').read_text()
    vote = re.search(r'bool (_\d+) = simd_any\(true\);', msl)
    if not vote:
        raise RuntimeError('no vote in the MSL:\n' + msl)
    guards = {}
    for name, component in (('P0', 'y'), ('UP0', 'z')):       # output <- copy <- the variable its predicated move writes
        copy = re.search(rf'out\.\w+\.{component} = as_type<float>\((_\d+)\);', msl)
        variable = copy and re.search(rf'int {copy.group(1)} = (_\d+);', msl)
        guard = variable and re.search(rf'if \((\w+)\)\s*\{{\s*{variable.group(1)} = {high};', msl)
        if not guard:
            raise RuntimeError(f'no predicated move for {name} in the MSL:\n' + msl)
        guards[name] = guard.group(1)
    print('guards:', guards, 'vote:', vote.group(1))
    if guards != {'P0': 'false', 'UP0': vote.group(1)}:
        raise SystemExit('FAILED: the vote must reach UP0 and leave P0 false')
    print('PASSED')


if __name__ == '__main__':
    main()
