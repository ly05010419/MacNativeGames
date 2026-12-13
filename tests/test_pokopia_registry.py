"""Pokopia's named-resource registry walk (shared/runtime/pokopia_registry.h) on a B-tree laid out as the game's
lookup reads it (main+0x1fdf8a0): keys at +16i, values at +8+16i, children at +0x120, count at +0x1b8."""
import pathlib, subprocess, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = r'''
#include "pokopia_registry.h"
#include <stdio.h>
#include <stdlib.h>
typedef struct { unsigned char b[0x1c0]; } node;
static node *mk(void) { return calloc(1, sizeof(node)); }
static void put(node *n, unsigned i, uint32_t key, uintptr_t value) { memcpy(n->b + 16 * i, &key, 4); memcpy(n->b + 8 + 16 * i, &value, 8); }
static void child(node *n, unsigned i, node *c) { uintptr_t v = (uintptr_t)c; memcpy(n->b + 0x120 + 8 * i, &v, 8); }
static void count(node *n, uint32_t c) { memcpy(n->b + 0x1b8, &c, 4); }
/* an entry's value: +0x8 the reference; a reference: +0x8 the cached handle */
static uintptr_t value_for(uintptr_t handle) {
    uintptr_t *ref = calloc(6, 8), *value = calloc(2, 8);
    ref[1] = handle; value[1] = (uintptr_t)ref; return (uintptr_t)value;
}
static uintptr_t ref_of(uintptr_t value) { uintptr_t r; memcpy(&r, (void *)(value + 8), 8); return r; }
int main(void) {
    pokopia_registry_item out[16];
    pokopia_registry_count c = pokopia_registry_read(0, out, 16);
    if (c.entries || c.listed || c.nodes || c.bad) return 1;
    /* root {100, 200}; leaves {10, 50} | {150} | {250, 300}; 50 and 250 hold nothing */
    node *root = mk(), *l0 = mk(), *l1 = mk(), *l2 = mk();
    const uint32_t keys[7] = {10, 50, 100, 150, 200, 250, 300};   /* keys[i] holds values[i] */
    const uintptr_t handles[7] = {0x1010, 0, 0x1100, 0x1150, 0x1200, 0, 0x1300};
    uintptr_t values[7];
    for (unsigned i = 0; i < 7; i++) values[i] = value_for(handles[i]);
    put(l0, 0, keys[0], values[0]); put(l0, 1, keys[1], values[1]); count(l0, 2);
    put(l1, 0, keys[3], values[3]); count(l1, 1);
    put(l2, 0, keys[5], values[5]); put(l2, 1, keys[6], values[6]); count(l2, 2);
    put(root, 0, keys[2], values[2]); put(root, 1, keys[4], values[4]); count(root, 2);
    child(root, 0, l0); child(root, 1, l1); child(root, 2, l2);
    c = pokopia_registry_read((uintptr_t)root, out, 16);
    /* listed: the names whose reference caches a handle (50 and 250 hold none), in key order */
    const uint32_t cached[5] = {10, 100, 150, 200, 300};
    const uintptr_t cached_handles[5] = {0x1010, 0x1100, 0x1150, 0x1200, 0x1300};
    const unsigned cached_at[5] = {0, 2, 3, 4, 6};
    if (c.entries != 7 || c.cached != 5 || c.listed != 5 || c.nodes != 4 || c.bad) return 2;
    for (unsigned i = 0; i < 5; i++)
        if (out[i].key != cached[i] || out[i].handle != cached_handles[i] || out[i].ref != ref_of(values[cached_at[i]])) return 10 + i;
    /* fewer slots than handles: the first ones, every name and handle counted */
    c = pokopia_registry_read((uintptr_t)root, out, 3);
    if (c.entries != 7 || c.cached != 5 || c.listed != 3 || out[2].key != 150) return 3;
    /* counting only */
    c = pokopia_registry_read((uintptr_t)root, 0, 0);
    if (c.entries != 7 || c.cached != 5 || c.listed != 0) return 34;
    /* a node that claims 19 entries is not read */
    count(l1, 19);
    c = pokopia_registry_read((uintptr_t)root, out, 16);
    if (c.bad != 1 || c.entries != 6 || c.cached != 4 || c.nodes != 3 || out[2].key != 200) return 4;
    count(l1, 1);
    /* a chain deeper than POKOPIA_REGISTRY_DEPTH stops there */
    node *chain[POKOPIA_REGISTRY_DEPTH + 2];
    for (unsigned i = 0; i < POKOPIA_REGISTRY_DEPTH + 2; i++) { chain[i] = mk(); put(chain[i], 0, 1000 + i, value_for(0x5000 + i)); count(chain[i], 1); }
    for (unsigned i = 0; i + 1 < POKOPIA_REGISTRY_DEPTH + 2; i++) child(chain[i], 0, chain[i + 1]);
    c = pokopia_registry_read((uintptr_t)chain[0], out, 16);
    if (c.nodes != POKOPIA_REGISTRY_DEPTH || c.bad != 1 || c.entries != POKOPIA_REGISTRY_DEPTH || c.cached != POKOPIA_REGISTRY_DEPTH) return 5;
    /* deepest first: the chain's keys come out from the deepest read node up */
    if (out[0].key != 1000 + POKOPIA_REGISTRY_DEPTH - 1 || out[POKOPIA_REGISTRY_DEPTH - 1].key != 1000) return 35;
    /* an entry whose value is 0 is counted, not listed */
    put(l1, 0, 150, 0);
    c = pokopia_registry_read((uintptr_t)root, out, 16);
    if (c.entries != 7 || c.cached != 4 || out[2].key != 200) return 6;
    put(l1, 0, 150, values[3]);
    /* find, in key order */
    c = pokopia_registry_read((uintptr_t)root, out, 16);
    for (unsigned i = 0; i < 5; i++) { const pokopia_registry_item *f = pokopia_registry_find(out, c.listed, cached[i]); if (!f || f->key != cached[i]) return 20 + i; }
    if (pokopia_registry_find(out, c.listed, 50) || pokopia_registry_find(out, c.listed, 301) || pokopia_registry_find(out, 0, 10)) return 7;
    /* a render target made for 2560x1440 (descriptor +0x10: width, +0x12: height) */
    const uint32_t made = 2560u | 1440u << 16;
    if (pokopia_texture_stale(made, (uint64_t)1440 << 32 | 2560)) return 40;
    if (!pokopia_texture_stale(made, (uint64_t)1080 << 32 | 1920) || !pokopia_texture_stale(made, (uint64_t)1440 << 32 | 3360) ||
        !pokopia_texture_stale(made, (uint64_t)1080 << 32 | 2560)) return 41;
    /* the four makers that set up a descriptor, and no other */
    if (!pokopia_texture_maker(0xd3d620) || !pokopia_texture_maker(0xd3e040) || !pokopia_texture_maker(0xd3ee60) || !pokopia_texture_maker(0xd3f780)) return 42;
    if (pokopia_texture_maker(0x895284) || pokopia_texture_maker(0xd3d624) || pokopia_texture_maker(0)) return 43;
    /* what a rebuild did to a name */
    const pokopia_registry_item none = {1, 0x10, 0}, a = {1, 0x10, 0xa0}, a2 = {1, 0x10, 0xa0}, b = {1, 0x10, 0xb0};
    if (pokopia_registry_kind(&a, &a2) != POKOPIA_REG_REUSED) return 8;
    if (pokopia_registry_kind(&none, &a) != POKOPIA_REG_MADE || pokopia_registry_kind(0, &a) != POKOPIA_REG_MADE) return 9;
    if (pokopia_registry_kind(&a, &b) != POKOPIA_REG_REPLACED) return 30;
    if (pokopia_registry_kind(&a, &none) != POKOPIA_REG_DROPPED || pokopia_registry_kind(&a, 0) != POKOPIA_REG_DROPPED) return 31;
    if (pokopia_registry_kind(&none, &none) != POKOPIA_REG_EMPTY || pokopia_registry_kind(0, 0) != POKOPIA_REG_EMPTY) return 32;
    if (strcmp(pokopia_registry_kind_name(POKOPIA_REG_REUSED), "reused") || strcmp(pokopia_registry_kind_name(99), "?")) return 33;
    return 0;
}
'''


