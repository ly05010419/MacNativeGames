"""The newest code for a released MNG Launcher, without a newer Launcher (user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能
下载代码用，除非launcher有更新 才更新launcher").

A Launcher carries the code it was released with (bundled_job.prepare). Code published after it is a package (code_package.py)
at the addresses its Info.plist names (MNGCodeUpdates, GitHub first). A build or an update of a game asks for the newest first
(latest), downloads only what differs from code that is here, and runs with it; every other job runs the newest code that is
here (here). Without a network the code that is here is used: the Launcher works offline as before. A player whose network does
not reach the addresses drops the package itself on the window (take).

What is trusted: the signature of the package's bundle, which must be the Launcher's own team's (requirement), and through the
statement in it the SHA-256 of a downloaded part and the digest of the finished folder. The code that decides this is the
signed app's own, never a download's.

  <support>/sources/
    <64 digits>/              code: the carried one by its archive's SHA-256, an update by its folder's digest (code_package)
      .ready                  written last; every job holds a shared lock on it while it runs (hold)
      .mng-code.json          which code it is: commit, number, each game's fingerprint (tools/game_code.py)
      .mng-code-update.json   an update's: the carried codes it is for
    code-check.json           the newest statement seen: for the window (its notes) and the update buttons (newest)
    .code-<12 digits>.part    a download; one that was cut off is kept and continued by the next
"""
from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
from pathlib import Path
import plistlib
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

sys.path.insert(0, str(Path(__file__).resolve().parent))
import code_package                    # noqa: E402  (beside this file, in the app and in the checkout)
import launcher_releases as releases   # noqa: E402
import launcher_update                 # noqa: E402

RECORD, MARK, STATE = '.mng-code.json', '.mng-code-update.json', 'code-check.json'
CONNECT = 6                       # seconds an address has to answer: GitHub cannot be reached from much of China
ASK = 15                          # and for its whole answer, a few KB
HEAD_START = 3                    # an address is asked when the ones before it have failed or not answered for this long
GRACE = 2                         # once one has answered, the others that were asked get this long: the newest answer counts
MAX_STATEMENT = 1 << 20
TRIES = 3                         # a download that is cut off goes on where it stopped, this often
REFUSED_FOR = 86400               # a code that did not work here is not downloaded again for a day
READY_WITHIN = 180                # seconds for the new code's own check (tools/builder_jobs ready)
_FOLDER = re.compile(r'[0-9a-f]{64}')


class CodeError(ValueError):
    """Why the newest code is not used, in the player's words."""


class Unusable(CodeError):
    """The new code does not start on this Mac, or is not what was announced."""


class NotWhole(Unusable):
    """What came out of the parts is not the folder the statement names."""


_text = releases.text


def _needs_launcher():
    return CodeError(_text('The newest code needs a newer MNG Launcher: update the Launcher first.',
                           '最新代码要用新版 Launcher：请先更新 Launcher。'))


def settings(resources):
    """What a released Launcher needs for code updates, or None: a Launcher built from a checkout names no address."""
    try:
        info = plistlib.loads((Path(resources).parent / 'Info.plist').read_bytes())
    except (OSError, plistlib.InvalidFileException, ValueError):
        return None
    addresses = tuple(a for a in info.get('MNGCodeUpdates') or () if isinstance(a, str) and a.endswith('/'))
    carried = info.get('MNGSourceArchiveSHA256', '')
    if not addresses or not _FOLDER.fullmatch(carried):
        return None
    return {'addresses': addresses, 'carried': carried, 'app': Path(resources).parent.parent,
            'requirement': info.get('MNGCodeRequirement')}


def requirement(conf):
    """What the signature on new code must satisfy: a Developer ID certificate of the team that signed this Launcher. One that
    has no team (tests; the release tool refuses a release that says so) names it in its Info.plist, MNGCodeRequirement."""
    try:
        team = launcher_update.signing(conf['app'])['team']
    except launcher_update.UpdateError as error:
        raise CodeError(str(error)) from None
    if re.fullmatch(r'[A-Z0-9]{10}', team):
        return (f'identifier "{code_package.IDENTIFIER}" and anchor apple generic '
                'and certificate 1[field.1.2.840.113635.100.6.2.6] exists '
                f'and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and certificate leaf[subject.OU] = "{team}"')
    if team or not conf['requirement']:
        raise CodeError(_text('This Launcher has no signature to compare new code with.', '这个 Launcher 没有可以用来核对新代码的签名。'))
    return conf['requirement']


# --- the code that is here --------------------------------------------------------------------------------------------------------
def _json(path):
    try:
        said = json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return {}
    return said if isinstance(said, dict) else {}


