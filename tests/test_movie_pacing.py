"""Every Zelda-line port's host movie decoder (games/<port>/runtime/movie_host.c) plays both formats libvpx decodes, VP8
and VP9, and paces across a seek or a loop the game makes without Flush.

- VP8: only VP9 (and H.264) ran on the host; a VP8 movie was left to the library in the game's files, which opens the
  console's video hardware and stops the program. Mario Kart 8 Deluxe has two such movies and a player's game ended at one
  (crash 461, December 2026). shared/runtime/movie_vpx.h names both formats once, for every port;
- pacing: a pts going back, or jumping more than a second ahead, starts the pacing again (shared/runtime/movie_pace.h).
  Mario Kart 8 Deluxe's Grand Prix waited 134 s for the engine-class clip at 144 s of its preview, and a loop back dropped
  the frames after it as late, because each copy paced from the first frame only.

tests/movie_pace_probe.c runs against each port's real movie_host.c, compiled with that port's own macros (frames from
libvpx's encoder, a fake 60 Hz clock): the constructors by name, every picture byte for byte, a forward seek and a loop
without Flush with every frame out one per game frame and none dropped, and a Flush. Each port's movie_host.c is either the
shared shared/runtime/movie_host.c (through a link) or its own copy, and takes both headers through links."""
import concurrent.futures
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define, game_view  # noqa: E402  a file as each game compiles it

ROOT = Path(__file__).resolve().parents[1]
SHARED_HEADERS = ('movie_pace.h', 'movie_vpx.h')
SHARED_HOST = ROOT / 'shared/runtime/movie_host.c'
PROBE = ROOT / 'tests/movie_pace_probe.c'
AVC_PROBE = ROOT / 'tests/movie_avc_probe.c'   # Luigi's Mansion 3's H.264 movies (its part of movie_host.c is Ori's too)
FRAMEWORKS = ['VideoToolbox', 'CoreMedia', 'CoreVideo', 'CoreFoundation', 'AudioToolbox']
PACE_SWITCHES = ('TOTK_MOVIE_PACE', 'PSV_MOVIE_PACE')   # the ports' pace_on() switches (Pokémon Scarlet's own prefix)


def ports():
    """The Zelda-line ports with a host movie decoder."""
    return sorted(p.parents[1].name for p in (ROOT / 'games').glob('*/runtime/movie_host.c'))


def builds():
    """[(name, game, -D flags)]: every port as it is compiled, plus Breath of the Wild Switch 1 & NS2 from games/totk."""
    return ([(game, game, game_define(game)) for game in ports()]
            + [('botw', 'totk', [*game_define('totk'), '-DGAME_BOTW=1']),
               ('bw2', 'totk', [*game_define('totk'), '-DGAME_BOTW2=1', '-DGAME_NS2=1'])])


def libvpx():
    out = subprocess.run([sys.executable, str(ROOT / 'tools/deps'), 'prefix', 'libvpx'], capture_output=True, text=True)
    prefix = Path(out.stdout.strip()) if out.returncode == 0 and out.stdout.strip() else None
    return prefix if prefix and (prefix / 'lib/libvpx.a').is_file() else None


def build_and_run(build, prefix, folder, probe=PROBE):
    """Build the probe against one port's movie_host.c, with that port's macros, and run it: (ok, message)."""
    name, game, defines = build
    runtime = ROOT / 'games' / game / 'runtime'
    exe = Path(folder) / f'{probe.stem}_{name}'
    cmd = ['xcrun', 'clang', *defines, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', f'-I{runtime}', f'-I{prefix}/include']
    nvn_include = ROOT / 'games' / game / 'third_party/d2r_gfx/gfx/nvn/include'   # mach_vm_compat.h (Dread)
    if nvn_include.is_dir():
        cmd.append(f'-I{nvn_include}')
    cmd += [str(probe), str(runtime / 'movie_host.c'), str(prefix / 'lib/libvpx.a')]
    for framework in FRAMEWORKS:
        cmd += ['-framework', framework]
    built = subprocess.run(cmd + ['-o', str(exe)], capture_output=True, text=True)
    if built.returncode != 0:
        return False, f'build failed:\n{built.stderr[-3000:]}'
    # Pacing on, also where it is off by default (Animal Crossing, Mario vs. Donkey Kong, Breath of the Wild).
    env = dict(os.environ, **{name: '1' for name in PACE_SWITCHES})
    try:
        out = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120, env=env)
    except subprocess.TimeoutExpired:
        return False, 'the probe did not finish in 120 s'
    lines = out.stdout.strip().splitlines()
    status = json.loads(lines[-1]).get('status') if lines else None
    return out.returncode == 0 and status == 'pass', out.stderr.strip() or out.stdout.strip()


