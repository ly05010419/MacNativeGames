#!/usr/bin/env python3
"""Write Ocarina of Time's rewrite-bound cheat guard using its ZBIC-aware NSO reader."""
import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PARSER_SPEC = importlib.util.spec_from_file_location('oot_rewritten_words_mod_exefs', HERE/'mod_exefs.py')
if PARSER_SPEC is None or PARSER_SPEC.loader is None:
    raise ImportError(f'cannot load Ocarina NSO reader: {HERE/"mod_exefs.py"}')
parser = importlib.util.module_from_spec(PARSER_SPEC)
PARSER_SPEC.loader.exec_module(parser)
Nso = parser.Nso

COMMON_SCRIPT = HERE.parents[1] / 'totk/scripts/rewritten_words.py'
spec = importlib.util.spec_from_file_location('totk_rewritten_words', COMMON_SCRIPT)
if spec is None or spec.loader is None:
    raise ImportError(f'cannot load shared rewritten-words helper: {COMMON_SCRIPT}')
common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(common)


def write(retail_main, patched_path, out):
    return common.write(retail_main, patched_path, out, Nso)


def main(argv):
    if len(argv) != 4:
        print(f'usage: {argv[0]} <retail main> <main.patched.bin> <out>', file=sys.stderr)
        return 2
    count = write(argv[1], argv[2], argv[3])
    print(f'{argv[3]}: {count} words of main are the app\'s own')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
