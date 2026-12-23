"""Whether a packaged app's own seal verifies, and what codesign says when it does not. One copy for the Zelda games
(build_app.py) and the ports (tools/port_app/bundle.py)."""
import subprocess


def seal_problem(app):
    """None when the app's own seal verifies (it records each helper bundle's signature; not --deep: that hashes the 16 GB
    image), else what codesign said, its first lines on one line. The site's report 115 (2026-12-14) said only that a new
    app's seal did not verify: codesign's own words were dropped."""
    done = subprocess.run(['codesign', '--verify', '--strict', '-v', str(app)], capture_output=True, text=True, errors='replace')
    if done.returncode == 0:
        return None
    said = [line.strip() for line in (done.stderr + done.stdout).splitlines() if line.strip()]
    return '; '.join(said[:6]) or f'codesign exit {done.returncode}, nothing printed'
