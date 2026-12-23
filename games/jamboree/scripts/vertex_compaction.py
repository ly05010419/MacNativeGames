"""Lower the three verified Jamboree vertex compaction passes for Metal at build time.

The ballot elects the last active lane to reserve a contiguous block with
atomicAdd. Each surviving vertex writes to the returned base plus the number
of earlier lanes. Two passes check whether all lanes use the same counter,
and already use individual atomics when they do not. A one-lane subgroup
reserves one slot and uses the returned index directly. Counter totals and
the set of records per bucket are preserved. Reservation order can differ.

This is specific to these allocations. A general shuffle or a vote that
changes a vertex output cannot be replaced this way.
"""
import hashlib
import os
from pathlib import Path
import struct
import sys

from inputs import check

# SHA-256 of control + code -> SHA-256 of the pinned translator's SPIR-V.
PASSES = {
    '2b5485a2a731a231404ba0054625f3d1b03df9e6c183219abc09b3e3ca2f8c83':
        'c3ef1035011deaec0f6c8520c02f5be8c17e54d9d1fd3c391f60ec01d5cb4117',
    '32815c04910d61188e84b24320934353be62419fc7a5a319fc4663c75cb9c2b6':
        'dfbf763f2b992992c0fe00d34bb336bc6cfdc67ec309905af1e8aece54811620',
    'f442a85d504cb1d27f97929a07a56159ba8eb243de1b74955aadc51e79848d06':
        'a9581583aa77124d899b5f163b8bfe50c03aacde35bfcfd4ae678fbf4e908c04',
}


def instructions(words):
    i = 5
    while i < len(words):
        size = words[i] >> 16
        check(size and i + size <= len(words), 'invalid SPIR-V instruction')
        yield words[i] & 65535, words[i + 1:i + size]
        i += size


def lower(key, data):
    check(key in PASSES and hashlib.sha256(data).hexdigest() == PASSES[key],
          'unexpected vertex compaction program')
    words = struct.unpack(f'<{len(data) // 4}I', data)
    check(words[0] == 0x07230203, 'invalid SPIR-V')
    check([args[0] for op, args in instructions(words) if op == 15] == [0], 'expected a vertex entry')
    uint = ballot = true = lane = lt_mask = None
    for op, args in instructions(words):
        if op == 71 and args[1:] == (11, 41):  # BuiltIn SubgroupLocalInvocationId
            lane = args[0]
        elif op == 71 and args[1:] == (11, 4420):  # BuiltIn SubgroupLtMask
            lt_mask = args[0]
        elif op == 21 and args[1:] == (32, 0):  # OpTypeInt
            uint = args[0]
        elif op == 41:  # OpConstantTrue
            true = args[1]
        elif op == 339:  # OpGroupNonUniformBallot
            check(args[3] == true, 'expected an active-lane ballot')
            ballot = args[0]
    check(all((uint, ballot, true, lane, lt_mask)), 'missing compaction inputs')
    result = list(words[:5])
    zero, one, mask = range(words[3], words[3] + 3)
    result[3] += 3

    def emit(op, *args):
        result.append((len(args) + 1) << 16 | op)
        result.extend(args)

    declared = False
    earlier = None
    loads = shuffles = ballots = 0
    for op, args in instructions(words):
        if op == 54 and not declared:  # constants before the first function
            emit(43, uint, zero, 0)
            emit(43, uint, one, 1)
            emit(44, ballot, mask, one, zero, zero, zero)
            declared = True
        if op == 65 and args[2] == lt_mask:  # OpAccessChain on the lower-lane mask
            earlier = args[1]
        elif op == 61 and args[2] in (lane, earlier):  # OpLoad -> OpCopyObject
            loads += 1
            emit(83, *args[:2], zero)
        elif op == 339:  # ballot(true) -> uint4(1, 0, 0, 0)
            ballots += 1
            emit(83, *args[:2], mask)
        elif op in (334, 345):  # All(predicate) or Shuffle(value, 0)
            shuffles += op == 345
            emit(83, *args[:2], args[3])
        else:
            emit(op, *args)
    check(earlier and declared and (loads, ballots, shuffles) == (3, 1, 1), 'incomplete vertex allocation')
    return struct.pack(f'<{len(result)}I', *result)


if __name__ == '__main__':
    cross, *args = sys.argv[1:]
    check(len(args) >= 3 and args[-2] == '--output' and args[-3].endswith('.spv'),
          'unexpected SPIRV-Cross arguments')
    path = Path(args[-3])
    # The translator owns this intermediate in the temporary seed directory.
    path.write_bytes(lower(path.stem.split('-')[0], path.read_bytes()))
    os.execv(cross, [cross, *args])