def _write(path, said):
    """The JSON object written whole: a file renamed."""
    part = Path(path).with_name(f'{Path(path).name}.{os.getpid()}')
    part.write_text(json.dumps(said, ensure_ascii=False))
    os.replace(part, path)


def record(folder):
    """What the code in folder says it is: commit, number, games. {} for code from before it was written down."""
    return _json(Path(folder) / RECORD)


def number(folder):
    n = record(folder).get('number')
    return n if type(n) is int else 0


def _usable(folder):
    return (folder / '.ready').is_file() and (folder / 'tools/builder_jobs/__main__.py').is_file()


def is_update(folder):
    return (Path(folder) / MARK).is_file()


def here(support, conf, carried):
    """The newest code on this Mac for this Launcher: the folder of an update made for it, else the carried code's."""
    updates = [mark.parent for mark in (Path(support) / 'sources').glob(f'*/{MARK}')
               if _FOLDER.fullmatch(mark.parent.name) and conf['carried'] in _json(mark).get('carried', ()) and _usable(mark.parent)]
    return max([Path(carried), *updates], key=number)   # the carried code, when an update is no newer


_held = []


def hold(folder):
    """Keep this code from being tidied away (tools/builder_jobs/old_sources.py) until this process ends."""
    lock = (Path(folder) / '.ready').open()
    fcntl.flock(lock, fcntl.LOCK_SH)
    _held.append(lock)


# --- what is known of newer code --------------------------------------------------------------------------------------------------
def state(support, conf):
    """code-check.json, when it is about this Launcher's code; {} otherwise."""
    said = _json(Path(support) / 'sources' / STATE)
    return said if said.get('for') == conf['carried'] else {}


def keep(support, conf, **fields):
    path = Path(support) / 'sources' / STATE
    path.parent.mkdir(parents=True, exist_ok=True)
    _write(path, {**state(support, conf), 'for': conf['carried'], **fields})


def _news(said):
    return {key: said[key] for key in ('commit', 'number', 'time', 'games', 'notes')}


def refused(support, conf, commit, now=None):
    """Why this code was not usable here within the last day, or None."""
    entry = (state(support, conf).get('refused') or {}).get(commit) or {}
    now = time.time() if now is None else now
    return entry.get('why') if 0 <= now - entry.get('at', 0) < REFUSED_FOR else None


def newest(support, conf, carried):
    """The code an update of a game would bring, for the update buttons: {commit, number, games}. The newest published one
    when it is known, newer than the code here and usable on this Mac; else the code here."""
    code, own = state(support, conf).get('code') or {}, record(here(support, conf, carried))
    if code.get('number', 0) > own.get('number', 0) and not refused(support, conf, code.get('commit')):
        own = code
    return {key: own.get(key) for key in ('commit', 'number', 'games')}


def _ask(address, wanted, folder, answers):
    """One address's statement into answers: (address, statement or None, what went wrong). It always answers."""
    try:
        file = folder / code_package.STATEMENT_FILE
        releases.curl(address + code_package.STATEMENT_FILE, output=file, max_time=ASK, max_size=MAX_STATEMENT, connect=CONNECT)
        answers.put((address, code_package.read_statement(file, wanted, folder), None))
    except Exception as error:   # whoever waits for the answers must get one from every address
        answers.put((address, None, error))


def ask(conf):
    """[(address, statement)] of the addresses that answered with one that is ours, the newest first, the first to answer first
    among equals; none when no code is out. An address is asked only when the ones before it do not answer; one that cannot be
    reached costs HEAD_START, not its whole time."""
    wanted, answers, good, problems = requirement(conf), queue.Queue(), [], []
    left, asked = list(conf['addresses']), 0
    # one that is still being asked when this ends finds its folder gone and leaves nothing behind
    with tempfile.TemporaryDirectory(prefix='mng-code-', ignore_cleanup_errors=True) as folder:
        while (left and not good) or asked > len(good) + len(problems):
            if left and not good:
                place = Path(folder, str(asked))
                place.mkdir()
                threading.Thread(target=_ask, args=(left.pop(0), wanted, place, answers), daemon=True).start()
                asked += 1
            try:
                address, said, problem = answers.get(timeout=GRACE if good else HEAD_START if left else None)
            except queue.Empty:
                if good:
                    break
                continue
            if said is None:
                problems.append((address, problem))
            else:
                good.append((address, said))
    if good:
        return sorted(good, key=lambda answer: -answer[1]['number'])
    if any(isinstance(problem, code_package.NewerFormat) for _, problem in problems):
        raise _needs_launcher()
    if any('returned error: 404' in str(problem) for _, problem in problems):   # reached, and it has none: not yet, or it was taken back
        return []
    said = '; '.join(f'{urllib.parse.urlsplit(address).hostname}: {_short(problem)}' for address, problem in problems)
    raise CodeError(_text(f'The newest code could not be fetched ({said}).', f'没能取到最新代码（{said}）。'))


