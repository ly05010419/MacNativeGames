"""Whether this Mac's memory can hold the largest block a game asks for, said before its build starts (MNG Launcher's
build job, build_app.py).

A game keeps its graphics in memory pools, and the renderer makes one Metal buffer over the whole of each pool. Metal
makes no buffer longer than the device's maxBufferLength, and a Mac with 8 GB of memory has 4096 MiB there (M1 and M2).
Two Nintendo Switch 2 games ask for one pool longer than that, whatever their resolution is: on such a Mac they end in
the first seconds of every start, and closing other apps does not help. 31 crash reports of December 2026 (26-29, 52, 53,
55, 60, 61, 507, 1254-1257, 1272-1282, 1284-1289) are that, from players who had each waited for a whole build first.

The limit is this Mac's own, asked of Metal (ctypes: nothing is compiled); a Mac that does not answer is left to the
game. MNG_BUILD_FOR_ANOTHER_MAC=1 builds all the same, for a Mac with more memory. Standard library only."""
import ctypes
import os
import subprocess

MIB = 1 << 20
# The largest memory pool each game makes, in bytes: its own number, from the "[pool]" lines of TOTK_POOL_LOG=1 and the
# reports. Only a game that asks for more than some Mac can give is listed; one that is not is not checked. Measured and
# within 4096 MiB (2026-12-22): Breath of the Wild's Nintendo Switch 2 Edition 3610 MiB, Donkey Kong Bananza 800 MiB.
LARGEST_POOL = {
    'tk2': 0x11a000000,   # Tears of the Kingdom, Nintendo Switch 2 Edition: 4512 MiB, with and without the 4K heaps
    'pkp': 0x110900000,   # Pokopia: 4361 MiB
}
ANOTHER_MAC = 'MNG_BUILD_FOR_ANOTHER_MAC'


def buffer_limit():
    """This Mac's MTLDevice.maxBufferLength in bytes; None without Metal (or not on a Mac)."""
    try:
        metal = ctypes.CDLL('/System/Library/Frameworks/Metal.framework/Metal')
        objc = ctypes.CDLL('/usr/lib/libobjc.A.dylib')
        metal.MTLCreateSystemDefaultDevice.restype = ctypes.c_void_p
        objc.sel_registerName.restype = ctypes.c_void_p
        objc.sel_registerName.argtypes = [ctypes.c_char_p]
        send = ctypes.CFUNCTYPE(ctypes.c_uint64, ctypes.c_void_p, ctypes.c_void_p)(('objc_msgSend', objc))
        device = metal.MTLCreateSystemDefaultDevice()
        return (send(device, objc.sel_registerName(b'maxBufferLength')) or None) if device else None
    except (OSError, AttributeError, ValueError):
        return None


def memory_gb():
    """This Mac's memory in GB, as Apple counts it (8, 16, ...); None when it cannot be read."""
    try:
        return round(int(subprocess.check_output(['/usr/sbin/sysctl', '-n', 'hw.memsize'], text=True).strip()) / 2**30)
    except (OSError, subprocess.SubprocessError, ValueError):
        return None


def problem(game):
    """Why a build of this game is of no use on this Mac, (English, Chinese); None when it is, or cannot be told."""
    need = LARGEST_POOL.get(game)
    if not need or os.environ.get(ANOTHER_MAC, '').strip() not in ('', '0'):
        return None
    most = buffer_limit()
    if most is None or need <= most:
        return None
    memory = memory_gb()
    en, zh = (f' ({memory} GB of memory)', f'（内存 {memory} GB）') if memory else ('', '')
    return (f'this Mac{en} cannot run this game: it needs one block of {need // MIB} MB of memory, and the GPU here can use '
            f'at most {most // MIB} MB in one block. Closing other apps does not change that. It runs on a Mac with 16 GB of '
            f'memory or more.',
            f'这台 Mac{zh}开不了这个游戏：它要一整块 {need // MIB} MB 的内存，这台 Mac 的显卡一块最多用 {most // MIB} MB。'
            f'关掉别的程序也没有用，要用内存 16 GB 或更大的 Mac。')
