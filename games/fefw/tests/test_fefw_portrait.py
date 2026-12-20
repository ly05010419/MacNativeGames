"""Check the final dialogue portrait quad independently of the 3D camera."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
NVN = ROOT / 'games/fefw/third_party/d2r_gfx/gfx/nvn'


class PortraitTest(unittest.TestCase):
    def test_portrait_composite(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'portrait'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-I', NVN, '-x', 'c',
                            '-', '-o', exe], check=True, text=True, input=r'''
#include <assert.h>
#include <math.h>
#include "fefw_ui_squeeze.h"

int main(void) {
    const char *vs = "48cc074e0e8da0d1";
    assert(fefw_dialogue_portrait(vs, "216ee215c8de156c"));
    assert(!fefw_dialogue_portrait(vs, "e65693f6a0602a18"));
    assert(!fefw_dialogue_portrait(NULL, NULL));

    double uy = 1, cy = 720;
    fefw_portrait_layout(16.0/9, 1440, &uy, &cy);
    assert(uy == 1 && cy == 720);
    fefw_portrait_layout(16.0/10, 1440, &uy, &cy);
    /* A 400 px square ending at the bottom of a 2560x1440 canvas
       must still be square after presentation at 2560x1600. */
    double top = cy + (1040 - cy) / uy;
    double bottom = cy + (1440 - cy) / uy;
    assert(bottom == 1440 && fabs((bottom - top) * 1600 / 1440 - 400) < 1e-6);
}
''')
            subprocess.run([exe], check=True)