def _short(problem):
    """A curl error without the address it begins with, its number once: 'curl 28 Connection timed out after 6000 ms'."""
    return re.sub(r'^(?:\S+?://\S+: )?(?:(curl \d+) curl: \(\d+\) )?', lambda m: f'{m[1]} ' if m[1] else '', str(problem)).strip()


def check(support, conf, carried, now=None):
    """Ask for the newest code and keep what is said of it for the window. Returns [(address, statement)], the newest first."""
    answers = ask(conf)
    said = answers[0][1] if answers else {'carried': ()}
    out, known = _news(said) if conf['carried'] in said['carried'] else {}, state(support, conf).get('code') or {}
    if out.get('number', 0) < known.get('number', 0) <= number(here(support, conf, carried)):   # came as a file (take) and is in use
        out = known
    keep(support, conf, checked_at=time.time() if now is None else now, carried=number(carried), code=out or None)
    return answers


# --- getting it -------------------------------------------------------------------------------------------------------------------
@contextmanager
def _alone(support, say):
    """One download or installation at a time; another job waits for it and then finds the code here."""
    root = Path(support) / 'sources'
    root.mkdir(parents=True, exist_ok=True)
    with (root / '.code.lock').open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            say('waiting')
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield root


def ways(said, conf, root, carried):
    """The parts that make this Launcher's new code from code that is here, the smallest first: [(part, folder)]."""
    own = said['carried'][conf['carried']]
    steps = [(step, root / step['from']) for step in said.get('steps', []) if step['tree'] == own['tree'] and _usable(root / step['from'])]
    return sorted([(own, Path(carried)), *steps], key=lambda way: way[0]['size'])


def _adopt(root, tree, conf):
    """The folder of the new code when it is here already (also one that was made for another Launcher), else None."""
    folder = root / tree
    if not _usable(folder):
        return None
    said = _json(folder / MARK)
    if conf['carried'] not in said.get('carried', ()):
        _write(folder / MARK, {**said, 'carried': [*said.get('carried', ()), conf['carried']]})
    return folder


def fetch(support, conf, carried, unpack, answers, say):
    """The folder of the newest code of answers (check), downloaded and made here unless it is there already."""
    said = answers[0][1]
    if conf['carried'] not in said['carried']:
        raise _needs_launcher()
    why = refused(support, conf, said['commit'])
    if why:
        raise CodeError(why)
    have = [address for address, other in answers if other['commit'] == said['commit']]
    addresses = [*have, *(a for a in conf['addresses'] if a not in have)]   # one that was not asked has the package as well
    with _alone(support, say) as root:
        done = _adopt(root, said['carried'][conf['carried']]['tree'], conf)
        if done:
            return done
        for part, start in ways(said, conf, root, carried):
            own = start == Path(carried)
            file = _downloaded(root, addresses, said['package'], part, say)
            try:
                return make(support, conf, said, part, file, 0, start, unpack if own else None, say)
            except Unusable as error:
                if own or not isinstance(error, NotWhole):   # else the longer way, from the carried code, is left
                    keep(support, conf, refused={said['commit']: {'why': str(error), 'at': time.time()}})
                    raise
            finally:
                file.unlink(missing_ok=True)


def _downloaded(root, addresses, package, part, say):
    """The part as a file of its own, from the first address that gives it whole. When none does, the first one's reason counts."""
    file = root / f'.code-{part["sha256"][:12]}.part'
    for old in root.glob('.code-*.part'):   # another package's: nobody will finish it
        if old != file:
            old.unlink(missing_ok=True)
    problems = []
    for address in addresses:
        try:
            download(address + package, part, file, say)
            return file
        except CodeError as error:
            problems.append(error)
    raise problems[0]


def download(url, part, target, say):
    """The part's bytes of the package at url into the file target, going on after what an earlier download left there."""
    size, problem = part['size'], ''
    for attempt in range(TRIES):
        have = target.stat().st_size if target.is_file() else 0
        if have > size:
            target.unlink()
            have = 0
        if have == size:
            break
        if attempt:
            time.sleep(1)
        wanted = url, part['offset'] + have, size - have, target
        status, problem = _range(*wanted, lambda: say('downloading', done=target.stat().st_size, total=size))
        if status == '200':
            problem = _out_of_all(*wanted, lambda done, total: say('downloading', done=done, total=total))
        if status.startswith('4'):   # it is not there: asking again changes nothing
            break
    if not target.is_file() or target.stat().st_size != size:
        raise CodeError(_text(f'The download of the newest code stopped ({problem}).', f'最新代码下载中断了（{problem}）。'))
    say('downloading', done=size, total=size)
    if _digest(target, 0, size) != part['sha256']:
        target.unlink()
        raise CodeError(_text('The download of the newest code was damaged. Try again.', '下载的代码坏了，请再试一次。'))


