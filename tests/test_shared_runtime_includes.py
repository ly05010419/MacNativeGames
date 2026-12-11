"""Every game that compiles a shared runtime source finds the shared headers that source includes.

A game compiles a shared source through a link in its own runtime folder (games/<game>/runtime/threads.c ->
../../../shared/runtime/threads.c). The compiler looks for a quoted include first in the folder of the path it was given,
games/<game>/runtime, so each shared header the source includes needs a link there too (or a folder the game's Makefile
passes with -I). c60f7938 made the shared threads.c include thread_cpu.h and linked the header for six of the seven games
that compile it; The Witcher 3 stopped building ("'thread_cpu.h' file not found").

Only what the game compiles counts, so the game's view comes from the compiler's own preprocessor (clang -MM -MG in the
game's folder): a header behind another game's GAME_ guard, or behind a setting the game leaves off (GAMEPAD_MOUSE_MODE,
which gamepad_core.h defaults to 0), asks nothing of the game. With -MG a header the compiler cannot find is listed as
written in the include instead of failing; one of those that is a shared runtime header is a missing link.

The flags are those of the game's real compiles, read from its Makefile (builds()): each clang command of a recipe whose
own text, or rule when it compiles $^ or $<, names runtime/*.c or *.m sources (a tests/ probe aside), with its -D, -I and
-std flags, make variables expanded and a flag a make function builds left out; the sources it names are checked in that
view. A pattern rule <dir>/%.o: % compiles the sources of the list its objects are made from (OBJECTS :=
$(patsubst %,<dir>/%.o,$(SOURCES)): Pokémon Scarlet / Violet's runtime, every game's graphics layer); a command that
names sources only inside such a $(patsubst ...) links their objects and compiles nothing. A game built once per game
version (VERSION_DEFINE := -D<prefix>$(shell echo $(VERSION) | tr a-z A-Z) on its
compile, VERSIONS := v103 ...: Octopath Traveler 0, Pokémon Scarlet / Violet, Xenoblade 3, whose game_version.h stops
without it) is checked in each version. The first version guessed the views instead (no GAME_ macro, then each GAME_ macro
of the Makefile alone): it reported xcx on a branch where xcx compiles every file with GAME_XCX=1, and never checked oot's
runtime the way oot compiles it (GAME_NS2 and GAME_OOT together)."""
import re
import shutil
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from fnmatch import fnmatchcase
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHARED = ROOT / 'shared' / 'runtime'
CLANG = re.compile(r'(?:xcrun clang|\$\(CLANG\))(?!\+\+)(?=\s)')   # as tests/test_game_define.py reads a compile
ASSIGN = re.compile(r'^([A-Za-z_][A-Za-z0-9_]*)\s*([:?+]?)=\s*(.*)$')
RULE = re.compile(r'^([^\t#][^=]*?):(?!=)(.*)$')
SOURCE = re.compile(r'(?<![\w/.$-])runtime/[\w*.-]*\.[cm]\b')
FILTER_OUT = re.compile(r'\$\(filter-out\s+([^,]*),')
OBJECTS = re.compile(r'^\$\(patsubst\s+%,\s*(.+?)/%\.o\s*,\s*\$\(([A-Za-z_][A-Za-z0-9_]*)\)\s*\)$')
PATTERN_RULE = re.compile(r'^\s*(.+?)/%\.o\s*$')
FLAG = re.compile(r'(?<!\S)-(D|I|std=|fobjc-arc)(\S*)')
VERSIONS = re.compile(r'^VERSIONS\s*:?=\s*(.+?)\s*$', re.M)
VERSION_DEFINE = re.compile(r'^VERSION_DEFINE\s*:?=\s*(.*?)\s*$', re.M)
VERSION_MACRO = re.compile(r'^-D(\w+)\$\(shell echo \$\(VERSION\) \| tr a-z A-Z\)$')
XCRUN = shutil.which('xcrun')


def shared_sources(runtime):
    """The game's runtime sources (.c, .m) that are links to a shared runtime source."""
    return [p for p in sorted(runtime.iterdir())
            if p.suffix in ('.c', '.m') and p.is_symlink() and SHARED in p.resolve().parents]


def records(text):
    """The Makefile's lines, a line ending in a backslash joined with the next; a comment cut off as make does, except
    in a recipe (the shell reads those)."""
    out, cur = [], ''
    for line in text.split('\n'):
        if line.endswith('\\'):
            cur += line[:-1] + ' '
            continue
        rec, cur = cur + line, ''
        out.append(rec if rec.startswith('\t') else re.sub(r'(?<!\\)#.*', '', rec))
    return out


