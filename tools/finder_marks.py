"""The Finder information macOS puts on an app's folder, which codesign refuses.

In a folder iCloud Drive syncs (the Desktop and Documents, by default) an app or a bundle gets the attribute
com.apple.FinderInfo moments after it is made. codesign then stops with "resource fork, Finder information, or similar
detritus not allowed", so a build whose app goes there ended at its last step (a player's update, 2026-12-15). The mark says
nothing the app needs: it is taken off before signing and checking, and once more when it came back meanwhile.
"""
import ctypes
import os
from pathlib import Path
import time

MARKS = (b'com.apple.FinderInfo', b'com.apple.ResourceFork')
PAUSES_S = (0, 0, 0.5, 1, 2, 4)   # before each try: the mark came back three times at once in report 2387 (2027-01-01)
XATTR_NOFOLLOW = 1


def refused(said):
    """Whether codesign's words are about such a mark."""
    return 'detritus not allowed' in said


def advice(said):
    """What to do when the marks keep coming back, for the error's end."""
    return ('. macOS keeps marking the files there, as it does in a folder iCloud Drive syncs (the Desktop, Documents): choose a '
            'folder outside iCloud Drive for the app') if refused(said) else ''


def clear(package):
    """Take the marks off an app or a bundle, and off the bundles in its Contents/Helpers: the folders Finder marks."""
    remove = ctypes.CDLL(None, use_errno=True).removexattr
    remove.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    package = Path(package)
    for folder in (package, *sorted(package.glob('Contents/Helpers/*.bundle'))):
        for mark in MARKS:
            remove(os.fsencode(folder), mark, XATTR_NOFOLLOW)   # one that is not there is an error, and all right


def without(package, attempt):
    """attempt() -> (done, what codesign said), with the marks cleared before it; again while they are what it refused."""
    for pause in PAUSES_S:
        time.sleep(pause)
        clear(package)
        done, said = attempt()
        if not refused(said):
            break
    return done
