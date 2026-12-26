"""Why a step's own program stopped, in its words, for the ERROR line that names the step.

A failed step was "import-original-nup failed (full output: ...)" with the reason at the end of the lines below it. The
list of failed builds on the site and MNG Launcher's first line show the ERROR line only: 1745 was a full disk, 1760 a
damaged game file and 1772 a damaged update, and all three read the same (2026-12-26). Standard library only."""
import re

LONGEST = 300
_REASON = re.compile(r'(?:[A-Za-z_][\w.]*\.)?([A-Z]\w*(?:Error|Exception)|SystemExit|ERROR): (\S.*)')
_PLAIN = ('ValueError', 'RuntimeError', 'SystemExit', 'BuildError', 'ERROR')   # raised with a whole sentence: the type adds nothing
_SAYS_NOTHING = ('CalledProcessError',)   # a command line and its exit code; what that command said is above it


def failure_reason(lines):
    """': <the last error these lines name>' ('' when none does), to follow 'x failed (exit 1)'."""
    for line in reversed(list(lines)):
        found = _REASON.fullmatch(line.strip())
        if not found or found[1] in _SAYS_NOTHING or 'full output: ' in line:   # a step inside the step: its log is named below
            continue
        text = found[2] if found[1] in _PLAIN else f'{found[1]}: {found[2]}'
        return ': ' + (text if len(text) <= LONGEST else text[:LONGEST - 1] + '…')
    return ''