def assignments(text):
    """Each variable's value (the last assignment; += appends)."""
    values = {}
    for rec in records(text):
        m = ASSIGN.match(rec)
        if m:
            name, op, value = m.groups()
            values[name] = f'{values.get(name, "")} {value}' if op == '+' else value
    return values


def expand(text, values, depth=0):
    """$(NAME) replaced by the variable's value, recursively; make functions ($(shell ...), $(filter-out ...)) stay."""
    if depth > 8:
        return text
    return re.sub(r'\$\(([A-Za-z_][A-Za-z0-9_]*)\)', lambda m: expand(values.get(m.group(1), ''), values, depth + 1),
                  text)


def without_patsubst(text):
    """The text with every $(patsubst ...) call taken out (what it makes are other names: objects, not sources)."""
    out, at = [], 0
    while (start := text.find('$(patsubst ', at)) >= 0:
        out.append(text[at:start])
        depth, end = 0, start + 1
        while end < len(text):
            depth += {'(': 1, ')': -1}.get(text[end], 0)
            if depth == 0:
                break
            end += 1
        at = end + 1
    return ''.join(out) + text[at:]


def rule_sources(target, prereqs, values, objects):
    """What a rule's $< and $^ name: for a pattern rule <dir>/%.o: % the sources its objects are made from, else its
    prerequisites."""
    pattern = PATTERN_RULE.match(expand(target, values))
    if pattern and prereqs.split()[:1] == ['%']:
        return expand(f'$({objects[pattern.group(1)]})', values) if pattern.group(1) in objects else ''
    return expand(prereqs, values)


def version_macros(text, name):
    """(prefix, [macros]) of a Makefile that builds once per game version, (None, []) for one that does not."""
    define = VERSION_DEFINE.search(text)
    if not define:
        return None, []
    macro, versions = VERSION_MACRO.match(define.group(1)), VERSIONS.search(text)
    if not macro or not versions:
        raise AssertionError(f'{name}: VERSION_DEFINE := {define.group(1)} with VERSIONS {"missing" if not versions else "set"}: '
                             f'not the form this test reads (-D<prefix>$(shell echo $(VERSION) | tr a-z A-Z) and '
                             f'VERSIONS := v...): teach builds() the new form')
    return macro.group(1), [macro.group(1) + v.upper() for v in versions.group(1).split()]


def builds(makefile):
    """[(sources, left out, flags)]: per compile of runtime sources in the Makefile (see the module text), the runtime
    sources it names and those a $(filter-out ...) leaves out (patterns, as fnmatch reads them), and the flags of its
    view; once per game version when the compile carries VERSION_DEFINE."""
    text = makefile.read_text(errors='replace')
    values = assignments(text)
    objects = {expand(m.group(1), values): m.group(2)
               for m in (OBJECTS.match(v.strip()) for v in values.values()) if m}   # object folder -> source list
    prefix, versions = version_macros(text, makefile.parent.name)
    views, prereqs = [], ''
    for rec in records(text):
        if not rec.startswith('\t'):
            rule = RULE.match(rec)
            if rule and not ASSIGN.match(rec):
                prereqs = rule_sources(rule.group(1), rule.group(2), values, objects)
            continue
        command = expand(rec, values)
        if not CLANG.search(rec) and not CLANG.search(command):   # $(CLANG) (CLANG ?= clang) or xcrun clang
            continue
        named = without_patsubst(command) + (' ' + prereqs if re.search(r'\$[\^<+?]', rec) else '')
        if 'tests/' in named:
            continue
        sources = sorted(set(SOURCE.findall(FILTER_OUT.sub(' ', named))))
        if not sources:
            continue
        left_out = sorted(set(SOURCE.findall(' '.join(FILTER_OUT.findall(named)))))
        flags = [f'-{kind}{value}' for kind, value in FLAG.findall(command) if not set(value) & set('$"\'()')]
        made = [flags + [f'-D{v}'] for v in versions] if prefix and f'-D{prefix}$(shell echo' in command else [flags]
        views += [view for view in ((sources, left_out, f) for f in made) if view not in views]
    return views


