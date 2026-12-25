# SPDX-License-Identifier: MPL-2.0
"""Signed requests against the real host worker and door, without a car."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import unittest
from phone_client import SoftwarePhone

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get('NBT_BUILD_DIR', ROOT / 'build'))

class PhoneAccessTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name) / 'managed'
        for part in ('state/manager', 'trust/apps', 'apps', 'data'):
            (self.root / part).mkdir(parents=True, exist_ok=True, mode=0o700)
        for path in [self.root, *self.root.rglob('*')]:
            path.chmod(0o700)
        self.parent, child = socket.socketpair()
        self.parent.settimeout(5)
        # Stands in for the car's sloginfo; each test writes it, or leaves it missing.
        self.sloginfo = Path(self.tmp.name) / 'sloginfo'
        self.worker = subprocess.Popen([BUILD / 'managerd-test', '--control-fd', str(child.fileno()),
                                        '--root', self.root], pass_fds=[child.fileno()],
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       env=dict(os.environ, NBT_TEST_SLOGINFO=str(self.sloginfo)))
        child.close()
        self.stream = self.parent.makefile('rb')
        self.addCleanup(self.close_worker)
        self.assertEqual(self.command('HELLO 1'), 'HELLO\t1')
        self.host = self.command('SESSION lo 0').split('\t')[1]
        self.phone = SoftwarePhone(self.tmp.name)

    def close_worker(self):
        if self.worker.poll() is None:
            try:
                self.command('QUIT')
            except OSError:
                self.worker.kill()
        self.stream.close()
        self.parent.close()
        _, err = self.worker.communicate(timeout=5)
        self.assertEqual(self.worker.returncode, 0, err)

    def command(self, text):
        self.parent.sendall(text.encode() + b'\n')
        return self.stream.readline().decode().rstrip('\n')

    def test_usb_wait_is_limited_to_explicit_usb_pairing(self):
        self.phone.pair(self.command, self.host)
        for _ in range(3):
            self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=wifi')
        self.assertEqual(self.command('PHONE OPEN USB'), 'OK')
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tusb-wait\tlink=wifi')
        self.assertEqual(self.command('PHONE CLOSE'), 'OK')
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=wifi')
        self.assertEqual(self.command('PHONE OPEN'), 'OK')
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=wifi')
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps')[0], 200)

    def test_link_is_wifi_after_a_signed_request_only(self):
        heard = os.path.join(self.root, 'state/manager/phone.heard')
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=none')
        # A nonce anyone may ask for, and a refused request: still none.
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps')[0], 403)
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=none')
        self.assertFalse(os.path.exists(heard))
        self.phone.pair(self.command, self.host)
        self.assertEqual(self.command('PHONE STATUS'), 'PHONE\tnone\tlink=wifi')
        # Kept for the next worker: when it was heard, on the monotonic clock.
        with open(heard) as kept:
            self.assertTrue(0 < int(kept.read()) <= time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000000)

    def test_pairing_requires_car_window_and_confirmation(self):
        self.assertEqual(self.phone.pair_request(self.host)[0], 403)
        self.assertEqual(self.command('PHONE OPEN'), 'OK')
        status, data = self.phone.pair_request(self.host)
        self.assertEqual(status, 202, data)
        pending = self.command('PHONE STATUS').split('\t')
        self.assertEqual(pending[:2], ['PHONE', 'pair'])
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps')[0], 403)
        self.assertEqual(self.command('PHONE YES ' + '0'*32), 'ERR phones')
        self.assertEqual(self.command('PHONE NO ' + pending[2]), 'OK cancelled')
        status, data = self.phone.request(self.host, 'GET', '/v1/status')
        self.assertEqual(status, 200)
        self.assertIn(b'\tcancelled\t', data)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/approve')[0], 400)
        self.assertEqual(list((self.root / 'trust/phones').glob('*.conf')), [])

    def test_signed_requests_replay_tampering_unknown_key_and_revocation(self):
        self.phone.pair(self.command, self.host)
        status, data = self.phone.request(self.host, 'GET', '/v1/apps')
        self.assertEqual((status, data), (200, b'APPS\t0\n'))
        used = self.phone.last_nonce
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps', nonce=used)[0], 403)
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps', bad_signature=True)[0], 403)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/settings/read', b'test\n', signed_body=b'evil\n')[0], 403)
        other = SoftwarePhone(self.tmp.name, 'Unknown phone')
        self.assertEqual(other.request(self.host, 'GET', '/v1/apps')[0], 403)
        self.assertEqual(self.command('PHONE FORGET ' + self.phone.id), 'OK')
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps')[0], 403)
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/status')[0], 403)

    def reader_body(self, key, app='test'):
        return f'NBTREAD1\napp={app}\nkey={key}\n'.encode()

    def test_a_reader_key_reads_one_page_and_nothing_else(self):
        """PROTOCOL.md "Reader keys": what a locked phone may still ask."""
        reader = SoftwarePhone(self.tmp.name, 'Reader')
        page = lambda who, body=b'test\n': who.request(self.host, 'POST', '/v1/companion', body)[0]
        put = lambda who, body: who.request(self.host, 'POST', '/v1/reader', body)
        self.assertEqual(put(self.phone, self.reader_body(reader.public.hex()))[0], 403)  # not paired
        self.phone.pair(self.command, self.host)
        self.assertEqual(page(reader), 403)
        for bad in (b'', b'NBTREAD1\n', self.reader_body('04' + '00' * 64), self.reader_body(reader.public.hex()[:-2]),
                    self.reader_body(reader.public.hex().upper()), self.reader_body(reader.public.hex(), 'manager'),
                    self.reader_body(reader.public.hex(), '../x'), self.reader_body(reader.public.hex()) + b'x=1\n',
                    self.reader_body(self.phone.public.hex())):
            self.assertEqual(put(self.phone, bad)[0], 400, bad)
        self.assertEqual(put(self.phone, self.reader_body(reader.public.hex())), (200, b'OK\n'))
        store = self.root / 'state/manager/phone-readers'
        self.assertEqual(store.read_text(), f'NBTREADERS1\n{self.phone.id}\ttest\t{reader.public.hex()}\n')
        # 404: accepted, and there is no such application here. Everything else is refused.
        self.assertEqual(page(reader), 404)
        for body in (b'manager\n', b'tes\n', b'test', b'test2\n', b'test\n\n', b''):
            self.assertEqual(page(reader, body), 403, body)
        self.assertEqual(reader.request(self.host, 'POST', '/v1/companion', b'test\n', bad_signature=True)[0], 403)
        for method, path, body in (('GET', '/v1/apps', b''), ('GET', '/v1/status', b''), ('GET', '/v1/manager', b''),
                                   ('GET', '/v1/keys', b''), ('POST', '/v1/companion/event', b'test\tgo\t\n'),
                                   ('POST', '/v1/settings/read', b'test\n'), ('POST', '/v1/autostart', b'test\ton\n'),
                                   ('POST', '/v1/logs/app', b'test\n'), ('POST', '/v1/files/list', b'test\t\n'),
                                   ('POST', '/v1/remove', b'test\n'), ('POST', '/v1/upload', b'test\n'),
                                   ('POST', '/v1/reader', self.reader_body(reader.public.hex()))):
            self.assertEqual(reader.request(self.host, method, path, body)[0], 403, path)
        # Asked again it is not written again; a new key replaces it; an empty one removes it.
        written = store.stat().st_ino
        self.assertEqual(put(self.phone, self.reader_body(reader.public.hex()))[0], 200)
        self.assertEqual(store.stat().st_ino, written)
        second = SoftwarePhone(self.tmp.name, 'Second reader')
        self.assertEqual(put(self.phone, self.reader_body(second.public.hex()))[0], 200)
        self.assertEqual((page(reader), page(second)), (403, 404))
        for _ in range(2):
            self.assertEqual(put(self.phone, self.reader_body('')), (200, b'OK\n'))
        self.assertEqual((page(second), page(self.phone)), (403, 404))
        self.assertEqual(store.read_text(), 'NBTREADERS1\n')

    def test_a_reader_key_ends_with_its_phone(self):
        reader, other, second = (SoftwarePhone(self.tmp.name, name) for name in ('Reader', 'Other', 'Other reader'))
        page = lambda who: who.request(self.host, 'POST', '/v1/companion', b'test\n')[0]
        for phone, key in ((self.phone, reader), (other, second)):
            phone.pair(self.command, self.host)
            self.assertEqual(phone.request(self.host, 'POST', '/v1/reader', self.reader_body(key.public.hex()))[0], 200)
        # Another phone's reader is not taken over.
        self.assertEqual(other.request(self.host, 'POST', '/v1/reader', self.reader_body(reader.public.hex()))[0], 400)
        store = self.root / 'state/manager/phone-readers'
        kept = store.read_text()
        self.assertEqual((page(reader), page(second)), (404, 404))
        self.assertEqual(self.command('PHONE FORGET ' + self.phone.id), 'OK')
        self.assertEqual((page(reader), page(second)), (403, 404))
        self.assertNotIn(self.phone.id, store.read_text())
        # Left behind by a manager without reader keys: worth nothing without its phone.
        store.write_text(kept)
        self.assertEqual((page(reader), page(second)), (403, 404))
        # Damaged: no reader counts, and a new one starts over.
        store.write_text(kept.replace('\ttest\t', ' test '))
        self.assertEqual((page(reader), page(second), page(other)), (403, 403, 404))
        self.assertEqual(other.request(self.host, 'POST', '/v1/reader', self.reader_body(second.public.hex()))[0], 200)
        self.assertEqual((page(reader), page(second)), (403, 404))

    def test_only_verified_wifi_inventory_marks_a_usb_pairing_wifi_capable(self):
        self.phone.pair(self.command, self.host)
        hints = self.root / 'state/manager/phone-usb-only'
        content = 'NBTUSBONLY1\n' + self.phone.id + '\n'
        hints.write_text(content)
        hints.chmod(0o600)
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps', bad_signature=True)[0], 403)
        self.assertEqual(hints.read_text(), content)
        self.assertEqual(self.phone.request(self.host, 'GET', '/v1/apps')[0], 200)
        self.assertEqual(hints.read_text(), 'NBTUSBONLY1\n')

    def test_phone_store_limit_rejection_and_symlink_policy(self):
        for i in range(4):
            phone = SoftwarePhone(self.tmp.name, f'Phone {i}')
            phone.pair(self.command, self.host)
        self.assertEqual(len(list((self.root / 'trust/phones').glob('*.conf'))), 4)
        self.assertEqual(self.command('PHONE OPEN'), 'OK')
        self.assertEqual(self.phone.pair_request(self.host)[0], 409)
        self.assertEqual(self.command('PHONE FORGET ../../outside'), 'ERR phones')
        profile = next((self.root / 'trust/phones').glob('*.conf'))
        backup = profile.read_bytes()
        profile.unlink()
        outside = Path(self.tmp.name) / 'outside'
        outside.write_bytes(backup)
        profile.symlink_to(outside)
        self.assertEqual(self.command('PHONE LIST'), 'ERR phones')
        self.assertEqual(self.command('PHONE FORGET ' + profile.stem), 'ERR phones')
        self.assertEqual(outside.read_bytes(), backup)

    def test_invalid_upload_signature_leaves_installed_state_untouched(self):
        self.phone.pair(self.command, self.host)
        before = self.command('STATUS')
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/upload', b'bad package', bad_signature=True)[0], 403)
        self.assertEqual(self.command('STATUS'), before)
        self.assertFalse((self.root / 'state/manager/phone.upload').exists())

    def test_application_log_is_read_by_a_paired_phone_only(self):
        profile = self.root / 'trust/apps/test.conf'
        profile.write_text('NBTAPP1\ncompat=demo-1\n')
        profile.chmod(0o600)
        (self.root / 'state/test').mkdir(mode=0o700)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n')[0], 403)
        self.phone.pair(self.command, self.host)
        # Nothing written yet: an empty log.
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n'), (200, b''))
        old, current = self.root / 'state/test/output.log.1', self.root / 'state/test/output.log'
        old.write_bytes(b'older line\n' * 3)
        current.write_bytes(b'--- 2026-11-16 10:00:00 started v1 (pid 7)\nnewer \xff line\n')
        for path in (old, current):
            path.chmod(0o600)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n'),
                         (200, old.read_bytes() + current.read_bytes()))
        for body in (b'manager\n', b'missing\n', b'../x\n', b'test', b''):
            self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', body)[0], 400, body)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n',
                                            signed_body=b'other\n')[0], 403)
        # Clearing empties the log in place: a host holding it open keeps appending to it.
        with current.open('ab') as host:
            self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/clear', b'test\n'), (200, b'OK\n'))
            self.assertFalse(old.exists())
            host.write(b'after clearing\n')
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n'), (200, b'after clearing\n'))
        for body in (b'manager\n', b'missing\n', b'test'):
            self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/clear', body)[0], 400, body)
        # A log that is a link to elsewhere is refused, not followed.
        current.unlink()
        current.symlink_to(Path(self.tmp.name) / 'sloginfo')
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/app', b'test\n')[0], 503)

    def test_manager_log_is_the_debug_log(self):
        # The user reads logs on the phone only: the manager's debug log too.
        self.phone.pair(self.command, self.host)
        (self.root / 'manager').mkdir(mode=0o700, exist_ok=True)
        debug = self.root / 'manager/debug.log'
        old = self.root / 'manager/debug.log.1'
        for path in (debug, old):
            path.unlink(missing_ok=True)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/manager'), (200, b''))
        old.write_bytes(b'older\n')
        old.chmod(0o600)
        debug.write_bytes(b'newer\n')
        debug.chmod(0o600)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/manager'), (200, b'older\nnewer\n'))
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/manager', b'x')[0], 400)

    def test_system_log_is_sloginfo_newest_part(self):
        self.phone.pair(self.command, self.host)
        # No sloginfo on this car.
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/system')[0], 503)
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/system', b'x')[0], 400)
        # 9 MiB of lines: the newest 8 MiB arrive.
        self.sloginfo.write_text('#!/usr/bin/python3\nimport sys\n'
                                 'line = b"%07d " + b"x" * 1015 + b"\\n"\n'
                                 'for i in range(9216):\n'
                                 '    sys.stdout.buffer.write(b"%07d " % i + b"x" * 1015 + b"\\n")\n')
        self.sloginfo.chmod(0o700)
        status, data = self.phone.request(self.host, 'POST', '/v1/logs/system')
        self.assertEqual(status, 200)
        self.assertEqual(len(data), 8 * 1024 * 1024)
        self.assertTrue(data.startswith(b'0001024 ') and data.endswith(b'x\n'))
        self.assertIn(b'0009215 ', data[-1024:])
        # A failing sloginfo is an error, and the next request works again.
        self.sloginfo.write_text('#!/bin/sh\necho partial\nexit 3\n')
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/system')[0], 503)
        self.sloginfo.write_text('#!/bin/sh\necho "slog line"\n')
        self.assertEqual(self.phone.request(self.host, 'POST', '/v1/logs/system'), (200, b'slog line\n'))
        self.assertEqual(list(Path('/tmp').glob(f'nbt-manager-slog.{self.worker.pid}')), [])

    def test_door_routes_off_switch_and_manager_lock_independence(self):
        self.phone.pair(self.command, self.host)
        with socket.socket() as available:
            available.bind(('127.0.0.1', 0))
            port = available.getsockname()[1]
        host = f'127.0.0.1:{port}'
        process = subprocess.Popen([BUILD / 'managerd-test', '--door', '--root', self.root,
                                    '--interface', 'lo', '--port', str(port)],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            deadline = time.monotonic()+5
            while True:
                try:
                    status, data = self.phone.request(host, 'GET', '/v1/apps')
                    break
                except OSError:
                    self.assertLess(time.monotonic(), deadline)
                    time.sleep(0.02)
            self.assertEqual((status, data), (200, b'APPS\t0\n'))
            reader = SoftwarePhone(self.tmp.name, 'Reader')
            self.assertEqual(self.phone.request(host, 'POST', '/v1/reader', self.reader_body(reader.public.hex()))[0], 200)
            for at in (host, self.host):
                self.assertEqual(reader.request(at, 'POST', '/v1/companion', b'test\n')[0], 404)
                self.assertEqual(reader.request(at, 'GET', '/v1/apps')[0], 403)
            self.assertEqual(reader.request(host, 'POST', '/v1/wake')[0], 403)
            # Open from phone is on unless switched off.
            self.assertEqual(self.command('SET manager phone_open off'), 'OK')
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\toff\n'))
            self.assertEqual(self.phone.request(host, 'POST', '/v1/remove', b'test\n')[0], 403)
            self.assertEqual(self.phone.request(host, 'POST', '/v1/pair', b'x')[0], 403)
            # The door serves the logs too, and the crash reports.
            self.assertEqual(self.phone.request(host, 'POST', '/v1/logs/app', b'missing\n')[0], 400)
            report = self.root / 'state/manager/crash.2'
            report.write_text('NBT Manager crash report\nApplication: manager\nVersion: 0.3.1\n'
                              'Report: 4\nTime: 2026-11-22 14:03:11\n'
                              'Ended: manager GUI terminated by signal 11\n\nmore\n')
            report.chmod(0o600)
            self.assertEqual(self.phone.request(host, 'POST', '/v1/crashes'),
                             (200, b'CRASHES\t1\nmanager\t2\t4\t2026-11-22 14:03:11\t0.3.1\t'
                                   b'manager GUI terminated by signal 11\n'))
            self.assertEqual(self.phone.request(host, 'POST', '/v1/crashes/read', b'manager\t2\n'),
                             (200, report.read_bytes()))
            self.assertEqual(self.phone.request(host, 'POST', '/v1/crashes/clear'), (200, b'OK\n'))
            self.assertFalse(report.exists())
            # And the installed manager (none here).
            self.assertEqual(self.phone.request(host, 'GET', '/v1/manager')[0], 503)
            self.assertEqual(self.command('SET manager phone_open on'), 'OK')
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (202, b'WAKE\topening\n'))
            marker = self.root / 'state/manager/phone.wake'
            original = marker.read_bytes()
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\topening\n'))
            self.assertEqual(marker.read_bytes(), original)
            # The plugin refuses (or gives up): the phone hears it, and again
            # for 3 s; a request after that is a new try, not the old answer
            # (car, 0.18.3: a second try heard the first one's busy for 30 s).
            self.assertTrue(original.endswith(b'state=0\n'))
            marker.write_bytes(original[:-2] + b'2\n')
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\tbusy\n'))
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\tbusy\n'))
            time.sleep(3.1)
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (202, b'WAKE\topening\n'))
            again = marker.read_bytes()
            self.assertTrue(again.endswith(b'state=0\n'))
            self.assertNotEqual(again, original)
            # Shown for the phone: `open` is repeated, never a new try.
            marker.write_bytes(again[:-2] + b'1\n')
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\topen\n'))
            self.assertEqual(self.phone.request(host, 'POST', '/v1/wake'), (200, b'WAKE\topen\n'))
            # Connection mode applies to the running door within seconds:
            # USB only and Off close its Wi-Fi listener, Auto reopens it.
            for value in ('usb', 'off'):
                self.assertEqual(self.command(f'SET manager connection {value}'), 'OK')
                deadline = time.monotonic() + 5
                while True:
                    try:
                        self.phone.request(host, 'GET', '/v1/apps')
                    except OSError:
                        break
                    self.assertLess(time.monotonic(), deadline)
                    time.sleep(0.05)
                self.assertEqual(self.command('SET manager connection auto'), 'OK')
                deadline = time.monotonic() + 5
                while True:
                    try:
                        status, data = self.phone.request(host, 'GET', '/v1/apps')
                        break
                    except OSError:
                        self.assertLess(time.monotonic(), deadline)
                        time.sleep(0.05)
                self.assertEqual((status, data), (200, b'APPS\t0\n'))
            # The door does not take the manager operation lock.
            import fcntl
            with (self.root / 'state/manager/operation.lock').open('a') as lock:
                fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        finally:
            process.terminate()
            _, err = process.communicate(timeout=5)
            self.assertEqual(process.returncode, 0, err)

    def connection_worker(self, apple=False):
        """A worker started under Connection Wi-Fi only, on the fake USB bus:
        its log records every accessory (STRING/START) and usbmux
        (CONFIG/APPLE CONTROL) claim."""
        root = Path(self.tmp.name) / ('apple' if apple else 'wifi-only')
        for part in ('state/manager', 'trust/apps', 'apps', 'data'):
            (root / part).mkdir(parents=True, exist_ok=True, mode=0o700)
        for path in [root, *root.rglob('*')]:
            path.chmod(0o700)
        (root / 'state/manager/phone-connection').write_text('wifi\n')
        (root / 'state/manager/phone-connection').chmod(0o600)
        log = root / 'usb.log'
        env = dict(os.environ, NBT_TEST_USBDI_LIBRARY=str(BUILD / 'libfake_usbdi.so'),
                   NBT_FAKE_USBDI_LOG=str(log))
        if apple:
            env['NBT_FAKE_APPLE_MODE'] = 'mux'
        parent, child = socket.socketpair()
        parent.settimeout(5)
        process = subprocess.Popen([BUILD / 'managerd-test', '--control-fd', str(child.fileno()),
                                    '--root', root], pass_fds=[child.fileno()],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        child.close()
        stream = parent.makefile('rb')
        def command(text):
            parent.sendall(text.encode() + b'\n')
            return stream.readline().decode().rstrip('\n')
        def close():
            if process.poll() is None:
                command('QUIT')
            stream.close()
            parent.close()
            _, err = process.communicate(timeout=5)
            self.assertEqual(process.returncode, 0, err)
        self.addCleanup(close)
        self.assertEqual(command('HELLO 1'), 'HELLO\t1')
        return command, log

    def test_wifi_only_never_claims_usb_and_release_survives_automatic(self):
        claims = ('STRING', 'START', 'RESET', 'CONFIG', 'APPLE CONTROL', 'INTERFACE')
        for apple in (False, True):
            with self.subTest(apple=apple):
                command, log = self.connection_worker(apple)
                time.sleep(1.5)  # several poll cycles: USB is never claimed
                lines = log.read_text().splitlines() if log.exists() else []
                self.assertFalse([line for line in lines if line.startswith(claims)], lines)
                # Add Phone USB names the mode, not "USB busy", and claims nothing.
                self.assertEqual(command('PHONE OPEN USB'), 'ERR connection-wifi')
                lines = log.read_text().splitlines() if log.exists() else []
                self.assertFalse([line for line in lines if line.startswith(claims)], lines)
                if apple:
                    continue
                # Release USB while Wi-Fi only, then Automatic: the release is
                # this opening's, so USB does not restart by itself.
                self.assertEqual(command('PHONE USB OFF'), 'OK')
                self.assertEqual(command('SET manager connection auto'), 'OK')
                time.sleep(2.5)
                lines = log.read_text().splitlines() if log.exists() else []
                self.assertFalse([line for line in lines if line.startswith(claims)], lines)
                # Add Phone USB explicitly re-enables it (and the bus was claimable).
                self.assertEqual(command('PHONE OPEN USB'), 'OK')
                deadline = time.monotonic() + 5
                while True:
                    lines = log.read_text().splitlines() if log.exists() else []
                    if any(line.startswith('STRING') for line in lines):
                        break
                    self.assertLess(time.monotonic(), deadline, lines)
                    time.sleep(0.05)
                # USB only / Off refuse the Wi-Fi side by name, with no session.
                self.assertEqual(command('SET manager connection usb'), 'OK')
                self.assertEqual(command('PHONE OPEN'), 'ERR connection-usb')
                self.assertEqual(command('SESSION lo 0'), 'ERR connection-usb')
                self.assertEqual(command('SET manager connection off'), 'OK')
                self.assertEqual(command('PHONE OPEN USB'), 'ERR connection-off')
                self.assertEqual(command('PHONE OPEN'), 'ERR connection-off')
                self.assertEqual(command('SESSION lo 0'), 'ERR connection-off')

if __name__ == '__main__':
    unittest.main()
