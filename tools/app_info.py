"""The bytes of an app's Info.plist. XML, as ever; the binary form when a string in it has a character XML cannot hold: the
app records the paths of its work folder and Python, and a folder or a disk may have a control character in its name (the
site's reports 857 and 893: an hour of packaging ended at "strings can't contain control characters"). macOS and plistlib
read both forms."""
import plistlib


def dumps(info):
    try:
        return plistlib.dumps(info)
    except ValueError:
        return plistlib.dumps(info, fmt=plistlib.FMT_BINARY)
