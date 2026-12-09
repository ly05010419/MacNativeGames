#!/usr/bin/env python3
"""Compile and execute the particle emitters' wait veneer natively on Apple silicon.

Instruction words come from patch_emit_wait of games/totk/runtime/game_patches_botw.c: its page load reads the probe's
own ratio and its branch back becomes a return. emit_wait_probe.c replays an emitter's by-time emission the way the
game's code does it, runs the veneer where the shipped code clears the counter, and compares the particles emitted a
second of real time at 20 to 240 fps with the console's 30 fps. No game data, interpreter or CPU emulator is required.
Optional original main images also check the patch guards and the padding:
verify_emit_wait_patch.py [--botw160 main.patched.bin] [--botw190 main.patched.bin]
Build products go to TMPDIR and are removed after the check.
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
# (text_end + 15) & ~15 of each main: 1.9.0's text ends at 0x15a1c64 (verify_kf_angle_patch.py), 1.6.0's at 0x2129ba4
STUB_BASE = {'botw160': 0x2129bb0, 'botw190': 0x15a1c70}
WORDS = 10                              # the veneer: 8 fixed words, the page's adrp and the branch back
ADRP_AT, BRANCH_AT = 3, 9


def branch(site, target):
    return 0x14000000 | (((target - site) >> 2) & 0x3ffffff)


def c_tables():
    """Per version: {off: original word}, the site; and the veneer's lines, its place in the padding."""
    source = (ROOT / 'runtime/game_patches_botw.c').read_text()
    body = source.split('static void patch_emit_wait(', 1)[1].split('\n}\n', 1)[0]
    first, second = body.split('#ifdef GAME_BOTW160', 1)[1].split('#endif', 1)[0].split('#else', 1)
    versions = {}
    for name, text in (('botw160', first), ('botw190', second)):
        site = int(re.search(r'enum \{ SITE = 0x([0-9a-f]+) \};', text).group(1), 16)
        table = text.split('check[] = {', 1)[1].split('};', 1)[0]
        # literal offsets only: scripts/patch_sites.py reserves a guarded word for the mod readers by its literal row
        checks = {int(a, 16): int(b, 16) for a, b in re.findall(r'\{0x([0-9a-f]+)u,\s*0x([0-9a-f]+)u\}', table)}
        if len(checks) != table.count('{') or site not in checks or site + 4 not in checks:
            raise ValueError(name + ': unrecognised patch guard table (the site and the word after it must be guarded rows)')
        versions[name] = (checks, site)
    lines = []
    for line in body.split('veneer[] = {', 1)[1].split('};', 1)[0].splitlines():
        line = re.sub(r'/\*.*?\*/', '', line).strip().rstrip(',')
        if line:
            lines.append(line)
    if len(lines) != WORDS:
        raise ValueError('unexpected veneer layout')
    if lines[ADRP_AT] != f'adrp_reg(8, (uintptr_t)m->base + stub + {4 * ADRP_AT}, page)':
        raise ValueError('unexpected page load: ' + lines[ADRP_AT])
    if lines[BRANCH_AT] != f'branch_to(stub + {4 * BRANCH_AT}, SITE + 4)':
        raise ValueError('unexpected branch back: ' + lines[BRANCH_AT])
    words = {}
    for at, line in enumerate(lines):
        if at in (ADRP_AT, BRANCH_AT):
            continue
        match = re.fullmatch(r'0x([0-9a-f]{8})u', line)
        if not match:
            raise ValueError('unrecognised veneer instruction: ' + line)
        words[at] = int(match.group(1), 16)
    plus = set(re.findall(r'patch_emit_wait\(m, page, \(\(m->text_end \+ 15\) & ~15ULL\) \+ 0x([0-9a-f]+)\);', source))
    if len(plus) != 1 or source.count('patch_emit_wait(m, page, ') != 2:
        raise ValueError('both versions must install the veneer at one place in the padding')
    return versions, words, int(plus.pop(), 16)


def check_image(name, path, checks, site, stub):
    image = path.read_bytes()
    for off, expected in checks.items():
        have, = struct.unpack_from('<I', image, off)
        if have != expected:
            raise ValueError(f'{name}: original instruction mismatch at main+{off:#x}: {have:08x} != {expected:08x}')
    if stub + 4 * WORDS > ((stub + 0xfff) & ~0xfff) or any(image[stub:stub + 4 * WORDS]):
        raise ValueError(f'{name}: the veneer does not fit the empty padding after the text')
    for at, target in ((site, stub), (stub + 4 * BRANCH_AT, site + 4)):
        word = branch(at, target)
        displacement = word & 0x3ffffff
        if displacement & (1 << 25):
            displacement -= 1 << 26
        if at + 4 * displacement != target:
            raise ValueError(f'{name}: a branch of the patch is outside the ARM64 range')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--botw160', type=Path)
    parser.add_argument('--botw190', type=Path)
    args = parser.parse_args()
    if platform.system() != 'Darwin' or platform.machine() != 'arm64':
        parser.error('this probe executes native ARM64 instructions on Apple silicon')
    versions, words, plus = c_tables()
    checked = []
    for name, path in (('botw160', args.botw160), ('botw190', args.botw190)):
        if path:
            checks, site = versions[name]
            check_image(name, path, checks, site, STUB_BASE[name] + plus)
            checked.append(name)
    # s0 = the counter and s1 = the interval arrive as the first float arguments, as they stand at the site; the step
    # goes to s8 and the counter's address to x24, both saved for the caller
    assembly = ['.text', '.p2align 2', '.globl _emit_wait', '_emit_wait:',
                'stp x29, x30, [sp, #-48]!', 'stp d8, d9, [sp, #16]', 'str x24, [sp, #32]',
                'fmov s8, s2', 'mov x24, x1']
    for at in range(WORDS):
        if at == ADRP_AT:
            assembly.append('mov x8, x0')          # the page: the probe's own ratio
        elif at == BRANCH_AT:
            assembly += ['ldr x24, [sp, #32]', 'ldp d8, d9, [sp, #16]', 'ldp x29, x30, [sp], #48', 'ret']
        else:
            assembly.append(f'.long {words[at]:#x}')
    with tempfile.TemporaryDirectory(prefix='botw-emit-') as tmp:
        work = Path(tmp)
        source = work / 'emit.S'
        source.write_text('\n'.join(assembly) + '\n')
        executable = work / 'emit-probe'
        subprocess.run(['xcrun', 'clang', '-O2', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror', str(source),
                        str(Path(__file__).with_name('emit_wait_probe.c')), '-o', str(executable)], check=True)
        result = subprocess.run([str(executable)], capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or f'native probe exit {result.returncode}')
        report = json.loads(result.stdout)
        report.update(images_checked=checked, veneer_at=hex(plus),
                      guarded_words={name: len(checks) for name, (checks, _) in versions.items()})
        print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
