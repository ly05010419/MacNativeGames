"""Locate ordinary AArch64 PLT stubs in verified module text, not a guessed suffix."""
import struct


def find_plt_slots(image, text_end, slot):
    if not 0 <= text_end <= len(image):
        raise ValueError('Text extent outside module image')
    matches = []
    cursor = 0
    while True:
        end = image.find(b'\x20\x02\x1f\xd6', cursor, text_end)  # BR x17
        if end < 0:
            return matches
        cursor = end + 1
        if end < 12 or end % 4:
            continue
        address = end - 12
        adrp, ldr, add, _ = struct.unpack_from('<IIII', image, address)
        if adrp & 0x9F00001F != 0x90000010:  # ADRP x16
            continue
        if ldr & 0xFFC003FF != 0xF9400211:  # LDR x17, [x16, #imm]
            continue
        if add & 0xFFC003FF != 0x91000210:  # ADD x16, x16, #imm (no shift)
            continue
        byte_offset = ((ldr >> 10) & 0xFFF) * 8
        if ((add >> 10) & 0xFFF) != byte_offset:
            continue
        pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2)
        pages = (pages ^ (1 << 20)) - (1 << 20)
        target = (address & ~4095) + (pages << 12) + byte_offset
        if target == slot:
            matches.append(address)
