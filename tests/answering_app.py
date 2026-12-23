"""A made-up app whose launcher answers --check: what a packager puts in place is asked there (tools/first_start.py)."""
from pathlib import Path
import plistlib


def answering(app, answer='exit 0', name='Game', bundle_id='org.example.game', log=False):
    """The app at `app`, its launcher a shell script that does what `answer` says; with log=True it first notes in asked.txt,
    beside the app, what it was started with."""
    app = Path(app)
    program = app / 'Contents/MacOS' / name
    program.parent.mkdir(parents=True)
    note = f'echo "$@" >> "{app.parent}/asked.txt"\n' if log else ''
    program.write_text(f'#!/bin/sh\n{note}{answer}\n')
    program.chmod(0o755)
    (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': name, 'CFBundleIdentifier': bundle_id,
                                                             'CFBundlePackageType': 'APPL'}))
    return app
