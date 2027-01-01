"""The first start of a new app, done by the packaging before the player opens it: for every game (build_app.check_installed,
tools/port_app/bundle.install_app).

macOS reads the whole of a new .app folder when the first program in it is started, and remembers that with the folder: a
copy of Ocarina of Time (35 GB) answered after 231 s, then after 0.01 s, one of Mario Kart 8 Deluxe (13 GB) after 121 s
(2026-12-23). The player's first start had nothing on the screen all that time. The app's own launcher is asked for that
start, with --check: it looks that the game is there, and starts nothing.
"""
import json
from pathlib import Path
import plistlib
import signal
import subprocess
import time

REPORTS = Path.home() / 'Library/Logs/DiagnosticReports'
LOG_WAIT_S = 60   # reading macOS's log of the minutes the check took
LOG_LINES = 4
REPORT_WAIT_S = 5   # macOS writes its report a moment after the program ended
CHECK_ONCE_S = 1800   # macOS reading a new app: 231 s for 35 GB (M6), longer from a slow disk or behind another app's check


def signal_name(number):
    try:
        return signal.Signals(number).name
    except ValueError:
        return f'signal {number}'


def macos_reason(launcher, since):
    """Why macOS ended the program, from its own report of it (', macOS: CODESIGNING, Invalid Page'); '' without one: a kill
    command leaves none. Reports 1968 and 2091 said SIGKILL only, and nobody could tell which of the two it was."""
    until = time.monotonic() + REPORT_WAIT_S
    while True:
        for path in REPORTS.glob(f'{launcher}-*.ips'):
            try:
                if path.stat().st_mtime < since:
                    continue
                ended = json.loads(path.read_text(errors='replace').split('\n', 1)[1]).get('termination') or {}
                words = [str(ended[k]) for k in ('namespace', 'indicator') if ended.get(k)]
            except (OSError, ValueError, IndexError, AttributeError):
                continue   # still being written, or not a report this can read
            if words:
                return ', macOS: ' + ', '.join(words)
        if time.monotonic() >= until:
            return macos_log(launcher, since)
        time.sleep(0.25)


def macos_log(launcher, since):
    """What the parts of macOS that end programs wrote about this one, or that they wrote nothing; '' when the log did not answer.
    Report 2215 said SIGKILL twice and macOS had made no report of it: a refused app, too little memory and a kill command
    look the same without this. macOS 27.2 refuses a program with "Security policy would not allow process" and "Launch
    Constraint Violation": the first words looked for had neither, and reports 2394 and 2403 came without a reason again."""
    who = ' OR '.join(f'process == "{p}"' for p in ('syspolicyd', 'amfid', 'XProtectService', 'kernel', 'runningboardd'))
    start = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(since))
    try:
        log = subprocess.run(['/usr/bin/log', 'show', '--style', 'compact', '--start', start, '--predicate',
                              f'({who}) AND eventMessage CONTAINS "{launcher}"'],
                             capture_output=True, text=True, errors='replace', timeout=LOG_WAIT_S)
    except (OSError, subprocess.TimeoutExpired):
        return ''
    if log.returncode:
        return ', macOS log: ' + (log.stderr.strip()[:300] or f'log show exit {log.returncode}')
    words = ('kill', 'den', 'reject', 'terminat', 'jetsam', 'invalid', 'malware', 'not allow', 'violation')
    every = [line.strip()[:300] for line in log.stdout.splitlines()[1:] if line.strip()]
    lines = [line for line in every if any(w in line.lower() for w in words)] or every
    return ', macOS log: ' + (' | '.join(lines[-LOG_LINES:]) or 'nothing about it')


def ask_launcher(app):
    """What keeps the app, in the place where it stays, from starting; None when it is ready, and when there was no answer in
    CHECK_ONCE_S: macOS is then still reading it, or a window of its own waits for a click. That says nothing against the
    app, whose seal was checked before, and used to throw away hours of packaging (the site's reports 1020 and 1674).
    A check that a signal ended is asked a second time: it was stopped, by macOS or by someone who took it for stuck, before
    the app could say anything (report 1968: SIGKILL after 315 s of reading). What macOS has read it does not read again."""
    contents, since = Path(app) / 'Contents', time.time()
    try:
        launcher = plistlib.loads((contents / 'Info.plist').read_bytes())['CFBundleExecutable']
        for again in (False, True):
            done = subprocess.run([str(contents / 'MacOS' / launcher), '--check'], capture_output=True, text=True, errors='replace',
                                  timeout=CHECK_ONCE_S)
            if done.returncode >= 0:
                break
            if not again:
                print(f'   the check was ended by {signal_name(-done.returncode)} before the app answered; asking once more', flush=True)
    except subprocess.TimeoutExpired:
        print(f'   macOS has not let the app start in {CHECK_ONCE_S / 60:.0f} minutes: it is still reading it, or one of its windows '
              'waits for an answer. The app is complete and stays; its first start may take as long', flush=True)
        return None
    except (KeyError, ValueError):
        return 'its Info.plist names no launcher'
    except OSError as error:
        return str(error)
    if done.returncode < 0:
        return f'its check was ended by {signal_name(-done.returncode)}, twice{macos_reason(launcher, since)}'
    return ((done.stdout + done.stderr).strip() or f'exit {done.returncode}') if done.returncode else None