def compiled_in(view, source):
    """Whether the view's compile builds this runtime source."""
    sources, left_out, _ = view
    name = f'runtime/{source.name}'
    return any(fnmatchcase(name, p) for p in sources) and not any(fnmatchcase(name, p) for p in left_out)


def listed(folder, source, flags):
    """What the preprocessor lists for the source compiled in folder: found headers as paths, missing ones as written."""
    lang = 'objective-c' if source.suffix == '.m' else 'c'
    args = [XCRUN, 'clang', '-MM', '-MG', '-x', lang]
    args += [] if any(f.startswith('-std=') for f in flags) else ['-std=gnu11']
    args += [f for f in flags if lang == 'objective-c' or f != '-fobjc-arc'] + [str(source.relative_to(folder))]
    result = subprocess.run(args, cwd=folder, capture_output=True, text=True, errors='replace')
    if result.returncode:
        raise RuntimeError(f'{folder.name}: clang -MM -MG {" ".join(flags)} {source.name} failed: '
                           f'{result.stderr.strip()[:400]}')
    return result.stdout.replace('\\\n', ' ').split(':', 1)[1].split()[1:]


def missing(folder, source, flags):
    """The shared runtime headers the source includes in this view that the game's build cannot find."""
    return sorted({n for n in listed(folder, source, flags) if not (folder / n).exists() and (SHARED / n).exists()})


def defines(flags):
    return ' '.join(f for f in flags if f.startswith('-D')) or 'no -D'


@unittest.skipUnless(XCRUN, 'needs Xcode (xcrun clang): the games build only on a Mac')
class SharedRuntimeIncludes(unittest.TestCase):
    def test_every_game_finds_the_shared_headers_it_compiles(self):
        jobs, unread = [], []
        for game in sorted((ROOT / 'games').iterdir()):
            sources = shared_sources(game / 'runtime') if (game / 'runtime').is_dir() else []
            if not sources:
                continue
            views = builds(game / 'Makefile') if (game / 'Makefile').is_file() else []
            if not views:
                unread.append(f'{game.name}: links shared runtime sources, but no compile of runtime sources is read '
                              f'from its Makefile: teach builds() its form')
            jobs += [(game, src, view[2]) for view in views for src in sources if compiled_in(view, src)]
        self.assertEqual(unread, [], '\n'.join(unread))
        self.assertGreater(len(jobs), 20, 'hardly any game links a shared runtime source: the check would prove little')
        with ThreadPoolExecutor(8) as pool:
            found = list(pool.map(lambda j: (j, missing(*j)), jobs))
        problems = sorted({f'{g.name} ({defines(flags)}): {src.name} includes {n}, but games/{g.name}/runtime/{n} is '
                           f'missing: link it to ../../../shared/runtime/{n} as the other games do'
                           for (g, src, flags), names in found for n in names})
        self.assertEqual(problems, [], '\n'.join(problems))

    def test_a_missing_shared_header_is_found(self):
        """The check sees a missing link (the w3 case): a header that exists only in shared/runtime."""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'runtime').mkdir()
            src = folder / 'runtime' / 'probe.c'
            src.write_text('#include "thread_cpu.h"\n')
            self.assertEqual(missing(folder, src, []), ['thread_cpu.h'])
            (folder / 'runtime' / 'thread_cpu.h').symlink_to(SHARED / 'thread_cpu.h')
            self.assertEqual(missing(folder, src, []), [])

    def test_the_view_is_the_compilers(self):
        """A header behind another game's macro, or behind a setting a header turns off, asks nothing of the game."""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / 'runtime').mkdir()
            (folder / 'runtime' / 'mode.h').write_text('#define MOUSE_MODE 0\n')
            src = folder / 'runtime' / 'probe.c'
            src.write_text('#include "mode.h"\n#if GAME_A\n#include "only_a.h"\n#endif\n'
                           '#if MOUSE_MODE\n#include "mouse.h"\n#endif\n#include "everyone.h"\n')
            with_a = listed(folder, src, ['-DGAME_A=1'])
            plain = listed(folder, src, [])
        self.assertEqual([n for n in with_a if not n.startswith('runtime/')], ['only_a.h', 'everyone.h'])
        self.assertEqual([n for n in plain if not n.startswith('runtime/')], ['everyone.h'])


