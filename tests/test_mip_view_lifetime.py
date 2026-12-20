"""A mip-chain view lets its texture go: the production cache, on real Metal textures. No game data, no game slot (no GPU work)."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
COPIES = ("games/totk", "games/fefw")   # every other game links games/totk's file

PROBE = r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
static uint64_t g_sub_serial = 1, g_mip_views_made, g_mip_views_let_go;
static NSMutableArray *retired;
static void defer_obj_unref(id o) { [retired addObject:o]; }
/* PRODUCTION */
static int failed;
static void require(int ok, const char *why) { if (!ok) { printf("FAIL %s\n", why); failed = 1; } }
static int alive(id __weak *p) { @autoreleasepool { return *p != nil; } }
static id<MTLTexture> take(id<MTLTexture> root, NSUInteger from) {
    return mip_view_take(root, root.pixelFormat, MTLTextureType2D, NSMakeRange(from, 1), NSMakeRange(0, 1));
}
static void submit(int n) { while (n--) { g_sub_serial++; @autoreleasepool { mip_views_sweep(); } } }
int main(void) { @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice(); if (!device) return 77;
    retired = [NSMutableArray array];
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:64 mipmapped:YES];
    d.usage = MTLTextureUsageShaderRead;
    enum { N = 40 };
    static __weak id roots[N];
    id<MTLTexture> kept; uint64_t rid = 0;
    @autoreleasepool {
        kept = [device newTextureWithDescriptor:d]; rid = take(kept, 1).gpuResourceID._impl;
        require(take(kept, 2).gpuResourceID._impl != rid, "another level is another view");
        require(take(kept, 1).gpuResourceID._impl == rid, "the same view again is the same object");
    }
    for (int i = 0; i < N; i++) {   // a texture the game uploads anew all the time: each root is used once and replaced
        @autoreleasepool { id<MTLTexture> root = [device newTextureWithDescriptor:d]; roots[i] = root; take(root, 1); }
        for (int k = 0; k < 8; k++) { @autoreleasepool { require(take(kept, 1).gpuResourceID._impl == rid, "a view in use is never made anew"); } submit(1); }
    }
    int waiting = 0; for (int i = 0; i < N; i++) waiting += alive(&roots[i]);
    require(waiting == N, "a view let go waits for the submissions that used it");
    @autoreleasepool { [retired removeAllObjects]; }
    int left = 0; for (int i = 0; i < N; i++) left += alive(&roots[i]);
    printf("replaced textures still held: %d of %d\n", left, N);
    require(left <= 17, "replaced textures are released");   // used within the last 128 submissions, 8 to a texture
    submit(128); @autoreleasepool { [retired removeAllObjects]; }
    left = 0; for (int i = 0; i < N; i++) left += alive(&roots[i]);
    require(!left && !g_mip_views.count, "nothing stays once no pass uses it");
    require(g_mip_views_made == g_mip_views_let_go, "every view made is let go");
} return failed; }
'''


def production(source):
    start = source.index("@interface NvMipView")
    return source[start:source.index("/* A mip-chain pass:", start)]


@unittest.skipUnless(sys.platform == "darwin", "requires Metal on Apple platforms")
class MipViewLifetime(unittest.TestCase):
    def run_probe(self, code):
        with tempfile.TemporaryDirectory() as tmp:
            probe, binary = Path(tmp, "probe.m"), Path(tmp, "probe")
            probe.write_text(PROBE.replace("/* PRODUCTION */", code))
            subprocess.run(["xcrun", "clang", "-fobjc-arc", "-fsanitize=address,undefined", "-Wall", "-Werror", "-framework", "Foundation",
                            "-framework", "Metal", str(probe), "-o", str(binary)], check=True)
            p = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        if p.returncode == 77:
            self.skipTest("no Metal device")
        return p

    def test_a_replaced_texture_is_released(self):
        for game in COPIES:
            with self.subTest(game=game):
                code = production((ROOT / game / "third_party/d2r_gfx/gfx/nvn/nvn_mtl.m").read_text())
                p = self.run_probe(code)
                self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
                kept = self.run_probe(code.replace("if (g_sub_serial & 63) return;", "return;"))   # without the sweep
                self.assertIn("FAIL replaced textures are released", kept.stdout)

    def test_the_sweep_runs_and_views_are_not_registered(self):
        for game in COPIES:
            with self.subTest(game=game):
                source = (ROOT / game / "third_party/d2r_gfx/gfx/nvn/nvn_mtl.m").read_text()
                self.assertEqual(source.count("    mip_views_sweep();\n"), 1)
                view = source[source.index("@interface NvMipView"):source.index("static uint8_t g_args_dirty[6]")]
                self.assertNotIn("res_add(", view)   # its root is resident; a registration of its own was never removed


if __name__ == "__main__":
    unittest.main()