class MovieDecoderEveryPort(unittest.TestCase):
    def test_ports_found(self):
        games = ports()
        self.assertGreaterEqual(len(games), 20, games)
        self.assertIn('mk8dx', games)
        self.assertIn('totk', games)

    def test_every_port_includes_the_shared_rules(self):
        for game in ports():
            with self.subTest(game=game):
                runtime = ROOT / 'games' / game / 'runtime'
                host = runtime / 'movie_host.c'
                if host.is_symlink():
                    self.assertEqual(host.resolve(), SHARED_HOST.resolve(), f'{game}: movie_host.c links elsewhere')
                text = game_view(game, host)
                for header in SHARED_HEADERS:
                    link = runtime / header
                    self.assertTrue(link.is_symlink() and link.resolve() == (ROOT / 'shared/runtime' / header).resolve(),
                                    f'{game}: runtime/{header} is not a link to shared/runtime/{header}')
                    self.assertIn(f'#include "{header}"', text, game)
                self.assertNotRegex(text, r'vpx_codec_vp[89]_dx|x-vnd', f'{game}: movie_vpx.h names the formats')
                self.assertIn('movie_pace_jump(m->last_pts, m->decoded[0].time)', text, game)
                self.assertIn('!movie_pace_jump(m->decoded[0].time, m->decoded[1].time)', text, game)
                # the probe turns pacing on through this switch (some ports have it off by default)
                self.assertTrue(any(f'getenv("{name}")' in text for name in PACE_SWITCHES), game)

    def test_shared_movie_host_has_only_links(self):
        """shared/runtime/movie_host.c is the one file of the ports whose copies were the same (TotK's, behind GAME_BOTW
        for Breath of the Wild); a port that keeps its own copy has no link to it."""
        self.assertTrue(SHARED_HOST.is_file() and not SHARED_HOST.is_symlink())
        linked = [g for g in ports() if (ROOT / 'games' / g / 'runtime/movie_host.c').is_symlink()]
        self.assertIn('totk', linked)
        for game in linked:
            target = os.readlink(ROOT / 'games' / game / 'runtime/movie_host.c')
            self.assertEqual(target, '../../../shared/runtime/movie_host.c', game)

    def test_movie_pace_default_for_botw_and_bw2(self):
        """Breath of the Wild (Switch 1 and Switch 2 Edition) defaults MOVIE_PACE_DEFAULT to 0 so late frames
        are never dropped while runtime_game_fps_limit() holds 30 fps; TotK and TotK NS2 keep default 1."""
        text = SHARED_HOST.read_text()
        tail = text[text.rindex('#if defined(GAME_BOTW) || defined(GAME_BOTW2)'):]
        snippet = tail[:tail.index('static Movie *g_movies')]
        source = (
            '#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n'
            + snippet
            + '\nint main(void) { printf("%d %d\\n", MOVIE_PACE_DEFAULT, pace_on()); return 0; }\n'
        )
        cases = (
            ('totk', [], '1 1', '1 0', '1 1'),
            ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], '1 1', '1 0', '1 1'),
            ('botw', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], '0 0', '0 0', '0 1'),
            ('bw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], '0 0', '0 0', '0 1'),
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'pace_default.c'
            exe = Path(tmp) / 'pace_default'
            src.write_text(source)
            for name, flags, want_unset, want_zero, want_one in cases:
                with self.subTest(game=name):
                    subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                                    *flags, str(src), '-o', str(exe)], check=True, capture_output=True, text=True)
                    base_env = {k: v for k, v in os.environ.items() if k != 'TOTK_MOVIE_PACE'}
                    for env_val, want in ((None, want_unset), ('0', want_zero), ('1', want_one)):
                        env = dict(base_env)
                        if env_val is not None:
                            env['TOTK_MOVIE_PACE'] = env_val
                        out = subprocess.run([str(exe)], env=env, check=True, capture_output=True, text=True).stdout.strip()
                        self.assertEqual(out, want, f'{name} TOTK_MOVIE_PACE={env_val!r}')

    def test_both_formats_play_in_every_port(self):
        prefix = libvpx()
        if not prefix:
            self.skipTest('libvpx from tools/deps is not built on this Mac')
        every = builds()
        with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
            results = list(pool.map(lambda b: build_and_run(b, prefix, tmp), every))
        for (name, _, _), (ok, message) in zip(every, results):
            with self.subTest(game=name):
                self.assertTrue(ok, f'{name}: {message}')

    def test_h264_movies_play_in_luigis_mansion_3_and_ori(self):
        prefix = libvpx()
        if not prefix:
            self.skipTest('libvpx from tools/deps is not built on this Mac')
        for game in ('lm3', 'ori'):
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                ok, message = build_and_run((game, game, game_define(game)), prefix, tmp, AVC_PROBE)
                self.assertTrue(ok, f'{game}: {message}')
                makefile = (ROOT / 'games' / game / 'Makefile').read_text()
                for framework in ('VideoToolbox', 'CoreMedia', 'CoreVideo'):
                    self.assertIn(f'-framework {framework}', makefile, game)


if __name__ == '__main__':
    unittest.main()