def _range(url, start, count, target, tick):
    """count bytes of url from start, added to target: (the server's status, '' or what went wrong). The bytes that did come
    stay for the next try."""
    have = target.stat().st_size if target.is_file() else 0
    cmd = [*releases.command(url, connect=CONNECT), '--speed-limit', '1024', '--speed-time', '30', '--max-time', '3600',
           '--max-filesize', str(count), '-r', f'{start}-{start + count - 1}', '-w', '%{stderr}%{http_code}', url]
    with target.open('ab') as out, subprocess.Popen(cmd, stdout=out, stderr=subprocess.PIPE, text=True) as p:
        try:
            while p.poll() is None:
                time.sleep(0.25)
                tick()
        finally:
            if p.poll() is None:   # the job was cancelled
                p.terminate()
        said = p.stderr.read().strip()
    status = said[-3:]
    if status != '206' and target.stat().st_size > have:   # other bytes than the ones asked for (_out_of_all), or a page
        os.truncate(target, have)
    return status, '' if p.returncode == 0 and status == '206' else said[:-3].strip() or f'HTTP {status}'


def _out_of_all(url, start, count, target, tick):
    """The same from a server that sends all of a file whatever part is asked for, as any may: what is before start goes by, and
    nothing after the last byte is waited for. '' or what went wrong. Only all of it stays: what came may be a login page."""
    have, passed, end, told = target.stat().st_size, 0, start + count, 0
    cmd = [*releases.command(url, connect=CONNECT), '--speed-limit', '1024', '--speed-time', '30', '--max-time', '3600', url]
    with target.open('ab') as out, subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as p:
        try:
            while passed < end and (block := p.stdout.read(min(end - passed, 1 << 16))):
                out.write(block[max(0, start - passed):])
                passed += len(block)
                if time.monotonic() - told > 0.25:
                    tick(passed, end)
                    told = time.monotonic()
        finally:
            p.terminate()
            if passed < end:
                out.truncate(have)
        said = p.stderr.read().decode(errors='replace').strip()
    return '' if passed == end else said or f'{passed} of {end} bytes'


def _digest(path, offset, size):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        f.seek(offset)
        while size > 0 and (block := f.read(min(size, 1 << 20))):
            h.update(block)
            size -= len(block)
    return h.hexdigest()


# --- making the folder ------------------------------------------------------------------------------------------------------------
def make(support, conf, said, part, package, offset, start, unpack, say):
    """The folder of the new code: a copy of start, which is code that is here, changed by the part in the file package, taken
    only when its digest is the statement's and it starts. unpack(folder) gives the carried code from the app's own archive,
    for when the copy of the carried code does not do (a file in it was changed since)."""
    say('installing')
    root = Path(support) / 'sources'
    stage = Path(tempfile.mkdtemp(prefix='.source-', dir=root))
    try:
        code = _first_whole([lambda folder: _copy(start, folder), *([unpack] if unpack else [])], stage, part, package, offset)
        own = record(code)
        if (own.get('commit'), own.get('number')) != (said['commit'], said['number']):
            raise Unusable(_text('The new code is not the one that was announced.', '下载的代码和说明的不是同一份。'))
        (code / '.mng-source-commit').write_text(said['commit'] + '\n')
        _starts(code, conf['app'], said['commit'])
        _write(code / MARK, {'carried': [conf['carried']]})
        (code / '.ready').write_text(part['tree'] + '\n')
        with (root / '.install.lock').open('a') as lock:   # as bundled_job.prepare
            fcntl.flock(lock, fcntl.LOCK_EX)
            target = root / part['tree']
            if target.exists():   # a folder without its .ready (_adopt): nothing ever ran from it
                shutil.rmtree(target)
            code.rename(target)
        return target
    finally:
        shutil.rmtree(stage, ignore_errors=True)


