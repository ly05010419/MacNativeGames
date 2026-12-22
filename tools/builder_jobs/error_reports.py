"""Build errors and game crashes to the site, with their whole logs (user 2026-12-13: "奔溃错误 也发送到网站来， log要全
方便我们优化和改进"; "每个游戏的 编译错误和游玩奔溃错误 都在确定的目录吗？ 这样每次启动launcher 或者每10分钟 有新错误 就可以
自动上传了"). Both wait in one fixed folder, ~/Library/Logs/MacNativeGames:

  build-errors/<time>-<game>.json  a failed build (build_job.py, through queue_build): build_errors.report()'s fields and
                                   the build's whole log (whole_build_log: the failed step's log, the build's own log,
                                   every other step log of that build)
  crashes/<program>-<time>.txt     a game that crashed (shared/runtime/crash_log.h): the game's output up to the crash
                                   and the crash's report (a fatal exit that is no signal, why exit-…: its reason is the
                                   output's last line, the message here), or the path of the game's log when the log was on; a test
                                   run's (owner: other than user, TOTK_SLOT_OWNER) is dropped, never sent
  DiagnosticReports/*.ips          macOS's own report of a crash of one of our apps (bundle id org.macnativegames.*),
                                   sent with the crash file it belongs to, or alone when the game left none (a crash
                                   the handler never saw: a kill, the GPU's watchdog)

`python -m tools.builder_jobs reports` (send_pending) sends what is waiting: the Launcher runs it at its start and
every ten minutes (ErrorReports.swift), a failed build right away. A report that went is moved to sent/ (the newest
KEEP_SENT stay), one that could not go waits for the next time; a macOS report is remembered by name (ips-sent.txt).
Each kind has its switch in the Launcher's settings (build-errors-off, crash-reports-off next to usage-stats-off); with
it off nothing of that kind leaves the Mac and what waits is dropped.

Everything is cleaned before it leaves (build_errors.clean: home folders, volume names, runs of 32+ hex digits) and
the site cleans it again. A whole log goes gzip-compressed (at most GZ_MAX packed: a longer one loses its beginning);
the site keeps it in its file store (MacNativeGamesWeb lib/builderrors.js)."""
import base64
import fcntl
import gzip
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

from tools.builder_jobs import build_errors

LOGS = Path.home() / 'Library/Logs/MacNativeGames'
DIAGNOSTICS = Path.home() / 'Library/Logs/DiagnosticReports'
CRASH_OFF = 'crash-reports-off'
KEEP_SENT = 20          # sent reports kept for a look
KEEP_WAITING = 50       # reports that could not go yet
PER_RUN = 10            # reports sent by one run
SETTLE_S = 30           # a crash file younger than this may still be written
IPS_DAYS = 14           # macOS reports older than this are not sent
GZ_MAX = 2_400_000      # one log packed (the site takes 4.5 MB a request)
OUTPUT_TAIL = 48_000    # the output's end shown on the site's page
DETAIL_MAX = 6_000
BUNDLE = re.compile(r'^org\.macnativegames\.([a-z0-9][a-z0-9-]{1,23})$')


def crashes_on(folder=None):
    return not (Path(folder or build_errors.data_dir()) / CRASH_OFF).exists()


