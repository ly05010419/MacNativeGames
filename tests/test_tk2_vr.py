"""VR on the Nintendo Switch 2 Edition (GAME_TOTK2) follows 1.4.3's design (2026-12-13, field save with the fake headset):
the image-coordinate programs that carry the scene camera to the presented picture are the Edition's own, first person
reads the Player the bow trigger finds, the canvas takes the headset's eye size, and the stereo key does not offer the
per-eye replay the Edition's queue-order replay does not run."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text()


class Tk2Vr(unittest.TestCase):
    def test_the_image_coordinate_programs_are_the_editions(self):
        text = read('zeldaVR/gfx/vr_totk_projection.h')
        tk2 = text[text.index('#ifdef GAME_TOTK2'):text.index('#else', text.index('#ifdef GAME_TOTK2'))]
        # 2811fab0 scene -> canvas, 6e5d9823 canvas -> presented texture (passdump F5610): without them the headset
        # showed the flat screen, the presented 3840x2160 picture had no camera (mapped=0)
        for key in ('2811fab011b7497b09ddbae71e5c9ab5512e0daf1bf214cadc9b23806579ebcc',
                    '6e5d9823928e301256286d019b011d284ca68de06a10e3b77e308e7213446d28'):
            self.assertIn(f'"{key}"', tk2)
        self.assertNotIn('"1a40e5f5', tk2)

    def test_the_vr_runtime_takes_1_4_3s_design(self):
        text = read('zeldaVR/gfx/totk_vr.m')
        self.assertRegex(text, r'#if defined\(TOTK_GAME_V143\) \|\| defined\(GAME_TOTK2\)\s*\n#define TOTK_VR_143 1')
        self.assertNotIn('TOTK_GAME_V143', text.replace('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)', ''))

    def test_first_person_reads_the_bow_triggers_player(self):
        patches = read('games/totk/runtime/tk2_patches.h')
        self.assertRegex(patches, r'TK2_VR\s*=\s*\{[^;]*\.first_person\s*=\s*1')
        survey = read('games/totk/runtime/world_survey.c')
        branch = survey[survey.index('#elif defined(GAME_TOTK2)'):]
        branch = branch[:branch.index('\n#else')]
        self.assertIn('bow_totk_player(', branch)
        self.assertIn('TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME', branch)
        self.assertIn('0x2b4', branch)

    def test_the_canvas_takes_the_eye_size(self):
        canvas = read('games/totk/runtime/tk2_canvas.h')
        self.assertIn('int runtime_vr_render_size_set(unsigned w, unsigned h)', canvas)
        self.assertRegex(canvas, r'atomic_store\(&tk2_canvas_page, page\);\s*\n\s*tk2_vr_start\(\);')

    def test_the_stereo_key_offers_no_per_eye_replay(self):
        text = read('games/totk/runtime/input.c')
        body = text[text.index('static void vr_dstereo_key(void){'):]
        body = body[:body.index('\n}\n')]
        tk2 = body[body.index('#ifdef GAME_TOTK2'):body.index('#else')]
        self.assertIn('vr_set_dstereo(depth);', tk2)
        self.assertNotIn('stereo_replay', tk2)


if __name__ == '__main__':
    unittest.main()
