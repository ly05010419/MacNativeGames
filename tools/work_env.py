"""Whether a work folder's Python environment can be used, or has to be made (again)."""
from pathlib import Path


def usable(venv):
    """Its Python is there and has pip. `python -m venv` puts the Python in first and pip last: one that stopped between
    the two (a full disk, a build that was closed) has the first only. The builds looked at no more than that, so each
    later one ended at "No module named pip", with 76 GB free as well (the site's reports 2114 and 2115)."""
    venv = Path(venv)
    return (venv / 'bin/python').exists() and any(venv.glob('lib/python3*/site-packages/pip/__main__.py'))
