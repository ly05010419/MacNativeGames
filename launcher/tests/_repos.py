"""Where the Launcher's tests find its code and the porting code: MAC is this folder's parent, launcher/ of
MacNativeGames (the window: Sources/, make_app.py, bundled_job.py, launcher_releases.py, launcher_update.py), and
PORTING the MacNativeGames checkout the Launcher runs (tools/builder_jobs, tools/builder, tools/deps, games/,
build_app.py): the one this folder is in, or MNG_PORTING_REPO. Importing it puts PORTING on sys.path and makes
`tools.builder_app` (the Launcher's Python modules, as they were named before launcher/) this folder's parent.

Run from MacNativeGames: python3 -m unittest discover -s launcher/tests -v"""
import importlib
import importlib.machinery
import importlib.util
import os
from pathlib import Path
import sys

MAC = Path(__file__).resolve().parents[1]   # MacNativeGames/launcher
LREPO = MAC.parent                          # the repository holding it
PORTING = Path(os.environ.get('MNG_PORTING_REPO') or LREPO).resolve()
if not (PORTING / 'tools/builder_jobs/__main__.py').is_file():
    raise SystemExit(f'{PORTING} is not a MacNativeGames checkout: set MNG_PORTING_REPO')
if str(PORTING) not in sys.path:
    sys.path.insert(0, str(PORTING))

tools = importlib.import_module('tools')
if 'tools.builder_app' not in sys.modules:
    spec = importlib.machinery.ModuleSpec('tools.builder_app', None, is_package=True)
    spec.submodule_search_locations = [str(MAC)]
    package = importlib.util.module_from_spec(spec)
    sys.modules['tools.builder_app'] = package
    tools.builder_app = package
