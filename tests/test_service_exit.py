"""A shader translator service that stops answering says why (shared/runtime/service_exit.h; issue #2559, 2026-12-14:
Ocarina of Time on an M4 Pro, eight services each stopped at their first request and the log named only the shader).

- A probe compiled against the real header starts children through pipes, as the runtime does, and reads the reason:
  an exit code, a signal by name, a child that closed its output but runs on, a stream never tracked.
- Every "shader service exited while translating" stop in every copy of the shader runtime carries mng_service_why, every
  service's output pipe is tracked where it is opened, and every game's host folder links the header beside
  exit_reason.h (the runtime includes it as "../../host/service_exit.h")."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'shared/runtime/service_exit.h'
RUNTIMES = [ROOT / p for p in ('shared/third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m',
                               'games/totk/third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m',
                               'games/fefw/third_party/d2r_gfx/gfx/nvn/fefw_shader_rt.m',
                               'games/pokesv/third_party/d2r_gfx/gfx/nvn/psv_shader_rt.m')]

PROBE = r'''
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "service_exit.h"
extern char **environ;
static FILE *start(const char *script) {   /* the child's stdout is a pipe the probe reads, as the runtime's services */
    int from[2]; if (pipe(from)) exit(90);
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, from[1], 1); posix_spawn_file_actions_addclose(&fa, from[0]);
    posix_spawn_file_actions_addclose(&fa, from[1]);   /* only fd 1 writes the pipe (the runtime: POSIX_SPAWN_CLOEXEC_DEFAULT) */
    const char *argv[] = {"/bin/sh", "-c", script, NULL};
    pid_t pid; if (posix_spawn(&pid, argv[0], &fa, NULL, (char *const *)argv, environ)) exit(91);
    posix_spawn_file_actions_destroy(&fa); close(from[1]);
    FILE *out = fdopen(from[0], "r"); mng_service_track(from[0], pid);
    return out;
}
static void show(const char *what, const char *script) {
    FILE *out = start(script); char line[64];
    while (fgets(line, sizeof line, out)) {}
    printf("%s|%s\n", what, mng_service_why(out));
    fclose(out);
}
int main(void) {
    show("exit", "echo answer; exit 3");
    show("signal", "kill -9 $$");
    show("closed", "exec 1>&- 2>&-; exec sleep 30");   /* stderr too: the test reads it until everyone closed it */
    FILE *other = fdopen(dup(1), "w");
    printf("untracked|%s\n", mng_service_why(other));
    return 0;
}
'''


class Probe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp())
        (cls.dir / 'probe.c').write_text(PROBE)
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(HEADER.parent),
                        str(cls.dir / 'probe.c'), '-o', str(cls.dir / 'probe')], check=True)
        done = subprocess.run([str(cls.dir / 'probe')], capture_output=True, text=True, timeout=30)
        cls.said = dict(line.split('|', 1) for line in done.stdout.splitlines() if '|' in line)

    def test_an_exit_code(self):
        self.assertRegex(self.said['exit'], r'^pid \d+: exit code 3$')

    def test_a_signal_by_name(self):
        self.assertRegex(self.said['signal'], r'^pid \d+: killed by signal 9 \(SIGKILL\)$')

    def test_a_child_that_closed_its_output_but_runs(self):
        self.assertRegex(self.said['closed'], r'^pid \d+ still running \d+ ms after it closed its output$')

    def test_a_stream_never_tracked(self):
        self.assertEqual(self.said['untracked'], 'its process id was not recorded')


class EveryCopy(unittest.TestCase):
    STOP = re.compile(r'die\("shader service exited while translating[^;]*;')

    def test_every_stop_says_why(self):
        for path in RUNTIMES:
            stops = self.STOP.findall(path.read_text())
            self.assertTrue(stops, path)
            for stop in stops:
                self.assertIn('mng_service_why(', stop, f'{path.relative_to(ROOT)}: {stop}')

    def test_every_service_pipe_is_tracked(self):
        for path in RUNTIMES:
            text = path.read_text()
            opened = re.findall(r'fdopen\(from\[0\], "r"\);[^\n]*', text)
            self.assertTrue(opened, path)
            for line in opened:
                self.assertIn('mng_service_track(from[0], pid)', line, f'{path.relative_to(ROOT)}: {line}')
            self.assertIn('#include "../../host/service_exit.h"', text, path)

    def test_every_host_folder_links_the_header(self):
        for exit_reason in sorted(ROOT.glob('games/*/third_party/d2r_gfx/host/exit_reason.h')) + \
                [ROOT / 'shared/third_party/d2r_gfx/host/exit_reason.h']:
            link = exit_reason.with_name('service_exit.h')
            self.assertTrue(link.is_symlink(), link.relative_to(ROOT))
            self.assertEqual(link.resolve(), HEADER.resolve(), link.relative_to(ROOT))


if __name__ == '__main__':
    unittest.main()
