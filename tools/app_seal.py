"""Whether a packaged app's own seal verifies, and what codesign says when it does not. One copy for the Zelda games
(build_app.py) and the ports (tools/port_app/bundle.py)."""
import subprocess

from tools import finder_marks


def seal_problem(app):
    """None when the app's own seal verifies (it records each helper bundle's signature; not --deep: that hashes the 16 GB
    image), else what codesign said, its first lines on one line. The site's report 115 (2026-12-14) said only that a new
    app's seal did not verify: codesign's own words were dropped. What Finder puts on the folders of an app is taken off first:
    an update keeps bundles of the installed app, which has been in Documents or on the Desktop a while (2026-12-25)."""
    def ask():
        done = subprocess.run(['codesign', '--verify', '--strict', '-v', str(app)], capture_output=True, text=True, errors='replace')
        if done.returncode == 0:
            return None, ''
        said = [line.strip() for line in (done.stderr + done.stdout).splitlines() if line.strip()]
        words = '; '.join(said[:6]) or f'codesign exit {done.returncode}, nothing printed'
        return words, words
    return finder_marks.without(app, ask)
