"""A texture description that follows its storage keeps its own channel selectors (#2484, 2026-12-09).

Breath of the Wild 1.9.0, inventory: for one frame in a few hundred the next page's first column showed unfaded. The
game fades that column into the picture behind the menu with a full-screen draw that samples a copy of that picture
through a texture object of its own over the copy's storage. It finalises the object before the draw is replayed, and
its next frame initialises other objects at the same storage: the copy's render target, a temporary, then the object the
next frame's draw names. A pool slot whose object was finalised follows its storage to the texture living there
(tex_by_id_p in the shared graphics layer), and took that texture's whole description, channel selectors included:
when the replay looked the slot up after the render target or the temporary was initialised and before the sampled
object was, the draw read the copy through the wrong channels: the object is registered with red, green, blue, one,
the render target and the temporary have red, green, blue, alpha. Measured with the texture lifetime log
(DM_NVN_LIFELOG) and the picture trigger (TOTK_ANOMALY_SPARSE) on one build, the inventory opened eight times: with
TOTK_REG_FOLLOW_OWN=0 the trigger reported 174 pictures in 3,387 frames of the open inventory, each at the sixth column
and each a frame whose lookup had followed to the render target or the temporary; with the rule none in 4,393 frames,
242 of which had such a lookup (issues_lessons.md, 2026-12-09).

On hardware the slot's entry (storage address, format, selectors) is written at registration and finalising the object
changes none of it, so the slot keeps the selectors it was registered with; the texture living at the storage only
tells where the bytes are. Breath of the Wild's second follow path, for the descriptions recorded commands hold
(botw_tex_follow), follows the same rule.

The Metal texture of the live serial can then be made from a description with a follower's selectors: tex_desc puts
them in the descriptor of a texture that is only sampled (block-compressed formats). Every slot still reads through
its own selectors because a slot whose selectors differ from the Metal texture's gets a view, and a view's swizzle
replaces its parent's (measured on Apple M6, macOS 27). The probe's last case and TOTK_PROBE_NEGATIVE=2 hold that.

Changing this back needs the same measurement: TOTK_REG_FOLLOW_OWN=0 is the behaviour before, and the game log counts
the lookups that met other selectors ("has channel selectors ... the registration ...").

The probe needs a built runtime and the player's game tables, which no checkout holds: set MNG_TOTK_PROBE (a
totk-native binary of games/totk, any version), MNG_TOTK_REWRITTEN (its rewritten/<version> folder) and
MNG_TOTK_GAME_DATA (its build/game-data/<version> folder).
"""
import json
import os
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[1]
NVN = REPO / 'games/totk/third_party/d2r_gfx/gfx/nvn'
PROBE = 'probe-gpu-reg-follow'


class FollowedDescriptionsKeepTheirSelectors(unittest.TestCase):
    def setUp(self):
        self.src = (NVN / 'nvn_mtl.m').read_text()

    def body(self, start, length=4000):
        return self.src[self.src.index(start):][:length]

    def test_a_pool_slot_keeps_its_selectors_when_it_follows_its_storage(self):
        follow = self.body('int dead = !ser_same && rp->t.mem && serial_is_dead(rp->t.serial);')
        keep, take = follow.index('follow_keeps_selectors(&rp->t, &live)'), follow.index('rp->t = live;')
        self.assertLess(keep, take, 'the slot\'s own selectors are written into the live description before the slot takes it')
        self.assertEqual(follow.count('rp->t = live;'), 1)

    def test_a_recorded_commands_description_keeps_them_too(self):
        follow = self.body('void botw_tex_follow(const void *tv) {', 3200)
        keep = follow.index('follow_keeps_selectors(t, &live)')
        self.assertLess(keep, follow.index('dm_nvn_pin_rekey(t, &live)'))
        self.assertLess(keep, follow.index('*t = live;'))

    def test_the_rule_writes_all_four_selectors_and_is_on_by_default(self):
        rule = self.body('static int follow_keeps_selectors(const tex_t *own, tex_t *live) {', 700)
        for channel in 'rgba':
            self.assertIn(f'live->d.swizzle_{channel} = own->d.swizzle_{channel};', rule)
        self.assertIn('if (other && reg_follow_own())', rule)
        self.assertRegex(self.src, r'getenv\("TOTK_REG_FOLLOW_OWN"\); v = !\(e && !atoi\(e\)\);',
                         'on unless TOTK_REG_FOLLOW_OWN=0 (see this file\'s docstring before changing the default)')

    def test_a_slot_gets_a_view_whenever_the_metal_texture_has_other_selectors(self):
        # the Metal texture may have been made through a follower: the slot's own selectors go on its view
        lookup = self.body('static void *tex_by_id_p(int tid) {', 12000)
        self.assertRegex(lookup, r'int need_swz = tex_swizzle_sel\(&r\.t, [^;]*\|\| \(!swizzle_eq\(base\.swizzle, MTLTextureSwizzleChannelsDefault\) && g_reg_follow_negative != 2\);')
        self.assertLess(lookup.index('treg_t r = *rp;'), lookup.index('int need_swz = '), 'the selectors of the slot as it was looked up')
        self.assertEqual(len(re.findall(r'g_reg_follow_negative = ', self.src)), 1, 'only the probe sets the negative control')

    def test_no_other_place_takes_a_live_textures_description(self):
        # every use of the live-texture table goes through the rule; a new one must too
        users = [m.start() for m in re.finditer(r'nvn_tex_live_at\(', self.src)]
        calls = [at for at in users if 'extern int nvn_tex_live_at' not in self.src[at - 20:at + 60]]
        self.assertEqual(len(calls), 2, 'a new follow path: make it keep the description\'s selectors, then count it here')
        for at in calls:
            self.assertIn('follow_keeps_selectors(', self.src[at:at + 3200])

    def test_the_probe_stays_wired_in(self):
        self.assertIn('int mtl_probe_reg_follow(void) {', self.src)
        self.assertIn('if (which == 2) g_reg_follow_negative = 2; else if (negative) setenv("TOTK_REG_FOLLOW_OWN", "0", 1);', self.src)
        self.assertIn('int mtl_probe_reg_follow(void);', (NVN / 'nvn_mtl.h').read_text())
        self.assertIn(f'!strcmp(which, "{PROBE}") ? mtl_probe_reg_follow()', (REPO / 'games/totk/runtime/gpu_path_probe.m').read_text())
        self.assertIn(f'!strcmp(argv[2],"{PROBE}")', (REPO / 'games/totk/runtime/loader.c').read_text())
        self.assertEqual((REPO / 'games/totk/Makefile').read_text().count(f' {PROBE} '), 2, 'the .PHONY list and the rule')