def _first_whole(sources, stage, part, package, offset):
    """stage/code: the first of sources that the part turns into the folder the statement names."""
    code, made, problem = stage / 'code', stage / 'made', None
    for fill in sources:
        for folder in (code, made):
            shutil.rmtree(folder, ignore_errors=True)
        made.mkdir()
        try:
            fill(code)
            code_package.apply(package, offset, part['size'], code, made)
            found = code_package.digest(code_package.tree(code))
            if found == part['tree']:
                return code
            problem = f'{found[:12]}, not {part["tree"][:12]}'
        except (code_package.PackageError, FileNotFoundError, subprocess.CalledProcessError) as error:
            problem = error
    raise NotWhole(_text(f'The new code did not come out whole ({problem}).', f'新代码拼出来不完整（{problem}）。'))


def _copy(start, folder):
    """The code in start as it was published. On APFS the copy shares every file with it until the part changes one, so an
    update takes the room of what it changes, not another 350 MB."""
    subprocess.run(['/bin/cp', '-Rc', f'{start}/.', str(folder)], check=True, capture_output=True)
    for name in ('.ready', '.mng-source-commit', MARK):
        (folder / name).unlink(missing_ok=True)


def _starts(folder, app, commit):
    """Raises Unusable unless the new code's own check says it runs with this Launcher's Python (tools/builder_jobs ready)."""
    env = {**os.environ, 'PYTHONPATH': str(folder), 'PYTHONDONTWRITEBYTECODE': '1', 'MNG_REPO': str(folder), 'MNG_LAUNCHER_APP': str(app)}
    try:
        done = subprocess.run([sys.executable, '-u', '-B', '-m', 'tools.builder_jobs', 'ready'], cwd=folder, env=env,
                              capture_output=True, text=True, errors='replace', timeout=READY_WITHIN)
        if done.returncode == 0 and json.loads(done.stdout.strip().splitlines()[-1]).get('ready') == commit:
            return
        why = (done.stderr.strip().splitlines() or [f'exit {done.returncode}'])[-1]
    except (subprocess.TimeoutExpired, ValueError, IndexError, AttributeError) as error:
        why = str(error)
    raise Unusable(_text(f'The new code does not start on this Mac ({why}).', f'新代码在这台 Mac 上启动不了（{why}）。'))


# --- what the jobs ask for --------------------------------------------------------------------------------------------------------
def latest(support, conf, carried, unpack, say):
    """(folder, why): the newest code, downloaded when what is published is newer than what is here; or what is here, and why
    not the newest. Never raises for a network, a download or new code that does not work."""
    say('looking')
    try:
        answers = check(support, conf, carried)
        own = here(support, conf, carried)
        if not answers or answers[0][1]['number'] <= number(own):
            return own, None
        folder = fetch(support, conf, carried, unpack, answers, say)
    except (CodeError, OSError) as error:
        return here(support, conf, carried), str(error)
    say('ready', commit=record(folder).get('commit'), number=number(folder))
    return folder, None


def take(support, conf, carried, unpack, package, say):
    """The code in a package a player dropped on the window: (its folder, True), or (the code here, False) when that is as new.
    Raises CodeError when it is not one of ours or not for this Launcher."""
    say('looking')
    package = Path(package)
    try:
        with package.open('rb') as file:
            file.read(1)
    except OSError as error:   # moved since, or in a folder macOS keeps from the Launcher
        raise CodeError(_text(f'{package.name} cannot be read ({error.strerror}).', f'读不了 {package.name}（{error.strerror}）。')) from None
    with tempfile.TemporaryDirectory(prefix='mng-code-') as folder:
        try:
            said = code_package.read_statement(package, requirement(conf), folder)
        except code_package.NewerFormat:
            raise _needs_launcher() from None
        except code_package.PackageError as error:
            print(f'{package.name}: {error}', file=sys.stderr)   # the log's; the window says what to do
            raise CodeError(_text(f'{package.name} is not a code update of MNG Launcher, or it is damaged: download it again.',
                                  f'{package.name} 不是 MNG Launcher 的代码包，或者文件坏了：请重新下载。')) from None
    own, now = said['carried'].get(conf['carried']), here(support, conf, carried)
    if said['number'] <= number(now):
        return now, False
    if own is None:
        raise _needs_launcher()
    with _alone(support, say) as root:
        done = _adopt(root, own['tree'], conf)
        if done is None:
            if _digest(package, own['offset'], own['size']) != own['sha256']:
                raise CodeError(_text(f'{package.name} is damaged: download it again.', f'{package.name} 坏了：请重新下载。'))
            done = make(support, conf, said, own, package, own['offset'], Path(carried), unpack, say)
    if said['number'] >= (state(support, conf).get('code') or {}).get('number', 0):   # else newer code is known already
        keep(support, conf, carried=number(carried), code=_news(said))
    say('ready', commit=said['commit'], number=said['number'])
    return done, True