class RegistryWalk(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'darwin', 'cc from the Xcode command line tools')
    def test_walk_order_limits_and_kinds(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / 'registry.c'
            exe = pathlib.Path(d) / 'registry'
            c.write_text(SOURCE)
            built = subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'games/totk/runtime'), str(c), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, f'check {result.returncode} failed')

    def test_runtime_reads_the_registry_only_when_asked(self):
        text = (ROOT / 'games/totk/runtime/game_patches_ns2.c').read_text()
        self.assertIn('#include "pokopia_registry.h"', text)
        self.assertIn('getenv("TOTK_LIVE_GRAPH_REGISTRY")', text)
        # the walk follows the lookup the game uses: verified 2.0.1 words for its lock, root, node layout and reference
        for word in ('{0x1fdf8e8,0xf94176a8}', '{0x1fdf908,0xf9409108}', '{0x1fdf910,0xb941b909}', '{0x1fdf924,0xb85f814d}',
                     '{0x1fdf98c,0xf94006f7}', 'pokopia_call(0x1fdf8d8,0x1fe5460)', 'pokopia_call(0x1fdf96c,0x1fe557c)'):
            self.assertIn(word, text)
        self.assertIn('if(pokopia_registry_on){', text)
        self.assertIn('if(pokopia_registry_on&&holder)pokopia_registry_compare', text)

    def test_rebuild_makes_render_targets_for_its_size(self):
        """A rebuild must not take render targets made for another render size (12-13, pkp-registry-2: the 3360 graph
        took the boot's 2560 targets and the game crashed; the 1920 graph took them and drew at 0.75)."""
        text = (ROOT / 'games/totk/runtime/game_patches_ns2.c').read_text()
        build = text[text.index('static uintptr_t pokopia_graph_build('):]
        build = build[:build.index('\n}\n')]
        size = build.index('memcpy((void *)(rc+0x658),&extent,8);')
        detach = build.index('if(pokopia_detach_on)pokopia_graph_detach(sys,ctx,extent);')
        create = build.index('pokopia_graph_create(')
        self.assertLess(size, detach, 'the render context has the new size before the registry forgets the old targets')
        self.assertLess(detach, create, 'the old targets are forgotten before the build resolves them')
        self.assertIn('static int pokopia_detach_on=1;', text)
        self.assertIn('getenv("TOTK_LIVE_GRAPH_DETACH")', text)
        # what the rule rests on, verified 2.0.1 words: the descriptor's recorded size and vtable, its four callers'
        # render-size arguments and render context, the reference lock and the game's own detach
        for word in ('{0x24d2d74,0x79002008}', '{0x24d2db4,0x79002408}', '{0x24d2d8c,0xf9465d29}', '{0x24d2dbc,0x91004128}',
                     'pokopia_call(0xd3dc80,0x24d2d58)', 'pokopia_call(0xd3e3d0,0x24d2d58)', 'pokopia_call(0xd3f490,0x24d2d58)',
                     'pokopia_call(0xd3fbb4,0x24d2d58)', '{0xd3dc40,0xb9465aca}', '{0xd3e39c,0xb9465b69}', '{0xd3f450,0xb9465b6a}',
                     '{0xd3fb80,0xb9465b29}', '{0xd3d7d0,0xf9407b16}', '{0xd3e1d0,0xf9407a9b}', '{0xd3f020,0xf9407adb}',
                     '{0xd3f918,0xf9407a99}', '{0xd3dcb0,0xf9001675}', '{0x1ffa9ec,0x88eafec9}', '{0x1ffaac8,0x88e9feca}',
                     '{0x1ff91b8,0xf900067f}', 'pokopia_call(0x1feb9e4,0x1ff9178)'):
            self.assertIn(word, text)
        detach_fn = text[text.index('static void pokopia_graph_detach('):]
        detach_fn = detach_fn[:detach_fn.index('\n}\n')]
        # each reference under its lock, the cache checked again inside it, all under the registry's read lock
        order = [detach_fn.index(x) for x in ('pokopia_registry_lock(sys+0x2f0,ctx);', 'pokopia_ref_lock(e->ref);',
                                              'pokopia_graph_word(e->ref+8)==e->handle', 'pokopia_graph_unref(sys,e->ref);',
                                              'pokopia_ref_unlock(e->ref);', 'pokopia_registry_unlock(sys+0x2f0);')]
        self.assertEqual(order, sorted(order))


    def test_rebuild_logs_the_render_target_memory(self):
        """12-13, pkp-pool-1: the 3360 rebuild failed because the render-target pool was full; each rebuild logs that
        pool's use before the build, after it, after the switch, 1 s and 5 s later."""
        text = (ROOT / 'games/totk/runtime/game_patches_ns2.c').read_text()
        reader = text[text.index('static pokopia_pool pokopia_pool_now('):]
        reader = reader[:reader.index('\n}\n')]
        for read in ('rc+0x18', 'dev+0x4778', 'mgr+0x20', 'mgr+0x140+0x58', 'mgr+0x140+0x60', 'pool+0x10'):
            self.assertIn(read, reader)
        # the 2.0.1 words those reads rest on
        for word in ('{0xd3f0ac,0xf9400f79}', '{0x179e294,0xf9669ea8}', '{0x11300fc,0x5288ef0a}', '{0x112e398,0xf9405000}',
                     '{0x17a5c44,0xf9402c00}', '{0x17a5bd0,0xf9002e68}', '{0x17a5bdc,0xf9003268}'):
            self.assertIn(word, text)
        submit = text[text.index('const pokopia_pool pool_before=pokopia_pool_now(rc);'):]
        order = [submit.index(x) for x in ('pokopia_graph_build(sys,ctx,rc,extent,&passes);', 'const pokopia_pool pool_built=pokopia_pool_now(rc);',
                                           'pokopia_graph_switch(sys,ctx,holder);', 'const pokopia_pool pool_switched=pokopia_pool_now(rc);')]
        self.assertEqual(order, sorted(order))
        self.assertIn('pokopia_pool_later_ns[1]=pokopia_graph_switched_ns+5000000000ULL;', text)
        # the committed size is built once the old graph's targets are counted back: what the pool says then is logged
        host = text[text.index('static void pokopia_graph_submit(uintptr_t sys,uintptr_t ctx) {'):]
        host = host[:host.index('\n}\n')]
        gate = host.index('if(stage==POKOPIA_SIZE_DRAIN){   /* the old graph\'s render targets are counted back: what the pool says */')
        self.assertLess(gate, host.index('const pokopia_pool pool_before=pokopia_pool_now(rc);'))
        self.assertIn("pokopia_mb(pokopia_change.switched_used)", host)
        self.assertNotIn('TOTK_LIVE_GRAPH_POOL_MB', text)   # 12-13, pkp-pool4g-1 / -2: a larger pool, the game exits at init


if __name__ == '__main__':
    unittest.main()
