# SPDX-License-Identifier: MPL-2.0
"""Settings > Self test, the worker's side (src/worker/self_test*.cpp,
docs/self-test.md): the bundled applications installed from the running
slot's release, hidden, signed with the manager key; the report kept and
summed up; their ids refused from a phone. Then the applications' own side:
their screens on the SDK's UI kit, their texts and fonts."""
import os
from pathlib import Path
import random
import re
import select
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time
import unittest
import sys
from phone_client import SoftwarePhone
import scratch

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get('NBT_BUILD_DIR', ROOT / 'build'))
SDK = Path(os.environ.get('NBT_SDK_DIR', ROOT.parent / 'sdk'))
PACK = ROOT / 'tools/package_release.py'
PACKAGE = ROOT / 'tools/package.py'
BUNDLED = (('selftest_native', 'manager-selftest-native'),
           ('selftest_guest', 'manager-selftest-guest'),
           ('selftest', 'manager-selftest'))
READY = 'SELFTEST\tready\tmanager-selftest-native,manager-selftest-guest,manager-selftest'


def run(*args, env=None):
    return subprocess.run([str(a) for a in args], capture_output=True, check=False, env=env)


def checked(*args):
    result = run(*args)
    if result.returncode:
        raise RuntimeError(result.stderr.decode())


def elf(kind, tag, machine=0x28):
    data = bytearray(128)
    data[:7] = b'\x7fELF\x01\x01\x01'
    data[16:20] = bytes((kind, 0, machine, 0))
    data[-1] = tag
    return bytes(data)


def runner_elf(mode, tag):
    """A module (1) or a guest (2) for nbt-runner: the SDK's NBT ABI note in it."""
    note = struct.pack('<III', 4, 12, 1) + b'NBT\0' + struct.pack('<III', 1, 1, mode)
    header = bytearray(elf(3 if mode == 1 else 2, tag)[:52])
    struct.pack_into('<I', header, 20, 1)
    struct.pack_into('<I', header, 28, 52)
    struct.pack_into('<HHH', header, 40, 52, 32, 1)
    return bytes(header) + struct.pack('<IIIIIIII', 4, 84, 0, 0, len(note), len(note), 4, 4) + note


class SelfTestTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.assets = tempfile.TemporaryDirectory()
        cls.path = Path(cls.assets.name)
        for name in ('manager', 'apps'):
            key = cls.path / f'{name}.pem'
            checked('openssl', 'genpkey', '-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:3072',
                    '-out', key)
            checked('openssl', 'pkey', '-in', key, '-pubout', '-out', cls.path / f'{name}.pub')
        parts = cls.path / 'parts'
        plugin = parts / 'plugin'
        plugin.mkdir(parents=True)
        for index, name in enumerate(('launcher', 'gui', 'worker')):
            (parts / name).write_bytes(elf(2, index))
        (plugin / 'libNbtManager.so').write_bytes(elf(3, 9))
        for name in ('NbtManager.manifest', 'NbtManager.xml', 'NbtManager_ALL_Texts.zip',
                     'NbtManager_ALL_Images.zip'):
            (plugin / name).write_bytes(name.encode())
        program = cls.path / 'program'
        program.write_bytes(elf(2, 42))
        # The bundled applications, signed with the manager key, as
        # tools/bundled_apps.py makes them (here three native programs).
        components = []
        for component, app in BUNDLED:
            output = cls.path / f'{component}.nbt'
            checked('python3', PACKAGE, '--app', app, '--version', 'v2', '--sequence', 2,
                    '--compat', 'nbt_6.5_armv7', '--key', cls.path / 'manager.pem',
                    '--bridge', '1.9', '--bridge-uses', 'show,status', '--output', output,
                    program)
            components += ['--component', f'{component}={output}']
        # A phone's package for a bundled id, signed with the apps key.
        checked('python3', PACKAGE, '--app', 'manager-selftest', '--version', 'v9', '--sequence',
                9, '--compat', 'nbt_6.5_armv7', '--key', cls.path / 'apps.pem', '--output',
                cls.path / 'phone.nbt', program)
        common = ['--compat', 'demo-1', '--key', cls.path / 'manager.pem', '--launcher',
                  parts / 'launcher', '--gui', parts / 'gui', '--worker', parts / 'worker',
                  '--plugin-dir', plugin]
        checked('python3', PACK, '--version', 'v2', '--sequence', 2, '--output',
                cls.path / 'release-bundled', *common, *components)
        checked('python3', PACK, '--version', 'v2', '--sequence', 2, '--output',
                cls.path / 'release-plain', *common)
        # As the release makes them since 0.59.1 (tools/bundled_apps.py): the
        # guest and the module as patches of the native program, which most
        # of theirs is. Over 4 MiB: more than one segment.
        cls.programs = cls.path / 'selftest'
        cls.programs.mkdir()
        same = random.Random(1).randbytes(5 << 20)
        for name, head in (('selftest-native', elf(2, 1)), ('selftest-guest.guest', runner_elf(2, 2)),
                           ('selftest-module.so', runner_elf(1, 3))):
            (cls.programs / name).write_bytes(head + name.encode() * 99 + same)
        for key in ('manager', 'apps'):
            made = cls.bundled(key)
            if key == 'apps':  # the first as it should be: only its patches are at fault
                made[0] = cls.bundled('manager', 'again')[0]
            checked('python3', PACK, '--version', 'v2', '--sequence', 2, '--output',
                    cls.path / f'release-patches-{key}', *common, *made)
        # Patches of a native program that is not the one the release carries.
        made = cls.bundled('manager', 'other', 'v3')
        checked('python3', PACK, '--version', 'v2', '--sequence', 2, '--output',
                cls.path / 'release-patches-other', *common, components[0], components[1], *made[1:])
        # The original NBT's: i386 programs, no test applications.
        x86 = cls.path / 'parts-x86'
        shutil.copytree(plugin, x86 / 'plugin')
        (x86 / 'plugin/libNbtManager.so').write_bytes(elf(3, 9, 3))
        for index, name in enumerate(('launcher', 'gui', 'worker')):
            (x86 / name).write_bytes(elf(2, index, 3))
        checked('python3', PACK, '--version', 'v2', '--sequence', 2, '--output',
                cls.path / 'release-x86', '--platform', 'qnx6.5-x86', '--compat', 'demo-1',
                '--key', cls.path / 'manager.pem', '--launcher', x86 / 'launcher', '--gui',
                x86 / 'gui', '--worker', x86 / 'worker', '--plugin-dir', x86 / 'plugin')

    @classmethod
    def bundled(cls, key, folder=None, version='v2'):
        """What tools/bundled_apps.py gives package_release.py."""
        made = run('python3', ROOT / 'tools/bundled_apps.py', '--programs', cls.programs, '--version',
                   version, '--sequence', 2, '--key', cls.path / f'{key}.pem', '--output',
                   cls.path / f'bundled-{folder or key}')
        if made.returncode:
            raise RuntimeError(made.stderr.decode())
        return made.stdout.decode().splitlines()

    @classmethod
    def tearDownClass(cls):
        cls.assets.cleanup()

    def start(self, release, platform=None, wifi=None):
        self.tmp = scratch.Folder()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name) / 'managed'
        self.root.mkdir(mode=0o700)
        result = run(BUILD / 'manager-setup-probe', self.root, self.path / release,
                     self.path / 'manager.pub', 'demo-1',
                     env=dict(os.environ, NBT_TEST_PLATFORM=platform or 'qnx6.5-armv7le'))
        self.assertEqual(result.returncode, 0, result.stderr)
        for part in ('trust/apps', 'apps', 'data'):
            (self.root / part).mkdir(parents=True, exist_ok=True, mode=0o700)
        files = Path(self.tmp.name) / 'disk'
        files.mkdir(mode=0o700)
        self.parent, child = socket.socketpair()
        self.parent.settimeout(10)
        self.mixer_state = Path(self.tmp.name) / 'mixer-state'  # absent: no mixer has run
        self.mixer_route = Path(self.tmp.name) / 'mixer-route'  # absent: none noted
        self.car = Path(self.tmp.name) / 'car'  # the head unit's files, none yet
        env = dict(os.environ, NBT_TEST_APPS_KEY=str(self.path / 'apps.pub'),
                   NBT_TEST_FILES_ROOT=str(files), NBT_TEST_MIXER_STATE=str(self.mixer_state),
                   NBT_TEST_MIXER_ROUTE=str(self.mixer_route), NBT_TEST_CAR_ROOT=str(self.car))
        env.pop('NBT_TEST_HMI_ROOT', None)
        if platform:
            env['NBT_TEST_PLATFORM'] = platform
        if wifi:  # the interface a phone joins, in place of the unit's
            env['NBT_TEST_PHONE_WIFI'] = wifi
        self.worker = subprocess.Popen([BUILD / 'managerd-test', '--control-fd', str(child.fileno()),
                                        '--root', self.root], pass_fds=[child.fileno()], env=env,
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        self.stream = self.parent.makefile('rb')
        self.addCleanup(self.close_worker)
        self.assertEqual(self.command('HELLO 1'), 'HELLO\t1')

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

    def report(self, app, text):
        # As the application writes it: its own, 0600 (a group-writable one is refused).
        path = self.root / 'data' / app / 'selftest.txt'
        path.write_text(text)
        path.chmod(0o600)

    def crash(self, app, number, ending):
        # As the application's host writes it (nbt/log/crash_report.hpp).
        folder = self.root / 'state' / app
        folder.mkdir(mode=0o700, exist_ok=True)
        path = folder / 'crash.0'
        path.write_text(f'NBT Manager crash report\nApplication: {app}\nVersion: v2\n'
                        f'Report: {number}\nTime: 2026-11-30 10:00:00\nEnded: {ending}\n\n')
        path.chmod(0o600)
        return path

    def test_bundled_applications_install_hidden_and_report(self):
        self.start('release-bundled')
        self.assertEqual(self.command('SELFTEST REPORT y y'), 'ERR selftest')
        self.assertEqual(self.command('SELFTEST LAST'), 'SELFTEST\tnone')
        host = self.command('SESSION lo 0').split('\t')[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(self.command, host)
        self.assertEqual(phone.request(host, 'GET', '/v1/selftest'), (200, b'SELFTEST1\tnone\n'))
        # Whether a test runs, and starting one: refused while a session is
        # open, as the screen's own Start is.
        # NBT Manager's own phone page: whether a test runs, and the button
        # that starts one, refused while a session is open as the screen's
        # own Start is.
        page = lambda: phone.request(host, 'POST', '/v1/companion', b'manager\n')
        self.assertEqual(page(), (200, b'COMPANION\tready\n0\ntitle\tNBT Manager\n'
                                       b'toggle\tselftest\tSelf test running\t0\n'
                                       b'button\tselftest-start\tStart the self test\n'))
        event = lambda body: phone.request(host, 'POST', '/v1/companion/event', body)
        self.assertEqual(event(b'manager\tselftest-start\t\n'), (409, b'ERR busy\n'))
        self.assertEqual(event(b'manager\tother\t\n')[0], 400)
        self.assertEqual(event(b'manager\tselftest-start\tx\n')[0], 400)
        self.assertEqual(self.command('CANCEL'), 'OK')
        self.mixer_state.write_text('1 2 0\n')  # before the run: level 1, two gaps earlier
        self.assertEqual(self.command('SELFTEST PREPARE'), READY)
        host = self.command('SESSION lo 0').split('\t')[1]  # the phone sees it run, and its number
        self.assertTrue(phone.request(host, 'POST', '/v1/companion', b'manager\n')[1].startswith(
            b'COMPANION\tready\n3\ntitle\tNBT Manager\ntoggle\tselftest\tSelf test running\t1\n'))
        self.assertEqual(self.command('CANCEL'), 'OK')
        for _, app in BUNDLED:
            profile = (self.root / 'trust/apps' / f'{app}.conf').read_text()
            self.assertEqual(profile, 'NBTAPP1\ncompat=nbt_6.5_armv7\nsigner=manager\n')
            self.assertTrue((self.root / 'apps' / app / 'bin/app').is_file())
        # Hidden from the lists, not from RUNNING (none runs).
        self.assertEqual(self.command('LIST'), 'APPS\t0')
        self.assertEqual(self.command('RUNNING'), 'RUNNING\t0')
        # What the applications found; the guest wrote nothing, the module
        # another form's report (refused), malformed lines are dropped.
        self.report('manager-selftest-native', 'SELFTEST1\tnative\nbridge\tpass\t2 capabilities\n'
                    'screen\tpass\t58 fps\ndiag\tskip\tno gateway\nBad\tpass\tx\nfiles\tmaybe\tx\n')
        self.report('manager-selftest', 'SELFTEST1\tguest\nscreen\tpass\t60 fps\n')
        self.mixer_state.write_text('1 5 1\n')  # while they played: three gaps, a longer queue
        reply = self.command('SELFTEST REPORT y n').split('\t')
        self.assertEqual(reply[0], 'SELFTEST')
        rows = reply[4:]
        self.assertIn('manager.audio|f|level 1, 3 gaps, 1 grown', rows)
        self.assertIn('manager.plugin|s|not-installed', rows)  # no head unit here
        self.assertIn('manager.shim|s|not installed', rows)
        self.assertIn('guest.start|f|no report', rows)
        self.assertIn('guest.crash|f|no crash report', rows)  # it never ended as asked
        self.assertFalse([row for row in rows if row.startswith(('native.crash', 'module.crash'))])
        self.assertIn('module.start|f|no report', rows)
        self.assertIn('you.sound|f|no', rows)
        self.assertIn('native.diag|s|no gateway', rows)
        self.assertIn('manager.runner|f|missing', rows)  # no nbt-runner beside the test worker
        self.assertFalse([row for row in rows if row.startswith('manager.screen|')], rows)
        self.assertIn('unit.firmware|s|build unknown', rows)  # no head unit files here
        self.assertIn('unit.wifi|s|no Wi-Fi Direct, wfd0 down', rows)
        failures = [row for row in rows if row.split('|')[1] == 'f']
        self.assertEqual(rows[:len(failures)], failures)  # failures first
        passed = int(reply[1])
        self.assertEqual(int(reply[2]), len(failures))
        # manager.release, files, space; native start, bridge, screen; you.screen.
        self.assertEqual(passed, 7)
        # The phone reads the kept report as it is (GET /v1/selftest).
        host = self.command('SESSION lo 0').split('\t')[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(self.command, host)
        self.assertTrue(phone.request(host, 'POST', '/v1/companion', b'manager\n')[1].startswith(
            b'COMPANION\tready\n2\n'))
        status, body = phone.request(host, 'GET', '/v1/selftest')
        self.assertEqual((status, body), (200, (self.root / 'state/manager/selftest.txt').read_bytes()))
        self.assertEqual(self.command('CANCEL'), 'OK')
        kept = (self.root / 'state/manager/selftest.txt').read_text().splitlines()
        self.assertTrue(kept[0].startswith('SELFTEST1\t') and kept[0].endswith('\tv2'))
        self.assertIn('native.screen\tp\t58 fps', kept)
        self.assertEqual(self.command('SELFTEST LAST').split('\t'), reply)
        # A second run keeps the same installation and forgets the old reports,
        # crash reports too.
        before = (self.root / 'apps/manager-selftest/bin/app').stat().st_ino
        stale = self.crash('manager-selftest', 1, 'ended by signal 11 (SIGSEGV)')
        self.assertEqual(self.command('SELFTEST PREPARE'), READY)
        self.assertFalse(stale.exists())
        self.assertEqual((self.root / 'apps/manager-selftest/bin/app').stat().st_ino, before)
        self.assertFalse((self.root / 'data/manager-selftest-native/selftest.txt').exists())
        self.assertFalse((self.root / 'state/manager/bundled.nbt').exists())
        # Queues made longer since this second start, and no gap: the mixer
        # settled, the sound check passes and says how many.
        self.mixer_state.write_text('1 5 3\n')
        # Now an NBT Evo with Wi-Fi Direct and CarPlay: both unit rows pass.
        for name, text in (('opt/sys/etc/nbt_version.txt', 'NBTevo_Y21432J\r\n'),
                           ('opt/conn/bin/wifidir_app', 'x'),
                           ('opt/conn/data/carplay/carplay.ini', 'x')):
            (self.car / name).parent.mkdir(parents=True, exist_ok=True)
            (self.car / name).write_text(text)
        self.mixer_route.write_text('0x1d0\n')  # Native audio on Media source
        # The guest ended as asked and its host wrote the crash report; the
        # native program crashed for real.
        self.report('manager-selftest-guest', 'SELFTEST1\tguest\nscreen\tpass\t60 fps\n')
        self.crash('manager-selftest-guest', 4, 'exited with status 125')
        self.report('manager-selftest-native', 'SELFTEST1\tnative\nscreen\tpass\t58 fps\n')
        self.crash('manager-selftest-native', 2, 'ended by signal 11 (SIGSEGV)')
        again = self.command('SELFTEST REPORT y y').split('\t')
        self.assertFalse([row for row in again[4:] if row.startswith('manager.audio')])
        self.assertIn('native.crash|f|ended by signal 11 (SIGSEGV)', again[4:])
        kept = (self.root / 'state/manager/selftest.txt').read_text().splitlines()
        self.assertIn('manager.audio\tp\tmedia, level 1, 0 gaps, 2 grown', kept)
        self.assertIn('guest.crash\tp\treport 4 written', kept)
        self.assertIn('unit.firmware\tp\tNBTevo_Y21432J', kept)
        # Its parts are there, the Wi-Fi a phone joins is not up: no pass.
        self.assertIn('unit.wifi\ts\tWi-Fi Direct, CarPlay, wfd0 down', kept)

    def installed(self, app):
        return self.root / 'apps' / app / 'bin/app'

    def prepared(self):
        """SELFTEST PREPARE, nothing of it left in the worker's folder."""
        reply = self.command('SELFTEST PREPARE')
        self.assertEqual(list((self.root / 'state/manager').glob('bundled*')), [])
        return reply

    def test_applications_carried_as_patches_install_as_their_packages_do(self):
        folder = self.path / 'bundled-manager'
        self.assertEqual(sorted(path.name for path in folder.iterdir() if path.suffix == '.nbtd'),
                         ['selftest.nbtd', 'selftest_guest.nbtd'])
        for name in ('selftest', 'selftest_guest'):
            self.assertEqual((folder / f'{name}.nbtd').read_bytes()[:8], b'NBTDLT1\n')
            self.assertLess((folder / f'{name}.nbtd').stat().st_size, 20000)
        self.start('release-patches-manager')
        self.assertEqual(self.prepared(), READY)
        programs = [self.programs / name for name in ('selftest-native', 'selftest-guest.guest',
                                                      'selftest-module.so')]
        for program, (_, app) in zip(programs, BUNDLED):
            self.assertEqual(self.installed(app).read_bytes(), program.read_bytes())
            profile = (self.root / 'trust/apps' / f'{app}.conf').read_text()
            self.assertEqual(profile, 'NBTAPP1\ncompat=nbt_6.5_armv7\nsigner=manager\n')
        # The next run keeps all three; one that is gone is made again.
        inodes = [self.installed(app).stat().st_ino for _, app in BUNDLED]
        self.assertEqual(self.prepared(), READY)
        self.assertEqual([self.installed(app).stat().st_ino for _, app in BUNDLED], inodes)
        for part in ('apps', 'state', 'data'):
            shutil.rmtree(self.root / part / 'manager-selftest-guest')
        (self.root / 'trust/apps/manager-selftest-guest.conf').unlink()
        self.assertEqual(self.prepared(), READY)
        self.assertEqual(self.installed(BUNDLED[1][1]).read_bytes(), programs[1].read_bytes())

    def only_the_first_installs(self, release):
        self.start(release)
        self.assertEqual(self.prepared(), 'SELFTEST\tready\tmanager-selftest-native')
        for app in ('manager-selftest', 'manager-selftest-guest'):
            self.assertFalse(self.installed(app).exists())
        rows = self.command('SELFTEST REPORT - -').split('\t')[4:]
        for group in ('guest', 'module'):
            self.assertIn(f'{group}.start|f|install failed', rows)

    def test_patches_not_signed_with_the_manager_key_are_refused(self):
        self.only_the_first_installs('release-patches-apps')

    def test_patches_of_another_program_are_refused(self):
        self.only_the_first_installs('release-patches-other')

    def test_wifi_passes_only_when_its_interface_is_up(self):
        self.start('release-plain', wifi='lo')
        self.assertEqual(self.command('SELFTEST PREPARE'), 'SELFTEST\tready\t')
        rows = self.command('SELFTEST REPORT - -').split('\t')[4:]
        self.assertFalse([row for row in rows if row.startswith('unit.wifi')])  # passed: not listed
        kept = (self.root / 'state/manager/selftest.txt').read_text().splitlines()
        self.assertIn('unit.wifi\tp\tno Wi-Fi Direct, lo up', kept)

    def test_release_without_them_reports_so(self):
        self.start('release-plain')
        self.assertEqual(self.command('SELFTEST PREPARE'), 'SELFTEST\tready\t')
        rows = self.command('SELFTEST REPORT - -').split('\t')[4:]
        for group in ('native', 'guest', 'module'):
            self.assertIn(f'{group}.start|s|not in this release', rows)
        self.assertIn('you.screen|s|not asked', rows)
        self.assertIn('manager.audio|s|no mixer', rows)  # no mixer has run

    def test_original_nbt_skips_what_it_has_not(self):
        # An x86 release carries no test applications (their toolchain is ARM's), the unit
        # no capture shim: skipped, nothing fails for them.
        self.start('release-x86', 'qnx6.5-x86')
        firmware = self.car / 'opt/sys/etc'
        firmware.mkdir(parents=True)
        (firmware / 'nbt_version.txt').write_text('NBT_O16255A\n')
        self.assertEqual(self.command('SELFTEST PREPARE'), 'SELFTEST\tready\t')
        rows = self.command('SELFTEST REPORT - -').split('\t')[4:]
        for group in ('native', 'guest', 'module'):
            self.assertIn(f'{group}.start|s|not in this release', rows)
        self.assertIn('manager.shim|s|not on this unit', rows)
        self.assertIn('you.screen|s|not asked', rows)
        kept = (self.root / 'state/manager/selftest.txt').read_text()
        self.assertIn('manager.shim\ts\tnot on this unit', kept)
        self.assertIn('unit.firmware\tp\tNBT_O16255A', kept)
        # Its car screen (manager/display): in use, failed in this version, or turned off.
        self.assertIn('manager.screen\tp\tcar screen in use', kept)  # passed: not in the reply
        gate = self.root / 'manager/display'
        for text, row in (('failed dev lock (EGL error 0x3002)\n',
                           'manager.screen|f|failed: lock (EGL error 0x3002)'),
                          ('off\n', 'manager.screen|s|turned off')):
            gate.write_text(text)
            gate.chmod(0o600)
            self.assertEqual(self.command('SELFTEST PREPARE'), 'SELFTEST\tready\t')
            self.assertIn(row, self.command('SELFTEST REPORT - -').split('\t')[4:])

    def test_commands_are_checked(self):
        self.start('release-bundled')
        for bad in ('SELFTEST', 'SELFTEST REPORT', 'SELFTEST REPORT y', 'SELFTEST REPORT yy',
                    'SELFTEST REPORT x y', 'SELFTEST REPORT y y y', 'SELFTEST OTHER'):
            self.assertEqual(self.command(bad), 'ERR invalid-command', bad)

    def test_a_phone_cannot_install_a_bundled_id(self):
        self.start('release-bundled')
        host = self.command('SESSION lo 0').split('\t')[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(self.command, host)
        status, data = phone.request(host, 'POST', '/v1/upload',
                                     (self.path / 'phone.nbt').read_bytes())
        self.assertLess(status, 500, data)
        status = self.command('STATUS').split('\t')
        self.assertEqual((status[1], status[-1]),
                         ('5', 'Package rejected: not an application package'))
        self.assertFalse((self.root / 'trust/apps/manager-selftest.conf').exists())
        self.assertEqual(self.command('CANCEL'), 'OK')


@unittest.skipUnless(os.access(BUILD / 'selftest/selftest-host', os.X_OK) and shutil.which('Xvfb'),
                     'selftest-host or Xvfb missing')
class SelftestHostTests(unittest.TestCase):
    def test_selftest_host_records_controller_and_touch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data, files = root / 'data', root / 'files'
            data.mkdir()
            files.mkdir()
            page, events = root / 'page', root / 'events'
            page_fd = os.open(page, os.O_RDWR | os.O_CREAT, 0o600)
            status_fd = os.open(root / 'status', os.O_RDWR | os.O_CREAT, 0o600)
            ctrl_send, ctrl_app = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
            touch_send, touch_app = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
            diag_send, diag_app = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
            # NBT Manager's side of the diagnostics channel (nbt/diag_wire.h):
            # no gateway, so the MOST tunnel (via 2), which reaches the engine
            # computer and the gearbox only.
            asked = []

            def answer_diag():
                while True:
                    try:
                        request = diag_send.recv(2048)
                    except OSError:
                        return
                    if len(request) < 7:
                        return
                    ecu, uds = request[1], request[6:]
                    asked.append((ecu, uds))
                    if ecu == 0x5f:
                        status, via, reply = 2, 0, b''
                    elif ecu not in (0x12, 0x18):
                        status, via, reply = 3, 2, b''
                    elif uds == bytes([0x19, 0x02, 0x0d]):
                        status, via, reply = 0, 2, bytes([0x59, 0x02, 0x0d]) + bytes(8)
                    elif uds[0] == 0x01:
                        status, via, reply = 0, 2, bytes([0x41, 0x00, 0xbe, 0x1f, 0xa8, 0x13])
                    else:
                        status, via, reply = 0, 2, bytes([uds[0] | 0x40]) + uds[1:] + b'\x01'
                    diag_send.send(bytes([0x81, ecu]) + request[2:4] + bytes([status, via]) + reply)

            threading.Thread(target=answer_diag, daemon=True).start()
            r, w = os.pipe()
            xvfb = subprocess.Popen(
                ['Xvfb', '-displayfd', str(w), '-screen', '0', '1280x480x24', '-nolisten', 'tcp'],
                pass_fds=(w,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            os.close(w)
            self.addCleanup(lambda: (xvfb.terminate(), xvfb.wait(timeout=5)))
            self.addCleanup(lambda: [s.close() for s in (ctrl_send, ctrl_app, touch_send, touch_app,
                                                         diag_send, diag_app)])
            self.addCleanup(lambda: (os.close(page_fd), os.close(status_fd)))
            num = b''
            while not num.endswith(b'\n'):
                ready, _, _ = select.select([r], [], [], 10)
                chunk = os.read(r, 1) if ready else b''
                if not chunk:
                    break
                num += chunk
            os.close(r)
            display = ':' + num.decode().strip()

            base = max(page_fd, status_fd, ctrl_app.fileno(), touch_app.fileno(),
                       diag_app.fileno(), 20) + 1
            mapping = [(5, status_fd), (8, ctrl_app.fileno()), (10, diag_app.fileno()),
                       (11, page_fd), (12, touch_app.fileno())]
            stage = ' '.join(f'{base + i}<&{fd} {fd}<&-' for i, (_, fd) in enumerate(mapping))
            place = ' '.join(f'{n}<&{base + i} {base + i}<&-' for i, (n, _) in enumerate(mapping))
            env = dict(os.environ, DISPLAY=display, LIBGL_ALWAYS_SOFTWARE='1', NBT_LAUNCH='user',
                       NBT_NO_AUDIO='1', NBT_DATA_DIR=str(data), NBT_FILES_DIR=str(files),
                       NBT_BRIDGE='1.12',
                       NBT_BRIDGE_CAPS='show,status,runner,controller,touch,files,car-data,companion,most',
                       NBT_STATUS_FD='5', NBT_CONTROLLER_FD='8', NBT_DIAG_FD='10',
                       NBT_COMPANION_FD='11',
                       NBT_COMPANION_EVENTS=str(events), NBT_TOUCH_FD='12')
            proc = subprocess.Popen(
                ['bash', '-c', f'exec "$0" "$@" {stage} {place}',
                 str(BUILD / 'selftest/selftest-host')],
                pass_fds=[fd for _, fd in mapping], env=env,
                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            self.addCleanup(lambda: proc.poll() is None and proc.kill())

            def wait_page(text, timeout=15.0):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    if page.exists() and text in page.read_text():
                        return
                    time.sleep(0.05)
                raise AssertionError(f'{text!r} missing from page: {page.read_text() if page.exists() else ""}')

            wait_page('button\tselftest-answer\tAnswer from the phone')
            events.write_text('1\tselftest-answer\t\n')  # as the phone app does by itself
            wait_page('The phone answered.')
            wait_page('Turn the iDrive controller.')
            ctrl_send.send(struct.pack('<BBBBIIi', 0x43, 1, 1, 0, 1, 0, 0))
            ctrl_send.send(struct.pack('<BBBBIIi', 0x43, 1, 1, 0, 2, 0, 1))
            wait_page('Push the iDrive controller.')
            ctrl_send.send(struct.pack('<BBBBIIi', 0x43, 1, 1, 0, 3, 1, 1))
            wait_page('Tap the screen, or press BACK to skip.')
            for seq, phase in enumerate((1, 3)):
                touch_send.send(struct.pack('<BBBBIHHBBHH', 84, 1, 1, 0, seq, 1440, 540, 0, phase, 720, 270))
            wait_page('Swipe to the right, or press BACK to skip.')
            # A drag too short does not count; one over a quarter of the width does.
            for seq, (phase, x) in enumerate(((1, 400), (3, 500), (1, 300), (2, 700), (3, 900)), 2):
                touch_send.send(struct.pack('<BBBBIHHBBHH', 84, 1, 1, 0, seq, 1440, 540, 0, phase, x, 270))
            _, err = proc.communicate(timeout=30)
            self.assertEqual(proc.returncode, 0, err.decode(errors='replace'))
            report = (data / 'selftest.txt').read_text().splitlines()
            self.assertIn('bridge\tpass\t8 capabilities', report)
            self.assertIn('controller\tpass\tturned and pushed', report)
            self.assertIn('touch\tpass\ttapped 640,240', report)


@unittest.skipUnless((SDK / 'tools/ui_text.py').exists(), 'no SDK checkout')
class SelftestTextTests(unittest.TestCase):
    def test_texts_and_fonts_are_up_to_date(self):
        """apps/selftest/text.* and fonts/ as `make -f apps/selftest/selftest.mk
        text` writes them from text/ (paths as the manager's Makefile gives them)."""
        for args in ((SDK / 'tools/ui_text.py', '--catalog', 'apps/selftest/text',
                      '--header', 'apps/selftest/text.hpp', '--source', 'apps/selftest/text.cpp',
                      '--namespace', 'selftest', '--guard', 'NBT_SELFTEST_TEXT_HPP', '--check'),
                     (SDK / 'tools/make_ui_fonts.py', '--catalog', 'apps/selftest/text',
                      '--out', 'apps/selftest/fonts', '--check')):
            result = subprocess.run([sys.executable] + [str(a) for a in args], cwd=ROOT,
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)


@unittest.skipUnless(os.access(BUILD / 'selftest/selftest-host', os.X_OK), 'selftest-host missing')
class SelftestScreenTests(unittest.TestCase):
    PAGES = ['bars', 'done', 'finish', 'push', 'swipe', 'touch', 'turn']

    def digests(self, language):
        """A health check draws every screen off screen: their digests."""
        with tempfile.TemporaryDirectory() as data:
            env = {k: v for k, v in os.environ.items() if not k.startswith('NBT_')}
            env.update(NBT_LAUNCH='check', NBT_DATA_DIR=data, NBT_LANGUAGE=language)
            proc = subprocess.Popen([str(BUILD / 'selftest/selftest-host')], env=env,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            self.addCleanup(lambda: proc.poll() is None and proc.kill())
            seen, buf, deadline = {}, b'', time.monotonic() + 20
            while 'done' not in seen and time.monotonic() < deadline:
                ready, _, _ = select.select([proc.stderr], [], [], 1)
                chunk = os.read(proc.stderr.fileno(), 4096) if ready else b''
                if ready and not chunk:
                    break
                buf += chunk
                seen = dict(re.findall(r'page (\w+) ([0-9a-f]{8})$', buf.decode(errors='replace'), re.M))
            proc.terminate()
            proc.communicate(timeout=10)
            self.assertEqual(proc.returncode, 0)
            return seen

    def test_each_screen_drawn_in_the_language_shown(self):
        english, japanese = self.digests('en'), self.digests('ja')
        self.assertEqual(sorted(english), self.PAGES)
        self.assertEqual(len(set(english.values())), len(self.PAGES))  # each its own picture
        for page in english:
            self.assertNotEqual(english[page], japanese[page], page)
        self.assertEqual(self.digests('en'), english)  # the same pixels every time


if __name__ == '__main__':
    unittest.main()