def packed(text):
    """base64 of the text gzip-compressed, its beginning cut until it is at most GZ_MAX packed."""
    data = text.encode('utf-8', 'replace')
    while True:
        gz = gzip.compress(data, 6)
        if len(gz) <= GZ_MAX or len(data) < 1024:
            return base64.b64encode(gz).decode()
        data = data[len(data) // 4:]


def _read(path, limit=None):
    try:
        with open(path, 'rb') as f:
            if limit:
                f.seek(0, os.SEEK_END)
                f.seek(max(0, f.tell() - limit))
            return f.read().decode('utf-8', 'replace')
    except (OSError, TypeError):
        return ''


# --- build errors -------------------------------------------------------------------------------------------------

def whole_build_log(step_log, build_log, since):
    """The failed step's log, the build's own log and every other step log of this build (changed since `since`),
    each under a ===== <name> ===== line."""
    parts, seen = [], set()

    def add(path):
        path = Path(path)
        if path in seen or not path.is_file():
            return
        seen.add(path)
        parts.append(f'===== {path.name} =====\n{_read(path)}')
    for path in (step_log, build_log):
        if path:
            add(path)
    if step_log:
        try:
            others = sorted((p for p in Path(step_log).parent.iterdir() if p.is_file() and p.stat().st_mtime >= since),
                            key=lambda p: p.stat().st_mtime)
        except OSError:
            others = []
        for path in others:
            add(path)
    return build_errors.clean('\n'.join(parts))


def queue_build(fields, log, logs=LOGS):
    """Saves a failed build's report to build-errors/ for send_pending; the file's path, or None."""
    if not fields:
        return None
    folder = logs / 'build-errors'
    try:
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / f'{time.strftime("%Y%m%d-%H%M%S")}-{fields.get("game", "game")}.json'
        n = 1
        while path.exists():
            n += 1
            path = path.with_name(f'{path.stem.split("~")[0]}~{n}.json')
        tmp = path.with_suffix('.tmp')
        tmp.write_text(json.dumps({**fields, 'log': log}, ensure_ascii=False))
        tmp.rename(path)
        return path
    except OSError:
        return None


def build_body(path):
    try:
        b = json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return None
    log = b.pop('log', '') or ''
    return {**b, 'type': 'build', **({'log_gz': packed(log)} if log else {})}


# --- crashes ------------------------------------------------------------------------------------------------------

def parse_crash(text):
    """A crash file's header (program, why, time, log) and its two parts: the output before the crash and the report."""
    head, _, rest = text.partition('\n--- ')
    fields = dict(line.split(': ', 1) for line in head.splitlines()[1:] if ': ' in line)
    output, report = '', ''
    if rest.startswith('output ---\n'):
        output, _, report = rest[len('output ---\n'):].partition('--- crash ---\n')
    return fields, output, report


_HEADER_ONLY = ('program', 'why', 'time', 'owner', 'log', 'output')
_REGISTER = re.compile(r'^x=', re.M)


def crash_state(fields):
    """What the game was doing (crash_log.h crash_put_state: uptime, thread, memory, the picture settings), as lines for
    the top of the report the site shows."""
    return ''.join(f'{k}: {v}\n' for k, v in fields.items() if k not in _HEADER_ONLY)


def name_registers(report):
    """The handlers print x0..x28 as 29 lines of "x=" in order: name them, so x21 need not be counted."""
    count = iter(range(1 << 30))
    return _REGISTER.sub(lambda m: f'x{next(count) % 29}=', report)


_LOCATION = re.compile(r'^(?:[\w.-]+ offset=(?:0x)?[0-9a-f]+|[pl]c host \S+)', re.M)
_SIGNAL = re.compile(r'\] signal=(?:0x)?([0-9a-f]+)')   # the games' own loaders print 0x…, the shared one not
_FRAME = re.compile(r'^\d+\s+(\S+)\s+0x[0-9a-f]+ (\S+)', re.M)
_CRASH_FILE = re.compile(r'^(.+)-(\d+)(?:~\d+)?\.txt$')
_PC = re.compile(r'^pc=(?:0x)?([0-9a-f]+)', re.M)
#: crash_log.h crash_take_turn: the report of a thread that crashed while the first one's was being written
ANOTHER_THREAD = "--- another thread's crash ---\n"


_MEMORY = re.compile(r'^--- memory ---\n.*?(?:^--- end of memory ---\n|\Z)', re.M | re.S)


def without_memory(report):
    """The report without the memory near the crash (crash_log.h crash_put_memory): that is in the whole log, and in the
    summary it would push out what comes after it."""
    return _MEMORY.sub('', report)


def app_location(report, fields):
    """A crash in the app's own code: 'TOTK+0x128330', its place in the app's binary (the header's "program at", crash_log.h
    crash_find_code), or ''."""
    pc, at = _PC.search(report), re.fullmatch(r'0x([0-9a-f]+)-0x([0-9a-f]+)', fields.get('program at', ''))
    if not pc or not at or not int(at.group(1), 16) <= int(pc.group(1), 16) < int(at.group(2), 16):
        return ''
    return f"{fields.get('program') or 'the app'}+0x{int(pc.group(1), 16) - int(at.group(1), 16):x}"


def crash_message(why, report, fields=None, host=''):
    """'signal 11 at main offset=…' / 'abort at …': what the site groups and lists. host: where macOS saw it (ips_location)."""
    report = report.partition(ANOTHER_THREAD)[0]
    signal = _SIGNAL.search(report)
    what = f'signal {int(signal.group(1), 16)}' if signal else (why or 'crash')
    # The handlers print the crash's own place above the frames. A crash that is in none of the game's modules has none
    # there: the first place below is its caller's, and was listed as the crash's (reports 510, 901 and 950, 2026-12-22).
    here, _, callers = report.partition('frame lr=')
    where = _LOCATION.search(here)
    if where:
        return f'{what} at {where.group(0).strip()}'
    caller = _LOCATION.search(callers)
    if caller:
        place = host or app_location(here, fields or {})
        return f"{what} {f'at {place}' if place else 'outside the game code'}, called from {caller.group(0).strip()}"
    # an abort's host call stack (backtrace_symbols_fd: "3  TOTK  0x… symbol + 44"): its first frame past the handler
    for frame in _FRAME.finditer(report):
        if not frame.group(1).startswith('libsystem') and frame.group(2) not in ('abort_report', '_sigtramp', 'abort', 'raise'):
            return f'{what} at {frame.group(1)} {frame.group(2)}'
    return what


def ips_location(ips):
    """Where macOS saw the crash: the crashed thread's first frame outside the system libraries ('TOTK2 prog_stage_set'),
    or ''. A crash in a host function or a kill leaves no guest module offset in the game's own report."""
    try:
        body = json.loads(ips.split('\n', 1)[1])
        images = body.get('usedImages', [])
        thread = next(t for t in body.get('threads', []) if t.get('triggered'))
    except (IndexError, ValueError, StopIteration, AttributeError):
        return ''
    for frame in thread.get('frames', []):
        try:
            image = images[frame['imageIndex']].get('name') or '?'
        except (KeyError, IndexError, TypeError):
            continue
        symbol = frame.get('symbol') or ''
        if image.startswith(('libsystem_', 'libdyld')) or symbol in ('abort', 'raise', '_sigtramp'):
            continue
        return f'{image} {symbol}' if symbol and not symbol.startswith('<') else f"{image}+0x{frame.get('imageOffset', 0):x}"
    return ''


def ips_reason(ips):
    """Why macOS ended the process, from its report: 'SIGABRT (EXC_CRASH): abort() called', 'SIGKILL (EXC_CRASH): JETSAM
    per-process-limit', or ''. A crash without a crash file of our own would otherwise say only "ended by macOS"."""
    try:
        body = json.loads(ips.split('\n', 1)[1])
    except (IndexError, ValueError):
        return ''
    if not isinstance(body, dict):
        return ''
    exc = body.get('exception') if isinstance(body.get('exception'), dict) else {}
    what = ' '.join(x for x in (str(exc.get('signal') or ''), f"({exc['type']})" if exc.get('type') else '') if x)
    why = []
    for lines in (body.get('asi') or {}).values() if isinstance(body.get('asi'), dict) else ():
        why += [str(line).strip() for line in lines if str(line).strip()] if isinstance(lines, list) else []
    term = body.get('termination') if isinstance(body.get('termination'), dict) else {}
    if not why and term:
        why = [' '.join(str(term[k]) for k in ('namespace', 'indicator') if term.get(k))]
    reason = '; '.join(w for w in why if w)[:160]
    return f'{what}: {reason}' if what and reason else what or reason


def ips_header(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return json.loads(f.readline())
    except (OSError, ValueError):
        return {}


def our_ips(diagnostics=DIAGNOSTICS, now=None):
    """macOS's reports of our apps' crashes from the last IPS_DAYS days: [(path, header)], oldest first."""
    now = now or time.time()
    found = []
    try:
        paths = list(Path(diagnostics).glob('*.ips'))
    except OSError:
        return []
    for path in paths:
        try:
            if now - path.stat().st_mtime > IPS_DAYS * 86400:
                continue
        except OSError:
            continue
        head = ips_header(path)
        if BUNDLE.match(str(head.get('bundleID', ''))):
            found.append((path, head))
    return sorted(found, key=lambda x: x[0].stat().st_mtime)


def ips_for(program, at, ips):
    """The macOS report of the crash of `program` at `at` (it comes within ten minutes after)."""
    best = None
    for path, head in ips:
        if head.get('app_name') != program:
            continue
        delta = path.stat().st_mtime - at
        if -10 <= delta <= 600 and (best is None or delta < best[0]):
            best = (delta, path, head)
    return best and best[1:]


LOG_GONE = ('(the game\'s log was on, and a later start of the game replaced it before this report was sent: the crash\'s '
            'output and report are lost; a game built from 2026-12-14 keeps them in its crash file)\n')


def crashed_runs_log(fields):
    """The log of the run that crashed, for a crash file that holds only the log's path (crash_log.h before 2026-12-14):
    the log, or the one the next start moved aside (<name>.previous.log, games/totk/app/launcher.m), whichever was made
    at that run's start: born after the run started (time - uptime, two minutes' leeway for the app's launcher) and not
    after the crash. A later run's log (born after the crash) or one a port's launcher emptied and wrote again (born at
    its first start) is never read: 2026-12-14 five reports went with the output of the run being played when they were
    sent, and no crash in it. None: neither is the crashed run's."""
    try:
        crashed = float(fields['time'])
        started = crashed - float(fields.get('uptime', '0').split()[0])
    except (KeyError, ValueError, IndexError):
        return None
    log = Path(fields['log']).expanduser()
    for candidate in (log, log.with_name(f'{log.stem}.previous{log.suffix}')):
        try:
            born = candidate.stat().st_birthtime
        except (OSError, AttributeError):
            continue
        if started - 120 <= born <= crashed:
            return _read(candidate, 8 << 20)
    return None


def crash_body(path, ips_path=None, head=None, folder=None):
    """The report of one crash: from its crash file (and macOS's report), or from macOS's report alone."""
    machine = build_errors.machine(Path.home())
    if path:
        fields, output, report = parse_crash(_read(path))
        program, why = fields.get('program', ''), fields.get('why', '')
        whole = _read(path)
        if fields.get('log') and 'output' not in fields:   # a crash file from before 2026-12-14 with the log on: its path
            log = crashed_runs_log(fields)
            if log is None:
                report = LOG_GONE
            else:
                at = max(log.rfind('] signal='), log.rfind('] host abort'))
                cut = log.rfind('\n', 0, at) + 1 if at >= 0 else len(log)
                output, report = log[:cut], log[cut:]
                whole += f'--- output ---\n{output}--- crash ---\n{report}'
    else:
        program, why, output, report, whole = head.get('app_name', ''), 'killed', '', '', ''
    head = head or {}
    bundle = BUNDLE.match(str(head.get('bundleID', '')))
    game = bundle.group(1) if bundle else re.sub(r'[^a-z0-9-]', '', program.lower())[:24] or 'game'
    ips = _read(ips_path) if ips_path else ''
    where = ips_location(ips) if ips else ''
    if not path:   # a crash only macOS saw: its report is the macOS one's exception and thread
        report = ips[:DETAIL_MAX]
    state = crash_state(fields) if path else ''
    if path and why.startswith('exit') and report == LOG_GONE:   # its reason line went with the replaced log
        message = f'{why}: its log was replaced by a later start before this report was sent'
    elif path and why.startswith('exit'):   # a fatal exit that is no signal (exit-die, exit-fail, …): its reason is its
        # last "[exit]" line (exit_reason.h), which another thread's line may follow; a game from before 2026-12-13
        # writes none: the output's last line
        lines = [line for line in output.rstrip().splitlines() if line.strip()]
        report = '\n'.join(lines[-80:]) + '\n' if lines else ''
        reason = next((line for line in reversed(lines) if line.startswith('[exit] ')), lines[-1] if lines else 'no reason printed')
        message = f'{why}: {reason.strip()}'
    else:
        reason = ips_reason(ips) if not path else ''
        message = crash_message(why, report, fields, where) if path else (
            f'{program} ended by macOS: {reason} (no crash log)' if reason else f'{program} ended by macOS (no crash log)')
    if where and ' at ' not in message:
        message += f' at {where}'
    clean = build_errors.clean
    return {
        'type': 'crash', 'install': build_errors.install_id(folder), 'game': game, 'kind': why[:20],
        'source': 'launcher', 'launcher': os.environ.get('MNG_LAUNCHER_VERSION', '')[:32],
        'app_version': str(head.get('app_version', ''))[:20], **machine,
        'message': clean(message),
        'detail': clean((state + name_registers(without_memory(report)))[:DETAIL_MAX]), 'step': re.sub(r'[^0-9A-Za-z._-]', '_', program)[:80],
        'step_log': clean(output[-OUTPUT_TAIL:]),
        **({'log_gz': packed(clean(whole))} if whole else {}),
        **({'ips_gz': packed(clean(ips))} if ips else {}),
    }


# --- sending ------------------------------------------------------------------------------------------------------

def start_sending(popen=subprocess.Popen):
    """Runs `python -m tools.builder_jobs reports` on its own (the job does not wait); True when it started."""
    root = Path(__file__).resolve().parents[2]
    env = {**os.environ, 'PYTHONPATH': str(root), 'PYTHONDONTWRITEBYTECODE': '1'}
    try:
        popen([sys.executable, '-B', '-m', 'tools.builder_jobs', 'reports'], cwd=root, env=env, stdin=subprocess.DEVNULL,
              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        return True
    except OSError:
        return False


def post(body, url, run=subprocess.run):
    """POSTs one report (curl, as every download here); True when the site took it."""
    try:
        r = run(['/usr/bin/curl', '-sS', '-m', '60', '-o', '/dev/null', '-w', '%{http_code}', '-X', 'POST',
                 '-H', 'content-type: application/json', '--data-binary', '@-', url],
                input=json.dumps(body).encode(), capture_output=True, timeout=90)
    except (OSError, subprocess.SubprocessError):
        return False
    return r.returncode == 0 and r.stdout.decode().strip().startswith('2')


def _done(path, logs):
    sent = logs / 'sent'
    try:
        sent.mkdir(parents=True, exist_ok=True)
        path.rename(sent / path.name)
    except OSError:
        path.unlink(missing_ok=True)


def _prune(folder, keep):
    try:
        files = sorted((p for p in folder.iterdir() if p.is_file()), key=lambda p: p.stat().st_mtime)
    except OSError:
        return
    for p in files[:-keep] if keep else files:
        p.unlink(missing_ok=True)


def send_pending(folder=None, logs=LOGS, diagnostics=DIAGNOSTICS, url=None, send=post, now=None):
    """Sends what waits (oldest first, PER_RUN at most); returns {'sent': n, 'waiting': n}, or {'busy': True} while
    another run sends (the Launcher's timer and a failed build's own run)."""
    Path(logs).mkdir(parents=True, exist_ok=True)
    with open(Path(logs) / '.sending.lock', 'w') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return {'busy': True}
        return _send_pending(folder, logs, diagnostics, url, send, now)


def _send_pending(folder, logs, diagnostics, url, send, now):
    url = url or os.environ.get('MNG_BUILD_ERRORS_URL') or build_errors.URL
    now = now or time.time()
    logs, builds_dir, crash_dir = Path(logs), Path(logs) / 'build-errors', Path(logs) / 'crashes'
    builds_on, crash_on = build_errors.on(folder), crashes_on(folder)
    if not builds_on:
        _prune(builds_dir, 0)
    if not crash_on:
        _prune(crash_dir, 0)
    work = []   # (time, kind, path)
    for d, kind, on in ((builds_dir, 'build', builds_on), (crash_dir, 'crash', crash_on)):
        try:
            work += [(p.stat().st_mtime, kind, p) for p in d.iterdir() if p.is_file() and p.suffix in ('.json', '.txt')
                     and on and now - p.stat().st_mtime >= (SETTLE_S if kind == 'crash' else 0)]
        except OSError:
            pass
    ips = our_ips(diagnostics, now) if crash_on else []
    ips_sent_file = logs / 'ips-sent.txt'
    try:
        ips_sent = set(ips_sent_file.read_text().split('\n'))
    except OSError:
        ips_sent = set()
    claimed = set()
    sent = 0
    for _, kind, path in sorted(work)[:PER_RUN]:
        if kind == 'build':
            body = build_body(path)
        else:
            fields, _, _ = parse_crash(_read(path))
            if fields.get('owner', 'user') != 'user':   # a test run's crash (TOTK_SLOT_OWNER=claude …): ours, not a player's
                path.unlink(missing_ok=True)
                continue
            try:
                at = float(fields.get('time', path.stat().st_mtime))
            except ValueError:
                at = path.stat().st_mtime
            match = ips_for(fields.get('program', ''), at, [x for x in ips if x[0].name not in ips_sent])
            body = crash_body(path, *(match or (None, None)), folder=folder)
            if match:
                claimed.add(match[0].name)
        if body is None:
            path.unlink(missing_ok=True)
            continue
        if send(body, url):
            sent += 1
            _done(path, logs)
        else:
            claimed.clear()
            break   # no network: the rest waits too
    else:
        crashed = {}   # program -> the times of its crash files, waiting or sent (their macOS reports went with them)
        for d in (crash_dir, logs / 'sent'):
            for p in (d.iterdir() if d.is_dir() else ()):
                m = _CRASH_FILE.match(p.name)
                if m:
                    crashed.setdefault(m.group(1), []).append(int(m.group(2)))
        for path, head in ips:   # crashes only macOS saw
            if sent >= PER_RUN or path.name in ips_sent or path.name in claimed:
                continue
            if any(-10 <= path.stat().st_mtime - t <= 600 for t in crashed.get(head.get('app_name', ''), ())):
                claimed.add(path.name)   # a crash file of its own covers it
                continue
            if now - path.stat().st_mtime < SETTLE_S:
                continue
            if not send(crash_body(None, path, head, folder=folder), url):
                break
            sent += 1
            claimed.add(path.name)
    if claimed:
        names = sorted((ips_sent | claimed) - {''})[-500:]
        try:
            logs.mkdir(parents=True, exist_ok=True)
            ips_sent_file.write_text('\n'.join(names) + '\n')
        except OSError:
            pass
    _prune(logs / 'sent', KEEP_SENT)
    _prune(builds_dir, KEEP_WAITING)
    _prune(crash_dir, KEEP_WAITING)
    waiting = sum(1 for d in (builds_dir, crash_dir) if d.is_dir() for p in d.iterdir() if p.is_file())
    return {'sent': sent, 'waiting': waiting}
