"""patch_sites.py: the sites the runtime and the rewriter patch themselves, read out of the C sources (no game data).

The known offsets below are the anchors: if a table moves in game_version.h / game_patches*.c / patch_nso.py and the
extraction stops following it, one of these fails instead of the build silently accepting a mod patch that lands on
a site the runtime writes over.
"""
import json
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'games/totk/scripts'))
import patch_sites            # noqa: E402

BUILD_ID_V0 = 'db0507f36b84200ac05f75d76ed5026f'      # the build ID patch_nso.py's tables are keyed on
SIGNED_BUILD_ID = '277178b7dba1b6d4949a84778d4abc58'  # the one SIGNED_TABLES is keyed on
NS2_BUILD_ID = '6fc84352f8ff29908d3e708f11be183a'     # Tears of the Kingdom, Nintendo Switch 2 Edition (games/totk2)
BW2_BUILD_ID = '417ada05f4c747cd9a2b408ff581a526'     # Breath of the Wild, Nintendo Switch 2 Edition (games/botw2)
OTHER = '00' * 16


def offsets(version, build_id=None):
    return {site.offset for site in patch_sites.sites(version, build_id)}


class Extraction(unittest.TestCase):
    def test_every_version_resolves_all_of_its_game_addr_names(self):
        patch_sites._unresolved.clear()
        for version in patch_sites.VERSIONS:
            patch_sites.sites(version, BUILD_ID_V0)
        self.assertEqual(sorted(patch_sites._unresolved), [], 'game_version.h no longer defines these sites')

    def test_v0_sites(self):
        found = offsets('v0', BUILD_ID_V0)
        self.assertIn(0x8f6c60, found)                  # 60 FPS, clamp (game_patches.c fps60_sites)
        self.assertIn(0x7a83f4, found)                  # real-time frame step
        self.assertIn(0xe996ac, found)                  # output resolution
        self.assertIn(0xc630c4, found)                  # render resolution
        self.assertIn(0x7b5988, found)                  # cloth/hair clock, the 1.0.0 table
        self.assertIn(0x7b6358, found)                  # ... and its shared update
        self.assertIn(0x12a1634, found)                 # the physics world's step count, both places
        self.assertIn(0x22b063c, found)
        self.assertNotIn(0x82192c, found)               # a 1.2.1 cloth address: not a site of 1.0.0
        self.assertNotIn(0x9d1e64, found)               # a 1.1.2 cloth address
        self.assertNotIn(0xce3fec + 1, found)           # only the instruction itself is a site

    def test_the_20_byte_build_id_the_build_passes_is_the_same_list(self):
        # mod_exefs.py reads the 20 bytes the runtime compares; the tables are keyed on the first 16, and the
        # rewriter's cuts must still arrive (a 40-hex id used to match nothing and silently drop them).
        for version in patch_sites.VERSIONS:
            self.assertEqual(offsets(version, BUILD_ID_V0), offsets(version, BUILD_ID_V0 + '00000000'))
        self.assertIn(0x8524c4, offsets('v0', BUILD_ID_V0 + '00000000'))      # CUTS: the video-memory budget word
        self.assertIn(0x1d53e80, offsets('v0', BUILD_ID_V0 + '00000000'))     # CUTS: a 17-byte cut

    def test_the_signed_jump_tables_are_reserved(self):
        # patch_nso.py 1.6.0/1.0.0 signed-table dispatch: a mod patch on the dispatch instruction or on the table it
        # reads moves a jump the rewriter relies on, and the rewriter's own assert would fire mid-rewrite.
        found = {(site.offset, site.size) for site in patch_sites.sites('v0', SIGNED_BUILD_ID)}
        # Every table in 1.4.3's block, not just the first: the dispatch with the 16 bytes patch_nso.py asserts with it,
        # and the offsets it jumps through (which may be negative - one table has -7264 among them).
        self.assertEqual(len(patch_sites.signed_table_sites(SIGNED_BUILD_ID)), 10)
        self.assertIn((0x393ba0, 0x14), found)          # IMG[dispatch-0x10:dispatch+4] is what the rewriter asserts
        self.assertIn((0x2d8626c, 24), found)           # the six signed offsets it jumps through
        self.assertIn((0x2d88e7c, 28), found)           # the table with negative offsets, 7 entries

    def test_the_switch_2_editions_dispatches_are_reserved_from_their_adr(self):
        # its adr is up to 28 bytes before the br: patch_nso.py checks every byte from the adr to the br, so all are reserved
        found = {(site.offset, site.size) for site in patch_sites.signed_table_sites(NS2_BUILD_ID)}
        self.assertEqual(len(found), 10)
        self.assertIn((0x5e928, 0x18), found)           # adr .. br x18 of 0x5e93c: six words
        self.assertIn((0x60f74, 0x20), found)           # ... of 0x60f90: eight
        self.assertIn((0x4f6888, 0x10), found)          # ... of 0x4f6894: four
        self.assertIn((0x2e8ebc8, 36), found)           # the nine offsets 0x5e93c jumps through

    def test_another_versions_block_is_not_reserved(self):
        # game_patches.c's ultrawide list is in the 1.2.1 branch only: a 1.0.0 / 1.1.2 mod patch there is unrelated
        # code and must not be refused with "the app patches this".
        self.assertNotIn(0xcb4b10, offsets('v0'))
        self.assertNotIn(0x12521cc, offsets('v0'))
        self.assertIn(0xcb4b10, offsets('v121'))        # ... and its own version still has it
        self.assertIn(0x19b36f0, offsets('v121'))

    def test_the_switch_2_editions_runtime_sites_come_from_its_table(self):
        """tk2 has no GAME_ADDR table or Patch rows: its runtime's sites are tk2_runtime_sites.txt (tests/test_tk2_patches.py
        keeps it equal to what the patches check or write), with the rewriter's own for its build."""
        table = [int(line, 16) for line in (ROOT / 'games/totk/scripts/tk2_runtime_sites.txt').read_text().splitlines()
                 if line.startswith('0x')]
        found = patch_sites.sites('tk2', NS2_BUILD_ID)
        offsets = {site.offset for site in found}
        self.assertTrue(set(table) <= offsets)
        for offset in (0xc0b22c, 0xc0b230, 0x6104c0, 0x3a32a8, 0x2a7e7a0):   # the swapchain's size, the canvas setter's entry, the physics steps
            self.assertIn(offset, offsets)
        self.assertEqual(len(found), len(set(table)) + len(patch_sites.signed_table_sites(NS2_BUILD_ID))
                         + len(patch_sites.rewriter_sites(NS2_BUILD_ID)))
        self.assertEqual(found, patch_sites.sites('tk2', NS2_BUILD_ID + '9593c8e6'))   # the 20 bytes the build passes

    def test_botw_switch_2_editions_runtime_sites_come_from_its_table(self):
        """bw2 has no GAME_ADDR table or Patch rows: its runtime's sites are bw2_runtime_sites.txt
        (tests/test_bw2_mod_sites.py keeps it equal to what bw2_patches.h and bw2_canvas.h check or write), with the
        rewriter's own for its build."""
        table = [int(line, 16) for line in (ROOT / 'games/totk/scripts/bw2_runtime_sites.txt').read_text().splitlines()
                 if line.startswith('0x')]
        found = patch_sites.sites('bw2', BW2_BUILD_ID)
        found_offsets = {site.offset for site in found}
        self.assertTrue(set(table) <= found_offsets)
        for offset in (0x1220, 0x52074, 0x252548, 0x8c9f68, 0x9eacc8, 0xb69760, 0xdb6df0, 0xdb6e20,
                       0xf36900, 0xf3da48, 0xf59070, 0x1125f68, 0x13cc988, 0x1400fa8, 0x16606d0):
            self.assertIn(offset, found_offsets, hex(offset))
        self.assertEqual(len(found), len(set(table)) + len(patch_sites.signed_table_sites(BW2_BUILD_ID))
                         + len(patch_sites.rewriter_sites(BW2_BUILD_ID)))
        self.assertEqual(found, patch_sites.sites('bw2', BW2_BUILD_ID + '00000000'))   # the 20 bytes the build passes

    def test_v121_sites_include_the_ultrawide_and_cloth_sites(self):
        found = offsets('v121', BUILD_ID_V0)
        self.assertIn(0x8f273c, found)                  # 0x8f6c60 in 1.2.1
        self.assertIn(0xcb4b10, found)                  # ultrawide stub site (aspect_install)
        self.assertIn(0x82192c, found)                  # the 1.2.1 cloth table
        self.assertIn(0x89822c, found)                  # its shared update
        self.assertIn(0xbda798, found)                  # the slow-motion bounce
        self.assertIn(0x12bd34c, found)                 # the physics world's step count, both places
        self.assertIn(0x232d1a4, found)

    def test_v143_uses_its_own_patch_source(self):
        found = offsets('v143', BUILD_ID_V0)
        self.assertIn(0x2db204, found)                  # 1.4.3's 60 FPS table
        self.assertIn(0x246eac, found)                  # 1.4.3's cloth veneer site
        self.assertIn(0x585e48, found)                  # render resolution
        self.assertIn(0x628c74, found)                  # ultrawide
        self.assertIn(0x14ca98, found)                  # the physics world's step count, both places
        self.assertIn(0x299f2c0, found)
        self.assertNotIn(0x8f6c60, found)               # game_patches.c is not compiled for 1.4.3

    def test_v143_sites_include_the_tables_it_shares_with_the_switch_2_edition(self):
        """effects_patch.h and totk_vr_headlook.h take 1.4.3's sites from tables of named fields (EffectsSites, TotkVrSites).
        A changed word of the effects page ends the app at the start (effects_install), so --mod has to refuse the mod."""
        found = offsets('v143', BUILD_ID_V0)
        lod = (0x7ad1c, 0x7c00c, 0x7c4b0, 0x7d4a8, 0x80f30, 0x1ee8474, 0x2870578, 0x287200c, 0x2872a30, 0x2874924, 0x2874cfc, 0x287f53c)
        for site in (*lod, *(site + 4 for site in lod),     # LOD distance, and the load after each site
                     0x628c30, 0x628c3c,                # render distance, field of view
                     0xf5998, 0xf59b8, 0x683604,        # shadow resolution, the sun's shadow size
                     0x1ec606c, 0x1ec6180,              # depth of field
                     0x628c38, 0x628c6c, 0xf599c, 0x683608, 0x1ec6070,          # words it only checks
                     0x6289a4, 0xbea74, 0xb33e8,        # the VR camera: its hook, the view setter's call and first word
                     0x6286d4, 0x6286e4, 0x628c14, 0x628c24, 0xb3438, 0x27d5438):   # the loads up to the camera, the projection
            self.assertIn(site, found, hex(site))
        vtable = {site.offset: site.size for site in patch_sites.sites('v143') if site.offset in (0x39023e0, 0x39023e0 + 0x58)}
        self.assertEqual(vtable, {0x39023e0: 8, 0x39023e0 + 0x58: 8})     # pointers of the projection's vtable
        self.assertNotIn(0xc9350, found)                # what the first of them points at: never read
        for site in (0x28e16c, 0x6e0704, 0x929208):     # the Switch 2 Edition's table (tk2_patches.h): not 1.4.3's
            self.assertNotIn(site, found, hex(site))

    def test_botw190_sites_follow_game_patches_botw_c(self):
        # Breath of the Wild 1.9.0: the rows {offset, word, ...} of the branch GAME_BOTW190 compiles, and nothing of 1.6.0's.
        found = offsets('botw190')
        for site in (0x151d484, 0x151d490,              # the VFR ratio (real-time frame step), first and last word
                     0x125f118, 0x1280ecc, 0x128106c,   # the fade, the UI step, the physics ratio
                     0xeb0f78, 0xeb0f88,                # the pad repeat count
                     0x12660c8,                         # the docked render size
                     0xc617e8, 0x15a01a0, 0x1d78198):   # GAME_ADDR sites of game_version.h's 1.9.0 block
            self.assertIn(site, found, hex(site))
        self.assertEqual({s.offset: s.size for s in patch_sites.sites('botw190')}[0x10edae0], 4 * 13)   # the ultrawide aspect writer, 13 instructions
        for word in (0x1266114, 0x1266118, 0x126611c):   # the phone's handheld render size, three instructions
            self.assertTrue(patch_sites.overlaps([(word, 4)], patch_sites.sites('botw190')), hex(word))
        self.assertNotIn(0x1c0120c, found)              # 1.6.0's VFR site: that branch is not compiled for 1.9.0
        self.assertNotIn(0x126e490, found)              # 1.6.0's pad loop
        self.assertNotIn(0x1821674, found)              # 1.6.0's render size
        self.assertNotIn(0x151d484 + 1, found)
        self.assertNotIn(0x12c1010, found)              # TOTK_JQ_CHECK's table: 1.6.0 addresses only
        self.assertNotIn(0x13a0508, found)

    def test_botw190_has_no_totk_sites(self):
        found = offsets('botw190')
        self.assertNotIn(0x8f6c60, found)               # TOTK 1.0.0 60 FPS
        self.assertNotIn(0xce3fec, found)               # the high-FPS bounce
        self.assertEqual(sorted(patch_sites._unresolved), [])

    def test_botw160_sites_follow_game_patches_botw_c(self):
        # Breath of the Wild 1.6.0: the branch GAME_BOTW160 compiles, its multi-word sequences whole, nothing of 1.9.0's.
        reserved = patch_sites.sites('botw160')
        found = {site.offset for site in reserved}
        for site in (0x1c0120c, 0x1c01218,              # the VFR ratio (real-time frame step), first and last word
                     0x1821564, 0x18522ec, 0x1618480,   # the fade, the UI step, the physics substeps
                     0x1214474,                         # the pause menu's countdown
                     0x1821674,                         # the docked render size
                     0xe53f8c, 0x2128690, 0x2c7ef90,    # GAME_ADDR sites of game_version.h's 1.6.0 block
                     0x182167c, 0x18216ac, 0x1804c44, 0xe53fa0,   # the output size's display-mode and heap checks
                     0x18216c8):                        # the phone's handheld render size (three instructions)
            self.assertIn(site, found, hex(site))
        sizes = {site.offset: site.size for site in reserved}
        for site in (0x1c59fa8, 0x1c59fb0, 0x1c5a00c, 0x1c5a010, 0x1c5a014, 0x1c5a018, 0x1c5a01c):   # the sound-link rate update
            self.assertTrue(patch_sites.overlaps([(site, 4)], reserved), hex(site))
        self.assertEqual(sizes[0x15c2118], 4 * 14)       # the ultrawide aspect writer, 14 instructions rewritten in place
        self.assertTrue(patch_sites.overlaps([(0x15c2118 + 4 * 13, 4)], reserved))   # its last word, the aspect store
        self.assertFalse(patch_sites.overlaps([(0x15c2118 + 4 * 14, 4)], reserved))
        for word in (0x18216cc, 0x18216d0):
            self.assertTrue(patch_sites.overlaps([(word, 4)], reserved), hex(word))
        self.assertEqual(sizes[0x126e490], 4 * 38)      # the pad loop, 38 instructions rewritten in place
        self.assertEqual(sizes[0x1214474], 4 * 9)       # the menu countdown, 9 instructions
        for site in (0xe563dc, 0x1805028):              # the output size's initialisers: movz, and the movk 12 bytes on
            self.assertEqual(sizes[site], 16, hex(site))
        self.assertTrue(patch_sites.overlaps([(0x126e490 + 4 * 37, 4)], reserved))   # its last word
        self.assertFalse(patch_sites.overlaps([(0x126e490 + 4 * 38, 4)], reserved))
        for site in (0x151d484, 0x12660c8, 0xeb0f78, 0xc617e8):   # 1.9.0's VFR, render size, pad count, GAME_ADDR
            self.assertNotIn(site, found, hex(site))
        self.assertNotIn(0x8f6c60, found)               # TOTK 1.0.0 60 FPS

    def test_upstreams_botw_sites_are_reserved(self):
        # The sites upstream's runtime (821ce8c8) patches that game_patches_botw.c here does not carry: BOTW_UPSTREAM lists
        # them whole (first and last byte in, the byte after out), and each version gets its own.
        expected = {
            'botw190': {0xc33730: 8, 0xc33678: 12, 0x124eef8: 16, 0x10edad0: 16, 0x10edad8: 4, 0xeb48ac: 4,   # blend, shadow, FOV (the load is 4 of the 16)
                        0x71c: 4, 0x12660d0: 8, 0xc61f28: 4,                                                          # the native-size block
                        0x12660d8: 4, 0x126610c - 4: 4},                                                        # its docked branch, checked whole
            'botw160': {0xdde044: 16, 0xdddfe4: 4, 0xdde090: 4},                                                # the camera blend
        }
        for version, sites in expected.items():
            reserved = patch_sites.sites(version)
            for offset, size in sites.items():
                for edit in (offset, offset + size - 1):
                    self.assertTrue(patch_sites.overlaps([(edit, 1)], reserved), (version, hex(edit)))
        reserved = patch_sites.sites('botw190')
        for after in (0x124eef8 + 16, 0xc33738, 0x10edad0 - 1):   # the byte past the shadow moves and the blend, the one before the FOV load
            self.assertFalse(patch_sites.overlaps([(after, 1)], reserved), hex(after))
        self.assertFalse(patch_sites.overlaps([(0xdde044 + 16, 1)], patch_sites.sites('botw160')))
        self.assertFalse(patch_sites.overlaps([(0xdde044, 4)], patch_sites.sites('botw190')))   # 1.6.0's blend is not 1.9.0's
        self.assertFalse(patch_sites.overlaps([(0xc33730, 4)], patch_sites.sites('botw160')))   # nor the other way
        self.assertEqual(sorted(patch_sites.BOTW_UPSTREAM), ['botw160', 'botw190'])

    def test_botw_sites_skip_the_runtime_copy_of_the_list(self):
        # g_pchtxt_reserved is TOTK_PCHTXT's copy of this list: its rows are not sites, or the parity test checks itself.
        text = 'static const struct { uint32_t off, size; } g_pchtxt_reserved[] = {\n    {0x40, 0x4},\n};\nx = {0x80u, 1};\n'
        self.assertEqual([site.offset for site in patch_sites.botw_sites(text, 't.c', set())], [0x80])

    def test_the_botw_branch_is_chosen_by_the_macros(self):
        text = '#ifdef A\none\n#else\ntwo\n#endif\n#ifndef A\nthree\n#endif\n#if defined(B)\nfour\n#elif C\nfive\n#endif\n#if X > 1\nsix\n#endif\n'
        kept = lambda defined: {line for line in patch_sites.compiled_text(text, defined).split() if line.isalpha()}
        self.assertEqual(kept({'A'}), {'one', 'five', 'six'})      # an #elif is not evaluated: its sites are reserved
        self.assertEqual(kept({'B'}), {'two', 'three', 'four', 'five', 'six'})
        self.assertEqual(kept(set()), {'two', 'three', 'five', 'six'})
        self.assertEqual(patch_sites.compiled_text(text, {'A'}).count('\n'), text.count('\n'))      # line numbers stay

    def test_rewriter_tables_need_the_build_id(self):
        without = offsets('v0')
        with_id = offsets('v0', BUILD_ID_V0)
        self.assertNotIn(0x8524c4, without)
        self.assertIn(0x8524c4, with_id)                # CUTS: the video-memory budget word
        self.assertIn(0x1d53e80, with_id)               # CUTS: a 17-byte cut
        self.assertIn(0xb1dc60, with_id)                # OBS: an observation gate
        self.assertIn(0xe12d8c, with_id)                # PARAMS: an output-resolution parameter site
        self.assertNotIn(0x8524c4, offsets('v0', OTHER))

    def test_a_cut_keeps_its_length(self):
        found = {site.offset: site for site in patch_sites.sites('v0', BUILD_ID_V0)}
        self.assertEqual(found[0x1d53e80].size, 17)
        self.assertEqual(found[0x8524c4].size, 4)

    def test_instruction_words_are_not_sites(self):
        for version in patch_sites.VERSIONS:
            found = offsets(version, BUILD_ID_V0)
            for word in (0x1e220020, 0x6b08015f, 0x7100055f, 0xd280f008):
                self.assertNotIn(word, found, f'{version}: an instruction word was read as an address')

    def test_sites_are_sorted_and_unique(self):
        found = patch_sites.sites('v121', BUILD_ID_V0)
        self.assertEqual(found, sorted(found, key=lambda site: (site.offset, site.size)))
        self.assertEqual(len({(site.offset, site.size) for site in found}), len(found))

    def test_overlaps(self):
        reserved = patch_sites.sites('v121', BUILD_ID_V0)
        self.assertTrue(patch_sites.overlaps([(0x8f273c, 4)], reserved))
        self.assertTrue(patch_sites.overlaps([(0x8f273a, 4)], reserved))        # half on each side
        self.assertFalse(patch_sites.overlaps([(0x8f2744, 4)], reserved))
        self.assertFalse(patch_sites.overlaps([], reserved))

    def test_the_command_line_prints_json(self):
        done = subprocess.run([sys.executable, str(ROOT/'games/totk/scripts/patch_sites.py'),
                               '--version', 'v121', '--json'], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        listed = json.loads(done.stdout)
        self.assertIn('0x8f273c', [site['offset'] for site in listed])
        self.assertTrue(all(site['size'] > 0 for site in listed))


if __name__ == '__main__':
    unittest.main()
