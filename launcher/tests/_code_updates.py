"""A small code update for the tests of launcher/code_package.py and code_updates.py: source folders, the archive a Launcher
carries, a signed package, and a server that answers as GitHub does (one byte range a request)."""
import hashlib
import http.server
import os
from pathlib import Path
import re
import subprocess
import tarfile
import threading

from _repos import MAC  # noqa: F401  (tools.builder_app)
from tools.builder_app import code_package

ANYONE = f'identifier "{code_package.IDENTIFIER}"'   # what a test Launcher asks of the signature (MNGCodeRequirement)


def write(root, files):
    """{path: text or bytes; ('->', target) a link; ('x', data) a program; None taken away} into the folder root."""
    for path, what in files.items():
        target = Path(root, path)
        if what is None:
            target.unlink()
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(what, tuple) and what[0] == '->':
            target.unlink(missing_ok=True)
            target.symlink_to(what[1])
            continue
        program, data = (True, what[1]) if isinstance(what, tuple) else (False, what)
        target.unlink(missing_ok=True)
        target.write_bytes(data.encode() if isinstance(data, str) else data)
        target.chmod(0o755 if program else 0o644)
    return Path(root)


def archive(folder, path):
    """The folder as the source.tar.gz of a Launcher; its SHA-256."""
    with tarfile.open(path, 'w:gz') as tar:
        for name in sorted(os.listdir(folder)):
            tar.add(Path(folder, name), name)
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def sign(bundle, identifier=code_package.IDENTIFIER):
    subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', '--identifier', identifier, str(bundle)],   # nested: not the app
                   check=True, capture_output=True)


def note(number, zh='修好了一个问题', en='A problem is fixed', time='2026-12-23T10:00:00+01:00'):
    return {'number': number, 'time': time, 'items': [{'zh': zh, 'en': en}]}


def said(number=2, commit='c' * 40, games=None, notes=None, time='2026-12-23T10:00:00+01:00'):
    return {'commit': commit, 'number': number, 'time': time, 'games': games or {'oot': f'{number:016x}'},
            'notes': [note(number)] if notes is None else notes}


def package(folder, carried, new, sign=sign, steps=(), **about):
    """MNG-Code-<number>.mngcode and code.zip in folder: carried is {Launcher version: (its unpacked code, archive SHA-256)},
    steps the folders of earlier updates."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    parts = []
    starts = [(old, archived, version) for version, (old, archived) in carried.items()]
    starts += [(old, code_package.digest(code_package.tree(old)), None) for old in steps]
    for i, (old, start, version) in enumerate(starts):
        part = folder / f'{i}.part'
        with part.open('wb') as out:
            parts.append((part, start, version, code_package.write_part(old, new, out, level=3)))
    about = said(**about)
    target = folder / f'MNG-Code-{about["number"]}.mngcode'
    statement = code_package.write_package(target, parts, about, sign, folder)
    for part, *_ in parts:
        part.unlink()
    return target, statement


class Server:
    """Serves files by path, one range a request as GitHub's downloads do; counts and records what was asked."""
    def __init__(self):
        self.files, self.hits, self.ranges = {}, {}, []
        self.cut = {}        # path: stop the answer after this many bytes, once
        self.instead = {}    # path: pages answered with a 200, each once (a hotel's login page)
        self.no_ranges = False
        self.slow = 0        # seconds before each 64 KB
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def do_GET(self):
                outer.hits[self.path] = outer.hits.get(self.path, 0) + 1
                body = outer.files.get(self.path)
                if body is None:
                    self.send_response(404)
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                asked = re.fullmatch(r'bytes=(\d+)-(\d+)', self.headers.get('Range') or '')
                pages = outer.instead.get(self.path)
                page = pages.pop(0) if pages else None
                body = body if page is None else page
                if asked and page is None and not outer.no_ranges:
                    first, last = int(asked[1]), min(int(asked[2]), len(body) - 1)
                    outer.ranges.append((self.path, first, last))
                    self.send_response(206)
                    self.send_header('Content-Range', f'bytes {first}-{last}/{len(body)}')
                    body = body[first:last + 1]
                else:
                    self.send_response(200)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                stop = None if asked and outer.no_ranges else outer.cut.pop(self.path, None)   # no part: the client leaves by itself
                for at in range(0, len(body) if stop is None else min(stop, len(body)), 1 << 16):
                    if outer.slow:
                        threading.Event().wait(outer.slow)
                    self.wfile.write(body[at:at + (1 << 16)][:None if stop is None else stop - at])
                if stop is not None:
                    self.wfile.flush()
                    self.close_connection = True

            def handle_one_request(self):
                try:
                    super().handle_one_request()
                except (BrokenPipeError, ConnectionResetError):   # the client left
                    self.close_connection = True

            def log_message(self, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.httpd.daemon_threads = True
        self.url = f'http://127.0.0.1:{self.httpd.server_address[1]}'
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def publish(self, folder, place='/code/'):
        for path in Path(folder).iterdir():
            if path.is_file():
                self.files[place + path.name] = path.read_bytes()

    def close(self):
        self.httpd.shutdown()
        self.httpd.server_close()
