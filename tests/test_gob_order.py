"""The order of a GOB's 16-byte pieces is each texture's own, from its NVN2 device (tests/gob_order_probe.m).

Tears of the Kingdom, Nintendo Switch 2 Edition gives nvnDeviceBuilderSetFlags 0x10000 (its run log: "device flags 0x10000")
and its textures are the Switch 1 game's files in the Tegra X1's order; the layer chose the Switch 2's order for every
texture of a Switch 2 build, which put the pieces of its hearts and ground in the wrong places (2026-12-10). The flag's
meaning was found by seedds/nxnative (a3e5ec1e3, MIT) in the NVN2 drivers: device bit 16 goes into texture descriptor word
2 bit 24 and the driver's CPU copies follow it. These checks fail if the order goes back to a build switch, if a texture
stops taking its device's, or if the CPU code and the Metal kernels disagree in either order."""
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx'
SHARED_TEX = ROOT / 'shared/third_party/d2r_gfx/gfx/tex'
# Every copy of the layer that builds Switch 2 games: games/totk (Bananza, Pokopia, Tears of the Kingdom NS2; Ocarina of
# Time links it) and Fire Emblem's own copy.
NS2_LAYERS = [ROOT / 'games/totk/third_party/d2r_gfx/gfx', ROOT / 'games/fefw/third_party/d2r_gfx/gfx']


@unittest.skipUnless(sys.platform == 'darwin', 'Metal and the layer build on macOS')
class GobOrderProbe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.binary = pathlib.Path(cls.tmp.name) / 'gob-order'
        args = ['xcrun', 'clang', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-fobjc-arc',
                '-I', str(GFX / 'nvn'), '-I', str(GFX / 'tex'), str(ROOT / 'tests/gob_order_probe.m'),
                str(GFX / 'nvn/nvn_tex.c'), str(GFX / 'tex/nvn_deswizzle.c'), str(GFX / 'tex/nvn_deswizzle_gpu.m'),
                '-framework', 'Foundation', '-framework', 'Metal', '-o', str(cls.binary)]
        cls.build = subprocess.run(args, capture_output=True, text=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_mode(self, mode):
        self.assertEqual(self.build.returncode, 0, self.build.stderr)
        run = subprocess.run([str(self.binary), mode], capture_output=True, text=True, timeout=120)
        if run.returncode == 77:
            self.skipTest(f'{mode}: {run.stdout.strip()}')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn(f'{mode}: pass', run.stdout)

    def test_cpu_orders(self):
        """Device rule, both orders by hand over a GOB, the bit 5 / 6 exchange, swizzle and deswizzle per texture."""
        self.run_mode('cpu')

    def test_metal_kernels_match_the_cpu(self):
        """The untiling and texel-region kernels (Metal 3 encoders) give the CPU's bytes in both orders."""
        self.run_mode('gpu3')

    def test_metal4_upload_encoder_matches_the_cpu(self):
        """The Metal 4 untiling encoder, the one the game's texture uploads use, gives the CPU's bytes in both orders."""
        self.run_mode('gpu4')


class GobOrderIsPerTexture(unittest.TestCase):
    def test_no_build_switch_picks_the_order(self):
        """The order comes from the texture (nvn_texdesc.gob_switch2), not from GAME_NS2: no copy of the tiling code in
        any game picks it by the build, and every Switch 2 build's is the one that follows the texture."""
        copies = [ROOT / 'shared/third_party/d2r_gfx/gfx/tex/nvn_deswizzle.c',
                  *sorted(ROOT.glob('games/*/third_party/d2r_gfx/gfx/tex/nvn_deswizzle.c')),
                  *sorted(ROOT.glob('games/*/third_party/d2r_gfx/gfx/tex/nvn_deswizzle_gpu.m'))]
        for path in copies:
            self.assertNotIn('GAME_NS2', path.read_text(), f'{path}: the order inside a GOB is the texture\'s, not the build\'s')
        for layer in NS2_LAYERS:
            self.assertEqual((layer / 'tex/nvn_deswizzle.c').resolve(), copies[0].resolve(), f'{layer}: the shared tiling code')
            self.assertIn('d->gob_switch2', (layer / 'tex/nvn_deswizzle.c').read_text())

    def test_every_gpu_encoder_passes_the_texture_order(self):
        for layer in NS2_LAYERS:
            text = (layer / 'tex/nvn_deswizzle_gpu.m').read_text()
            self.assertEqual(text.count('d->gob_switch2'), 3, f'{layer}: the untile, Metal 4 untile and region encoders')
            self.assertEqual(len(re.findall(r'uint [^;"]*\bs2; \};', text)), 2, f'{layer}: both kernel parameter structs carry s2')

    def test_textures_take_their_device_order(self):
        """TextureInitialize sets the order from the texture's device in a Switch 2 build; the device's flags are logged."""
        for layer in NS2_LAYERS:
            text = (layer / 'nvn/hle_nvn.c').read_text()
            init = text[text.index('NVN(nvnTextureInitialize,'):]
            init = init[:init.index('\nNVN(')]
            self.assertIn('o->d.gob_switch2 = tex_gob_switch2(s);', init, f'{layer}: a texture takes its device\'s order')
            helper = text[text.index('static unsigned tex_gob_switch2(const tex_builder_t *s) {'):]
            helper = helper[:helper.index('\n}\n')]
            self.assertRegex(helper, r'#ifdef GAME_NS2[\s\S]*return [^;]*nvn_gob_switch2_of_device\(dev->flags\)[^;]*;'
                                     r'\s*#else\s*\(void\)s;\s*return 0;\s*#endif',
                             f'{layer}: a Switch 2 build asks the device, a Switch build has the Tegra X1\'s order')
            device = text[text.index('NVN(nvnDeviceInitialize,'):]
            device = device[:device.index('\nNVN(')]
            self.assertIn('device flags %#x', device, f'{layer}: the device flags are in every Switch 2 game\'s log')
        header = (ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/nvn_tex.h').read_text()
        self.assertIn('#define NVN2_DEVICE_FLAG_X1_GOB 0x10000u', header)


if __name__ == '__main__':
    unittest.main()
