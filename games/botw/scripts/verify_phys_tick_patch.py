#!/usr/bin/env python3
"""Compile and execute the Havok deactivation pacing veneers natively on Apple silicon.

Instruction words come from patch_phys_tick in games/totk/runtime/game_patches_botw.c;
no game data, interpreter or CPU emulator is required. An optional original 1.9.0 main
image also checks every patch guard, solver-info load and veneer padding:
    verify_phys_tick_patch.py [image]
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
STUB = ((TEXT_END + 15) & ~15) + 0x160
WORLD_SITES = (0x0f5e20, 0x12644c)
BODY_SITES = (0x11f95c, 0x1207cc)


def c_tables():
    source = (ROOT / 'runtime/game_patches_botw.c').read_text()
    body = source.split('static void patch_phys_tick(', 1)[1].split('\n}\n', 1)[0]
    guards_src = body.split('check[] = {', 1)[1].split('};', 1)[0]
    checks = [(int(o, 16), int(m, 16), int(e, 16))
              for o, m, e in re.findall(r'\{0x([0-9a-f]+)u,\s*0x([0-9a-f]+)u,\s*0x([0-9a-f]+)u\}', guards_src)]
    if len(checks) != 36:
        raise ValueError(f'expected 36 guard entries, found {len(checks)}')

    # Extract the body veneer instruction words directly from patch_phys_tick.
    veneer_src = body.split('const uint32_t veneer[20] = {', 1)[1].split('};', 1)[0]
    asm_lines = []
    for raw in veneer_src.splitlines():
        line = re.sub(r'/\*.*?\*/', '', raw).strip().rstrip(',')
        if not line:
            continue
        if line == 'load_x8':
            asm_lines.append('ldur x8, [x29, #-0x78]')
        elif line.startswith('adrp_reg(9,'):
            asm_lines.append('adrp x9, _probe_data_page@PAGE')
        elif line == 'branch_to(v + 64, skip)':
            asm_lines.append('b L_skip')
        elif line == 'body_sites[s].orig_ldrb':
            asm_lines.append('.long 0x39403688')
        elif line == 'branch_to(v + 76, body_sites[s].site + 4)':
            asm_lines.append('b L_back')
        elif m := re.fullmatch(r'0x([0-9a-f]{8})u', line):
            asm_lines.append(f'.long 0x{m.group(1)}')
        else:
            raise ValueError(f'unrecognised body veneer line: {line}')
    if len(asm_lines) != 20:
        raise ValueError(f'expected 20 body veneer instructions, found {len(asm_lines)}')
    return checks, asm_lines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', nargs='?', type=Path)
    args = parser.parse_args()
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        parser.error('this probe executes native ARM64 instructions on Apple silicon')

    checks, body_asm = c_tables()
    if args.image:
        image = args.image.read_bytes()
        for off, mask, expected in checks:
            have, = struct.unpack_from('<I', image, off)
            if (have & mask) != expected:
                raise ValueError(f'instruction mismatch at main+{off:#x}: {have:08x} & {mask:08x} != {expected:08x}')
        for site in BODY_SITES:
            info, = struct.unpack_from('<I', image, site + 0xc0)
            if (info & 0xffe00c1f) != 0xf840000d and (info & 0xffc0001f) != 0xf940000d:
                raise ValueError(f'unexpected solver-info load at main+{site + 0xc0:#x}: {info:08x}')
        if any(image[STUB:STUB + 0x100]):
            raise ValueError('phys deactivation veneer padding is not empty')

    for site in WORLD_SITES + BODY_SITES:
        if abs(STUB - site) >= (1 << 27):
            raise ValueError(f'site {site:#x} outside ARM64 branch range from {STUB:#x}')

    wrapper_asm = '\n'.join([
        '.text',
        '.p2align 2',
        '.globl _run_body_veneer',
        '_run_body_veneer:',
        '    stp x29, x30, [sp, #-16]!',
        '    mov x29, sp',
        '    stp x19, x20, [sp, #-16]!',
        '    stp x21, x22, [sp, #-16]!',
        '    sub sp, sp, #128',           # reserve [x29 - 0x78]
        '    stur x0, [x29, #-0x78]',     # solver_info
        '    mov x20, x1',                # motion
        '    mov x21, x2',                # out_w8
        '    mov x22, x3',                # out_nzcv
        '    mov x10, #0xaaaa',
        '    mov x11, #0xbbbb',
        '    mov x9, #0xa0000000',
        '    msr nzcv, x9',
        '    b L_veneer',
        '.p2align 2',
        'L_veneer:',
        *('    ' + line for line in body_asm),
        'L_skip:',
        '    mrs x12, nzcv',
        '    str x12, [x22]',
        '    mov w0, #0',
        '    b L_done',
        'L_back:',
        '    mrs x12, nzcv',
        '    str x12, [x22]',
        '    str w8, [x21]',
        '    mov w0, #1',
        'L_done:',
        '    add sp, sp, #128',
        '    ldp x21, x22, [sp], #16',
        '    ldp x19, x20, [sp], #16',
        '    ldp x29, x30, [sp], #16',
        '    ret',
        '',
    ])

    with tempfile.TemporaryDirectory(prefix='botw-phys-tick-') as tmp:
        work = Path(tmp)
        asm_path = work / 'body_veneer.S'
        asm_path.write_text(wrapper_asm)
        exe = work / 'phys-tick-probe'
        subprocess.run([
            'xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            str(asm_path), str(Path(__file__).with_name('phys_tick_probe.c')),
            '-lm', '-o', str(exe),
        ], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or f'native probe exit {result.returncode}')
        report = json.loads(result.stdout)
        report.update(image=str(args.image) if args.image else None,
                      guarded_words=len(checks), veneer=hex(STUB))
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
