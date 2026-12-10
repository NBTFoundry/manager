# SPDX-License-Identifier: MPL-2.0
"""Cable contract against real framing, HTTP parser, signatures, stores and approval."""
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import unittest
from unittest import mock
from phone_client import SoftwarePhone

BUILD = Path(os.environ.get('NBT_BUILD_DIR', Path(__file__).resolve().parents[1] / 'build'))
TARGET = 'usb:0123456789abcdef0123456789abcdef:worker'

class Peer:
    """A phone. `window`: it asks for that many DATA frames in flight, as the app does;
    without, it is an older app, one frame at a time."""
    def __init__(self, stream, window=1):
        self.stream = stream
        self.stream.settimeout(3)
        self.id = 0
        self.base = 0x57000000 | window << 16 if window > 1 else 0
        self.window = window
        self.granted = 1
        self.most = 0  # the most reply frames the car sent before an ACK
        self.send(1, 0)
        assert self.read() == (1, 0, TARGET.encode())

    def send(self, kind, request, data=b''):
        head = struct.pack('!4sBBHI', b'NBU1', kind, 0, len(data), request)
        # Split every header; the production parser cannot rely on USB transfer boundaries.
        for part in (head[:3], head[3:9], head[9:] + data):
            self.stream.sendall(part)

    def exact(self, count):
        out = b''
        while len(out) < count:
            part = self.stream.recv(count-len(out))
            if not part:
                raise ConnectionError('closed')
            out += part
        return out

    def read(self):
        magic, kind, reserved, size, request = struct.unpack('!4sBBHI', self.exact(12))
        assert magic == b'NBU1' and not reserved and size <= 4096
        return kind, request, self.exact(size)

    def http(self, host, method, path, body=b'', headers=None):
        self.id += 1
        request = self.base + self.id
        self.send(2, request)
        headers = dict(headers or {}, Host=host, Connection='close')
        if method == 'POST':
            headers['Content-Length'] = str(len(body))
        wire = f'{method} {path} HTTP/1.1\r\n'.encode() + b''.join(
            f'{key}: {value}\r\n'.encode() for key, value in headers.items()) + b'\r\n' + body
        reply = bytearray()
        ended = False
        unanswered = held = 0
        def receive():
            nonlocal ended, unanswered, held
            # Reply frames are answered late, a window at a time, as a busy phone would.
            if held and (held >= self.granted or not select.select([self.stream], [], [], 0.05)[0]):
                for _ in range(held):
                    self.send(6, request)
                held = 0
            kind, got, data = self.read()
            if kind == 7:  # the car grants the window this phone asked for
                assert self.window > 1 and self.granted == 1 and 1 < got <= self.window
                self.granted = got
                return kind
            assert got == request
            if kind == 3:
                reply.extend(data)
                held += 1
                self.most = max(self.most, held)
            elif kind == 6:
                unanswered -= 1
                assert unanswered >= 0
            elif kind == 4:
                ended = True
            return kind
        for offset in range(0, len(wire), 4096):
            if reply:  # early HTTP refusal: stop the remaining upload
                break
            while unanswered >= self.granted:
                receive()
            self.send(3, request, wire[offset:offset+4096])
            unanswered += 1
        self.send(4, request)
        while not ended or unanswered:  # every frame is answered, also after an early reply
            receive()
        head, data = bytes(reply).split(b'\r\n\r\n', 1)
        fields = head.decode().split('\r\n')
        response = dict(line.split(': ', 1) for line in fields[1:])
        assert len(data) == int(response['Content-Length'])
        return int(fields[0].split()[1]), data, response

class UsbTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name) / 'managed'
        for part in ('state/manager', 'trust/apps', 'apps', 'data'):
            (self.root / part).mkdir(parents=True, mode=0o700, exist_ok=True)
        for path in [self.root, *self.root.rglob('*')]:
            path.chmod(0o700)
        self.setUp_streams()
        self.peer = Peer(self.raw)
        self.phone = SoftwarePhone(self.tmp.name)
        self.phone.domain = 'NBT-REQ-USB-1'
        self.phone.http = self.peer.http

    def setUp_streams(self):
        self.control, child = socket.socketpair()
        self.raw, stream = socket.socketpair()
        self.next_raw, next_stream = socket.socketpair()
        self.control.settimeout(3)
        self.worker = subprocess.Popen([BUILD / 'phone-usb-probe', self.root, str(child.fileno()),
            str(stream.fileno()), str(next_stream.fileno())],
            pass_fds=[child.fileno(), stream.fileno(), next_stream.fileno()], stderr=subprocess.PIPE)
        child.close(); stream.close(); next_stream.close()
        self.file = self.control.makefile('rb')
        self.addCleanup(self.stop)

    def command(self, text):
        self.control.sendall(text.encode() + b'\n')
        return self.file.readline().decode().strip()

    def stop(self):
        if self.worker.poll() is None:
            self.control.sendall(b'QUIT\n')
        self.raw.close(); self.next_raw.close(); self.file.close(); self.control.close()
        _, err = self.worker.communicate(timeout=5)
        self.assertEqual(self.worker.returncode, 0, err)

    def pair(self):
        self.assertEqual(self.command('PHONE OPEN USB'), 'OK')
        status, reply = self.phone.pair_request(TARGET)
        self.assertEqual((status, reply), (202, b'PAIR\tpending\tusb\n'))
        action = self.command('PHONE STATUS').split('\t')
        self.assertEqual(action[1::3], ['pair', 'usb'])
        self.assertEqual(self.command('LINK'), 'usb')
        self.assertEqual(self.command('PHONE YES ' + action[2]), 'OK paired')
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/status'),
            (200, f'STATUS\tpaired\tPhone paired\nUSB\t{TARGET}\n'.encode()))

    def test_transport_hints_preserve_trust_and_count_only_known_wifi_phones(self):
        for directory in ('data/test', 'state/test', 'apps/test'):
            (self.root / directory).mkdir(mode=0o700)
        self.assertEqual(self.command('WIFI COUNT'), '0')
        self.assertEqual(self.command('WIFI ENV'), 'NBT_WIFI_PHONE_COUNT=0')
        self.pair()
        profile = self.root / 'trust/phones' / (self.phone.id + '.conf')
        original = profile.read_bytes()
        self.assertTrue(original.startswith(b'NBTPHONE1\n'))
        self.assertEqual(self.command('WIFI COUNT'), '0')
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)
        self.assertEqual(self.command('WIFI COUNT'), '0')
        # The same operation made by a verified Wi-Fi request changes only the hint.
        self.assertEqual(self.command('WIFI REMEMBER ' + self.phone.id), 'OK')
        self.assertEqual(self.command('WIFI COUNT'), '1')
        self.assertEqual(self.command('WIFI ENV'), 'NBT_WIFI_PHONE_COUNT=1')
        self.assertEqual(profile.read_bytes(), original)
        self.assertEqual(self.command('FORGET ' + self.phone.id), 'OK')
        self.assertEqual(self.command('WIFI COUNT'), '0')

    def test_legacy_and_corrupt_transport_hints_never_revoke_pairing(self):
        for directory in ('data/test', 'state/test', 'apps/test'):
            (self.root / directory).mkdir(mode=0o700)
        self.pair()
        hints = self.root / 'state/manager/phone-usb-only'
        hints.unlink()
        self.assertEqual(self.command('WIFI COUNT'), '1')  # older versions paired over Wi-Fi
        self.assertEqual(self.command('WIFI ENV'), 'NBT_WIFI_PHONE_COUNT=1')
        for text in ('broken', 'NBTUSBONLY1\n' + self.phone.id + '\n' + self.phone.id + '\n',
                     'NBTUSBONLY1\n' + 'x'*64 + '\n', 'x'*400):
            hints.write_text(text)
            hints.chmod(0o600)
            self.assertEqual(self.command('WIFI COUNT'), '-1')
            self.assertEqual(self.command('WIFI ENV'), 'NONE')
            self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)
        hints.unlink()
        hints.symlink_to(self.root / 'trust/phones' / (self.phone.id + '.conf'))
        self.assertEqual(self.command('WIFI COUNT'), '-1')
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)

    def test_pairing_and_all_requests_share_worker_authentication(self):
        self.assertEqual(self.phone.pair_request(TARGET)[0], 403)
        self.assertEqual(self.command('PHONE OPEN'), 'OK')
        self.assertEqual(self.phone.pair_request(TARGET)[0], 403)  # Wi-Fi window cannot admit USB
        self.pair()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps'), (200, b'APPS\t0\n'))
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/keys'), (200, b'KEYS\t0\n'))
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/theme')[0], 200)
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/approve')[0], 400)
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps', bad_signature=True)[0], 403)
        used = self.phone.last_nonce
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps', nonce=used)[0], 403)
        self.phone.domain = 'NBT-REQ-1'
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 403)
        self.phone.domain = 'NBT-REQ-USB-1'
        self.assertEqual(self.phone.request(TARGET.replace('0123', 'abcd', 1), 'GET', '/v1/apps', nonce=self.phone.nonces[TARGET])[0], 403)

    def test_detach_invalidates_only_unapproved_proposal_and_keeps_window(self):
        self.assertEqual(self.command('PHONE OPEN USB'), 'OK')
        self.assertEqual(self.phone.pair_request(TARGET)[0], 202)
        action = self.command('PHONE STATUS').split('\t')[2]
        self.raw.shutdown(socket.SHUT_RDWR)
        self.raw.close()
        # RECONNECT follows detach; API cancellation is polled on the probe loop.
        import time
        time.sleep(0.05)
        self.assertEqual(self.command('PHONE YES ' + action), 'ERR phones')
        self.assertEqual(self.command('RECONNECT'), 'OK')
        self.peer = Peer(self.next_raw)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.pair_request(TARGET)[0], 202)
        pending = self.command('PHONE STATUS').split('\t')
        self.assertNotEqual(pending[2], action)

    def test_early_upload_refusal_does_not_deadlock_or_poison_next_request(self):
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/upload', b'x' * 32768)[0], 403)
        self.pair()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)

    def test_native_app_restart_rehandshakes_without_requiring_cable_detach(self):
        self.pair()
        old_nonce = self.phone.nonces[TARGET]
        self.peer = Peer(self.raw)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps', nonce=old_nonce)[0], 403)
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)
        self.peer.send(7, 0)
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/keys')[0], 200)

    def test_a_handshake_in_the_middle_of_a_reply_starts_over_on_the_same_stream(self):
        # The phone ended its session (app sent to the background, a request given up) and
        # keeps the stream: the car drops the old request and serves the next one.
        self.pair()
        (self.root / 'manager').mkdir(mode=0o700, exist_ok=True)
        log = self.root / 'manager/debug.log'
        log.write_bytes(b'log line\n' * 8192)
        log.chmod(0o600)
        sent = []
        http = self.peer.http
        def abandoned(host, method, path, body=b'', headers=None):
            if path != '/v1/logs/manager':
                return http(host, method, path, body, headers)
            self.peer.id += 1
            self.peer.send(2, self.peer.id)
            head = f'POST {path} HTTP/1.1\r\n'.encode() + b''.join(f'{key}: {value}\r\n'.encode()
                for key, value in dict(headers, Host=host, **{'Content-Length': '0'}).items()) + b'\r\n'
            self.peer.send(3, self.peer.id, head)
            self.assertEqual(self.peer.read()[0], 6)
            self.peer.send(4, self.peer.id)
            sent.append(self.peer.read())  # the reply's first part, never acknowledged
            raise ConnectionError('given up')
        self.phone.http = abandoned
        with self.assertRaises(ConnectionError):
            self.phone.request(TARGET, 'POST', '/v1/logs/manager')
        self.assertEqual(sent[0][0], 3)
        self.peer = Peer(self.raw)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)

    def test_large_bodies_and_replies_keep_the_next_request_usable(self):
        self.pair()
        (self.root / 'manager').mkdir(mode=0o700, exist_ok=True)
        content = b'log line\n' * 8192
        log = self.root / 'manager/debug.log'
        log.write_bytes(content)
        log.chmod(0o600)
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/logs/manager'), (200, content))
        # Authentication and staging run on the shared worker; invalid packages still fail verification.
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/upload', b'x' * 65536)[0], 400)
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)

    def test_a_phone_that_asks_sends_and_gets_a_window_of_frames(self):
        self.peer = Peer(self.raw, window=16)
        self.phone.http = self.peer.http
        self.pair()
        self.assertEqual(self.peer.granted, 16)
        (self.root / 'manager').mkdir(mode=0o700, exist_ok=True)
        content = bytes(range(256)) * 1024
        log = self.root / 'manager/debug.log'
        log.write_bytes(content)
        log.chmod(0o600)
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/logs/manager'), (200, content))
        self.assertEqual(self.peer.most, 16)
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/upload', b'x' * 300000)[0], 400)
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)
        # A phone asking for more gets the car's own limit; the next session starts at one again.
        self.peer = Peer(self.raw, window=200)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)
        self.assertEqual(self.peer.granted, 16)
        self.peer = Peer(self.raw)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/logs/manager'), (200, content))
        self.assertEqual((self.peer.granted, self.peer.most), (1, 1))

    def test_more_frames_than_the_window_close_the_channel(self):
        self.pair()
        self.peer.id += 1
        self.peer.send(2, self.peer.id)
        # An older phone's window is one frame; three arrive in one piece.
        frame = struct.pack('!4sBBHI', b'NBU1', 3, 0, 4, self.peer.id) + b'POST'
        with self.assertRaises(ConnectionError):
            self.raw.sendall(frame * 3)
            while True:
                self.peer.read()

    def test_stale_phone_session_is_reset_at_once_and_handshakes_again(self):
        # App Manager reopened while the phone kept its session: nothing was served
        # before HELLO, the phone's request is refused at once, the stream stays usable.
        self.pair()
        self.raw.shutdown(socket.SHUT_RDWR)
        self.raw.close()
        import time
        time.sleep(0.05)
        self.assertEqual(self.command('RECONNECT'), 'OK')
        stale = Peer.__new__(Peer)
        stale.stream = self.next_raw
        stale.stream.settimeout(3)
        stale.send(7, 0)
        stale.send(2, 9)
        self.assertEqual(stale.read(), (5, 9, b''))
        stale.send(3, 9, b'GET /v1/apps HTTP/1.1\r\n\r\n')
        stale.send(4, 9)
        stale.send(7, 0)
        self.peer = Peer(self.next_raw)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'GET', '/v1/apps')[0], 200)

    def test_malformed_record_closes_channel_without_local_approval(self):
        self.raw.sendall(b'BAD!' + bytes(8))
        self.assertEqual(self.raw.recv(1), b'')
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone')
        self.assertEqual(self.command('LINK'), 'none')

    def test_ownership_is_nonblocking_and_released(self):
        self.assertEqual(self.command('OWNER'), 'OK')
        self.assertEqual(subprocess.run([BUILD / 'phone-usb-probe', '--owner']).returncode, 1)
        # The one refused left word: an owner that yields (the door) lets go on it.
        self.assertEqual(self.command('WANTED'), 'YES')
        self.assertEqual(self.command('WANTED'), 'NO')
        self.assertEqual(self.command('RELEASE'), 'OK')
        self.assertEqual(subprocess.run([BUILD / 'phone-usb-probe', '--owner']).returncode, 0)
        self.assertEqual(self.command('WANTED'), 'NO')

    def test_the_door_on_a_cable_wakes_app_manager_for_an_app_that_knows_it(self):
        self.pair()
        self.stop()
        # App Manager closed: the door has the cable.
        with mock.patch.dict(os.environ, NBT_TEST_USB_DOOR='1'):
            self.setUp_streams()
        older = Peer(self.raw)  # asks for no window: an app that cannot ask the door
        older.send(2, 1)
        self.assertEqual(older.read()[:2], (5, 1))
        self.command('RECONNECT')
        self.peer = Peer(self.next_raw, window=16)
        self.phone.http = self.peer.http
        self.phone.nonces.clear()
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/wake'), (202, b'WAKE\topening\n'))
        # What only App Manager does is refused, as on the door's Wi-Fi listener.
        self.assertEqual(self.phone.request(TARGET, 'POST', '/v1/remove', b'test\n')[0], 403)

class QnxSocketSetupTests(UsbTests):
    """The same wire contract with QNX's allowed positive setup result."""
    def setUp(self):
        with mock.patch.dict(os.environ, NBT_TEST_FCNTL_POSITIVE='socket'):
            super().setUp()


if __name__ == '__main__':
    unittest.main()
