"""Check every exit of the two nested walks with synthetic input, without game shaders."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def walk(limit):
    lines = []
    for depth in range(48):
        indent = '    ' * depth
        lines += [indent + f'int stop_{limit}_{depth} = {limit} == {depth};',
                  indent + f'if (!stop_{limit}_{depth})', indent + '{', indent + '    result++;']
    lines += ['    ' * depth + '}' for depth in reversed(range(48))]
    return '\n'.join(lines)


@unittest.skipUnless(sys.platform == 'darwin', 'requires Foundation')
class ComputeDepth(unittest.TestCase):
    def test_exit_preserves_the_stores_after_each_walk(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'rewrite'
            tool = r'''
#include "splr_compute_depth.h"
int main(void) {
    @autoreleasepool {
        NSData *data = NSFileHandle.fileHandleWithStandardInput.readDataToEndOfFile;
        NSString *source = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
        if (splr_compute_retry(source)) return 1;  // unknown source must never be patched
        NSString *output = splr_shallow_walks(source);
        if (!output) return 2;
        puts(output.UTF8String);
    }
}
'''
            subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-I', NVN,
                            '-framework', 'Foundation', '-x', 'objective-c', '-', '-o', exe],
                           input=tool, text=True, check=True, timeout=60)
            body = walk('a') + '\nresult *= 100;\n' + walk('b')
            changed = subprocess.check_output([exe], input=body, text=True, timeout=10)
            self.assertEqual(changed.count('break;'), 16)
            code = '#include <stdbool.h>\nint run(int a, int b) { int result = 0;\n' + changed + '\nreturn result; }' + '''
int main(void) {
    for (int a = 0; a <= 48; a++)
        for (int b = 0; b <= 48; b++)
            if (run(a, b) != 100*a + b) return 1;
    return 0;
}
'''
            check = Path(tmp) / 'check'
            subprocess.run(['xcrun', 'clang', '-x', 'c', '-', '-o', check],
                           input=code, text=True, check=True, timeout=60)
            subprocess.run([check], check=True, timeout=10)
