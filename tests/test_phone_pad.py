"""A loopback browser peer and the game's real macOS input code."""
import http.client
import os
from pathlib import Path
import select
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]


class PhoneFiles(unittest.TestCase):
    def test_shared_files(self):
        for frontend in (ROOT / 'games').glob('*/runtime/frontend.m'):
            self.assertIn('phone_install_menu();', frontend.read_text(), frontend)
            for name in ('phone_input.h', 'phone_page.h', 'phone_server.h', 'phone_panel.h', 'phone_tls.h'):
                self.assertEqual((frontend.parent / name).resolve(strict=True), ROOT / 'shared/runtime' / name)
            source = frontend.with_name('gamepad.m')
            if source.exists():
                self.assertIn('#include "phone_input.h"', source.read_text(), source)
            else:
                self.assertIn('runtime_phone_pad_set(', frontend.with_name('input.c').read_text())


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS frameworks')
class PhonePad(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.probe = Path(tmp.name) / 'probe'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        'tests/phone_pad_probe.m', 'games/totk/runtime/input_prompts.m',
                        'games/totk/runtime/gamepad_feedback.m', '-framework', 'CoreHaptics', '-framework', 'CoreAudio',
                        '-framework', 'Cocoa', '-framework', 'GameController', '-framework', 'IOKit',
                        '-framework', 'CoreText', '-framework', 'CoreGraphics', '-o', cls.probe], check=True, cwd=ROOT)

    def setUp(self):
        self.proc = subprocess.Popen([self.probe, self.probe.parent / 'cert'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     env={k: v for k, v in os.environ.items() if not k.startswith('TOTK_')})
        self.addCleanup(self.stop)
        self.url = urlsplit(self.command(b''))

    def stop(self):
        self.proc.stdin.close()
        try:
            self.proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
        self.proc.stdout.close()
        self.assertEqual(self.proc.returncode, 0)

    def command(self, c=b's'):
        self.proc.stdin.write(c)
        self.proc.stdin.flush()
        self.assertTrue(select.select([self.proc.stdout], [], [], 60)[0])   # a certificate takes seconds on a slow Mac
        line = self.proc.stdout.readline().decode().strip()
        self.assertTrue(line)
        return line

    def pass_time(self, times=1):
        """251 ms on the server's clock, which stands still otherwise."""
        for _ in range(times):
            self.command(b'e')

    def wait(self, command, start):
        """The probe's answer, once it starts so. Its timer looks at the clock 20 times a second."""
        deadline = time.monotonic() + 30
        while not (answer := self.command(command)).startswith(start):
            self.assertLess(time.monotonic(), deadline, f'{answer}, not {start}')
            time.sleep(.03)

    def upgrade(self, token=None, origin=None, status=101, connection='keep-alive, Upgrade'):
        sock = socket.create_connection((self.url.hostname, self.url.port), timeout=30)
        self.addCleanup(sock.close)
        if self.url.scheme == 'https':
            sock = self.context.wrap_socket(sock, server_hostname=self.url.hostname)
            self.addCleanup(sock.close)
        sock.sendall((f'GET /pad/{token or self.url.fragment} HTTP/1.1\r\nHost: {self.url.netloc}\r\n'
                      f'Origin: {origin or self.url.scheme + "://" + self.url.netloc}\r\nConnection: {connection}\r\nUpgrade: websocket\r\n'
                      'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n').encode())
        response = b''
        while b'\r\n\r\n' not in response:
            chunk = sock.recv(4096)
            self.assertTrue(chunk)
            response += chunk
            self.assertLess(len(response), 8192)
        self.assertTrue(response.startswith(f'HTTP/1.1 {status} '.encode()), response)
        if status == 101:
            self.assertIn(b'Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=', response)
        return sock

    def expect(self, sock, expected):
        data = b''
        while len(data) < len(expected):
            part = sock.recv(len(expected) - len(data))
            self.assertTrue(part)
            data += part
        self.assertEqual(data, expected)

    def press(self):
        sock = self.upgrade()
        mask = os.urandom(4)
        # Physical east + ZR, left stick up, right stick left.
        payload = bytes([2, 2, 0, 127, 129, 0])
        sock.sendall(b'\x82\x86' + mask[:1])
        sock.sendall(mask[1:] + bytes(n ^ mask[i % 4] for i, n in enumerate(payload)))
        expected = b'\x81\x031P+' if self.url.scheme == 'https' else b'\x81\x021P'
        self.expect(sock, expected)
        self.assertEqual(self.command(), '1 513 0 32767 -32767 0')
        return sock

    def test_page_and_pairing(self):
        self.assertEqual(self.command(b'i'), self.url.geturl())
        conn = http.client.HTTPConnection(self.url.netloc, timeout=30)
        self.addCleanup(conn.close)
        conn.request('GET', '/')
        response = conn.getresponse()
        self.assertEqual(response.status, 200)
        page = response.read()
        self.assertNotIn(self.url.fragment.encode(), page)
        self.assertIn(b'onpointercancel', page)
        self.upgrade(token='wrong', status=403)
        self.upgrade(origin='http://example.invalid', status=403)
        self.upgrade(connection='not-an-upgrade', status=403)
        self.press()
        self.upgrade(status=409)
        self.assertEqual(self.command(b'x'), '0 0 0 0 0 0')
        old = self.url
        self.url = urlsplit(self.command(b'r'))
        self.assertNotEqual(self.url.fragment, old.fragment)
        self.upgrade(token=old.fragment, status=403)

    def test_releases(self):
        for action in ('disconnect', 'invalid', 'plaintext_motion', 'timeout'):
            sock = self.press()
            if action == 'disconnect':
                sock.close()
            elif action == 'invalid':
                sock.sendall(b'\x82\x06' + bytes(6))  # missing client mask
            elif action == 'plaintext_motion':
                sock.sendall(b'\x82\x8c' + bytes(16))  # motion requires WSS
            elif action == 'timeout':
                self.pass_time(2)
                time.sleep(.1)
                self.assertEqual(self.command(), '1 513 0 32767 -32767 0')   # 0.5 s without a report is not the end
                self.pass_time()
            with self.subTest(action):
                self.wait(b's', '0 0 0 0 0 0')

    def check_rumble(self, sock):
        # Run the game's real feedback code without attaching a controller.
        # Stop and expiry both send a zero, independent of the seat ACKs.
        for op, duration in ((b'v', 46), (b'w', 80), (b'z', 0), (b'v', 46), (b'e', 0)):
            self.assertEqual(int(self.command(op)), duration)
            frame = bytes([0x82, 1, duration])
            received = b''
            while frame not in received:
                chunk = sock.recv(128)
                self.assertTrue(chunk)
                received += chunk
                self.assertLess(len(received), 128)

    def test_game_rumble(self):
        self.check_rumble(self.press())

    def test_https_and_motion(self):
        self.url = urlsplit(self.command(b't'))
        self.assertEqual(self.url.scheme, 'https')
        self.assertEqual(self.command(b'i'), self.url.geturl())
        folder = self.probe.parent / 'cert'
        cert = folder / 'Share/MNG Phone Controller.cer'
        root = cert.read_bytes()
        self.assertEqual((folder / 'server.p12').stat().st_mode & 0o777, 0o600)
        self.assertEqual(set(folder.iterdir()), {folder / 'server.p12', folder / 'Share'})
        plain = socket.create_connection((self.url.hostname, self.url.port), timeout=30)
        with plain:
            plain.sendall(f'GET / HTTP/1.1\r\nHost: {self.url.netloc}\r\n\r\n'.encode())
            try:
                self.assertFalse(plain.recv(64).startswith(b'HTTP/'))
            except ConnectionResetError:
                pass
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        conn = http.client.HTTPSConnection(self.url.netloc, timeout=30, context=self.context)
        with self.assertRaises(ssl.SSLCertVerificationError):
            conn.connect()
        conn.close()
        self.context.load_verify_locations(cadata=root)
        conn = http.client.HTTPSConnection(self.url.netloc, timeout=30, context=self.context)
        self.addCleanup(conn.close)
        conn.request('GET', '/')
        response = conn.getresponse()
        self.assertEqual(response.status, 200)
        self.assertIn('connect-src wss://' + self.url.netloc, response.getheader('Content-Security-Policy'))
        page = response.read()
        self.assertIn(b'DeviceMotionEvent.requestPermission', page)
        self.assertIn(b'wss://', page)
        self.assertNotIn(self.url.fragment.encode(), page)
        self.upgrade(origin='http://' + self.url.netloc, status=403)
        sock = self.press()

        def motion(data):
            key = os.urandom(4)
            # A pong confirms that the server parsed the preceding motion
            # report, even when the socket read is split on a busy CI host.
            sock.sendall(b'\x82\x8c' + key + bytes(n ^ key[i % 4] for i, n in enumerate(data))
                         + b'\x89\x80' + os.urandom(4))
            self.expect(sock, b'\x8a\x00')
            return self.command(b'm')
        sample = struct.pack('<6h', 0, 2048, -4096, 512, -1024, 256)
        self.assertEqual(motion(sample), '1 1 0 0.5 -1 0.5 -1 0.25')
        self.assertTrue(motion(bytes(12)).startswith('0 1 '))
        self.assertTrue(motion(sample).startswith('1 2 '))
        self.pass_time()   # motion ends 0.2 s after its last report, the buttons later
        self.wait(b'm', '0 2 ')
        self.assertTrue(self.command().startswith('1 513 '))
        self.assertTrue(motion(sample).startswith('1 3 '))
        self.url = urlsplit(self.command(b't'))
        self.assertTrue(self.command(b'm').startswith('0 3 '))
        self.assertEqual(root, cert.read_bytes())
        self.check_rumble(self.press())
