"""A file somebody put into an app's folder beside Contents.

codesign signs no app that has one ("unsealed contents present in the bundle root"; .DS_Store and a folder's own icon it
lets pass). An update copies the installed app, that file with it, and ended at its last step (the site's report 2110).
"""
import os
from pathlib import Path

PASS = ('Contents', '.DS_Store', 'Icon\r')


def move_out(app, say=print):
    """Move everything of that kind out of the app, to a folder beside it: it is somebody's file, so it is not deleted.
    Returns the folder, None when there was nothing."""
    app = Path(app)
    if app.is_symlink() or not (app / 'Contents').is_dir():
        return None
    found = sorted(name for name in os.listdir(app) if name not in PASS)
    if not found:
        return None
    folder, n = app.with_name(f'{app.stem} - files from inside the app'), 1
    while os.path.lexists(folder):
        n += 1
        folder = app.with_name(f'{app.stem} - files from inside the app {n}')
    folder.mkdir()
    for name in found:
        os.rename(app / name, folder / name)
    say(f'   {app.name} had files in it that are not the app\'s, and macOS signs no app with them: {", ".join(found)}. '
        f'They are in "{folder.name}" beside it now')
    return folder
