"""Which game a .nup holds, read from its package table (the table's SHA-256 is checked first; no game data is read).
Issue #2333: every .nup was taken for Ocarina of Time by its extension, a Mario Kart World update among them."""
from pathlib import Path
import struct
import sys

_READER = str(Path(__file__).resolve().parents[1] / 'games/oot/third_party/nup')
if _READER not in sys.path:
    sys.path.insert(0, _READER)

from nup.format import KIND_BASE, KIND_UPDATE, NupError  # noqa: E402
from nup.read import NupReader  # noqa: E402

OOT_TITLE = '0400486024DEC000'
OOT_VERSION = 131072   # the version games/oot/scripts/import_nup.py imports
BANANZA_TITLE = '040074A01BF12000'
BANANZA_VERSION = 458752   # its 3.2.0 update: build_app.py NS2, games/dkb/assets/expected-v458752.json
FEFW_TITLE = '04007EF01F8AE000'
FEFW_VERSION = 131072   # Fortune's Weave 1.1.1 update: build_app.py NS2, games/fefw/assets/expected-v131072.json
TOTK2_TITLE = '0400F2C0115B6000'   # Tears of the Kingdom, Nintendo Switch 2 Edition: program 0400F2C0115B6001
TOTK2_VERSION = 0   # its one program package (1.4.3), the RomFS holding the upgrade pack: build_app.py NS2, games/totk2
BOTW2_TITLE = '04007EF00011E000'   # Breath of the Wild, Nintendo Switch 2 Edition: program 04007EF00011E001
BOTW2_VERSION = 1114112   # its one program package (1.9.0); the upgrade pack is add-on content: build_app.py NS2, games/botw2
SPLR_TITLE = '0400380020056000'
SPLR_VERSION = 65536    # Splatoon Raiders 1.1.0 update: build_app.py NS2, games/splr/assets/expected-v65536.json
CP77_TITLE = '0400DDB020648000'
CP77_VERSION = 262144   # Cyberpunk 2077 update: games/cp77/scripts/import_nup.py, games/cp77/assets/expected-v262144.json
BUILT = {OOT_TITLE: OOT_VERSION, BANANZA_TITLE: BANANZA_VERSION, FEFW_TITLE: FEFW_VERSION, TOTK2_TITLE: TOTK2_VERSION,
         BOTW2_TITLE: BOTW2_VERSION, SPLR_TITLE: SPLR_VERSION, CP77_TITLE: CP77_VERSION}
READ_ERRORS = (NupError, OSError, ValueError, struct.error, IndexError)


def version_name(version, title=OOT_TITLE):
    """Ocarina of Time's 2.0.0. Another game's title version is no display version (Bananza's 3.2.0 is 458752): said as it is."""
    if title != OOT_TITLE:
        return f'v{version}'
    return f'{version >> 16}.{(version >> 8) & 0xFF}.{version & 0xFF}'


def read(path):
    """(the application's title ID, the versions of its base and update packages). More or fewer than one game raises."""
    with NupReader(str(path)) as reader:
        apps = [p for p in reader.packages if p.kind in (KIND_BASE, KIND_UPDATE)]
    titles = {f'{p.title_id & ~0xFFF:016X}' for p in apps}
    if len(titles) != 1:
        raise NupError(f'expected one game in the package, found {len(titles)}')
    return titles.pop(), sorted({p.version for p in apps})


def builds(title, versions):
    """Ocarina of Time and Donkey Kong Bananza, at the version each build takes, are built from a .nup."""
    return title in BUILT and BUILT[title] in versions
