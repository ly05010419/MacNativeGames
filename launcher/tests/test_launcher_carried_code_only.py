"""A downloaded Launcher runs only the code it carries (user 2026-11-20: "这个功能去掉 用户只能通过 更新 launcher 更新代码").

From 1.0.2 to 1.1.1 a Launcher also read signed source releases (tag source-*) on GitHub, downloaded the newest one in
the background from its home page and before every update (an express update too), and ran it. Now new code reaches a
player only in a new Launcher: every job runs the source the app carries, even with a newer source release served; the
home page reads the release list only for the newest launcher-v* release (the version label, the update button).
These tests run the real bundled_job.py against a local HTTP server."""
import hashlib
import http.server
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest

from _repos import MAC, LREPO, PORTING as ROOT  # noqa: E402  (MacNativeGames; MAC: launcher/)

# the fake tools.builder_jobs the carried source holds: says which source ran it
PROGRAM = (b'import json, os, sys\n'
           b'print(json.dumps(dict(repo=os.environ["MNG_REPO"], commit=open(".mng-source-commit").read().strip(),'
           b' args=sys.argv[1:])))\n')


def tar_gz(files):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode='w:gz') as t:
        for name, data in files.items():
            member = tarfile.TarInfo(name)
            member.size = len(data)
            member.mode = 0o644
            t.addfile(member, io.BytesIO(data))
    return buf.getvalue()


class Server:
    """Serves a GitHub-like release list and its assets; counts the requests per path."""
    def __init__(self):
        self.files, self.hits = {}, {}
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                outer.hits[self.path] = outer.hits.get(self.path, 0) + 1
                body = outer.files.get(self.path)
                if body is None:
                    self.send_response(404); self.end_headers(); return
                self.send_response(200)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.url = f'http://127.0.0.1:{self.httpd.server_address[1]}'
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self):
        self.httpd.shutdown()
        self.httpd.server_close()