class MakefileViews(unittest.TestCase):
    def views(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            makefile = Path(tmp) / 'Makefile'
            makefile.write_text(text)
            return builds(makefile)

    def test_the_views_are_the_compiles_of_runtime_sources(self):
        views = self.views(
            'GAME_DEFINE := -DGAME_X=1   # on every compile (tests/test_game_define.py)\nOUT := build\n'
            'RUNTIME_SRC := $(filter-out runtime/frontend_ios.m,$(wildcard runtime/*.c runtime/*.m))\n'
            'GFX_FLAGS := -std=gnu11 -DGAME_X=1 -fobjc-arc -Igfx\n'
            '$(OUT)/game: $(RUNTIME_SRC)\n\txcrun clang -std=c11 $(GAME_DEFINE) -DOTHER=1 \\\n'
            '\t  -Iinc -I"$(OUT)" $(if $(V),-DVERBOSE=1) $(RUNTIME_SRC) -o $@\n'
            '$(OUT)/gfx.o: gfx/a.m\n\txcrun clang $(GFX_FLAGS) -c $< -o $@\n'
            'probe: tests/p.c runtime/threads.c\n\txcrun clang -DPROBE=1 $^ -o $@\n'
            'one: runtime/threads.c\n\txcrun clang -DONE=1 $^ -o $@\n'
            'CLANG ?= clang\ntwo: runtime/two.c\n\t$(CLANG) $(GAME_DEFINE) -c $< -o $@\n')
        self.assertEqual(views, [(['runtime/*.c', 'runtime/*.m'], ['runtime/frontend_ios.m'],
                                  ['-std=c11', '-DGAME_X=1', '-DOTHER=1', '-Iinc']),
                                 (['runtime/threads.c'], [], ['-DONE=1']),
                                 (['runtime/two.c'], [], ['-DGAME_X=1'])])
        self.assertTrue(compiled_in(views[0], Path('runtime/gamepad.m')))
        self.assertFalse(compiled_in(views[0], Path('runtime/frontend_ios.m')))
        self.assertFalse(compiled_in(views[1], Path('runtime/gamepad.m')))

    def test_a_pattern_rule_compiles_the_sources_its_objects_come_from(self):
        views = self.views(
            'RUNTIME_SRC := $(wildcard runtime/*.c)\nGFX_SRC := $(wildcard gfx/*.m)\nOUT := build\n'
            'RUNTIME_OBJECTS := $(patsubst %,$(OUT)/rt/%.o,$(RUNTIME_SRC))\n'
            'GFX_OBJECTS := $(patsubst %,$(OUT)/gfx/%.o,$(GFX_SRC))\n'
            '$(OUT)/rt/%.o: % Makefile | gen\n\txcrun clang -DRT=1 -c "$<" -o "$@"\n'
            '$(OUT)/gfx/%.o: % Makefile\n\txcrun clang -DGFX=1 -c "$<" -o "$@"\n'
            '$(OUT)/game: $(RUNTIME_OBJECTS) $(GFX_OBJECTS)\n'
            '\txcrun clang -DLINK=1 $(RUNTIME_OBJECTS) $(GFX_OBJECTS) -o $@\n')
        self.assertEqual(views, [(['runtime/*.c'], [], ['-DRT=1'])])

    def test_a_game_built_per_version_is_checked_in_each(self):
        text = 'VERSIONS := v103 v105\nVERSION_DEFINE := -DOT0_GAME_$(shell echo $(VERSION) | tr a-z A-Z)\n'
        self.assertEqual(version_macros(text, 'probe'), ('OT0_GAME_', ['OT0_GAME_V103', 'OT0_GAME_V105']))
        self.assertEqual(version_macros('CFLAGS := -O2\n', 'probe'), (None, []))
        views = self.views(text + 'all: runtime/a.c\n\txcrun clang $(VERSION_DEFINE) $^ -o $@\n'
                                  'other: runtime/b.c\n\txcrun clang -DB=1 $^ -o $@\n')
        self.assertEqual(views, [(['runtime/a.c'], [], ['-DOT0_GAME_V103']), (['runtime/a.c'], [], ['-DOT0_GAME_V105']),
                                 (['runtime/b.c'], [], ['-DB=1'])])

    def test_a_form_it_cannot_read_stops_the_check(self):
        with self.assertRaises(AssertionError):
            version_macros('VERSIONS := v1\nVERSION_DEFINE := -DX_$(VERSION)\n', 'probe')
        with self.assertRaises(AssertionError):
            version_macros('VERSION_DEFINE := -DX_$(shell echo $(VERSION) | tr a-z A-Z)\n', 'probe')


if __name__ == '__main__':
    unittest.main()
