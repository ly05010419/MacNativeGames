import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from plt import find_plt_slots


def stub(address, slot):
    pages = ((slot & ~4095) - (address & ~4095)) >> 12
    adrp = 0x90000010 | ((pages & 3) << 29) | (((pages >> 2) & 0x7ffff) << 5)
    offset = slot & 4095
    return struct.pack('<IIII', adrp, 0xf9400211 | ((offset // 8) << 10),
                       0x91000210 | (offset << 10), 0xd61f0220)


class PLTTests(unittest.TestCase):
    def test_early_plt_not_just_last_64k(self):
        image = bytearray(0x30000)
        image[0x100:0x110] = stub(0x100, 0x4028)
        self.assertEqual(find_plt_slots(image, len(image), 0x4028), [0x100])

    def test_negative_page_delta_and_multiple_candidates(self):
        image = bytearray(0x10000)
        for at in (0x8100, 0x8200):
            image[at:at + 16] = stub(at, 0x1010)
        self.assertEqual(find_plt_slots(image, len(image), 0x1010), [0x8100, 0x8200])

    def test_reject_wrong_slot_malformed_add_and_outside_text(self):
        image = bytearray(0x1000)
        image[0x100:0x110] = stub(0x100, 0x3028)
        self.assertEqual(find_plt_slots(image, len(image), 0x3030), [])
        self.assertEqual(find_plt_slots(image, 0x108, 0x3028), [])
        struct.pack_into('<I', image, 0x108, 0xd503201f)
        self.assertEqual(find_plt_slots(image, len(image), 0x3028), [])
        with self.assertRaises(ValueError):
            find_plt_slots(image, len(image) + 1, 0x3028)


if __name__ == '__main__':
    unittest.main()