class CarriedCodeOnly(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.home = self.root / 'home'
        self.support = self.home / 'Library/Application Support/MacNativeGames/Builder'
        self.resources = self.root / 'MNG Launcher.app/Contents/Resources'
        self.resources.mkdir(parents=True)
        self.server = Server()
        self.addCleanup(self.server.close)
        # a newer signed source release and a newer Launcher on the list, as 1.1.1 found them
        newer = tar_gz({'build_app.py': b'# downloaded', 'tools/builder_jobs/__main__.py': PROGRAM})
        self.server.files['/download/source-x/mng-source-cccccccccccc.tar.gz'] = newer
        self.server.files['/download/source-x/mng-source.json'] = b'{}'
        self.server.files['/download/source-x/mng-source.json.sig'] = b'sig'
        assets = [{'name': n, 'browser_download_url': f'{self.server.url}/download/source-x/{n}'}
                  for n in ('mng-source.json', 'mng-source.json.sig', 'mng-source-cccccccccccc.tar.gz')]
        self.server.files['/releases'] = json.dumps([
            {'tag_name': 'source-x', 'draft': False, 'published_at': '2026-11-20T10:00:00Z', 'assets': assets},
            {'tag_name': 'launcher-v1.2.0', 'draft': False, 'html_url': 'https://github.com/owner/repo/releases/tag/launcher-v1.2.0',
             'assets': [{'name': 'MNG-Launcher-1.2.0-macOS-arm64.dmg',
                         'browser_download_url': 'https://github.com/owner/repo/releases/download/launcher-v1.2.0/MNG-Launcher-1.2.0-macOS-arm64.dmg'}]},
        ]).encode()

    def launcher(self, version='1.1.2'):
        archive = tar_gz({'build_app.py': b'# bundled', 'tools/builder_jobs/__main__.py': PROGRAM})
        (self.resources / 'source.tar.gz').write_bytes(archive)
        (self.resources.parent / 'Info.plist').write_bytes(plistlib.dumps({
            'CFBundleShortVersionString': version, 'MNGSourceCommit': 'b' * 40,
            'MNGSourceArchiveSHA256': hashlib.sha256(archive).hexdigest(),
            'MNGLauncherReleases': 'owner/repo', 'MNGLauncherReleasesAPI': self.server.url + '/releases',
        }))
        for name in ('bundled_job.py', 'launcher_releases.py'):
            shutil.copy2(MAC / name, self.resources / name)
        return hashlib.sha256(archive).hexdigest()

    def job(self, *args):
        env = dict(os.environ, HOME=str(self.home), PYTHONDONTWRITEBYTECODE='1', MNG_LANG='en')
        env.pop('PYTHONPATH', None)
        done = subprocess.run([sys.executable, str(self.resources / 'bundled_job.py'), *args], cwd=self.root, env=env,
                              capture_output=True, text=True, timeout=120)
        self.assertEqual(done.returncode, 0, done.stderr)
        return json.loads(done.stdout.strip().splitlines()[-1]), done

    def downloads(self):
        return [p for p in self.server.hits if p.startswith('/download/')]

    def test_an_update_builds_with_the_carried_code_and_downloads_nothing(self):
        digest = self.launcher()
        result, done = self.job('build', 'request.json')
        self.assertEqual(result['commit'], 'b' * 40)
        self.assertEqual(Path(result['repo']).resolve(), (self.support / 'sources' / digest).resolve())
        self.assertEqual(result['args'], ['build', 'request.json'])
        self.assertIn('Code: bbbbbbbbbbbb (the code this Launcher carries)', done.stdout)
        self.assertEqual(self.downloads(), [])
        self.assertNotIn('/releases', self.server.hits)   # an update does not even read the list

    def test_the_home_page_reads_the_list_once_for_the_newest_launcher_and_downloads_nothing(self):
        self.launcher()
        for _ in range(2):
            result, done = self.job('apps')
            self.assertEqual(result['commit'], 'b' * 40)
            self.assertEqual(len(done.stdout.strip().splitlines()), 1)   # nothing but the job's JSON on stdout
        self.assertEqual(self.server.hits.get('/releases'), 1)           # once in ten minutes
        self.assertEqual(self.downloads(), [])
        state = json.loads((self.support / 'sources/update-check.json').read_text())
        self.assertEqual(state['launcher']['version'], '1.2.0')        # the version label turns blue
        self.assertEqual(sorted(p.name for p in (self.support / 'sources').iterdir() if not p.name.startswith('.')),
                         sorted([hashlib.sha256((self.resources / 'source.tar.gz').read_bytes()).hexdigest(),
                                 'update-check.json']))

    def test_a_source_downloaded_by_an_older_launcher_is_not_run(self):
        self.launcher()
        old = self.support / 'sources' / ('d' * 64)   # what 1.0.2 ... 1.1.1 installed from a source release
        (old / 'tools/builder_jobs').mkdir(parents=True)
        (old / 'tools/builder_jobs/__main__.py').write_bytes(PROGRAM)
        (old / 'build_app.py').write_text('# downloaded\n')
        (old / '.mng-source-commit').write_text('c' * 40 + '\n')
        (old / '.ready').write_text('d' * 64 + '\n')
        (old / '.mng-source.json').write_text(json.dumps({'commit': 'c' * 40, 'commit_time': 9999999999}))
        for job in ('build', 'checks', 'apps'):
            self.assertEqual(self.job(job)[0]['commit'], 'b' * 40, job)

    def test_a_launcher_from_a_checkout_reads_no_list(self):
        self.launcher()
        info = plistlib.loads((self.resources.parent / 'Info.plist').read_bytes())
        for key in ('MNGLauncherReleases', 'MNGLauncherReleasesAPI'):
            info.pop(key)
        (self.resources.parent / 'Info.plist').write_bytes(plistlib.dumps(info))
        self.assertEqual(self.job('apps')[0]['commit'], 'b' * 40)
        self.assertEqual(self.server.hits, {})

    def test_no_code_update_is_left(self):
        self.assertFalse((MAC / 'source_updates.py').exists())
        self.assertFalse((MAC / 'source_signing.pub').exists())
        job = (MAC / 'bundled_job.py').read_text()
        for gone in ('source_updates', '--fetch-source', 'download(', 'choose('):
            self.assertNotIn(gone, job)
        make = (MAC / 'make_app.py').read_text()
        for gone in ('MNGSourcePublicKey', 'MNGSourceCommitTime', 'source_signing', 'source_updates'):
            self.assertNotIn(gone, make)
        builder = __import__('importlib').import_module('tools.builder_app.make_app')
        self.assertEqual(builder.release_settings(), {'MNGLauncherReleases': 'ly05010419/MacNativeGames'})


if __name__ == '__main__':
    unittest.main()
