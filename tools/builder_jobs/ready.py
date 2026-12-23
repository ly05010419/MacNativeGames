"""Does this code run on this Mac with the Python that runs it?

MNG Launcher asks a code it has just downloaded before any game is made with it (launcher/code_updates.py _starts: python -m
tools.builder_jobs ready). A code that says no is not used, and the one that is here goes on working. So this imports every
module the window's jobs use, which a newer Python or a missing package would stop, and checks that every ready-made
program the code carries can be used: without one a build would compile it, which a player's Mac may have no tools for."""
import importlib
import pkgutil

from tools import prebuilt
from tools.builder_jobs import repo

PACKAGES = ('tools.builder_jobs', 'tools.builder')
PROGRAMS = ('update_runtime', 'shader_update')   # beside build_app.py, which repo.build_app() loads
APART = {'tools.builder_jobs.__main__',          # what runs this
         'tools.builder.icons_generate'}         # a program of its own: fontTools is only in its environment (icons_env.py)


class NotReady(Exception):
    """This code cannot be used here."""


def modules():
    """The names of the modules the window's jobs use."""
    found = [m.name for package in PACKAGES for m in pkgutil.iter_modules(importlib.import_module(package).__path__, package + '.')]
    return [*(name for name in found if name not in APART), *PROGRAMS]


def ready(source=repo.REPO):
    """The commit of this code once all of it is usable here; raises what is wrong otherwise."""
    repo.build_app()
    for name in modules():
        importlib.import_module(name)
    if (source / prebuilt.FOLDER).is_dir():
        missing = [name for name in prebuilt.NAMES if prebuilt.program(source, name) is None]
        if missing:
            raise NotReady(f'not usable: {", ".join(missing)}')
    return prebuilt.commit_of(source) or repo.build_app().source_commit()
