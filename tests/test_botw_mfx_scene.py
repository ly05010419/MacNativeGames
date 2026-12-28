"""Run BotW's native scene/UI classifier for direct-compose and upscale frames."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'requires the Apple SDK')
class SceneBoundary(unittest.TestCase):
    def test_botw190_scene_boundary(self):
        self.run_classifier(0, 0)

    def test_botw160_scene_boundary(self):
        self.run_classifier(1, 0)

    def test_botw2_scene_boundary(self):
        self.run_classifier(2, 1)

    def run_classifier(self, compose_index, mfxup_index):
        text = (NVN / 'nvn_mtl.m').read_text()
        start = text.index('static int g_botw_scene_ready;')
        end = text.index('\n}\n', text.index('int botw_mfx_ui_draw(', start)) + 3
        classifier = text[start:end]
        header = (NVN / 'nvn_obj.h').read_text()
        # The first three compose definitions are BotW 1.9.0, BotW 1.6.0 and BotW NS2; the last is TotK.
        compose_macro = re.findall(r'^#define TAA_COMPOSE\(fs\).*$', header, re.M)[compose_index]
        mfxup_macro = re.findall(r'^#define BOTW_MFXUP_KEY.*$', header, re.M)[mfxup_index]
        macros = mfxup_macro + '\n' + compose_macro
        composes = re.findall(r'"([0-9a-f]{64}-)"', compose_macro)
        self.assertGreaterEqual(len(composes), 1)
        scene_items = ', '.join(['BOTW_MFXUP_KEY "probe"'] + [f'"{c}probe"' for c in composes])
        source = '''#import <Foundation/Foundation.h>
#include <assert.h>
#include <string.h>
typedef struct { const char *key; } NvShader;
@interface NvProg : NSObject { @public NvShader *sh[6]; }
@end
@implementation NvProg
@end
''' + macros + '\n' + classifier + r'''
int main(void) { @autoreleasepool {
    NvProg *program = [NvProg new];
    NvShader shader = { "unrelated-draw" };
    program->sh[1] = &shader;
    void *p = (__bridge void *)program;
    botw_mfx_frame_reset();
    assert(!botw_mfx_ui_draw(p) && !g_botw_scene_ready);
    const char *scene[] = { SCENE_ITEMS };
    for (unsigned i = 0; i < sizeof scene / sizeof *scene; i++) {
        botw_mfx_frame_reset();
        shader.key = scene[i];
        assert(!botw_mfx_ui_draw(p)); /* The scene must not enter the UI layer. */
        assert(g_botw_scene_ready);
        shader.key = "following-ui-draw";
        assert(botw_mfx_ui_draw(p));
        botw_mfx_frame_reset();
        assert(!botw_mfx_ui_draw(p) && !g_botw_scene_ready);
    }
    program->sh[1] = NULL;
    assert(!botw_mfx_ui_draw(p) && !g_botw_scene_ready);
} }
'''.replace('SCENE_ITEMS', scene_items)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            (path / 'scene.m').write_text(source)
            subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                            str(path / 'scene.m'), '-framework', 'Foundation', '-o', str(path / 'scene')], check=True)
            subprocess.run([str(path / 'scene')], check=True)

    def test_botw2_dock_key_separates_scene_marking_from_upscale_eligibility(self):
        header = (NVN / 'nvn_obj.h').read_text()
        bw2 = header[header.index('#ifdef GAME_BOTW2'):header.index('#define UW_UI_BEGINS', header.index('#ifdef GAME_BOTW2'))]
        # Pure key classification: never prematurely marks scene ready before target validation.
        dock_key = re.search(r'^#define BOTW_MFXUP_DOCK_KEY\(fs\).*$', bw2, re.M)[0]
        self.assertNotIn('botw_mfx_scene_ready', dock_key)
        self.assertIn('#define BOTW_MFXUP_DOCK_MARK(fs) if (!strncmp((fs)->key, BOTW_MFXUP_KEY, 65)) botw_mfx_scene_ready();', bw2)
        mtl = (NVN / 'nvn_mtl.m').read_text()
        easu = mtl[mtl.index('static int easu_site('):mtl.index('\n}\n', mtl.index('static int easu_site(')) + 3]
        # Keep a2047493 dt=1 refusal, src != dst, effective source rect < canvas, and color domain equivalence intact.
        self.assertIn('R.rt.depth && (S.ds.dt || S.ds.dw || S.ds.st || R.clear_d || R.clear_s || fs->writes_depth)', easu)
        self.assertIn('src == dst', easu)
        self.assertIn('cw >= dst.width || ch >= dst.height', easu)
        self.assertIn('if (dom == BOTW_COLOR_UNKNOWN) why = 2;', easu)
        dock = mtl[mtl.index('static int mfxup_dock('):mtl.index('\n}\n', mtl.index('static int mfxup_dock(')) + 3]
        self.assertLess(dock.index('mfxup_encode_ex('), dock.index('BOTW_MFXUP_DOCK_MARK(fs)'))
        self.assertLess(dock.index('BOTW_MFXUP_DOCK_MARK(fs)'), dock.rindex('return 1;'))


if __name__ == '__main__':
    unittest.main()
