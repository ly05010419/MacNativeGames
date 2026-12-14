"""A write that fails says why, in the system's words.

The site's reports 83 and 85 (2026-12-14: Tears of the Kingdom Switch 2 Edition's seed, its work folder on an external
volume) stopped on a bare "write shader code <path>": -[NSData writeToFile:atomically:] answers only NO, so the reason
(the folder gone, no permission, no file descriptors left, ...) was thrown away and the report could not be explained.
shared/third_party/d2r_gfx/host/dm.h's dm_write_file / dm_make_folder keep it: dm_file_why() is the POSIX error and its
number (Foundation's own text only says the file "couldn't be saved").

Checked here: in shipped code a write whose failure is checked goes through dm_write_file or takes the error (error:&),
and the failure's message names dm_file_why(); the shader runtimes make their cache folder with dm_make_folder; and a
probe built on dm.h gets each reason (no folder, no permission, nothing to write, no file descriptors left), per thread."""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'shared/third_party/d2r_gfx/host'
# a checked write: if (![x writeToFile:...]) or if (!x || ![x writeToFile:...]) or "] ||" chains
CHECKED = re.compile(r'!\s*\[[^;]*?writeToFile:[^;]*?\]\s*(\)|\|\|)')
WHY_CALL = re.compile(r'!\s*dm_(?:write_file|make_folder)\(')
FOLDER = re.compile(r'createDirectoryAtPath:g_dir withIntermediateDirectories:YES attributes:nil error:nil\]')

PROBE = r'''
#include "dm.h"
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
static void say(const char *what, BOOL ok) { printf("%s %d %s\n", what, ok, ok ? "-" : dm_file_why()); }
static void *other(void *base) {
    dm_write_file(nil, [(__bridge NSString *)base stringByAppendingPathComponent:@"other.code"]);
    printf("other thread %s\n", dm_file_why());
    return NULL;
}
int main(int argc, char **argv) { @autoreleasepool {
    (void)argc;
    NSString *base = @(argv[1]);
    NSData *bytes = [@"abc" dataUsingEncoding:NSUTF8StringEncoding];
    NSString *written = [base stringByAppendingPathComponent:@"a.code"];
    say("written", dm_write_file(bytes, written));
    printf("content %s\n", [[NSString alloc] initWithData:[NSData dataWithContentsOfFile:written] encoding:NSUTF8StringEncoding].UTF8String);
    say("no folder", dm_write_file(bytes, [base stringByAppendingPathComponent:@"missing/a.code"]));
    NSString *ro = [base stringByAppendingPathComponent:@"ro/deeper"];
    say("folder", dm_make_folder(ro));
    chmod(ro.fileSystemRepresentation, 0555);
    say("no permission", dm_write_file(bytes, [ro stringByAppendingPathComponent:@"a.code"]));
    say("no permission folder", dm_make_folder([ro stringByAppendingPathComponent:@"sub"]));
    chmod(ro.fileSystemRepresentation, 0755);
    say("nothing", dm_write_file(nil, [base stringByAppendingPathComponent:@"b.code"]));
    dm_write_file(bytes, [base stringByAppendingPathComponent:@"missing/c.code"]);
    pthread_t t;
    pthread_create(&t, NULL, other, (__bridge void *)base);
    pthread_join(t, NULL);
    printf("this thread %s\n", dm_file_why());
    struct rlimit r = {32, 32};
    setrlimit(RLIMIT_NOFILE, &r);
    while (open("/dev/null", O_RDONLY) >= 0) {}
    say("no descriptors", dm_write_file(bytes, [base stringByAppendingPathComponent:@"d.code"]));
} return 0; }
'''


def shipped_sources():
    names = subprocess.run(['git', 'ls-files', '-co', '--exclude-standard', '--', '*.m', '*.mm'], cwd=ROOT,
                           capture_output=True, text=True, check=True).stdout.splitlines()
    for name in names:
        path = ROOT / name
        if 'tests' not in Path(name).parts and path.is_file() and not path.is_symlink():
            yield name, path.read_text(errors='replace')


