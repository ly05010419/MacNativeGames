"""Every game that compiles a shared runtime source finds the shared headers that source includes.

A game compiles a shared source through a link in its own runtime folder (games/<game>/runtime/threads.c ->
../../../shared/runtime/threads.c). The compiler looks for a quoted include first in the folder of the path it was given,
games/<game>/runtime, so each shared header the source includes needs a link there too (or a folder the game's Makefile
passes with -I). c60f7938 made the shared threads.c include thread_cpu.h and linked the header for six of the seven games
that compile it; The Witcher 3 stopped building ("'thread_cpu.h' file not found").

Only what the game compiles counts, so the game's view comes from the compiler's own preprocessor (clang -MM -MG in the
game's folder): a header behind another game's GAME_ guard, or behind a setting the game leaves off (GAMEPAD_MOUSE_MODE,
which gamepad_core.h defaults to 0), asks nothing of the game. With -MG a header the compiler cannot find is listed as
written in the include instead of failing; one of those that is a shared runtime header is a missing link. Each game is
checked in its plain build and once per GAME_ macro its Makefile defines (The Witcher 3 compiles its runtime with no GAME_
macro, its graphics with GAME_W3), with the Makefile's -I folders that need no make variable."""
import re
import shutil
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHARED = ROOT / 'shared' / 'runtime'
DEFINE = re.compile(r'-D(GAME_[A-Z0-9_]+)(?:=\S+)?')
INCDIR = re.compile(r'(?<!\S)-I(\S+)')
XCRUN = shutil.which('xcrun')


def shared_sources(runtime):
    """The game's runtime sources (.c, .m) that are links to a shared runtime source."""
    return [p for p in sorted(runtime.iterdir())
            if p.suffix in ('.c', '.m') and p.is_symlink() and SHARED in p.resolve().parents]


def builds(makefile):
    """([macro sets], [-I folders]): the plain build and one per -DGAME_ macro of the Makefile; the -I folders that need
    no make variable."""
    text = makefile.read_text(errors='replace') if makefile.exists() else ''
    sets = [frozenset()] + [frozenset({m}) for m in sorted(set(DEFINE.findall(text)))]
    return sets, sorted({d for d in INCDIR.findall(text) if '$' not in d and '"' not in d})


def listed(folder, source, defined, incdirs):
    """What the preprocessor lists for the source compiled in folder: found headers as paths, missing ones as written."""
    lang = 'objective-c' if source.suffix == '.m' else 'c'
    args = [XCRUN, 'clang', '-MM', '-MG', '-x', lang, '-std=gnu11']
    args += ['-fobjc-arc'] if lang == 'objective-c' else []
    args += [f'-D{m}=1' for m in sorted(defined)] + [f'-I{d}' for d in incdirs] + [str(source.relative_to(folder))]
    result = subprocess.run(args, cwd=folder, capture_output=True, text=True, errors='replace')
    if result.returncode:
        raise RuntimeError(f'{folder.name}: clang -MM -MG {source.name} failed: {result.stderr.strip()[:400]}')
    return result.stdout.replace('\\\n', ' ').split(':', 1)[1].split()[1:]


def missing(folder, source, defined, incdirs):
    """The shared runtime headers the source includes in this build that the game's build cannot find."""
    return sorted({n for n in listed(folder, source, defined, incdirs)
                   if not (folder / n).exists() and (SHARED / n).exists()})


@unittest.skipUnless(XCRUN, 'needs Xcode (xcrun clang): the games build only on a Mac')
class SharedRuntimeIncludes(unittest.TestCase):
    def test_every_game_finds_the_shared_headers_it_compiles(self):
        jobs = []
        for game in sorted((ROOT / 'games').iterdir()):
            if (game / 'runtime').is_dir():
                sets, incdirs = builds(game / 'Makefile')
                jobs += [(game, src, s, incdirs) for src in shared_sources(game / 'runtime') for s in sets]
        self.assertGreater(len(jobs), 20, 'hardly any game links a shared runtime source: the check would prove little')
        with ThreadPoolExecutor(8) as pool:
            found = list(pool.map(lambda j: (j, missing(*j)), jobs))
        problems = sorted({f'{g.name} ({" ".join(sorted(s)) or "plain build"}): {src.name} includes {n}, but '
                           f'games/{g.name}/runtime/{n} is missing: link it to ../../../shared/runtime/{n} as the other '
                           f'games do' for (g, src, s, _), names in found for n in names})
        self.assertEqual(problems, [], '\n'.join(problems))

    def test_a_missing_shared_header_is_found(self):
        """The check sees a missing link (the w3 case): a header that exists only in shared/runtime."""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'runtime').mkdir()
            src = folder / 'runtime' / 'probe.c'
            src.write_text('#include "thread_cpu.h"\n')
            self.assertEqual(missing(folder, src, frozenset(), []), ['thread_cpu.h'])
            (folder / 'runtime' / 'thread_cpu.h').symlink_to(SHARED / 'thread_cpu.h')
            self.assertEqual(missing(folder, src, frozenset(), []), [])

    def test_the_view_is_the_compilers(self):
        """A header behind another game's macro, or behind a setting a header turns off, asks nothing of the game."""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'runtime').mkdir()
            (folder / 'runtime' / 'mode.h').write_text('#define MOUSE_MODE 0\n')
            src = folder / 'runtime' / 'probe.c'
            src.write_text('#include "mode.h"\n#if GAME_A\n#include "only_a.h"\n#endif\n'
                           '#if MOUSE_MODE\n#include "mouse.h"\n#endif\n#include "everyone.h"\n')
            with_a = listed(folder, src, frozenset({'GAME_A'}), [])
            plain = listed(folder, src, frozenset(), [])
        self.assertEqual([n for n in with_a if not n.startswith('runtime/')], ['only_a.h', 'everyone.h'])
        self.assertEqual([n for n in plain if not n.startswith('runtime/')], ['everyone.h'])


if __name__ == '__main__':
    unittest.main()