@unittest.skipUnless(all(os.environ.get(k) for k in ('MNG_TOTK_PROBE', 'MNG_TOTK_REWRITTEN', 'MNG_TOTK_GAME_DATA')),
                     'requires a built games/totk runtime and its game tables (see the docstring)')
class SlotReadOnTheGpu(unittest.TestCase):
    def run_probe(self, **switches):
        env = dict(os.environ, **switches, TOTK_GAME_DATA=os.environ['MNG_TOTK_GAME_DATA'], TOTK_HEADLESS='1',
                   MTL_DEBUG_LAYER='1', MTL_DEBUG_LAYER_ERROR_MODE='assert',
                   TOTK_SLOT_OWNER='claude', TOTK_SLOT_PURPOSE='reg-follow regression probe', TOTK_SLOT_EXPECT_S='60')
        for name in ('TOTK_PROBE_NEGATIVE', 'TOTK_REG_FOLLOW_OWN'):
            if name not in switches:
                env.pop(name, None)
        result = subprocess.run([os.environ['MNG_TOTK_PROBE'], os.environ['MNG_TOTK_REWRITTEN'], PROBE],
                                env=env, capture_output=True, text=True, timeout=120)
        return result, result.stdout + result.stderr

    def test_the_slot_reads_through_its_own_selectors_at_every_moment_of_the_frame(self):
        result, log = self.run_probe()
        self.assertEqual(result.returncode, 0, log[-6000:])
        records = [json.loads(line) for line in log.splitlines() if line.startswith('{"status":')]
        self.assertTrue(records, log[-6000:])
        self.assertEqual((records[-1]['status'], records[-1]['probe']), ('pass', PROBE))
        self.assertGreaterEqual(records[-1]['checked'], 8 * 256 + 7)
        self.assertIn('the slot keeps its own', log, 'the lookup that met other selectors is reported')

    def test_taking_the_live_textures_selectors_is_caught(self):
        result, log = self.run_probe(TOTK_PROBE_NEGATIVE='1')
        self.assertNotEqual(result.returncode, 0, 'the behaviour before the fix must fail the probe')
        self.assertIn("the next frame's render target living at the storage: texel 0 reads 0x996633 through the slot, want 0xff336699", log)
        self.assertNotIn('"status":"pass"', log)

    def test_a_slot_that_takes_a_texture_made_with_a_followers_selectors_as_it_is_is_caught(self):
        result, log = self.run_probe(TOTK_PROBE_NEGATIVE='2')
        self.assertNotEqual(result.returncode, 0, 'the texture\'s own slot must not read through the follower\'s selectors')
        self.assertIn('that texture through its own slot: texel 0 reads 0xff31659c through the slot, want 0x409c6531', log)
        self.assertNotIn('"status":"pass"', log)


if __name__ == '__main__':
    unittest.main()
