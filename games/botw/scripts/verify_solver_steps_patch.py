#!/usr/bin/env python3
"""Compile and execute the Havok solver microsteps veneer natively on Apple silicon.

Instruction words come from patch_solver_steps in games/totk/runtime/game_patches_botw.c;
no game data, interpreter or CPU emulator is required. An optional original 1.9.0 main
image also checks every patch guard and veneer padding:
    verify_solver_steps_patch.py [image]
"""
import argparse
import json
import platform
import re
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2] / 'totk'
TEXT_END = 0x15a1c64
STUB = ((TEXT_END + 15) & ~15) + 0x260
SITE, BACK = 0x156f930, 0x156f934


def c_tables():
    source = (ROOT / 'runtime/game_patches_botw.c').read_text()
    body = source.split('static void patch_solver_steps(', 1)[1].split('\n}\n', 1)[0]
    guards_src = body.split('check[] = {', 1)[1].split('};', 1)[0]
    checks = {}
    for k, v in re.findall(r'\{(0x[0-9a-f]+u|SITE|BACK),\s*0x([0-9a-f]+)u\}', guards_src):
        off = SITE if k == 'SITE' else BACK if k == 'BACK' else int(k[:-1], 16)
        checks[off] = int(v, 16)
    if len(checks) != 9:
        raise ValueError(f'expected 9 guard entries, found {len(checks)}')

    veneer_src = body.split('const uint32_t veneer[15] = {', 1)[1].split('};', 1)[0]
    asm_lines = []
    for raw in veneer_src.splitlines():
        line = re.sub(r'/\*.*?\*/', '', raw).strip().rstrip(',')
        if not line:
            continue
        if line.startswith('branch_to('):
            asm_lines.append('b L_back')
        elif m := re.fullmatch(r'0x([0-9a-f]{8})u?', line):
            asm_lines.append(f'.long 0x{m.group(1)}')
        else:
            raise ValueError(f'unrecognised veneer line: {line}')
    if len(asm_lines) != 15:
        raise ValueError(f'expected 15 veneer words, found {len(asm_lines)}')
    return checks, asm_lines


PROBE_C = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>

extern float run_solver_veneer(float delta_frame, float per_frame, float *out_s3);

static float expected(float r, float k) {
    if (!(r > 0.0f) || r >= 1.0f) return r * k;
    return r >= 0.4f ? k / sqrtf(r) : 1.0f;
}

int main(void) {
    const float cases[] = { -1.0f, 0.0f, 30.0f / 360.0f, 30.0f / 240.0f, 30.0f / 144.0f,
                            30.0f / 120.0f, 30.0f / 90.0f, 0.399f, 0.4f, 30.0f / 60.0f,
                            0.75f, 1.0f, 1.5f, NAN };
    int checks = 0;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        float s3 = 0.0f;
        float got = run_solver_veneer(cases[i], 6.0f, &s3);
        float want = expected(cases[i], 6.0f);
        if (s3 != 123.5f) {
            fprintf(stderr, "s3 (dt) was clobbered: got %f\n", s3);
            return 1;
        }
        if (isnan(want)) {
            if (!isnan(got)) { fprintf(stderr, "NaN case returned %f\n", got); return 1; }
        } else if (fabsf(got - want) > 1e-5f) {
            fprintf(stderr, "ratio %f: got %f expected %f\n", cases[i], got, want);
            return 1;
        }
        checks++;
    }
    printf("{\"status\": \"pass\", \"checks\": %d}\n", checks);
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', nargs='?', type=Path)
    args = parser.parse_args()
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        parser.error('this probe executes native ARM64 instructions on Apple silicon')

    checks, asm_lines = c_tables()
    if args.image:
        image = args.image.read_bytes()
        for off, expected in checks.items():
            have, = struct.unpack_from('<I', image, off)
            if have != expected:
                raise ValueError(f'original instruction mismatch at main+{off:#x}: {have:08x} != {expected:08x}')
        if any(image[STUB:STUB + 4 * len(asm_lines)]):
            raise ValueError('solver microsteps veneer padding is not empty')

    if abs(STUB - SITE) >= (1 << 27):
        raise ValueError('patch branch outside ARM64 range')

    wrapper_asm = '\n'.join([
        '.text',
        '.p2align 2',
        '.globl _run_solver_veneer',
        '_run_solver_veneer:',
        '    stp d8, d9, [sp, #-16]!',
        '    fmov s2, s1',          # per_frame
        '    fmov s1, s0',          # delta_frame
        '    fmov s8, #1.0',        # as set at main+0x156f908
        '    ldr  s3, L_dt_canary', # dt held in s3, must not be clobbered
        '    b L_veneer',
        '.p2align 2',
        'L_veneer:',
        *('    ' + line for line in asm_lines),
        'L_back:',
        '    str  s3, [x0]',
        '    fmov s0, s2',
        '    ldp d8, d9, [sp], #16',
        '    ret',
        '.p2align 2',
        'L_dt_canary:',
        '    .long 0x42f70000',     # 123.5f
        '',
    ])

    with tempfile.TemporaryDirectory(prefix='botw-solver-steps-') as tmp:
        work = Path(tmp)
        asm_path = work / 'solver_veneer.S'
        c_path = work / 'probe.c'
        exe = work / 'solver-probe'
        asm_path.write_text(wrapper_asm)
        c_path.write_text(PROBE_C)
        subprocess.run(['xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(asm_path), str(c_path), '-lm', '-o', str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or f'native probe exit {result.returncode}')
        report = json.loads(result.stdout)
        report.update(image=str(args.image) if args.image else None,
                      guarded_words=len(checks), veneer=hex(STUB))
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
