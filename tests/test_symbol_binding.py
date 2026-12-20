"""Which definition a game module's symbol reference binds to: rtld's rule, in shared/runtime/symbol_bind.h, for every
loader (#2546, 2026-12-13).

On the Switch, rtld binds a reference to a symbol of default visibility to the first module in load order (main, subsdk0..,
sdk) that defines it, even when the referring module defines it too; hidden and protected symbols stay in their module
(oss-rtld, ISC: librtld/source/ModuleObject.cpp TryResolveSymbol, ld.cpp lookup_global_auto). Our loaders bound a module's
own definition first. In Tears of the Kingdom, Nintendo Switch 2 Edition, that split the movie library's
HeapMemoryManager::GetInstance()::instance into two copies (subsdk0's and the SDK's): the SDK read the movie allocator from
TLS slot 29, the adapter had stored it in slot 0, MediaExtractor::Initialize returned 0x3ed00 and the blood moon movie
ended the game. Measured in the game with mscan breakpoints (bm8, bm9b, bm10 in issues_lessons.md 2026-12-13).

The program below links the header with three modules and checks each case; the source checks keep every loader on it."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'shared/runtime/symbol_bind.h'
LOADERS = ['games/totk/runtime/loader.c', 'games/oot/runtime/loader.c', 'games/fefw/runtime/loader.c',
           'shared/runtime/loader.c']

PROGRAM = r'''
#include "symbol_bind.h"
#include <stdio.h>

/* three modules in load order and the names each defines (with its visibility) */
typedef struct { const char *name; unsigned binding, visibility; } Def;
typedef struct { const char *module; const Def *defs; unsigned count; uintptr_t base; } Mod;
static const Def main_defs[] = {{"_Znwm", 2, 0}, {"_init", 1, 3}, {"_ZTISt9exception", 1, 0}, {"helper", 0, 0}};
static const Def subsdk0_defs[] = {{"instance", 2, 0}, {"_init", 1, 3}};
static const Def sdk_defs[] = {{"instance", 2, 0}, {"_Znwm", 2, 0}, {"_init", 1, 3}, {"_ZTISt9exception", 1, 0}, {"only_sdk", 1, 0},
                               {"helper", 0, 0}};
static const Mod mods[] = {{"main", main_defs, 4, 0x10000}, {"subsdk0", subsdk0_defs, 2, 0x20000}, {"sdk", sdk_defs, 6, 0x30000}};

static void *address(unsigned m, unsigned i) { return (void *)(mods[m].base + 0x100 * i); }
static void *global(const char *name) {   /* the loaders' runtime_symbol: the first module in load order, LOCAL skipped */
    for (unsigned m = 0; m < 3; m++)
        for (unsigned i = 0; i < mods[m].count; i++)
            if (mods[m].defs[i].binding && !strcmp(mods[m].defs[i].name, name)) return address(m, i);
    return NULL;
}
static void *bind_in(unsigned m, const char *name) {   /* module m's reference to name, as relocate binds it */
    for (unsigned i = 0; i < mods[m].count; i++)
        if (!strcmp(mods[m].defs[i].name, name))
            return symbol_bind(1, mods[m].defs[i].binding, mods[m].defs[i].visibility, address(m, i), global, name);
    return symbol_bind(0, 1, 0, NULL, global, name);
}

static uint8_t image[0x400];
static void put32(unsigned at, uint32_t v) { memcpy(image + at, &v, 4); }
static void put64(unsigned at, uint64_t v) { memcpy(image + at, &v, 8); }
/* MOD0 at 0x10, its dynamic section at 0x300 (DT_SYMTAB 0x100, DT_SYMENT), three dynamic symbols at 0x100 */
static void make(const char *magic, uint64_t syment, int terminated) {
    memset(image, 0, sizeof image);
    put32(4, 0x10);
    memcpy(image + 0x10, magic, 4);
    put32(0x14, 0x300 - 0x10);
    put64(0x300, 6); put64(0x308, 0x100);
    put64(0x310, 11); put64(0x318, syment);
    if (!terminated) for (unsigned at = 0x320; at < sizeof image; at += 16) put64(at, 1);
    put64(0x100 + 24 + 8, 0x40);
    image[0x100 + 48 + 5] = 3; put64(0x100 + 48 + 8, 0x80);
}

static int failed;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok" : "FAIL", what); failed |= !ok; }

int main(void) {
    check(bind_in(2, "instance") == address(1, 0), "sdk's weak instance binds subsdk0's (the movie allocator's TLS slot, #2546)");
    check(bind_in(2, "instance") != address(2, 0), "sdk's instance is not its own copy");
    check(bind_in(1, "instance") == address(1, 0), "subsdk0's instance is its own (no module before it defines one)");
    check(bind_in(2, "_Znwm") == address(0, 0), "sdk's weak operator new binds main's (Bayonetta 3)");
    check(bind_in(2, "_ZTISt9exception") == address(0, 2), "a global definition in sdk also yields to main's");
    check(bind_in(2, "_init") == address(2, 2), "a protected symbol stays in its module (sdk's _init)");
    check(bind_in(1, "_init") == address(1, 1), "subsdk0's protected _init is its own");
    check(bind_in(2, "only_sdk") == address(2, 4), "a name only sdk defines binds sdk's");
    check(bind_in(0, "instance") == address(1, 0), "main's import binds the first definer");
    check(bind_in(2, "missing") == NULL, "an undefined name binds nothing (the loader decides by the binding)");
    check(bind_in(2, "helper") == address(2, 5), "a LOCAL definition stays its module's own (as ro_host.c binds an NRO's)");
    check(bind_in(0, "helper") == address(0, 3), "main's LOCAL helper is its own");
    check(bind_in(1, "helper") == NULL, "another module's LOCAL definition is not found by the lookup");

    uint64_t value;
    make("MOD0", 24, 1);
    const uint8_t *table = symbol_table_of(image, sizeof image, 0x200, 3);   /* image_end: the loaders' key_off */
    check(table == image + 0x100, "symbol_table_of finds DT_SYMTAB through MOD0 and the dynamic section");
    check(table && symbol_visibility(table, 1, &value) == 0 && value == 0x40, "entry 1: default visibility, its value");
    check(table && symbol_visibility(table, 2, &value) == 3 && value == 0x80, "entry 2: protected, its value");
    check(symbol_table_of(image, sizeof image, 0x200, 6) != NULL, "a table that ends before the data segment");
    check(symbol_table_of(image, sizeof image, 0x200, 11) == NULL, "a table that would run into the data segment");
    check(symbol_table_of(image, sizeof image, 0x80, 1) == NULL, "a table past the start of the data segment");
    make("MODX", 24, 1);
    check(symbol_table_of(image, sizeof image, 0x200, 3) == NULL, "no MOD0 header");
    make("MOD0", 16, 1);
    check(symbol_table_of(image, sizeof image, 0x200, 3) == NULL, "DT_SYMENT other than 24");
    make("MOD0", 24, 0);
    check(symbol_table_of(image, sizeof image, 0x200, 3) == NULL, "a dynamic section without DT_NULL");
    return failed;
}
'''


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'builds a Mac program')
class Rule(unittest.TestCase):
    def test_rtld_rule(self):
        folder = Path(tempfile.mkdtemp(prefix='symbol-bind-'))
        try:
            (folder / 'main.c').write_text(PROGRAM)
            subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{HEADER.parent}',
                            str(folder / 'main.c'), '-o', str(folder / 'bind')], check=True)
            run = subprocess.run([str(folder / 'bind')], capture_output=True, text=True, timeout=30)
        finally:
            shutil.rmtree(folder, ignore_errors=True)
        failures = [line for line in run.stdout.splitlines() if not line.startswith('ok ')]
        self.assertEqual((run.returncode, failures), (0, []), run.stdout)
        self.assertEqual(run.stdout.count('ok '), 22)


def relocate_bodies(text):
    """Each `static void relocate(Module *m) {` body, to the closing brace at the start of a line."""
    return [m.group(0) for m in re.finditer(r'static void relocate\(Module \*m\) \{.*?\n\}', text, re.S)]


class EveryLoader(unittest.TestCase):
    def test_each_relocate_binds_by_the_rule(self):
        for path in LOADERS:
            text = (ROOT / path).read_text()
            bodies = relocate_bodies(text)
            with self.subTest(loader=path):
                self.assertIn('#include "symbol_bind.h"', text)
                self.assertTrue(bodies, 'no relocate() found')
                for body in bodies:
                    self.assertIn('symbol_table_of(m->base,m->key_off,m->data_off,m->nsym)', body)
                    self.assertIn('symbol_bind(s->defined,s->binding,visibility,own,runtime_symbol,s->name)', body)
                    self.assertIn('need(value==s->value,"module dynamic symbol table differs from the game tables")', body)

    def test_relocate_copies(self):
        # every game's copy of relocate: games/totk, games/oot, games/fefw one each, shared/runtime/loader.c one per branch
        counts = {path: len(relocate_bodies((ROOT / path).read_text())) for path in LOADERS}
        self.assertEqual(counts, {'games/totk/runtime/loader.c': 1, 'games/oot/runtime/loader.c': 1,
                                  'games/fefw/runtime/loader.c': 1, 'shared/runtime/loader.c': 23})

    def test_no_own_copy_first(self):
        # the rules this replaced: own definition first (every loader), part of rtld's rule in six ports (weak only:
        # Unicorn Overlord; LOCAL own and the rest by lookup: Luigi's Mansion 3, Ori; non-LOCAL by lookup first: Age of
        # Calamity, Persona 5 Royal, The Witcher 3)
        old = ['s->defined?(s->value<m->key_off?m->base+s->value:NULL):runtime_symbol(s->name)',
               's->defined&&s->binding!=2?(s->value<m->key_off?m->base+s->value:NULL):runtime_symbol(s->name)',
               'if(!p&&s->defined&&s->binding==0)p=', 'if(!p&&s->defined&&s->binding!=0)p=runtime_symbol(s->name)']
        for path in LOADERS:
            text = (ROOT / path).read_text()
            for rule in old:
                with self.subTest(loader=path, rule=rule):
                    self.assertNotIn(rule, text)

    def test_lookup_skips_local_definitions(self):
        # rtld's lookup_global_auto takes a definition only when its binding is not LOCAL
        for path in LOADERS:
            text = (ROOT / path).read_text()
            with self.subTest(loader=path):
                self.assertNotIn('for(unsigned i=1;i<m->nsym;i++)if(m->symbols[i].defined) {', text)
                self.assertIn('for(unsigned i=1;i<m->nsym;i++)if(m->symbols[i].defined&&m->symbols[i].binding) {', text)

    def test_every_game_runtime_has_the_header(self):
        # a loader included through a game's runtime folder (a link to shared/runtime/loader.c or its own) finds
        # "symbol_bind.h" next to it
        target = HEADER.resolve()
        for runtime in sorted(ROOT.glob('games/*/runtime')):
            loader = runtime / 'loader.c'
            if not loader.exists() or '#include "symbol_bind.h"' not in loader.read_text():
                continue
            with self.subTest(runtime=str(runtime.relative_to(ROOT))):
                self.assertEqual((runtime / 'symbol_bind.h').resolve(), target)


if __name__ == '__main__':
    unittest.main()
