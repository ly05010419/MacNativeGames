"""Folders on a developer's own Mac that some tests read when they are there (the built apps, the release store), without
their paths in the repository (user 2026-12-07: no local path of the maintainer's Mac in the repository;
tests/test_no_game_content.py fails on one).

The artifacts folder (the one with keep/ and scratch/) comes from MNG_ARTIFACTS, else from this clone's own git config
`mng.artifacts` (`git config mng.artifacts <folder>`: .git/config, never committed). Without either, artifact() gives
a path that does not exist, so the test skips as on any other Mac."""
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NOWHERE = ROOT / '.no-artifacts-folder'   # never made: is_dir() / is_file() are False under it


def artifacts():
    """The artifacts folder, or None when this Mac names none."""
    value = os.environ.get('MNG_ARTIFACTS', '').strip()
    if not value:
        try:
            value = subprocess.run(['git', '-C', str(ROOT), 'config', '--get', 'mng.artifacts'],
                                   capture_output=True, text=True, timeout=10).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            value = ''
    return Path(value) if value else None


def artifact(relative):
    """<artifacts>/<relative>, or a path that does not exist when no artifacts folder is named."""
    base = artifacts()
    return (base if base else NOWHERE) / relative