def statements(text, at):
    """The statement around index at: from the line's start to the next ';' outside brackets and strings, or the
    end of the block that follows the condition."""
    start = text.rfind('\n', 0, at) + 1
    depth, i, quoted = 0, start, False
    while i < len(text):
        c = text[i]
        if quoted:
            if c == '\\':
                i += 2
                continue
            if c == '"':
                quoted = False
        elif c == '"':
            quoted = True
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
            if depth == 0 and c == '}':
                return text[start:i + 1]
        elif c == ';' and depth <= 0:
            return text[start:i + 1]
        i += 1
    return text[start:]


def unreasoned(name, text):
    found = []
    for m in CHECKED.finditer(text):
        call = text[m.start():m.end()]
        if 'error:&' not in call:
            found.append(f'{name}:{text.count(chr(10), 0, m.start()) + 1}: a checked write without its error')
    for m in WHY_CALL.finditer(text):
        if 'dm_file_why()' not in statements(text, m.start()):
            found.append(f'{name}:{text.count(chr(10), 0, m.start()) + 1}: a dm_write_file / dm_make_folder failure without dm_file_why()')
    for m in FOLDER.finditer(text):
        found.append(f'{name}:{text.count(chr(10), 0, m.start()) + 1}: the cache folder made with error:nil')
    return found


class FileWriteReasons(unittest.TestCase):
    def test_a_checked_write_in_shipped_code_keeps_its_reason(self):
        found = [line for name, text in shipped_sources() for line in unreasoned(name, text)]
        self.assertEqual(found, [], 'a failed write that cannot say why (reports 83 and 85)')

    def test_the_rule_finds_the_writes_that_said_nothing(self):
        """The rule over the files as they were before dm_write_file: the 53 checked writes and 4 cache folders."""
        rev = '6559a472'
        names = ['games/totk/third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m', 'shared/third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m',
                 'games/fefw/third_party/d2r_gfx/gfx/nvn/fefw_shader_rt.m', 'games/pokesv/third_party/d2r_gfx/gfx/nvn/psv_shader_rt.m',
                 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', 'games/fefw/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m',
                 'shared/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', 'games/fefw/tools/pool_sources_list.m',
                 'games/oot/tools/pool_sources_list.m']
        found = []
        for name in names:
            old = subprocess.run(['git', 'show', f'{rev}:{name}'], cwd=ROOT, capture_output=True, text=True)
            if old.returncode:
                self.skipTest(f'{rev} is not in this checkout')
            found += unreasoned(name, old.stdout)
        self.assertEqual(sum('checked write' in f for f in found), 53, found)
        self.assertEqual(sum('cache folder' in f for f in found), 4, found)

    def test_dm_h_names_each_reason(self):
        if os.geteuid() == 0:
            self.skipTest('root writes into a read-only folder')
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'probe.m').write_text(PROBE)
            subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', f'-I{HOST}',
                            f'-I{ROOT / "shared/runtime"}', str(tmp / 'probe.m'), '-framework', 'Foundation', '-o',
                            str(tmp / 'probe')], check=True, capture_output=True)
            (tmp / 'out').mkdir()
            run = subprocess.run([str(tmp / 'probe'), str(tmp / 'out')], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stderr[-2000:])
        self.assertEqual(run.stdout.splitlines(), [
            'written 1 -', 'content abc',
            'no folder 0 No such file or directory (errno 2)',
            'folder 1 -',
            'no permission 0 Permission denied (errno 13)',
            'no permission folder 0 Permission denied (errno 13)',
            'nothing 0 no data to write',
            'other thread no data to write',
            'this thread No such file or directory (errno 2)',
            'no descriptors 0 Too many open files (errno 24)'])


if __name__ == '__main__':
    unittest.main()
