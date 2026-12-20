"""Exercise the production TAA pass selector on real Metal attachment descriptors."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Metal attachment descriptors')
class ForwardScene(unittest.TestCase):
    def test_production_history_and_defaults(self):
        with tempfile.TemporaryDirectory() as folder:
            for game in ('splr', 'totk'):
                binary = Path(folder) / game
                build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                    *(['-DGAME_SPLR=1'] if game == 'splr' else []), '-I' + str(NVN),
                    str(ROOT / 'tests/taa_resize_probe.m'), '-framework', 'Foundation', '-framework', 'Metal',
                    '-framework', 'MetalFX', '-o', str(binary)], capture_output=True, text=True, timeout=90)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_TAA')}
                for overrides, expected in (({}, '1 1' if game == 'splr' else '0 0'),
                                            ({'TOTK_TAA': '0', 'TOTK_TAA_FAST': '0'}, '0 0'),
                                            ({'TOTK_TAA': '1', 'TOTK_TAA_FAST': '0'}, '1 0')):
                    run = subprocess.run([str(binary), 'defaults'], env={**env, **overrides},
                                         capture_output=True, text=True, timeout=15)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertEqual(run.stdout.strip(), expected)
                if game == 'splr':
                    outputs = [Path(folder) / name for name in ('separate', 'fused')]
                    for mode, output in enumerate(outputs):
                        run = subprocess.run([str(binary), str(mode), str(output)], env=env,
                                             capture_output=True, text=True, timeout=30)
                        if run.returncode == 77:
                            self.skipTest('no Metal 4 device')
                        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                        self.assertIn('camera cut resets; 24 GPU frames passed', run.stdout)
                    self.assertEqual(outputs[0].stat().st_size, 12 * (96 * 54 + 64 * 36) * 12)
                    self.assertTrue(outputs[0].read_bytes() == outputs[1].read_bytes(),
                                    'fused TAA changed resolved color or depth history')

    def test_forward_hdr_scene_and_existing_gbuffer_contracts(self):
        source = (NVN / 'totk_taa.m').read_text()
        start = source.rindex('int taa_pass(MTL4RenderPassDescriptor *pd) {')
        selector = source[start:source.index('\nint taa_jittered(', start)]
        probe = r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>
#include <assert.h>
static struct { int active, up, jit_ok, jit_pass; id<MTLTexture> depth; } g;
static int up_known(NSUInteger w,NSUInteger h){(void)w;(void)h;return 1;}
SELECTOR
static id<MTLDevice> dev;
static id<MTLTexture> tex(MTLPixelFormat f,int w,int h){
 MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
 d.usage=MTLTextureUsageRenderTarget;d.storageMode=MTLStorageModePrivate;return [dev newTextureWithDescriptor:d];
}
static MTL4RenderPassDescriptor *pass(MTLPixelFormat f,int w,int h,int nc){
 MTL4RenderPassDescriptor *p=[MTL4RenderPassDescriptor new];p.depthAttachment.texture=tex(MTLPixelFormatDepth32Float,w,h);
 for(int i=0;i<nc;i++)p.colorAttachments[i].texture=tex(f,w,h);return p;
}
static void reset(void){g.active=1;g.up=0;g.jit_ok=1;g.jit_pass=0;g.depth=nil;}
int main(void){@autoreleasepool{dev=MTLCreateSystemDefaultDevice();if(!dev)return 77;
#ifdef GAME_SPLR
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,1))==2);assert(g.depth&&g.jit_pass);
 id<MTLTexture> depth=g.depth;MTL4RenderPassDescriptor *later=pass(MTLPixelFormatRG11B10Float,960,540,1);later.depthAttachment.texture=depth;assert(taa_pass(later)==1);
 reset();assert(taa_pass(pass(MTLPixelFormatRGBA16Float,1920,1080,1))==2);
 reset();assert(taa_pass(pass(MTLPixelFormatRGBA8Unorm,960,540,1))==0);assert(!g.depth);
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,512,512,1))==0);assert(!g.depth);
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,256,144,1))==0);assert(!g.depth);
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,3))==0);assert(!g.depth);
 reset();MTL4RenderPassDescriptor *mismatch=pass(MTLPixelFormatRG11B10Float,960,540,1);mismatch.colorAttachments[0].texture=tex(MTLPixelFormatRG11B10Float,480,270);assert(taa_pass(mismatch)==0);
 reset();g.jit_ok=0;assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,1))==2);assert(!g.jit_pass);
#else
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,1))==0);
 reset();assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,3))==2);assert(g.jit_pass);
#endif
 reset();g.active=0;assert(taa_pass(pass(MTLPixelFormatRG11B10Float,960,540,1))==0);assert(!g.depth);
 return 0;}}
'''.replace('\nSELECTOR\n', '\n'+selector+'\n')
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder)/'probe.m'
            src.write_text(probe)
            for game in ('splr', 'totk'):
                binary = Path(folder)/game
                build = subprocess.run(['xcrun','clang','-fobjc-arc','-Wall','-Wextra','-Werror',
                    *(['-DGAME_SPLR=1'] if game == 'splr' else []),str(src),'-framework','Foundation','-framework','Metal','-o',str(binary)],capture_output=True,text=True,timeout=60)
                self.assertEqual(build.returncode,0,build.stdout+build.stderr)
                run = subprocess.run([str(binary)],capture_output=True,text=True,timeout=30)
                if run.returncode == 77:
                    self.skipTest('no Metal device')
                self.assertEqual(run.returncode,0,run.stdout+run.stderr)
