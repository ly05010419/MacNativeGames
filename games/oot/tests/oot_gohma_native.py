"""Run Gohma's fight counter veneers (runtime/oot_gohma_veneer.h) natively on arm64 macOS.

Usage: python3 games/oot/tests/oot_gohma_native.py --work-dir <external-directory>
No game files are required. The veneers' own words run between our entry and body labels; their ADRP / ADD pairs and
their branches back are replaced by the assembler's (addresses are not known before linking); GEN checks those words.
"""
from pathlib import Path
import argparse
import platform
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--work-dir', required=True, type=Path)
args = parser.parse_args()
if platform.system() != 'Darwin' or platform.machine() != 'arm64':
    parser.error('requires arm64 macOS')
work = args.work_dir.resolve()
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).resolve().parent / 'oot_gohma_native.c'

subprocess.run(['xcrun', 'clang', '-DGEN', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(work / 'gohma-gen')], check=True)
words = {}
for line in subprocess.run([str(work / 'gohma-gen')], check=True, capture_output=True, text=True).stdout.splitlines():
    name, *rest = line.split()
    words[name] = [int(w, 16) for w in rest]
made, gone = words['made'], words['gone']
assert len(made) == 6 and made[0] == 0xf9000008 and len(gone) == 11 and gone[9] == 0xd503237f, words

SEEN = [' adrp x9, _gohma_seen@PAGE', ' add x9, x9, _gohma_seen@PAGEOFF', ' stp x0, x1, [x9]', ' stp x2, x3, [x9, #16]',
        ' stp x4, x5, [x9, #32]', ' stp x6, x7, [x9, #48]']
asm = ['.data', '.p2align 14', '.globl _gohma_page', '_gohma_page: .space 16384', '.globl _gohma_seen', '_gohma_seen: .space 64',
       '.p2align 3', '.globl _gohma_vt', '_gohma_vt: .quad 1, 2', '.text', '.p2align 2',
       # made(obj, x1..x7, vtable on the stack): x8 = the vtable, then the veneer as the factory reaches it
       '.globl _made', '_made:', ' ldr x8, [sp]', f' .long 0x{made[0]:08x}', ' adrp x16, _gohma_page@PAGE']
asm += [f' .long 0x{w:08x}' for w in made[2:5]]
asm += [' b L_made_body', 'L_made_body:'] + SEEN + [' ret',
        '.globl _gone', '_gone:', f' .long 0x{gone[0]:08x}', ' adrp x16, _gohma_vt@PAGE', ' add x16, x16, _gohma_vt@PAGEOFF']
asm += [f' .long 0x{w:08x}' for w in gone[3:5]] + [' adrp x16, _gohma_page@PAGE']
asm += [f' .long 0x{w:08x}' for w in gone[6:10]]
asm += [' b L_gone_body', 'L_gone_body:'] + SEEN + [' retab', '']
(work / 'gohma.S').write_text('\n'.join(asm))
subprocess.run(['xcrun', 'clang', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', str(source), str(work / 'gohma.S'), '-o', str(work / 'gohma')], check=True)
subprocess.run([str(work / 'gohma')], check=True)
