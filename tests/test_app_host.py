# SPDX-License-Identifier: MPL-2.0
import fcntl
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import threading
import signal
import socket
import struct
import subprocess
import time
import unittest
from unittest import mock

import scratch


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
DAEMON = BUILD / "managerd-test"
TEST_APP = BUILD / "test-app-host"
FAKE_LM = ROOT / "tests/fake_layer_manager.py"


def lock_holder(path):
    """The pid holding a write-conflicting lock on `path`, or 0."""
    try:
        fd = os.open(path, os.O_RDONLY)
    except FileNotFoundError:
        return 0
    try:
        # struct flock on Linux: short type, short whence, off_t start, off_t len, pid_t pid.
        request = struct.pack("hhqqi", fcntl.F_WRLCK, os.SEEK_SET, 0, 0, 0)
        reply = fcntl.fcntl(fd, fcntl.F_GETLK, request + b"\0" * 4)
        kind, _, _, _, pid = struct.unpack("hhqqi", reply[:struct.calcsize("hhqqi")])
        return 0 if kind == fcntl.F_UNLCK else pid
    finally:
        os.close(fd)


def app_holder(path):
    """The pid of the application holding its lease `path`, or 0. The
    application's lock is shared (F_RDLCK); its host holds the lease alone
    (F_WRLCK) while it prepares the start, before the application exists."""
    try:
        fd = os.open(path, os.O_RDONLY)
    except FileNotFoundError:
        return 0
    try:
        request = struct.pack("hhqqi", fcntl.F_WRLCK, os.SEEK_SET, 0, 0, 0)
        reply = fcntl.fcntl(fd, fcntl.F_GETLK, request + b"\0" * 4)
        kind, _, _, _, pid = struct.unpack("hhqqi", reply[:struct.calcsize("hhqqi")])
        return pid if kind == fcntl.F_RDLCK else 0
    finally:
        os.close(fd)


def byte_lock_holder(path, byte):
    """The pid holding a write lock on `byte` of `path`, or 0."""
    try:
        fd = os.open(path, os.O_RDONLY)
    except FileNotFoundError:
        return 0
    try:
        request = struct.pack("hhqqi", fcntl.F_WRLCK, os.SEEK_SET, byte, 1, 0)
        reply = fcntl.fcntl(fd, fcntl.F_GETLK, request + b"\0" * 4)
        kind, _, _, _, pid = struct.unpack("hhqqi", reply[:struct.calcsize("hhqqi")])
        return 0 if kind == fcntl.F_UNLCK else pid
    finally:
        os.close(fd)


def show_holder(path, byte=1):
    """PID advertising show, or 0; a whole-file write lock is not a marker."""
    try:
        fd = os.open(path, os.O_RDONLY)
    except FileNotFoundError:
        return 0
    try:
        request = struct.pack("hhqqi", fcntl.F_WRLCK, os.SEEK_SET, byte, 1, 0)
        reply = fcntl.fcntl(fd, fcntl.F_GETLK, request + b"\0" * 4)
        kind, _, start, length, pid = struct.unpack("hhqqi", reply[:struct.calcsize("hhqqi")])
        return pid if kind == fcntl.F_RDLCK and start == byte and length == 1 else 0
    finally:
        os.close(fd)


def payload_with_note(mode=1, abi=(1, 1)):
    """An ARM ELF image carrying the SDK's NBT ABI note: a module (ET_DYN) or a
    guest (ET_EXEC) for nbt-runner."""
    note = struct.pack("<III", 4, 12, 1) + b"NBT\0" + struct.pack("<III", abi[0], abi[1], mode)
    header = bytearray(52)
    header[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHI", header, 16, 3 if mode == 1 else 2, 40, 1)
    struct.pack_into("<I", header, 28, 52)        # e_phoff
    struct.pack_into("<HHH", header, 40, 52, 32, 1)  # e_ehsize, e_phentsize, e_phnum
    phdr = struct.pack("<IIIIIIII", 4, 84, 0, 0, len(note), len(note), 4, 4)
    return bytes(header) + phdr + note + b"payload"


class FakeKombi:
    """The Supra's instrument cluster's SOME/IP services (TCP): records each
    message and answers each request with a response of one byte."""

    def __init__(self):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(8)
        self.port = self.server.getsockname()[1]
        self.messages, self.connections, self.running = [], 0, True
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while self.running:
            try:
                connection, _ = self.server.accept()
            except OSError:
                return
            self.connections += 1
            threading.Thread(target=self.talk, args=(connection,), daemon=True).start()

    def talk(self, connection):
        buffer = b""
        with connection:
            while self.running:
                try:
                    data = connection.recv(4096)
                except OSError:
                    return
                if not data:
                    return
                buffer += data
                while len(buffer) >= 16:
                    length = struct.unpack(">I", buffer[4:8])[0]
                    if len(buffer) < 8 + length:
                        break
                    message, buffer = buffer[:8 + length], buffer[8 + length:]
                    service, method = struct.unpack(">HH", message[:4])
                    client, session = struct.unpack(">HH", message[8:12])
                    self.messages.append((service, method, session, message[14], message[16:]))
                    wait = self.delay(message[16:])
                    if message[14] == 0x00 and wait is not None:
                        time.sleep(wait)
                        connection.sendall(struct.pack(">HHIHHBBBB", service, method, 9, client, session,
                                                       1, message[13], 0x80, 0) + b"\x2a")

    def delay(self, body):
        """Seconds before a request is answered; None: never."""
        return 0

    def close(self):
        self.running = False
        self.server.close()


class GuidanceKombi(FakeKombi):
    """The cluster's guidance panel: iDrive's order of a guidance's start and
    end. After any other end it answers everything and shows nothing more."""

    END = [("state", 7), ("state", 5), ("state", 0), ("list", 0), ("flush", 0), ("destination", 0)]

    def steps(self):
        """The guidance's steps so far."""
        out = []
        for _, method, _, _, body in list(self.messages):
            kind = body[4] if len(body) > 4 else 0
            if method == 9 and kind == 33:
                out.append(("state", body[30]))
            elif method == 9 and kind == 17:
                out.append(("destination", 0))
            elif method == 12:
                out.append(("list", struct.unpack(">I", body[22:26])[0]))
            elif method == 3:
                out.append(("road", body[28:].decode("utf-16-be").split("\0")[0].lstrip("\ufeff")))
            elif method in (2, 4):
                out.append(({2: "allocate", 4: "flush"}[method], 0))
        return out

    def ended(self):
        return self.steps()[-len(self.END):] == self.END

    def panel(self):
        """The text the driver sees, None without one."""
        text, road, dead, before = None, None, False, []
        for step in self.steps():
            if step[0] == "road":
                road = step[1]
            elif step[0] == "allocate":  # a new guidance: how did the one before it end?
                start = len(before) - 1 - before[::-1].index(("state", 1))
                earlier = before[:start]
                while earlier[-2:] == [("destination", 0)] * 2:
                    earlier.pop()
                if earlier not in ([], [("destination", 0)]) and earlier[-len(self.END):] != self.END:
                    dead = True
            elif step == ("state", 2) and not dead:
                text = road
            elif step in (("state", 7), ("state", 0)):
                text = None
            before.append(step)
        return text


class FakeHsfzGateway:
    """The car's central gateway on HSFZ (TCP): acknowledges each request,
    checks once that the tester is alive, and answers the DME (0x12)."""

    ANSWERS = {"010c": "410c1af8", "22f40c": "62f40c1af8", "1902ff": "5902ff", "14ffffff": "54"}

    def __init__(self, host="127.0.0.1", refuse_testers=(), silent_targets=()):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind((host, 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        self.refuse_testers, self.refused = set(refuse_testers), []
        self.silent_targets = set(silent_targets)
        self.requests, self.alive_replies, self.running = [], [], True
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    @staticmethod
    def frame(control, payload):
        return struct.pack(">IH", len(payload), control) + payload

    def serve(self):
        while self.running:
            try:
                connection, _ = self.server.accept()
            except OSError:
                return
            threading.Thread(target=self.talk, args=(connection,), daemon=True).start()

    def talk(self, connection):
        buffer, alive_asked = b"", False
        with connection:
            while self.running:
                try:
                    data = connection.recv(4096)
                except OSError:
                    return
                if not data:
                    return
                buffer += data
                while len(buffer) >= 6:
                    length, control = struct.unpack(">IH", buffer[:6])
                    if len(buffer) < 6 + length:
                        break
                    payload, buffer = buffer[6:6 + length], buffer[6 + length:]
                    if control == 0x0013:
                        self.alive_replies.append(payload)
                        continue
                    src, dst, uds = payload[0], payload[1], payload[2:]
                    if src in self.refuse_testers:  # HSFZ: incorrect tester address
                        self.refused.append(src)
                        connection.sendall(self.frame(0x0040, payload[:2]))
                        continue
                    self.requests.append((src, dst, uds))
                    connection.sendall(self.frame(0x0002, payload))
                    if dst in self.silent_targets:  # acknowledged, never answered
                        continue
                    if not alive_asked:
                        alive_asked = True
                        connection.sendall(self.frame(0x0012, b""))
                    answer = bytes.fromhex(self.ANSWERS.get(uds.hex(), "7f%02x11" % uds[0]))
                    connection.sendall(self.frame(0x0001, bytes([dst, src]) + answer))

    def close(self):
        self.running = False
        self.server.close()


class FakeSpeed:
    """The plugin's car data driving.speedActual: four times a second the
    value set, as `<next sequence> <value>\n` written over the old line then
    cut (src/gui/hmi_hold.cpp writeLine); UNKNOWN alternates an empty file
    and a value with no speed, as a torn read or iDrive's unknown would."""

    ZERO, UNKNOWN = '{"speedActual":0}', object()

    def __init__(self, path, sequence):
        self.path, self.sequence, self.value, self.turn = path, sequence, None, 0
        self.lock, self.stopped = threading.Lock(), threading.Event()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def set(self, value):
        with self.lock:
            self.value = value

    def run(self):
        while not self.stopped.wait(0.25):
            with self.lock:
                value = self.value
            if value is None:
                continue
            self.turn += 1
            if value is self.UNKNOWN:
                value = "" if self.turn % 2 else '{"speedActual":-1}'
            self.sequence += 1
            line = f"{self.sequence} {value}\n".encode() if value else b""
            try:
                # Never created: tearDown removes the folder while this still writes.
                fd = os.open(self.path, os.O_WRONLY)
            except FileNotFoundError:
                return
            try:
                os.write(fd, line)
                os.ftruncate(fd, len(line))
            finally:
                os.close(fd)

    def close(self):
        self.stopped.set()
        self.thread.join()


class FakeDoipGateway:
    """A gateway speaking DoIP (ISO 13400-2) on TCP: routing activation for
    the tester addresses it accepts, then diagnostic messages answered as
    FakeHsfzGateway answers them. With `ident`, it also answers DoIP vehicle
    identification on UDP, same port, as logical address 0x0010."""

    def __init__(self, host="127.0.0.1", accept_testers=(0x00F4,), ident=False):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind((host, 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        self.accept_testers = set(accept_testers)
        self.activations, self.requests, self.asked, self.running = [], [], [], True
        threading.Thread(target=self.serve, daemon=True).start()
        self.udp = None
        if ident:
            self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.udp.bind(("0.0.0.0", self.port))
            self.sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.sender.bind((host, 0))
            threading.Thread(target=self.identify, daemon=True).start()

    @staticmethod
    def frame(kind, payload):
        return struct.pack(">BBHI", 2, 0xFD, kind, len(payload)) + payload

    def identify(self):
        while self.running:
            try:
                data, peer = self.udp.recvfrom(512)
            except OSError:
                return
            self.asked.append((data, peer[0]))
            if data[:4] == b"\x02\xfd\x00\x01":
                announce = b"0TESTVIN000000000" + b"\x00\x10" + bytes(6) + bytes(6) + b"\x00"
                self.sender.sendto(self.frame(0x0004, announce), peer)

    def serve(self):
        while self.running:
            try:
                connection, _ = self.server.accept()
            except OSError:
                return
            threading.Thread(target=self.talk, args=(connection,), daemon=True).start()

    def talk(self, connection):
        buffer = b""
        with connection:
            while self.running:
                try:
                    data = connection.recv(4096)
                except OSError:
                    return
                if not data:
                    return
                buffer += data
                while len(buffer) >= 8:
                    _, _, kind, length = struct.unpack(">BBHI", buffer[:8])
                    if len(buffer) < 8 + length:
                        break
                    payload, buffer = buffer[8:8 + length], buffer[8 + length:]
                    if kind == 0x0005:
                        tester = struct.unpack(">H", payload[:2])[0]
                        self.activations.append(tester)
                        code = 0x10 if tester in self.accept_testers else 0x00
                        connection.sendall(self.frame(0x0006, payload[:2] + b"\x00\x10" + bytes([code]) + bytes(4)))
                        if code != 0x10:
                            return
                    elif kind == 0x8001:
                        src, dst = struct.unpack(">HH", payload[:4])
                        uds = payload[4:]
                        self.requests.append((src, dst, uds))
                        connection.sendall(self.frame(0x8002, payload[2:4] + payload[:2] + b"\x00"))
                        answer = bytes.fromhex(FakeHsfzGateway.ANSWERS.get(uds.hex(), "7f%02x11" % uds[0]))
                        connection.sendall(self.frame(0x8001, payload[2:4] + payload[:2] + answer))

    def close(self):
        self.running = False
        self.server.close()
        if self.udp:
            self.udp.close()
            self.sender.close()


class FakeHsfzIdent:
    """A gateway answering HSFZ vehicle identification (UDP): it takes the
    request on any address of its port and answers from 127.0.0.1, naming
    itself diagnostic address 0x10."""

    ANSWER = b"DIAGADR10BMWMAC000000000000BMWVIN0TESTVIN0000000000"

    def __init__(self):
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.listener.bind(("0.0.0.0", 0))
        self.port = self.listener.getsockname()[1]
        self.sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sender.bind(("127.0.0.1", 0))
        self.asked, self.running = [], True
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while self.running:
            try:
                data, peer = self.listener.recvfrom(512)
            except OSError:
                return
            self.asked.append((data, peer[0]))
            if data == b"\0\0\0\0\0\x11":
                self.sender.sendto(struct.pack(">IH", len(self.ANSWER), 0x0011) + self.ANSWER, peer)

    def close(self):
        self.running = False
        self.listener.close()
        self.sender.close()


class AppHostTests(unittest.TestCase):
    """Running applications outlive the worker in detached hosts."""

    def setUp(self):
        try:
            left, right = socket.socketpair()
            left.close()
            right.close()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        self.tmp = scratch.Folder()
        self.root = Path(self.tmp.name) / "root"
        for part in ("data/test", "apps/test/bin", "state/test", "state/manager", "trust/apps", "trust/keys", "manager"):
            (self.root / part).mkdir(parents=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            path.chmod(0o700)
        active = self.root / "apps/test/bin/app"
        shutil.copyfile(TEST_APP, active)
        active.chmod(0o700)
        digest = hashlib.sha256(active.read_bytes()).hexdigest()
        for path, text in (("state/test/installed", "NBTSTATE1\nsequence=00000000000000000001\n"
                            f"highwater=00000000000000000001\nversion=v1\nsha256={digest}\n"),
                           ("trust/apps/test.conf", "NBTAPP1\ncompat=demo-1\n")):
            (self.root / path).write_text(text)
            (self.root / path).chmod(0o600)
        self.host_lock = self.root / "state/test/host.lock"
        self.surface_lock = self.root / "state/manager/surface.lock"
        self.lease = self.root / "state/test/lease"
        self.daemons = []

    def tearDown(self):
        # Never leave a detached host (or its application) behind.
        if hasattr(self, "host_lock"):
            for lock in (self.host_lock, self.root / "state/test/service.lock"):
                pid = lock_holder(lock)
                if pid:
                    os.kill(pid, signal.SIGKILL)
            self.wait_for(lambda: not lock_holder(self.lease), fail=False)
            self.wait_for(lambda: not lock_holder(self.root / "state/test/service.lease"),
                          fail=False)
        for daemon, parent in getattr(self, "daemons", []):
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
            daemon.communicate()
        if hasattr(self, "tmp"):
            self.tmp.cleanup()

    def wait_for(self, predicate, seconds=8, fail=True):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if predicate():
                return True
            time.sleep(0.05)
        if fail:
            detail = ""
            if getattr(self, "trace", None) and self.trace.exists():
                detail += "\napp events:\n" + self.trace.read_text()
            if (self.root / "dsi-log").exists():
                detail += "\nDSI log:\n" + (self.root / "dsi-log").read_text()[-3000:]
            if (self.root / "state/test/output.log").exists():
                detail += "\napplication log:\n" + (self.root / "state/test/output.log").read_text()[-3000:]
            if (self.root / "manager/debug.log").exists():
                detail += "\nmanager log:\n" + (self.root / "manager/debug.log").read_text()[-3000:]
            self.fail("timed out" + detail)
        return False

    def worker(self, ignore_sigchld=False):
        parent, child = socket.socketpair()
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  preexec_fn=(lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN)) if ignore_sigchld else None)
        child.close()
        self.daemons.append((daemon, parent))
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        self.assertEqual(command("HELLO 1"), "HELLO\t1")
        return daemon, command

    def traced_app(self, uses=None, optional="", ready_delay=0, ignore_stop=False, bridge="1.5"):
        """An app with SIGUSR1's default fatal action unless granted show or hold."""
        self.trace = self.root / "app-events"
        self.trace.write_text("")
        program = r"""#!/usr/bin/python3
import fcntl, os, signal, time
path = @LOG@
stopping = showing = False
def event(text):
    with open(path, "a") as output:
        output.write(text + "\n")
def stop(number, frame):
    global stopping
    stopping = True
def show(number, frame):
    global showing
    showing = True
signal.signal(signal.SIGTERM, signal.SIG_IGN if @IGNORE_STOP@ else stop)
if {"show", "hold"} & set(os.environ.get("NBT_BRIDGE_CAPS", "").split(",")):
    signal.signal(signal.SIGUSR1, show)
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
event("start " + str(os.getpid()))
event("bridge=" + os.environ.get("NBT_BRIDGE", "absent"))
event("caps=" + os.environ.get("NBT_BRIDGE_CAPS", "absent"))
event("status=" + os.environ.get("NBT_STATUS_FD", "absent"))
event("surface=" + os.environ.get("NBT_SURFACE", "absent"))
event("theme=" + os.environ.get("NBT_THEME", "absent"))
event("motion=" + os.environ.get("NBT_MOTION", "absent"))
try:
    os.fstat(5)
    event("fd5=open")
except OSError:
    event("fd5=closed")
time.sleep(@DELAY@)
last = 0
while not stopping:
    now = time.monotonic()
    if now - last >= 0.5:
        try:
            os.write(3, b"R")
        except BrokenPipeError:
            break
        last = now
    if showing:
        showing = False
        event("show")
    time.sleep(0.02)
event("exit")
""".replace("@LOG@", repr(str(self.trace))).replace("@DELAY@", repr(ready_delay)).replace("@IGNORE_STOP@", repr(ignore_stop))
        active = self.root / "apps/test/bin/app"
        active.write_text(program)
        active.chmod(0o700)
        record = ("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                  f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n")
        if uses is not None:
            record = record.replace("NBTSTATE1\n", "NBTSTATE2\n")
            record += f"bridge={bridge}\nbridge-uses={uses}\nbridge-optional={optional}\n"
        (self.root / "state/test/installed").write_text(record)

    def events(self):
        return self.trace.read_text().splitlines()


    def test_a_payload_with_the_nbt_note_starts_through_the_runner(self):
        # Built without the QNX SDP: the release's nbt-runner starts it with
        # --nbt-payload, after the bridge arguments (docs/app-bridge.md, runner).
        self.trace = self.root / "app-events"
        self.trace.write_text("")
        runner = Path(self.tmp.name) / "runner"
        runner.write_text(r"""#!/usr/bin/python3
import fcntl, os, signal, sys, time
stopping = False
def stop(number, frame):
    global stopping
    stopping = True
signal.signal(signal.SIGTERM, stop)
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
with open(@LOG@, "a") as output:
    output.write("argv=" + " ".join(sys.argv[1:]) + "\n")
    output.write("caps=" + os.environ.get("NBT_BRIDGE_CAPS", "absent") + "\n")
while not stopping:
    os.write(3, b"R")
    time.sleep(0.2)
""".replace("@LOG@", repr(str(self.trace))))
        runner.chmod(0o700)
        active = self.root / "apps/test/bin/app"
        active.write_bytes(payload_with_note())
        active.chmod(0o700)
        (self.root / "state/test/installed").write_text(
            "NBTSTATE2\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n"
            "bridge=1.7\nbridge-uses=runner\nbridge-optional=\n")
        with mock.patch.dict(os.environ, {"NBT_TEST_RUNNER": str(runner)}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "caps=runner" in self.events())
        self.assertIn(f"argv=--ready-fd 3 --lease-fd 4 --nbt-payload {active}", self.events())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not lock_holder(self.lease))

    def test_status_grant_readiness_worker_restart_and_fresh_instance(self):
        self.traced_app(uses="show,status", ready_delay=0.8)
        path = self.root / "nbt-bridge1-test.status"
        path.write_bytes(b"99 old run\n")
        path.chmod(0o600)
        daemon, command = self.worker(ignore_sigchld=True)
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: "status=5" in self.events())
        self.assertIn("fd5=open", self.events())
        self.assertEqual(path.read_bytes(), b"")
        path.write_bytes(b"1 Connecting\n")
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")  # not ready
        self.wait_for(lambda: show_holder(self.host_lock, 3))
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest|Connecting")
        self.assertEqual(command("RUNNING"), "RUNNING\t1\ttest")
        self.assertEqual(command("START test"), "OK screen")  # both markers coexist
        self.wait_for(lambda: "show" in self.events())
        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)
        _, command = self.worker()
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest|Connecting")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("RUNNING status"), "RUNNING\t0")
        self.assertEqual(path.read_bytes(), b"1 Connecting\n")  # harmless leftover
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock, 3))
        self.assertEqual(path.read_bytes(), b"")
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")

    def test_status_invalid_and_unsafe_files_fall_back_without_modification(self):
        self.traced_app(uses="status")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: show_holder(self.host_lock, 3))
        path = self.root / "nbt-bridge1-test.status"
        for content in (b"", b"1 Missing newline", b"01 Bad\n", b"1 x\nextra", b"1 \x00\n",
                        b"1 \xff\n", b"1 Tab\tvalue\n", b"1 " + b"x" * 25 + b"\n", b"x" * 65536):
            with self.subTest(content=content[:50]):
                path.write_bytes(content)
                self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")
        path.write_bytes(b"18446744073709551615 abcdefghijklmnopqrstuvwx\n")
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest|abcdefghijklmnopqrstuvwx")
        path.write_bytes(b"0 Connected | ready\n")
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest|Connected | ready")
        path.unlink()
        protected = self.root / "trust/apps/test.conf"
        # A separate OEM stand-in keeps the application's profile itself valid;
        # hard-linking its actual profile correctly makes LIST fail closed.
        protected = self.root / "oem-protected"
        protected.write_bytes(b"1 protected OEM bytes\n")
        protected.chmod(0o600)
        original = protected.read_bytes()
        for kind in ("symlink", "hardlink", "fifo", "directory"):
            with self.subTest(kind=kind):
                if kind == "symlink": path.symlink_to(protected)
                elif kind == "hardlink": os.link(protected, path)
                elif kind == "fifo": os.mkfifo(path, 0o600)
                else: path.mkdir()
                self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")
                self.assertEqual(protected.read_bytes(), original)
                if kind == "directory": path.rmdir()
                else: path.unlink()
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")

    def test_status_only_declared_grants_are_exposed(self):
        for uses, optional, granted in ((None, "", False), ("show", "", False), ("", "status", True)):
            with self.subTest(uses=uses, optional=optional):
                self.traced_app(uses=uses, optional=optional)
                path = self.root / "nbt-bridge1-test.status"
                path.write_bytes(b"1 Untrusted\n")
                path.chmod(0o600)
                daemon, command = self.worker()
                self.assertEqual(command("START test"), "OK screen" if uses == "show" else "OK")
                self.wait_for(lambda: any(e.startswith("fd5=") for e in self.events()))
                self.assertIn("status=5" if granted else "status=absent", self.events())
                self.assertIn("fd5=open" if granted else "fd5=closed", self.events())
                if granted:
                    self.wait_for(lambda: show_holder(self.host_lock, 3))
                    path.write_bytes(b"2 Granted\n")
                else:
                    self.assertFalse(show_holder(self.host_lock, 3))
                self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest" + ("|Granted" if granted else ""))
                self.assertEqual(command("STOP test"), "OK")
                self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
                self.assertEqual(command("QUIT"), "OK")
                self.assertEqual(daemon.wait(timeout=10), 0)

    def test_status_test_app_publishes_and_shorter_writes_truncate(self):
        record = self.root / "state/test/installed"
        record.write_text(record.read_text().replace("NBTSTATE1\n", "NBTSTATE2\n") +
                          "bridge=1.5\nbridge-uses=show,status\nbridge-optional=\n")
        daemon, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: command("RUNNING status") == "RUNNING\t1\ttest|Hello v1")
        path = self.root / "nbt-bridge1-test.status"
        path.write_bytes(b"1 " + b"x" * 24 + b"\n")
        self.wait_for(lambda: command("RUNNING status") == "RUNNING\t1\ttest|Hello v1")
        self.assertTrue(path.read_bytes().endswith(b" Hello v1\n"))

        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)
        gui = subprocess.run([BUILD / "ui-probe", DAEMON, self.root], input=b"", stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, timeout=10)
        self.assertEqual(gui.returncode, 0, gui.stderr)
        self.assertIn(b"test  (Hello v1)", gui.stdout)

    def test_status_unsafe_leftover_starts_without_status_and_preserves_protected_file(self):
        # A status label is not worth the launch: without a safe channel the
        # application starts with neither NBT_STATUS_FD nor descriptor 5.
        self.traced_app(uses="status")
        path = self.root / "nbt-bridge1-test.status"
        protected = self.root / "oem-protected"  # the app's own profile must stay unlinked
        protected.write_bytes(b"1 protected OEM bytes\n")
        protected.chmod(0o600)
        original = protected.read_bytes()
        _, command = self.worker()
        for kind in ("symlink", "hardlink", "fifo"):
            with self.subTest(kind=kind):
                self.trace.write_text("")
                if kind == "symlink": path.symlink_to(protected)
                elif kind == "hardlink": os.link(protected, path)
                else: os.mkfifo(path, 0o600)
                self.assertEqual(command("START test"), "OK")
                self.wait_for(lambda: any(e.startswith("fd5=") for e in self.events()))
                self.assertIn("status=absent", self.events())
                self.assertIn("fd5=closed", self.events())
                self.assertFalse(show_holder(self.host_lock, 3))
                self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")
                self.assertEqual(protected.read_bytes(), original)
                self.assertEqual(command("STOP test"), "OK")
                self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
                path.unlink()
        self.assertEqual(command("QUIT"), "OK")

    def test_show_reaches_the_same_child_after_worker_restart(self):
        self.traced_app(uses="show")
        daemon, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        host, application = lock_holder(self.host_lock), lock_holder(self.lease)
        self.assertEqual(show_holder(self.host_lock), host)
        self.assertIn("bridge=1.27", self.events())
        self.assertIn("caps=show", self.events())
        # The one application surface, held by this host for its life.
        self.assertIn("surface=1291", self.events())
        self.assertIn("theme=bmw", self.events())  # the manager's look: BMW's with no car
        self.assertIn("motion=absent", self.events())  # Animations on: nothing said
        self.assertEqual(lock_holder(self.surface_lock), host)
        for _ in range(20):
            self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: "show" in self.events())
        self.assertEqual((lock_holder(self.host_lock), lock_holder(self.lease)), (host, application))
        self.assertEqual(sum(e.startswith("start ") for e in self.events()), 1)
        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)
        old_count = self.events().count("show")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: self.events().count("show") > old_count)
        self.assertEqual((lock_holder(self.host_lock), lock_holder(self.lease)), (host, application))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertFalse(show_holder(self.host_lock))
        self.assertFalse(lock_holder(self.surface_lock))
        self.assertEqual(command("QUIT"), "OK")

    def test_one_application_at_a_time_has_the_surface(self):
        self.traced_app(uses="show")
        # Another application's host holds the surface.
        code = ("import fcntl, os, sys, time; "
                "fd=os.open(sys.argv[1], os.O_CREAT|os.O_RDWR, 0o600); "
                "fcntl.lockf(fd, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 0); print('ready', flush=True); time.sleep(20)")
        other = subprocess.Popen(["python3", "-c", code, self.surface_lock], stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(other.stdout.readline(), "ready\n")
            daemon, command = self.worker()
            self.assertEqual(command("START test"), "ERR screen")
            self.assertEqual(command("STATUS").split("\t")[7], "Another application has the screen")
            time.sleep(0.3)
            self.assertFalse(lock_holder(self.host_lock))
        finally:
            other.terminate()
            other.wait(timeout=5)
            other.stdout.close()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.assertIn("surface=1291", self.events())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)

    def test_show_is_not_forwarded_without_a_grant(self):
        for uses, optional in ((None, ""), ("", ""), ("", "future")):
            with self.subTest(uses=uses, optional=optional):
                self.traced_app(uses, optional)
                daemon, command = self.worker()
                self.assertEqual(command("START test"), "OK")
                self.wait_for(lambda: app_holder(self.lease))
                host, application = lock_holder(self.host_lock), lock_holder(self.lease)
                self.assertFalse(show_holder(self.host_lock))
                self.assertIn("surface=absent", self.events())
                self.assertFalse(lock_holder(self.surface_lock))
                self.assertEqual(command("START test"), "ERR running")
                # Even an unsolicited request to the host cannot grant show.
                # This child's default SIGUSR1 action is termination.
                os.kill(host, signal.SIGUSR1)
                time.sleep(0.3)
                self.assertEqual((lock_holder(self.host_lock), lock_holder(self.lease)), (host, application))
                self.assertNotIn("show", self.events())
                self.assertEqual(command("STOP test"), "OK")
                self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
                self.assertEqual(command("QUIT"), "OK")
                self.assertEqual(daemon.wait(timeout=10), 0)

    def test_show_reaches_an_application_that_holds_its_own_surface(self):
        # Bridge 1.6 `hold` (Android Auto): no surface of the manager's, but
        # chosen again in the manager while it runs, it is asked to come back.
        self.traced_app(uses="", optional="hold", bridge="1.6")
        daemon, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.assertIn("surface=absent", self.events())
        self.assertIn("theme=absent", self.events())  # no screen of its own
        self.assertFalse(lock_holder(self.surface_lock))
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "show" in self.events())
        # The phone opened the manager over it and the manager closed: the
        # plugin names it and the launcher's --return-app asks it back.
        record = Path(self.tmp.name) / "return-app"
        launcher = [str(BUILD / "launcher-host"), "--return-app"]
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_RETURN_APP=str(record))
        record.write_text("../test")
        record.chmod(0o600)
        self.assertEqual(subprocess.run(launcher, env=env).returncode, 1)
        record.write_text("test")
        self.assertEqual(subprocess.run(launcher, env=env).returncode, 0)
        self.wait_for(lambda: self.events().count("show") == 2)
        record.write_text("other")
        self.assertEqual(subprocess.run(launcher, env=env).returncode, 1)  # not running
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)

    def test_show_waits_for_readiness_and_accepts_optional_grants(self):
        self.traced_app(uses="", optional="show", ready_delay=1.5)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: app_holder(self.lease))
        self.assertFalse(show_holder(self.host_lock))
        self.assertEqual(command("START test"), "ERR running")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: "show" in self.events())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_number_keys_are_left_to_idrive_only_while_the_application_is_shown(self):
        note = self.root / "number-keys"
        os.environ["NBT_TEST_NUMBER_KEYS"] = str(note)
        self.addCleanup(os.environ.pop, "NBT_TEST_NUMBER_KEYS", None)
        self.traced_app(uses="show", optional="number-keys", bridge="1.26")  # any minor may ask
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        host = lock_holder(self.host_lock)
        self.wait_for(note.exists)
        self.assertEqual(note.read_text(), f"NBTKEYS1 {host}\n")
        os.kill(host, signal.SIGUSR2)  # aside: iDrive has every key again
        self.wait_for(lambda: not note.exists())
        self.assertEqual(command("START test"), "OK screen")  # shown again
        self.wait_for(note.exists)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertFalse(note.exists())

        # An application that does not ask keeps them: Doom's weapons, the emulators' buttons.
        self.traced_app(uses="show", bridge="1.26")
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.assertFalse(note.exists())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_a_show_asked_while_it_is_being_paused_is_not_lost(self):
        """Opened again while the host was still setting it aside: the show was taken as done and
        the application stayed stopped, behind its own screen, for the two minutes of a pause."""
        note, stall = self.root / "number-keys", self.root / "pause-stall"
        for name, path in (("NBT_TEST_NUMBER_KEYS", note), ("NBT_TEST_PAUSE_STALL", stall)):
            os.environ[name] = str(path)
            self.addCleanup(os.environ.pop, name, None)
        self.traced_app(uses="show", optional="number-keys", bridge="1.26")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.wait_for(note.exists)
        stall.write_text("700")  # the host is held up between its pause and what follows
        os.kill(lock_holder(self.host_lock), signal.SIGUSR2)
        self.wait_for(lambda: not note.exists())
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: not stall.exists())
        self.wait_for(lambda: "show" in self.events())
        self.assertTrue(note.exists())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_a_pause_asked_while_it_starts_waits_for_readiness(self):
        def state():
            return Path(f"/proc/{lock_holder(self.lease)}/stat").read_text().rsplit(")", 1)[1].split()[0]

        self.traced_app(uses="", optional="show", ready_delay=1)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: app_holder(self.lease))
        os.kill(lock_holder(self.host_lock), signal.SIGUSR2)  # the manager closed meanwhile
        self.wait_for(lambda: show_holder(self.host_lock))
        self.wait_for(lambda: state() == "T")
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: "show" in self.events())
        self.assertNotEqual(state(), "T")
        # The last asked for counts: a show, then iDrive before the host took it.
        host = lock_holder(self.host_lock)
        os.kill(host, signal.SIGSTOP)
        os.kill(host, signal.SIGUSR1)
        os.kill(host, signal.SIGUSR2)
        os.kill(host, signal.SIGCONT)
        self.wait_for(lambda: state() == "T")
        time.sleep(0.5)
        self.assertEqual((state(), self.events().count("show")), ("T", 1))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_stop_all_ends_every_application_before_the_files_go(self):
        self.traced_app(uses="", optional="show")
        launcher = [str(BUILD / "launcher-host"), "--stop-all"]
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root))

        def stop_all():
            return subprocess.run(launcher, env=env, stdout=subprocess.PIPE, text=True, timeout=20)

        self.assertEqual((stop_all().stdout, stop_all().returncode), ("STOP_ALL OK\n", 0))
        daemon, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        application = lock_holder(self.lease)
        os.kill(lock_holder(self.host_lock), signal.SIGUSR2)  # aside: paused
        time.sleep(0.4)
        done = stop_all()
        self.assertEqual((done.stdout, done.returncode), ("STOP_ALL OK\n", 0))
        self.assertFalse(lock_holder(self.host_lock) or Path(f"/proc/{application}").exists())
        self.assertEqual(command("QUIT"), "OK")

    def test_show_is_withdrawn_before_slow_child_shutdown(self):
        self.traced_app(uses="show,status", ignore_stop=True)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        self.wait_for(lambda: show_holder(self.host_lock, 3))
        path = self.root / "nbt-bridge1-test.status"
        path.write_bytes(b"1 Still alive\n")
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest|Still alive")
        host = lock_holder(self.host_lock)
        os.kill(host, signal.SIGTERM)
        self.wait_for(lambda: not show_holder(self.host_lock))
        self.assertFalse(show_holder(self.host_lock, 3))
        self.assertEqual(command("RUNNING status"), "RUNNING\t1\ttest")
        self.assertEqual(lock_holder(self.host_lock), host)  # child still refuses TERM
        self.assertTrue(lock_holder(self.lease))
        self.assertEqual(command("START test"), "ERR running")
        self.wait_for(lambda: not lock_holder(self.host_lock))
        self.assertFalse(lock_holder(self.lease))
        self.assertNotIn("show", self.events())
        self.assertEqual(command("QUIT"), "OK")

    def test_show_marker_must_belong_to_the_host(self):
        self.traced_app()  # no show handler in the child
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        host, application = lock_holder(self.host_lock), lock_holder(self.lease)
        code = ("import fcntl, os, sys, time; fd=os.open(sys.argv[1], os.O_RDONLY); "
                "fcntl.lockf(fd, fcntl.LOCK_SH, 1, 1); print('ready', flush=True); time.sleep(20)")
        dummy = subprocess.Popen(["python3", "-c", code, self.host_lock], stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(dummy.stdout.readline(), "ready\n")
            self.assertEqual(show_holder(self.host_lock), dummy.pid)
            self.assertEqual(command("START test"), "ERR running")
            self.assertEqual((lock_holder(self.host_lock), lock_holder(self.lease)), (host, application))
            self.assertNotIn("show", self.events())
        finally:
            dummy.terminate()
            dummy.wait(timeout=5)
            dummy.stdout.close()
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_whole_file_lock_is_not_a_show_marker(self):
        self.traced_app(uses="show")
        code = ("import fcntl, os, sys, time; "
                "fd=os.open(sys.argv[1], os.O_CREAT|os.O_RDWR, 0o600); "
                "fcntl.lockf(fd, fcntl.LOCK_EX); print('ready', flush=True); time.sleep(20)")
        dummy = subprocess.Popen(["python3", "-c", code, self.host_lock], stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(dummy.stdout.readline(), "ready\n")
            _, command = self.worker()
            self.assertEqual(command("RUNNING"), "RUNNING\t1\ttest")
            self.assertFalse(show_holder(self.host_lock))
            self.assertEqual(command("START test"), "ERR running")
            self.assertIsNone(dummy.poll())  # SIGUSR1 would have killed it
            self.assertEqual(command("QUIT"), "OK")
        finally:
            dummy.terminate()
            dummy.wait(timeout=5)
            dummy.stdout.close()
        self.assertFalse(lock_holder(self.host_lock) or show_holder(self.host_lock))

    def test_application_outlives_the_worker_and_is_stopped_by_the_next(self):
        daemon, command = self.worker()
        self.assertEqual(command("RUNNING"), "RUNNING\t0")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease) and command("RUNNING") == "RUNNING\t1\ttest")
        self.assertEqual(command("START test"), "ERR running")
        self.assertEqual(command("STATUS").split("\t")[7], "Application already running")
        host = lock_holder(self.host_lock)
        application = lock_holder(self.lease)
        self.assertTrue(host and application and host != application and host != daemon.pid)
        # The worker (and with it the GUI) goes away; the application stays.
        self.assertEqual(command("QUIT"), "OK")
        self.assertEqual(daemon.wait(timeout=10), 0)
        time.sleep(1.5)
        self.assertEqual((lock_holder(self.host_lock), lock_holder(self.lease)), (host, application))
        # The next worker sees it and stops it.
        daemon, command = self.worker()
        self.assertEqual(command("RUNNING"), "RUNNING\t1\ttest")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("RUNNING"), "RUNNING\t0")
        self.assertFalse(lock_holder(self.lease) or lock_holder(self.host_lock))
        with self.assertRaises(ProcessLookupError):
            os.kill(application, 0)
        self.assertEqual(command("QUIT"), "OK")

    def test_an_incompatible_application_is_disabled_until_updated(self):
        record = self.root / "state/test/installed"
        declared = record.read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        _, command = self.worker()
        # A capability this manager does not implement; a version older than it runs.
        for bridge in ("bridge=1.5\nbridge-uses=future\nbridge-optional=\n",
                       "bridge=1.4\nbridge-uses=\nbridge-optional=show\n"):
            with self.subTest(bridge=bridge):
                record.write_text(declared + bridge)
                self.assertEqual(command("LIST"), "APPS\t1\ttest|update")
                self.assertEqual(command("START test"), "ERR incompatible")
                self.assertEqual(command("STATUS").split("\t")[7], "Application needs an update")
                # Its page still opens, to uninstall it; it offers no live settings or files.
                self.assertRegex(command("SETTINGS test live"),
                                 r"^SETTINGS\t0\trestart\+update\+version:[0-9A-Za-z._~-]+$")
                self.assertFalse(lock_holder(self.host_lock) or lock_holder(self.lease))
        # An update declaring what this manager runs enables it again.
        record.write_text(declared + "bridge=1.5\nbridge-uses=\nbridge-optional=\n")
        self.assertEqual(command("LIST"), "APPS\t1\ttest")
        # Its page shows the installed version.
        self.assertRegex(command("SETTINGS test live"), r"^SETTINGS\t0\trestart\+version:[0-9A-Za-z._~-]+$")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        self.assertEqual(command("QUIT"), "OK")

    def test_application_ends_with_its_host(self):
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        host = lock_holder(self.host_lock)
        os.kill(host, signal.SIGKILL)
        # Its heartbeat pipe closes, and by contract the application exits.
        self.wait_for(lambda: not lock_holder(self.lease))
        self.assertEqual(command("RUNNING"), "RUNNING\t0")
        # A second host for the same application is refused while one runs.
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        result = subprocess.run([DAEMON, "--host", "test", "--root", self.root], timeout=10)
        self.assertEqual(result.returncode, 3)
        self.assertEqual(command("QUIT"), "OK")

    def test_a_lock_the_disk_refuses_is_not_taken_for_an_update(self):
        # The application's log said "update in progress" with no update anywhere.
        log = self.root / "state/test/output.log"
        for name in ("lock", "lease"):
            with self.subTest(name):
                refused = self.root / "state/test" / name
                refused.touch()
                refused.chmod(0o666)  # anyone may write it: never opened
                result = subprocess.run([DAEMON, "--host", "test", "--root", self.root], timeout=10)
                self.assertEqual(result.returncode, 1)
                self.assertIn("the manager's disk refuses its lock (error 1)", log.read_text())
                self.assertNotRegex(log.read_text(), "update in progress|already running")
                refused.unlink()
                log.unlink()

    MOST_POLICY = "rx:05.00.621,rx:82.00.*,rx:E5.*.*,tx:82.00.*,tx:A2.00.*,tx:A3.00.*,ctl:E5.03,ctl:15.02"

    @staticmethod
    def most_send(request, fblock, inst, fkt, op, data=b"", dst=0, tag=0):
        return struct.pack("<BBBBHHBBHIIHH", 1, 0x81, 0, op, 0, dst, fblock, inst, fkt, tag, request,
                           len(data), 0) + data

    @staticmethod
    def most_message(fkt, data, fblock=0x05, inst=0, op=12, tx=0, variant=2, value=0):
        """A DSYSMOSTServer MessageType as the server delivers it (information 0x80000001)."""
        return (struct.pack("<IIIHHBBHB3xII", tx, variant, value, 0x1234, 0x0101, fblock, inst, fkt, op, 0, len(data))
                + data).hex()

    def most_app(self, uses, optional, policy, sends):
        """A traced app that logs every MOST record and sends `sends` once the link is up."""
        self.trace = self.root / "app-events"
        self.trace.write_text("")
        program = r"""#!/usr/bin/python3
import fcntl, os, signal, socket, struct, time
path = @LOG@
sends = @SENDS@
stopping = False
def event(text):
    with open(path, "a") as output:
        output.write(text + "\n")
def stop(number, frame):
    global stopping
    stopping = True
signal.signal(signal.SIGTERM, stop)
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
event("caps=" + os.environ.get("NBT_BRIDGE_CAPS", "absent"))
event("most=" + os.environ.get("NBT_MOST_FD", "absent"))
try:
    os.fstat(6)
    event("fd6=open")
except OSError:
    event("fd6=closed")
sock = socket.socket(fileno=6) if os.environ.get("NBT_MOST_FD") == "6" else None
if sock:
    sock.setblocking(False)
up = registry = sent = False
last = 0
while not stopping:
    now = time.monotonic()
    if now - last >= 0.5:
        os.write(3, b"R")
        last = now
    while sock:
        try:
            r = sock.recv(8192)
        except BlockingIOError:
            break
        if r[1] == 1:
            event("state %d %04X %d" % (r[4], r[6] | r[7] << 8, struct.unpack_from("<I", r, 8)[0]))
            up = r[4] == 4
        elif r[1] == 2:
            n = struct.unpack_from("<I", r, 4)[0]
            event("registry %d" % n)
            registry = True
        elif r[1] == 3:
            src, dst, fb, inst, fkt, tag, dropped, length = struct.unpack_from("<HHBBHIIH", r, 4)
            event("message %d %04X %04X %02X.%02X.%03X %d %s" % (r[2], src, dst, fb, inst, fkt, r[3], r[24:].hex()))
        elif r[1] == 4:
            request, code = struct.unpack_from("<IB", r, 4)
            event("result %d %d" % (request, code))
        else:
            event("unknown %s" % r.hex())
    if sock and up and registry and not sent:
        sent = True
        for record in sends:
            sock.send(bytes.fromhex(record))
    time.sleep(0.01)
event("exit")
""".replace("@LOG@", repr(str(self.trace))).replace("@SENDS@", repr([s.hex() for s in sends]))
        active = self.root / "apps/test/bin/app"
        active.write_text(program)
        active.chmod(0o700)
        (self.root / "state/test/installed").write_text(
            "NBTSTATE3\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n"
            f"bridge=1.5\nbridge-uses={uses}\nbridge-optional={optional}\nbridge-most={policy}\n")

    def most_environment(self, script_lines, refuse=False):
        os.environ["NBT_TEST_DSI_LIBRARY"] = str(BUILD / "libfake_dsi.so")
        os.environ["NBT_FAKE_DSI_LOG"] = str(self.root / "dsi-log")
        os.environ["NBT_FAKE_DSI_SCRIPT"] = str(self.root / "dsi-script")
        (self.root / "dsi-script").write_text("".join(line + "\n" for line in script_lines))
        if refuse:
            os.environ["NBT_FAKE_DSI_REFUSE"] = "1"
        self.addCleanup(lambda: [os.environ.pop(k, None) for k in (
            "NBT_TEST_DSI_LIBRARY", "NBT_FAKE_DSI_LOG", "NBT_FAKE_DSI_SCRIPT", "NBT_FAKE_DSI_REFUSE")])

    def dsi_log(self):
        path = self.root / "dsi-log"
        return path.read_text().splitlines() if path.exists() else []

    def test_most_messages_are_filtered_joined_and_sends_checked(self):
        registry = struct.pack("<I", 4) + struct.pack("<HHHHHHHH", 0x0101, 0x8200, 0x0102, 0xA100,
                                                      0x0005, 0xA300, 0x0103, 0x0500)
        sentinel = self.most_message(0xFFF, b"", fblock=0xE5)
        self.most_environment([
            "ID c0000001 " + registry.hex(),
            "ID c0000000 01000000",   # comm state 1 before OK: still up
            self.most_message(0x621, b"\x01\x02"),
            self.most_message(0x622, b"\x09"),                                   # not in the policy
            self.most_message(0x400, b"\xaa", fblock=0x82, tx=1, value=19),
            self.most_message(0x400, b"\xbb", fblock=0x82, tx=1, value=20),
            self.most_message(0x400, b"\xcc", fblock=0x82, tx=1, value=21),
            self.most_message(0x401, b"", fblock=0x82, value=5),                 # transmit status
            self.most_message(0x123, b"\x05", fblock=0xE5, inst=3, variant=1),   # no transmission info
            sentinel,
        ])
        sends = [
            self.most_send(1, 0x82, 0, 0x400, 1, b"\x01\x02", tag=0x01020304),
            self.most_send(2, 0x05, 0, 0x621, 1),            # rx only
            self.most_send(3, 0x82, 0, 0x400, 12),           # a reply op
            self.most_send(4, 0x82, 0, 0x400, 0, dst=0x0102),  # node without that FBlock
            self.most_send(5, 0xA2, 0, 0x003, 0),            # FBlock not on the ring
            self.most_send(6, 0xA3, 0, 0x003, 0),            # registered at a non-ring address
            self.most_send(7, 0x82, 1, 0x400, 0),            # other instance
            b"\x01\x81",                                     # malformed
            self.most_send(8, 0x82, 0, 0x400, 0, dst=0x0101),
            *[self.most_send(9 + f, 0x82, 0, f, 0) for f in range(3)],
        ]
        self.most_app("most", "", self.MOST_POLICY, sends)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "message 0 0101 1234 E5.00.FFF 12 " in self.events()
                      and sum(e.startswith("result ") for e in self.events()) == len(sends))
        events = self.events()
        self.assertEqual(events[:3], ["caps=most", "most=6", "fd6=open"])
        self.assertEqual(events[3], "state 0 0000 0")
        states = [e for e in events if e.startswith("state ")]
        self.assertEqual(states, ["state 0 0000 0", "state 1 0000 0", "state 4 1234 0"])
        self.assertIn("registry 4", events)
        messages = [e for e in events if e.startswith("message ")]
        self.assertEqual(messages, ["message 0 0101 1234 05.00.621 12 0102",
                                    "message 1 0101 1234 82.00.400 12 aabbcc",
                                    "message 2 0101 1234 E5.03.123 12 05",
                                    "message 0 0101 1234 E5.00.FFF 12 "])
        results = sorted(e for e in events if e.startswith("result "))
        self.assertEqual(results, ["result 0 2", "result 1 0", "result 10 1", "result 11 1", "result 2 1", "result 3 2", "result 4 4",
                                   "result 5 4", "result 6 4", "result 7 1", "result 8 0", "result 9 1"])
        log = self.dsi_log()
        # Registered under the application's name: length 12, "NBTAPP_test" and its terminator.
        self.assertIn("REQUEST f " + (struct.pack("<I", 12) + b"NBTAPP_test\0").hex(), log)
        # Device controls from the policy, in order: client 7, two keys E503 and 1502.
        self.assertIn("REQUEST 1 070000000200000003e50215", log)
        sent = [line for line in log if line.startswith("REQUEST 2 ")]
        self.assertEqual(sent, [
            "REQUEST 2 07000000" "00000000" "01000000" "00000000" "0101" "3412" "8200" "0004" "01000000"
            "04030201" "02000000" "0102",
            "REQUEST 2 07000000" "00000000" "01000000" "00000000" "0101" "3412" "8200" "0004" "00000000"
            "00000000" "00000000"])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events())
        self.assertEqual(command("QUIT"), "OK")

    def test_most_link_follows_comm_state(self):
        sentinel = self.most_message(0xFFF, b"", fblock=0xE5)
        self.most_environment(["ID c0000000 01000000", "ID c0000000 02000000", "ID c0000000 01000000",
                               "ID c0000000 00000000", "ID c0000000 02000000", "DETACH", sentinel])
        self.most_app("most", "", self.MOST_POLICY, [])
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: any(e.endswith("E5.00.FFF 12 ") for e in self.events()))
        # 1 before OK keeps the link up; after OK, anything else is lost until OK
        # again. A detach re-registers (the fake answers only the first time).
        self.assertEqual([e for e in self.events() if e.startswith("state ")],
                         ["state 0 0000 0", "state 1 0000 0", "state 4 1234 0", "state 3 1234 0",
                          "state 4 1234 0", "state 0 0000 0", "state 1 0000 0"])
        self.assertEqual(command("QUIT"), "OK")

    def test_most_subscriptions_follow_registry_link_and_detach(self):
        registry = "ID c0000001 " + (struct.pack("<IHH", 1, 0x101, 0x500)).hex()
        status = self.most_message(0x621, b"\x00\x01")
        self.most_environment([
            "ID c0000001 00000000", "WAIT 200", registry, "WAIT 200", status,
            "ID c0000000 02000000", "ID c0000000 01000000", "WAIT 200",
            "ID c0000000 02000000", "WAIT 200", status,
            "DETACH", "ID 80000000 070000003412", registry, "WAIT 200", status,
            "ID c0000001 00000000", "WAIT 200", registry, "WAIT 200", status,
            registry, "WAIT 1200", self.most_message(0xFFF, b"", fblock=0xE5),
        ])
        self.most_app("most", "", "rx:*.*.*,sub:05.00.621,ctl:E5.03", [])
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "message 0 0101 1234 E5.00.FFF 12 " in self.events())
        requests = [bytes.fromhex(line.split()[2]) for line in self.dsi_log()
                    if line.startswith("REQUEST 2 ")]
        self.assertEqual(len(requests), 4)
        for request in requests:
            self.assertEqual(struct.unpack_from("<I", request)[0], 7)
            self.assertEqual(struct.unpack_from("<HHBBHB", request, 16), (0x101, 0x1234, 5, 0, 1, 0))
            self.assertEqual(request[36:], b"\x01\x12\x34\x06\x21")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: len([line for line in self.dsi_log() if line.startswith("REQUEST 2 ")]) == 5)
        clear = bytes.fromhex([line for line in self.dsi_log() if line.startswith("REQUEST 2 ")][-1].split()[2])
        self.assertEqual(clear[36:], b"\x03\x12\x34\x06\x21")
        self.assertEqual(command("QUIT"), "OK")

    def test_most_subscriptions_retry_until_status(self):
        self.most_environment([
            "ID c0000001 " + struct.pack("<IHH", 1, 0x101, 0x500).hex(),
            "WAIT 1400", self.most_message(0x621, b"\0\1"), "WAIT 2200",
            self.most_message(0xFFF, b"", fblock=0xE5),
        ])
        self.most_app("most", "", "rx:*.*.*,sub:05.00.621,ctl:E5.03", [])
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "message 0 0101 1234 E5.00.FFF 12 " in self.events())
        self.assertEqual(sum(line.startswith("REQUEST 2 ") for line in self.dsi_log()), 2)
        self.assertEqual(command("STOP test"), "OK")
        self.assertEqual(command("QUIT"), "OK")

    def test_most_send_rate_is_limited(self):
        registry = struct.pack("<I", 1) + struct.pack("<HH", 0x0101, 0x8200)
        self.most_environment(["ID c0000001 " + registry.hex()])
        sends = [self.most_send(i, 0x82, 0, 0x400, 0) for i in range(130)]
        self.most_app("", "most", self.MOST_POLICY, sends)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: sum(e.startswith("result ") for e in self.events()) == len(sends))
        codes = [int(e.split()[2]) for e in self.events() if e.startswith("result ")]
        self.assertGreaterEqual(codes.count(6), 1)       # busy
        self.assertLessEqual(codes.count(0), 110)        # 100 at once, then 100 per second
        self.assertEqual(codes.count(0) + codes.count(6), len(sends))
        self.assertEqual(sum(l.startswith("REQUEST 2 ") for l in self.dsi_log()), codes.count(0))
        self.assertEqual(command("QUIT"), "OK")

    def test_most_refused_registration_and_unavailable_client(self):
        self.most_environment([], refuse=True)
        self.most_app("most", "", self.MOST_POLICY, [self.most_send(1, 0x82, 0, 0x400, 0)])
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "state 2 0000 0" in self.events())
        # Never up, so nothing is sent; the policy's controls are not registered either.
        time.sleep(0.3)
        self.assertNotIn("result 1 0", self.events())
        self.assertFalse(any(l.startswith(("REQUEST 1 ", "REQUEST 2 ")) for l in self.dsi_log()))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events() and not lock_holder(self.host_lock))
        self.assertEqual(command("QUIT"), "OK")
        # Without a DSI library: optional `most` is not granted and fd 6 stays closed;
        # a required `most` stops the start.
        os.environ["NBT_TEST_DSI_LIBRARY"] = str(self.root / "missing.so")
        for uses, optional, started in (("", "most", True), ("most", "", False)):
            with self.subTest(uses=uses):
                self.most_app(uses, optional, self.MOST_POLICY, [])
                _, command = self.worker()
                self.assertEqual(command("START test"), "OK")
                if started:
                    self.wait_for(lambda: "fd6=closed" in self.events())
                    self.assertEqual(self.events()[:2], ["caps=", "most=absent"])
                    self.assertEqual(command("STOP test"), "OK")
                    self.wait_for(lambda: "exit" in self.events() and not lock_holder(self.host_lock))
                else:
                    time.sleep(0.5)
                    self.assertFalse(lock_holder(self.host_lock) or lock_holder(self.lease))
                    self.assertEqual(self.events(), [])
                self.assertEqual(command("QUIT"), "OK")

    def controller_app(self, uses, optional="", bridge="1.5", opens=0):
        """A traced app that logs every controller state on fd 8 (and asks
        for the focus hold when granted), `opens` seconds after its start."""
        self.trace = self.root / "app-events"
        self.trace.write_text("")
        program = r"""#!/usr/bin/python3
import fcntl, os, signal, socket, struct, time
path = @LOG@
stopping = False
def event(text):
    with open(path, "a") as output:
        output.write(text + "\n")
def stop(number, frame):
    global stopping
    stopping = True
signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGUSR1, lambda n, f: None)
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
event("caps=" + os.environ.get("NBT_BRIDGE_CAPS", "absent"))
event("most=" + os.environ.get("NBT_MOST_FD", "absent"))
event("controller=" + os.environ.get("NBT_CONTROLLER_FD", "absent"))
sock = socket.socket(fileno=8) if os.environ.get("NBT_CONTROLLER_FD") == "8" else None
if os.environ.get("NBT_HOLD_FD") == "9":
    os.pwrite(9, b"1 hold\n", 0)
if sock:
    sock.setblocking(False)
time.sleep(@OPENS@)
last = 0
while not stopping:
    now = time.monotonic()
    if now - last >= 0.5:
        os.write(3, b"R")
        last = now
    while sock:
        try:
            r = sock.recv(64)
        except BlockingIOError:
            break
        seq, keys, rotation = struct.unpack_from("<IIi", r, 4)
        event("state %d %d %08x %d" % (len(r), r[2], keys, rotation))
    time.sleep(0.01)
event("exit")
""".replace("@LOG@", repr(str(self.trace))).replace("@OPENS@", str(opens))
        active = self.root / "apps/test/bin/app"
        active.write_text(program)
        active.chmod(0o700)
        (self.root / "state/test/installed").write_text(
            "NBTSTATE2\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n"
            f"bridge={bridge}\nbridge-uses={uses}\nbridge-optional={optional}\n")

    def test_controller_states_reach_a_shown_application(self):
        knob = lambda pos, push=0: self.most_message(
            0xC46, bytes([0x4c, pos >> 8, pos & 0xff, push, 0, 0, 0, 0xff]), fblock=0xE5, inst=3)
        self.most_environment([
            "WAIT 400", knob(0x8001), knob(0x8003),
            self.most_message(0xC47, bytes([0, 0, 1, 0, 0, 0, 0]), fblock=0xE5, inst=3),
            self.most_message(0xC02, bytes([0, 0, 0, 0, 0, 0, 1, 2]), fblock=0x15, inst=0x0C),  # 7 touched, 8 pressed
            self.most_message(0xC01, bytes([1]), fblock=0x15, inst=0x0C),  # volume button: not ours
            self.most_message(0xC08, bytes([9]), fblock=0x20, inst=1),     # master volume: not ours
        ])
        self.controller_app("show,controller")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        # OPTION (slot 2) and favourite key 8, two detents clockwise, link up.
        self.wait_for(lambda: "state 16 1 00800008 2" in self.events())
        events = self.events()
        self.assertEqual(events[:3], ["caps=show,controller", "most=absent", "controller=8"])
        self.assertEqual(events[-1], "state 16 1 00800008 2")
        # One client: the E5 instances and the favourite keys as device controllers.
        controls = [line for line in self.dsi_log() if line.startswith("REQUEST 1 ")]
        self.assertEqual(controls, ["REQUEST 1 0700000008000000" "01e502e503e505e510e512e514e50c15"])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events())
        self.assertEqual(command("QUIT"), "OK")

    def pushes(self):
        return [line for line in self.events() if re.match(r"state 16 1 0*1 ", line)]

    def test_a_second_push_on_the_entry_presses_nothing_in_the_application(self):
        """Pushed twice on its entry: the second came while the application opened, waited in its
        socket and pressed a button of its page (four applications each worked around it)."""
        knob = lambda push: self.most_message(
            0xC46, bytes([0x4c, 0x80, 0x01, push, 0, 0, 0, 0xff]), fblock=0xE5, inst=3)
        later = self.root / "later"
        self.most_environment(["WAIT 400", knob(0), "WAIT 100", knob(1), "WAIT 60", knob(0),
                               f"UNTIL {later}", knob(1), "WAIT 60", knob(0)])
        self.controller_app("show,controller", opens=1.2)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: len([e for e in self.events() if e.startswith("state")]) >= 3)
        self.assertEqual(self.pushes(), [], self.events())
        time.sleep(1.5)  # its page has been up for more than half a second
        later.write_text("")
        self.wait_for(self.pushes)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events())
        self.assertEqual(command("QUIT"), "OK")

    def test_a_second_push_on_the_entry_presses_nothing_as_the_application_comes_back(self):
        knob = lambda push: self.most_message(
            0xC46, bytes([0x4c, 0x80, 0x01, push, 0, 0, 0, 0xff]), fblock=0xE5, inst=3)
        back, later = self.root / "back", self.root / "later"
        self.most_environment(["WAIT 400", knob(0), f"UNTIL {back}", knob(1), "WAIT 60", knob(0),
                               f"UNTIL {later}", knob(1), "WAIT 60", knob(0)])
        self.controller_app("show,controller")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: show_holder(self.host_lock))
        time.sleep(1.5)
        host = lock_holder(self.host_lock)
        os.kill(host, signal.SIGUSR2)  # iDrive is shown: paused
        time.sleep(0.4)
        seen = len(self.events())
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: len(self.events()) >= seen + 2)  # quiet, then the state as it is now
        back.write_text("")
        self.wait_for(lambda: len(self.events()) >= seen + 4)  # both halves of the second push
        self.assertEqual(self.pushes(), [], self.events())
        time.sleep(1.5)
        later.write_text("")
        self.wait_for(self.pushes)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events())
        self.assertEqual(command("QUIT"), "OK")

    def test_host_refuses_invalid_applications(self):
        for app in ("manager", "../x", "missing"):
            result = subprocess.run([DAEMON, "--host", app, "--root", self.root], timeout=10,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.assertNotEqual(result.returncode, 0, app)
        self.assertFalse((self.root / "state/missing").exists())

    def script_app(self, body):
        """Installs a Python application whose main part is `body`."""
        active = self.root / "apps/test/bin/app"
        active.write_text("#!/usr/bin/python3\nimport fcntl, os, signal, sys, time\n"
                          "fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)\n" + body)
        active.chmod(0o700)
        (self.root / "state/test/installed").write_text(
            "NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n")

    def app_log(self):
        path = self.root / "state/test/output.log"
        return path.read_text() if path.exists() else ""

    def service_log(self):
        path = self.root / "state/test/service.log"
        return path.read_text() if path.exists() else ""

    def files_app(self, required):
        """An application of bridge 1.5 declaring `files`, which logs what it gets."""
        self.script_app("print('files=' + os.environ.get('NBT_FILES_DIR', 'absent'), flush=True)\n"
                        "print('caps=' + os.environ.get('NBT_BRIDGE_CAPS', 'absent'), flush=True)\n"
                        "os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE4\n")
        record += (f"bridge=1.5\nbridge-uses={'files' if required else ''}\n"
                   f"bridge-optional={'' if required else 'files'}\nbridge-files=sfc|1|2\n")
        (self.root / "state/test/installed").write_text(record)

    def test_files_reach_the_application_only_with_a_usable_disk(self):
        disk = Path(self.tmp.name) / "disk"
        disk.mkdir()
        previous = os.environ.get("NBT_TEST_FILES_ROOT")
        os.environ["NBT_TEST_FILES_ROOT"] = str(disk / "nbt-manager")
        self.addCleanup(lambda: os.environ.__setitem__("NBT_TEST_FILES_ROOT", previous)
                        if previous is not None else os.environ.pop("NBT_TEST_FILES_ROOT", None))
        self.files_app(required=True)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        folder = disk / "nbt-manager/files/test"
        self.wait_for(lambda: f"files={folder}" in self.app_log())
        self.assertIn("caps=files", self.app_log())
        self.assertEqual(oct(folder.stat().st_mode & 0o777), "0o700")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        # An unsafe root: a required `files` refuses the start, an optional one is not granted.
        (disk / "nbt-manager").chmod(0o755)
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "needs files; not available on this car" in self.app_log())
        self.wait_for(lambda: not lock_holder(self.host_lock))
        self.files_app(required=False)
        self.wait_for(lambda: command("START test") == "OK")
        self.wait_for(lambda: "files=absent" in self.app_log())
        self.assertIn("caps=\n", self.app_log())  # granted nothing
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_16_hold_car_data_and_network(self):
        """Bridge 1.6: the hold request is relayed to the plugin and released at
        the end, the car-data names and network rules are published while the
        application runs, and its packet-filter rules are opened and closed."""
        firewall = self.root / "firewall-log"
        previous = os.environ.get("NBT_TEST_FIREWALL_LOG")
        os.environ["NBT_TEST_FIREWALL_LOG"] = str(firewall)
        self.addCleanup(lambda: os.environ.__setitem__("NBT_TEST_FIREWALL_LOG", previous)
                        if previous is not None else os.environ.pop("NBT_TEST_FIREWALL_LOG", None))
        self.script_app("for key in ('NBT_HOLD_FD', 'NBT_HOLD_STATE', 'NBT_CDS_DIR', 'NBT_NET'):\n"
                        "    print(key + '=' + os.environ.get(key, 'absent'), flush=True)\n"
                        "os.write(3, b'R')\n"
                        "os.pwrite(9, b'1 hold\\n', 0)\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE5\n")
        record += ("bridge=1.6\nbridge-uses=\nbridge-optional=hold,car-data,net\n"
                   "bridge-cds=driving.gear,sensors.PDCStatus\nbridge-net=tcp:5277@uap0+wfd0\n")
        (self.root / "state/test/installed").write_text(record)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        relay = self.root / "nbt-bridge1-hmi"
        self.wait_for(lambda: relay.exists() and relay.read_text().endswith(" 1 test hold\n"))
        log = self.app_log()
        self.assertIn("NBT_HOLD_FD=9", log)
        self.assertIn(f"NBT_HOLD_STATE={self.root}/nbt-bridge1-test.hmi", log)
        self.assertIn(f"NBT_CDS_DIR={self.root}", log)
        self.assertIn("NBT_NET=tcp:5277@uap0+wfd0", log)
        want, net = self.root / "nbt-bridge1-test.want", self.root / "nbt-bridge1-test.net"
        self.wait_for(lambda: want.exists() and net.exists())
        self.assertRegex(want.read_text(), r"^\d+ driving.gear,sensors.PDCStatus\n$")
        self.assertRegex(net.read_text(), r"^\d+ tcp:5277@uap0\+wfd0\n$")
        app_rules = lambda: [l for l in firewall.read_text().splitlines() if l.startswith("app ")]
        self.assertEqual(app_rules()[:3],
                         ["app close test", "app open test uap0 5277", "app open test wfd0 5277"])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.wait_for(lambda: relay.read_text().endswith(" 1 test release\n"))
        self.assertFalse(want.exists() or net.exists())
        self.assertEqual(app_rules()[-1], "app close test")
        self.assertEqual(command("QUIT"), "OK")

    # The manager reads the speed four times a second: long enough that a machine which stands still
    # for a second (CI, 28 Dec 2026) does not hide a value from it, and well within a 0's 3 s.
    SEEN = 1.6

    def test_bridge_18_diag_through_a_fake_gateway(self):
        """Bridge 1.8 `diag`: the application's requests reach the gateway over
        HSFZ only when its policy allows them; the speed is asked for as car
        data, and a clear waits for the car to stand still: a 0 the plugin
        wrote (a new sequence) within 3 s, no other speed since."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        previous = os.environ.get("NBT_DIAG_GATEWAY")
        os.environ["NBT_DIAG_GATEWAY"] = f"127.0.0.1:{gateway.port}"
        self.addCleanup(lambda: os.environ.__setitem__("NBT_DIAG_GATEWAY", previous)
                        if previous is not None else os.environ.pop("NBT_DIAG_GATEWAY", None))
        speed = self.root / "nbt-bridge1-cds-driving.speedActual"
        go = self.root / "go"
        self.script_app(
            "import socket, struct\n"
            "print('diag=' + os.environ.get('NBT_DIAG_FD', 'absent'), flush=True)\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 1)\n"
            "ask(0x40, bytes.fromhex('22f190'), 2)\n"
            "ask(0x12, bytes.fromhex('2ef19001'), 3)\n"
            "ask(0x12, bytes.fromhex('1902ff'), 4)\n"
            "ask(0x12, bytes.fromhex('14ffffff'), 5)\n"
            "for ident in range(6, 13):\n"
            f"    while not os.path.exists({str(go)!r} + '-%d' % ident):\n"
            "        time.sleep(0.05)\n"
            "        os.write(3, b'R')\n"
            "    ask(0x12, bytes.fromhex('1003' if ident == 6 else '14ffffff'), ident)\n"
            "link.send(b'\\x01')\n"
            "print('malformed %d' % link.recv(64)[4], flush=True)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += ("bridge=1.8\nbridge-uses=\nbridge-optional=diag\n"
                   "bridge-diag=12:read+codes+clear\n")
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        refusals = lambda: [l for l in debug.read_text().splitlines() if "not known to stand still" in l]
        # A 0 left by an earlier run, the plugin's line as it writes it.
        speed.write_text('7 {"speedActual":0}\n')
        plugin = FakeSpeed(speed, sequence=7)
        self.addCleanup(plugin.close)

        def ask(ident):
            (self.root / f"go-{ident}").touch()
            self.wait_for(lambda: f"reply {ident} status" in self.app_log())
            line = next(l for l in self.app_log().splitlines() if l.startswith(f"reply {ident} status"))
            return int(line.split()[3])

        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 5 status" in self.app_log())
        log = self.app_log()
        self.assertIn("diag=10", log)
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", log)
        self.assertIn("reply 2 status 2 via 0 ", log)  # ECU not in its policy
        self.assertIn("reply 3 status 2 via 0 ", log)  # a write: never allowed
        self.assertIn("reply 4 status 0 via 1 5902ff", log)
        self.assertIn("reply 5 status 4 via 0 ", log)  # a stale 0: never written while we read
        self.wait_for(lambda: refusals())
        self.assertIn('speed "7 {"speedActual":0}\\n", no new 0', refusals()[0])
        want = self.root / "nbt-bridge1-test.want"
        self.wait_for(lambda: want.exists() and "driving.speedActual" in want.read_text())
        plugin.set(FakeSpeed.ZERO)  # a fresh 0 four times a second
        time.sleep(self.SEEN)
        self.assertEqual(ask(6), 0)  # the session before a clear
        self.assertEqual(ask(7), 0)
        unknown_since = time.monotonic()
        plugin.set(FakeSpeed.UNKNOWN)  # "-": an empty file, a value with no speed
        time.sleep(0.6)
        self.assertEqual(ask(8), 0)  # the last 0 holds for 3 s
        time.sleep(max(0, unknown_since + 3.8 - time.monotonic()))
        self.assertEqual(ask(9), 4)  # no 0 within 3 s
        self.assertEqual(len(refusals()), 1)  # logged at most every 10 s
        plugin.set(FakeSpeed.ZERO)
        time.sleep(self.SEEN)
        plugin.set('{"speedActual":12}')
        time.sleep(self.SEEN)
        plugin.set(FakeSpeed.UNKNOWN)
        time.sleep(0.3)
        self.assertEqual(ask(10), 4)  # a speed after the last 0
        plugin.set('{"speedActual":12}')
        time.sleep(0.6)
        self.assertEqual(ask(11), 4)  # moving
        plugin.set(FakeSpeed.ZERO)
        time.sleep(self.SEEN)
        self.assertEqual(ask(12), 0)  # standing still again
        self.wait_for(lambda: "malformed" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 6 status 0 via 1 7f1011", log)
        self.assertIn("reply 7 status 0 via 1 54", log)
        self.assertIn("malformed 6", log)
        # Only what the policy allows reached the gateway, from the tester 0xF4.
        self.assertEqual([uds.hex() for _, _, uds in gateway.requests],
                         ["22f40c", "1902ff", "1003", "14ffffff", "14ffffff", "14ffffff"])
        self.assertTrue(all(src == 0xF4 and dst == 0x12 for src, dst, _ in gateway.requests))
        self.assertIn(b"\x00\xf4", gateway.alive_replies)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertFalse(want.exists())
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_118_someip_relays_only_what_the_policy_allows(self):
        """Bridge 1.18 `someip`: links to the KOMBI open as TCP connections;
        requests its policy allows go out and their answers come back; any
        other request closes the link before it leaves; what the application
        sent just before it ended still goes out."""
        kombi = FakeKombi()
        self.addCleanup(kombi.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{kombi.port}"}))
        self.script_app(
            "import socket, struct\n"
            "print('someip=' + os.environ.get('NBT_SOMEIP_FD', 'absent'), flush=True)\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=14)\n"
            "def put(kind, number, payload=b''):\n"
            "    link.send(bytes([1, kind, number, 0]) + payload)\n"
            "def message(service, method, session, kind=0, body=b''):\n"
            "    return struct.pack('>HHIHHBBBB', service, method, 8 + len(body), 0x1234, session, 1, 1, kind, 0) + body\n"
            "def show(step):\n"
            "    d = link.recv(9000)\n"
            "    print('%s: %02x link %d why %d %s' % (step, d[1], d[2], d[3], d[4:].hex()), flush=True)\n"
            "put(1, 0, b'kombi'); show('open')\n"
            "put(2, 0, message(0xb006, 0x0003, 1, body=b'\\x01')); show('answer')\n"
            "put(1, 0, b'kombi'); show('again')\n"
            "put(1, 1, b'cluster'); show('unknown')\n"
            "put(2, 0, message(0xb006, 0x0001, 2)); show('refused')\n"
            "put(2, 0, message(0xb006, 0x0003, 3)); show('closed')\n"
            "put(1, 2, b'kombi'); put(2, 2, message(0xb00e, 0x0003, 4, kind=1))\n"
            "print('last sent', flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE8\n")
        record += ("bridge=1.18\nbridge-uses=\nbridge-optional=someip\n"
                   "bridge-someip=kombi:b006:0002-0004,kombi:b00e:0003\n")
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "last sent" in self.app_log())
        self.wait_for(lambda: len(kombi.messages) == 2)
        log = self.app_log()
        self.assertIn("someip=14", log)
        self.assertIn("open: 81 link 0 why 0 \n", log)
        self.assertIn("answer: 82 link 0 why 0 b00600030000000912340001010180002a\n", log)
        self.assertIn("again: 81 link 0 why 3 \n", log)  # busy
        self.assertIn("unknown: 81 link 1 why 1 \n", log)  # not in its policy
        self.assertIn("refused: 83 link 0 why 5 \n", log)
        self.assertIn("closed: 83 link 0 why 4 \n", log)  # sent on a closed link
        # Only what the policy allows reached the KOMBI, the last one after the end.
        self.assertEqual(kombi.messages, [(0xB006, 0x0003, 1, 0x00, b"\x01"), (0xB00E, 0x0003, 4, 0x01, b"")])
        self.assertEqual(kombi.connections, 2)
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        self.assertIn("someip link 0: kombi b006.0001 type 00 refused", debug.read_text())
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_119_dsi_passes_only_what_the_policy_allows(self):
        """Bridge 1.19 `dsi`: the host opens a client of each service the
        policy names, at its version; requests and notifications it allows go
        out and the service's messages come back; others are refused before
        they leave; a request sent just before the application ended still
        goes out."""
        log = self.root / "fake-dsi-services.log"
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_TEST_DSI_SERVICES_LIBRARY": str(BUILD / "libfake_dsi_services.so"),
            "NBT_FAKE_DSI_SERVICES_LOG": str(log)}))
        self.script_app(
            "import socket, struct\n"
            "print('dsi=' + os.environ.get('NBT_DSI_FD', 'absent'), flush=True)\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=15)\n"
            "def put(kind, client, payload=b''):\n"
            "    link.send(bytes([1, kind, client, 0]) + payload)\n"
            "def show(step):\n"
            "    d = link.recv(9000)\n"
            "    print('%s: %02x client %d why %d %s' % (step, d[1], d[2], d[3], d[4:].hex()), flush=True)\n"
            "gap, voice = b'BSS_GAP.SGBluetoothGap', b'Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio'\n"
            "put(2, 2, struct.pack('>I', 3)); show('not open')\n"
            "put(1, 0, gap); show('open'); show('attached')\n"
            "put(2, 0, struct.pack('>I', 0x13) + b'\\x01\\x02'); show('answer')\n"
            "put(3, 0, struct.pack('>I', 0x80000001)); show('inform')\n"
            "put(2, 0, struct.pack('>I', 0x14)); show('refused')\n"
            "put(3, 0, struct.pack('>I', 0x80000002)); show('no notify')\n"
            "put(1, 1, gap); show('busy')\n"
            "put(1, 1, b'MOSTSubSystem.DSYSMOSTServer'); show('undeclared')\n"
            "put(1, 2, voice); show('voice'); show('voice attached')\n"
            "put(2, 0, struct.pack('>I', 0xdead)); show('detached'); show('attached again')\n"
            "link.send(bytes([1, 2, 0, 0])); show('malformed')\n"
            "put(4, 0); put(2, 0, struct.pack('>I', 0x13)); show('closed')\n"
            "put(2, 2, struct.pack('>I', 4) + b'bye')\n"
            "print('last sent', flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE9\n")
        record += ("bridge=1.19\nbridge-uses=\nbridge-optional=dsi\n"
                   "bridge-dsi=BSS_GAP.SGBluetoothGap:35.0:13+18+2e-2f+dead:80000000-80000001+80000007-8000000b,"
                   "Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio:1.0:3-4:-\n")
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "last sent" in self.app_log())
        self.wait_for(lambda: log.exists() and "DSCPSpeechHandsfreeAudio 4 627965" in log.read_text())
        out = self.app_log()
        self.assertIn("dsi=15", out)
        self.assertIn("not open: 85 client 2 why 7 00000003\n", out)
        self.assertIn("open: 81 client 0 why 0 \n", out)
        self.assertIn("attached: 82 client 0 why 0 \n", out)
        self.assertIn("answer: 84 client 0 why 0 0000010180000013000000010102\n", out)
        self.assertIn("inform: 84 client 0 why 0 000001028000000100000002" + b"inform".hex() + "\n", out)
        self.assertIn("refused: 85 client 0 why 5 00000014\n", out)
        self.assertIn("no notify: 85 client 0 why 6 80000002\n", out)
        self.assertIn("busy: 81 client 1 why 3 \n", out)
        self.assertIn("undeclared: 81 client 1 why 1 \n", out)
        self.assertIn("voice: 81 client 2 why 0 \n", out)
        self.assertIn("voice attached: 82 client 2 why 0 \n", out)
        self.assertIn("detached: 83 client 0 why 0 \n", out)
        self.assertIn("attached again: 82 client 0 why 0 \n", out)
        self.assertIn("malformed: 85 client 0 why 4 \n", out)
        self.assertIn("closed: 85 client 0 why 7 00000013\n", out)
        # Each service once at its policy's version; only what the policy allows reached it.
        calls = [line for line in log.read_text().splitlines()]
        self.assertEqual(calls, ["CLIENT BSS_GAP.SGBluetoothGap 35.0",
                                 "REQUEST BSS_GAP.SGBluetoothGap 13 0102",
                                 "NOTIFY BSS_GAP.SGBluetoothGap 80000001",
                                 "CLIENT Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio 1.0",
                                 "REQUEST BSS_GAP.SGBluetoothGap dead ",
                                 "REQUEST Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio 4 627965"])
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        self.assertIn("dsi: BSS_GAP.SGBluetoothGap request 0x14 refused", debug.read_text())

    def test_bridge_119_accessory_switches_a_phone_and_carries_its_data(self):
        """Bridge 1.19 `accessory`: after the application's identity, the host
        switches a phone to accessory mode (never a USB stick), tells the
        accessory, opens its bulk pair as a link: writes go out (a zero-length
        transfer after a multiple of the packet size), reads come back in
        order; a link or a device in use is refused; a reset brings the
        accessory back as a new device; a new session (a restarted process)
        closes the earlier one's links and tells the accessories again, as
        present at start; an unplug ends the link."""
        log = self.root / "fake-usbdi.log"
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_TEST_USBDI_LIBRARY": str(BUILD / "libfake_usbdi.so"),
            "NBT_FAKE_USBDI_LOG": str(log), "NBT_TEST_ACCESSORY_CLAIM": "1"}))
        self.script_app(
            "import socket, struct, threading, time\n"
            "print('accessory=' + os.environ.get('NBT_ACCESSORY_FD', 'absent'), flush=True)\n"
            "def beat():\n"
            "    while True:\n"
            "        os.write(3, b'R')\n"
            "        time.sleep(0.5)\n"
            "threading.Thread(target=beat, daemon=True).start()\n"
            "link = socket.socket(fileno=16)\n"
            "def put(kind, l=255, arg=0, value=0, body=b''):\n"
            "    link.sendall(struct.pack('>I', 8 + len(body)) + bytes([1, kind, l, arg]) + struct.pack('>I', value) + body)\n"
            "def take(n):\n"
            "    data = b''\n"
            "    while len(data) < n:\n"
            "        data += link.recv(n - len(data))\n"
            "    return data\n"
            "early = []\n"
            "def get(*kinds):\n"
            "    for d in early:\n"
            "        if not kinds or d[1] in kinds:\n"
            "            early.remove(d)\n"
            "            return d\n"
            "    while True:\n"
            "        d = take(struct.unpack('>I', take(4))[0])\n"
            "        if not kinds or d[1] in kinds:\n"
            "            return d\n"
            "        early.append(d)\n"
            "def show(step, *kinds):\n"
            "    d = get(*kinds)\n"
            "    print('%s: %02x link %d why %d value %08x %s' % (step, d[1], d[2], d[3], struct.unpack('>I', d[4:8])[0], d[8:].decode('latin-1')), flush=True)\n"
            "    return d\n"
            "put(2); show('before hello')\n"
            "ident = b'NBTFoundry|Android Auto|Android Auto|1.0|https://nbtfoundry.github.io|serial|'.replace(b'|', bytes(1))\n"
            "put(1, value=7, body=ident); show('ready')\n"
            "put(2); show('switched', 0x82)\n"
            "key = show('plugged', 0x89)[8:]\n"
            "put(3, 0, body=key); show('opened', 0x83)\n"
            "put(4, 0)\n"
            "put(5, 0, body=b'hello'); show('written', 0x85); show('data', 0x8b)\n"
            "put(5, 0, body=b'x' * 512); show('written 512', 0x85); d = get(0x8b); print('data 512: %d' % len(d[8:]), flush=True)\n"
            "put(3, 1, body=key); show('open again', 0x83)\n"
            "put(8, body=key); show('reset while open', 0x88)\n"
            "put(7, 0); show('closed', 0x87)\n"
            "put(8, body=key); show('reset', 0x88)\n"
            "show('gone', 0x8a); key = show('back', 0x89)[8:]\n"
            "put(3, 2, body=key); show('opened again', 0x83)\n"
            "put(1, value=8, body=ident); show('new session', 0x81); show('told again', 0x89)\n"
            "put(3, 1, body=key); show('link 2 closed', 0x83)\n"
            "put(4, 1); put(5, 1, body=b'unplug'); show('unplugged', 0x8c)\n"
            "print('done', flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        record += "bridge=1.19\nbridge-uses=\nbridge-optional=accessory\n"
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "done" in self.app_log(), seconds=15)
        out = self.app_log()
        self.assertIn("accessory=16", out)
        self.assertIn("before hello: 82 link 255 why 7 value 00000000 \n", out)
        self.assertIn("ready: 81 link 255 why 0 value 00000007 \x01\n", out)
        self.assertIn("switched: 82 link 255 why 0 value 00000001 \n", out)
        self.assertIn("plugged: 89 link 255 why 0 value 18d12d01 usb1.5.1\n", out)
        self.assertIn("opened: 83 link 0 why 0 value 00000000 \n", out)
        self.assertIn("written: 85 link 0 why 0 value 00000000 \n", out)
        self.assertIn("data: 8b link 0 why 0 value 00000000 echo:hello\n", out)
        self.assertIn("written 512: 85 link 0 why 0 value 00000000 \n", out)
        self.assertIn("data 512: 517\n", out)
        self.assertIn("open again: 83 link 1 why 4 value 00000000 \n", out)
        self.assertIn("reset while open: 88 link 255 why 4 value 00000000 usb1.5.1\n", out)
        self.assertIn("closed: 87 link 0 why 0 value 00000000 \n", out)
        self.assertIn("reset: 88 link 255 why 0 value 00000000 usb1.5.1\n", out)
        self.assertIn("gone: 8a link 255 why 0 value 00000000 usb1.5.1\n", out)
        self.assertIn("back: 89 link 255 why 0 value 18d12d01 usb1.5.2\n", out)
        self.assertIn("opened again: 83 link 2 why 0 value 00000000 \n", out)
        self.assertIn("new session: 81 link 255 why 0 value 00000008 \x01\n", out)
        self.assertIn("told again: 89 link 255 why 1 value 18d12d01 usb1.5.2\n", out)
        self.assertIn("link 2 closed: 83 link 1 why 0 value 00000000 \n", out)
        self.assertIn("unplugged: 8c link 1 why 3 value 00000000 unplugged\n", out)
        # The identity in AOA's order, the start, one zero-length transfer, the
        # reset; the stick never asked.
        self.assertEqual(log.read_text().splitlines(), [
            "STRING 0 NBTFoundry", "STRING 1 Android Auto", "STRING 2 Android Auto", "STRING 3 1.0",
            "STRING 4 https://nbtfoundry.github.io", "STRING 5 serial", "START", "ZLP", "RESET"])
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        self.assertIn("accessory: USB usb1.3.1 0781:5567 class 08 plugged in", debug.read_text())

    def test_usb_in_use_refuses_only_an_application_that_requires_it(self):
        """An application that merely can use `accessory` (Android Auto,
        wireless too) gets its channel but leaves USB to NBT Manager's phone
        link until its first HELLO; one that requires it takes USB at its start,
        and is refused while another owner holds it."""
        lease = f"/tmp/nbt-manager.aoa-owner.{os.geteuid()}"
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_TEST_USBDI_LIBRARY": str(BUILD / "libfake_usbdi.so"),
            "NBT_FAKE_USBDI_LOG": str(self.root / "fake-usbdi.log")}))
        self.script_app(
            "print('accessory=' + os.environ.get('NBT_ACCESSORY_FD', 'absent'), flush=True)\n"
            "os.write(3, b'R')\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        base = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        (self.root / "state/test/installed").write_text(
            base + "bridge=1.19\nbridge-uses=\nbridge-optional=accessory\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "accessory=" in self.app_log(), seconds=15)
        self.assertNotIn("accessory=absent", self.app_log())
        # Running without a HELLO: the lease is free for the phone link.
        free = os.open(lease, os.O_RDWR | os.O_CREAT, 0o600)
        try:
            fcntl.lockf(free, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 0)
            fcntl.lockf(free, fcntl.LOCK_UN, 1, 0)
        finally:
            os.close(free)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        owner = os.open(lease, os.O_RDWR | os.O_CREAT, 0o600)
        self.addCleanup(os.close, owner)
        fcntl.lockf(owner, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 0)
        (self.root / "state/test/installed").write_text(
            base + "bridge=1.19\nbridge-uses=accessory\nbridge-optional=\n")
        (self.root / "state/test/output.log").write_text("")
        self.wait_for(lambda: command("START test") == "OK")  # once the stop is over
        self.wait_for(lambda: "start refused" in debug.read_text(), seconds=15)
        self.assertIn("USB in use", debug.read_text())
        self.assertNotIn("accessory=", self.app_log())

    def test_bridge_121_wifi_spp_and_tap(self):
        """Bridge 1.21: `wifi` answers what a phone needs to join the hotspot
        (iap2.cfg first, iap2_Wifi.cfg's older passphrase second) and the Wi-Fi
        Direct group (as the worker last brought it up); `spp` lists the
        Bluetooth serial links and hands an open one over; `tap` copies the
        policy's UDP datagrams and TCP segments (whole frames), nothing
        else."""
        conn = self.root / "conn/var/opt/conn/carplay"
        conn.mkdir(parents=True)
        (conn / "iap2.cfg").write_text("[accessory]\nname=Car\n[WiFi]\nSSID=Car CarPlay\nPassphrase=newsecret1\n")
        (conn / "iap2_Wifi.cfg").write_text("[WiFi]\n; old\nSSID=Car CarPlay\nPassphrase=oldsecret2\n")
        live = self.root / "wfd-live"
        live.write_text("ssid=" + b"DIRECT-03-Car".hex() + "\npass=" + b"directpass".hex() + "\n")
        nodes = self.root / "dev"
        nodes.mkdir()
        (nodes / "btspp1").write_bytes(b"")
        (nodes / "btspp3").write_bytes(b"")
        ports = []
        for _ in range(2):
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.bind(("127.0.0.1", 0))
                ports.append(probe.getsockname()[1])
        port, tcp_port = ports
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_TEST_CONN_ROOT": str(self.root / "conn"), "NBT_TEST_WFD_LIVE": str(live),
            "NBT_TEST_WIFI_HOTSPOT_IF": "lo", "NBT_TEST_WIFI_DIRECT_IF": "nbtnone0",
            "NBT_TEST_SPP_DIR": str(nodes), "NBT_TEST_TAP_UDP": "1"}))
        self.script_app(
            "import socket, struct\n"
            "print('fds=%s,%s,%s' % tuple(os.environ.get(k, 'absent') for k in ('NBT_WIFI_FD', 'NBT_SPP_FD', 'NBT_TAP_FD')), flush=True)\n"
            "os.write(3, b'R')\n"
            "wifi = socket.socket(fileno=17)\n"
            "def text(d, at):\n"
            "    n = d[at]\n"
            "    return d[at + 1:at + 1 + n].decode(), at + 1 + n\n"
            "for network in (0, 1):\n"
            "    wifi.send(bytes([1, 1, network, 0]))\n"
            "    d = wifi.recv(512)\n"
            "    ssid, at = text(d, 4)\n"
            "    passes = []\n"
            "    count, at = d[at], at + 1\n"
            "    for _ in range(count):\n"
            "        p, at = text(d, at)\n"
            "        passes.append(p)\n"
            "    bssid, ip = d[at:at + 6].hex(), socket.inet_ntoa(d[at + 6:at + 10])\n"
            "    name, at = text(d, at + 10)\n"
            "    print('wifi %d: %02x up %d ssid %s passes %s bssid %s ip %s if %s' % (network, d[1], d[3], ssid, ','.join(passes), bssid, ip, name), flush=True)\n"
            "spp = socket.socket(fileno=18)\n"
            "spp.send(bytes([1, 1, 0, 0])); d = spp.recv(16); print('nodes: %02x %02x' % (d[1], d[3]), flush=True)\n"
            "spp.send(bytes([1, 2, 2, 0])); d = spp.recv(16); print('absent: %02x node %d why %d' % (d[1], d[2], d[3]), flush=True)\n"
            "spp.send(bytes([1, 2, 1, 0]))\n"
            "d, anc, _, _ = spp.recvmsg(16, socket.CMSG_LEN(4))\n"
            "fds = [struct.unpack('i', a[2][:4])[0] for a in anc if a[1] == socket.SCM_RIGHTS]\n"
            "print('opened: %02x node %d why %d fds %d' % (d[1], d[2], d[3], len(fds)), flush=True)\n"
            "os.write(fds[0], b'wpp'); os.close(fds[0])\n"
            "spp.send(b'\\x01'); d = spp.recv(16); print('malformed: %02x why %d' % (d[1], d[3]), flush=True)\n"
            "tap = socket.socket(fileno=19)\n"
            "for _ in range(2):\n"
            "    d = tap.recv(4096); print('tap state: %02x rule %d on %d' % (d[1], d[2], d[3]), flush=True)\n"
            "print('tap ready', flush=True)\n"
            "for _ in range(2):\n"
            "    d = tap.recv(4096)\n"
            "    if d[1] == 0x82:\n"
            "        print('tap: %02x rule %d from %s:%d %s' % (d[1], d[2], socket.inet_ntoa(d[4:8]), struct.unpack('>H', d[8:10])[0], d[10:].decode()), flush=True)\n"
            "    else:\n"
            "        print('tap frame: %02x rule %d %s' % (d[1], d[2], d[4:].hex()), flush=True)\n"
            "print('done', flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE10\n")
        record += (f"bridge=1.21\nbridge-uses=\nbridge-optional=wifi,spp,tap\n"
                   f"bridge-tap=udp:{port}@vlan73,tcp:{tcp_port}@vlan73\n")
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "tap ready" in self.app_log(), seconds=15)
        def tcp_frame(dport):
            payload = b"list"
            tcp = struct.pack(">HHIIBBHHH", 49200, dport, 7, 0, 5 << 4, 0x18, 1024, 0, 0) + payload
            ip = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(tcp), 0, 0x4000, 64, 6, 0,
                             bytes([160, 48, 199, 16]), bytes([160, 48, 199, 96]))
            return b"\x02" * 12 + b"\x81\x00\x00\x49\x08\x00" + ip + tcp
        frame = tcp_frame(tcp_port)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            sender.bind(("127.0.0.1", 0))
            sender.sendto(tcp_frame(tcp_port + 1), ("127.0.0.1", tcp_port))  # another port: not copied
            sender.sendto(b"\x02" * 20, ("127.0.0.1", tcp_port))               # no segment
            sender.sendto(frame, ("127.0.0.1", tcp_port))
            self.wait_for(lambda: "tap frame" in self.app_log(), seconds=15)
            sender.sendto(b"gesture", ("127.0.0.1", port))
            sender_port = sender.getsockname()[1]
        self.wait_for(lambda: "done" in self.app_log(), seconds=15)
        out = self.app_log()
        self.assertIn("fds=17,18,19", out)
        self.assertIn("wifi 0: 81 up 1 ssid Car CarPlay passes newsecret1,oldsecret2 bssid 021122334455 "
                      "ip 127.0.0.1 if lo\n", out)
        self.assertIn("wifi 1: 81 up 0 ssid DIRECT-03-Car passes directpass bssid 000000000000 "
                      "ip 0.0.0.0 if nbtnone0\n", out)
        self.assertIn("nodes: 81 0a\n", out)  # btspp1 and btspp3
        self.assertIn("absent: 82 node 2 why 1\n", out)
        self.assertIn("opened: 82 node 1 why 0 fds 1\n", out)
        self.assertEqual((nodes / "btspp1").read_bytes(), b"wpp")
        self.assertIn("malformed: 82 why 3\n", out)
        self.assertIn("tap state: 81 rule 0 on 1\n", out)
        self.assertIn("tap state: 81 rule 1 on 1\n", out)
        self.assertIn(f"tap frame: 83 rule 1 {frame.hex()}\n", out)
        self.assertEqual(out.count("tap frame"), 1)
        self.assertIn(f"tap: 82 rule 0 from 127.0.0.1:{sender_port} gesture\n", out)
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        self.assertIn("host test: SPP link 1 opened for the application", debug.read_text())
        self.assertNotIn("directpass", debug.read_text())
        self.assertNotIn("wireless:", debug.read_text())  # original NBT only
        self.assertNotIn("wireless:", out)

    def test_original_nbt_wifi_spp_dsi_and_net_backends(self):
        """The phone asks for the app's record by its registered name ("AA")."""
        self.original_nbt_backends("AA")

    def test_original_nbt_accepts_generic_spp_for_a_registered_record(self):
        """The phone asks for "SPP", as BMW's logs show (NBT-AAD's sppRequestHolds):
        accepted for the app's registered record, logged `via=` it, and
        ServiceConnect names the service as requested."""
        self.original_nbt_backends("SPP")

    def original_nbt_backends(self, service):
        """Original NBT (qnx6.5-x86): `net` opens uap0 and skips wfd0; `wifi`
        reads uaputl for hotspot and reports Direct down (ignoring Evo files);
        `dsi` adapts BSS_GAP.SGBluetoothGap 35.0 to 23.1, zero-pads unpadded
        trailing strings, accepts app-registered SPP requests via
        ServiceConnect("BtCtrl", "btsppN", ...) so `spp` finds btspp0, and
        keeps ServiceConnect responses and private secrets out of app/log."""
        conn = self.root / "conn/var/opt/conn/carplay"
        conn.mkdir(parents=True)
        (conn / "iap2.cfg").write_text("[WiFi]\nSSID=StaleEvo\nPassphrase=staleevopass\n")
        live = self.root / "wfd-live"
        live.write_text("ssid=" + b"DIRECT-EVO".hex() + "\npass=" + b"stalewfdpass".hex() + "\n")
        nodes = self.root / "dev"
        nodes.mkdir()
        fwlog = self.root / "firewall.log"
        dsi_log = self.root / "fake-dsi-nbt.log"
        tool = self.root / "uaputl"
        tool.write_text(
            "#!/bin/sh\n"
            "[ \"$1\" = sys_cfg_ssid ] && printf 'SSID = BMW NBT AP\\n' && exit 0\n"
            "[ \"$1\" = sys_cfg_wpa_passphrase ] && printf 'WPA passphrase = nbttestpass\\n' && exit 0\n"
            "[ \"$1\" = sys_cfg_channel ] && printf 'Mode    = Manual\\nChannel = 3\\n' && exit 0\n"
            "[ \"$1\" = sys_cfg_bss_status ] && printf 'BSS status = started\\n' && exit 0\n"
            "[ \"$1\" = sys_cfg_protocol ] && printf 'PROTOCOL = WPA2 \\n' && exit 0\n"
            "[ \"$1\" = sys_cfg_cipher ] && printf 'PairwiseCipher = AES CCMP\\nGroupCipher = AES CCMP\\n' && exit 0\n"
            "exit 2\n")
        tool.chmod(0o700)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_TEST_PLATFORM": "qnx6.5-x86",
            "NBT_TEST_AP_TOOL": str(tool),
            "NBT_TEST_CONN_ROOT": str(self.root / "conn"),
            "NBT_TEST_WFD_LIVE": str(live),
            "NBT_TEST_WIFI_HOTSPOT_IF": "lo",
            "NBT_TEST_WIFI_DIRECT_IF": "nbtnone0",
            "NBT_TEST_SPP_DIR": str(nodes),
            "NBT_TEST_DSI_SERVICES_LIBRARY": str(BUILD / "libfake_dsi_services.so"),
            "NBT_FAKE_DSI_SERVICES_LOG": str(dsi_log),
            "NBT_FAKE_DSI_GAP_TRIGGER": "1",
            "NBT_FAKE_DSI_GAP_SERVICE": service,
            "NBT_TEST_FIREWALL_LOG": str(fwlog)}))
        self.script_app(
            "import socket, struct, time\n"
            "os.write(3, b'R')\n"
            "wifi = socket.socket(fileno=17)\n"
            "def text(d, at):\n"
            "    n = d[at]\n"
            "    return d[at + 1:at + 1 + n].decode(), at + 1 + n\n"
            "for network in (0, 1):\n"
            "    wifi.send(bytes([1, 1, network, 0]))\n"
            "    d = wifi.recv(512)\n"
            "    ssid, at = text(d, 4)\n"
            "    count, at = d[at], at + 1\n"
            "    passes = []\n"
            "    for _ in range(count):\n"
            "        p, at = text(d, at)\n"
            "        passes.append(p)\n"
            "    bssid, ip = d[at:at + 6].hex(), socket.inet_ntoa(d[at + 6:at + 10])\n"
            "    name, _ = text(d, at + 10)\n"
            "    print('wifi %d: %02x up %d ssid %s passes %s ip %s if %s' % (network, d[1], d[3], ssid, ','.join(passes), ip, name), flush=True)\n"
            "def dsi_str(s):\n"
            "    b = s.encode() + b'\\x00'\n"
            "    pad = (4 - (len(b) & 3)) & 3\n"
            "    return struct.pack('<I', len(b)) + b + b'\\x00' * pad\n"
            "dsi = socket.socket(fileno=15)\n"
            "def put(kind, client, payload=b''):\n"
            "    dsi.send(bytes([1, kind, client, 0]) + payload)\n"
            "def take():\n"
            "    d = dsi.recv(9000)\n"
            "    return d[1], d[2], d[3], d[4:]\n"
            "def data_msg(body):\n"
            "    t, ident, seq = struct.unpack('>III', body[:12])\n"
            "    return t, ident, seq, body[12:]\n"
            "put(1, 0, b'BSS_GAP.SGBluetoothGap')\n"
            "print('open:', take()[:3], flush=True)\n"
            "print('attached:', take()[:3], flush=True)\n"
            "put(2, 0, struct.pack('>I', 0x13) + b'\\x01\\x02')\n"
            "k, c, a, b = take(); t, ident, _, pl = data_msg(b)\n"
            "print('devlist: %02x %08x %s' % (k, ident, pl.hex()), flush=True)\n"
            "put(2, 0, struct.pack('>I', 0x18) + dsi_str('AA:BB:CC:DD:EE:FF'))\n"
            "k, c, a, b = take(); t, ident, _, pl = data_msg(b)\n"
            "print('svclist: %02x %08x %d' % (k, ident, len(pl) % 4), flush=True)\n"
            "put(2, 0, struct.pack('>I', 0x14))\n"
            "k, c, a, b = take()\n"
            "print('refused: %02x why %d id %s' % (k, a, b.hex()), flush=True)\n"
            "put(3, 0, struct.pack('>I', 0x80000009))\n"
            "reg = dsi_str('AA') + dsi_str('4DE17A00-52CB-11E6-BDF4-0800200C9A66') + dsi_str('4DE17A00-52CB-11E6-BDF4-0800200C9A66') + struct.pack('<I', 0)\n"
            "put(2, 0, struct.pack('>I', 0x2e) + reg)\n"
            "k, c, a, b = take(); t, ident, _, pl = data_msg(b)\n"
            "print('reg: %02x %08x %s' % (k, ident, pl.hex()), flush=True)\n"
            "for idx in range(2):\n"
            "    k, c, a, b = take(); t, ident, _, pl = data_msg(b)\n"
            "    print('req %d: %02x %08x mod4 %d' % (idx, k, ident, len(pl) % 4), flush=True)\n"
            "spp = socket.socket(fileno=18)\n"
            "present = 0\n"
            "for _ in range(100):\n"
            "    spp.send(bytes([1, 1, 0, 0]))\n"
            "    d = spp.recv(16)\n"
            "    present = d[3]\n"
            "    if present:\n"
            "        break\n"
            "    time.sleep(0.02)\n"
            "print('nodes: %02x' % present, flush=True)\n"
            "spp.send(bytes([1, 2, 0, 0]))\n"
            "d, anc, _, _ = spp.recvmsg(16, socket.CMSG_LEN(4))\n"
            "fds = [struct.unpack('i', x[2][:4])[0] for x in anc if x[1] == socket.SCM_RIGHTS]\n"
            "print('opened: %02x node %d why %d fds %d' % (d[1], d[2], d[3], len(fds)), flush=True)\n"
            "for f in fds: os.close(f)\n"
            f"os.remove({str(nodes / 'btspp0')!r})\n"
            "spp.send(bytes([1, 1, 0, 0]))\n"
            "print('gone: %02x' % spp.recv(16)[3], flush=True)\n"
            "put(2, 0, struct.pack('>I', 0x2f) + dsi_str('AA'))\n"
            "k, c, a, b = take(); t, ident, _, pl = data_msg(b)\n"
            "print('dereg: %02x %08x %s' % (k, ident, pl.hex()), flush=True)\n"
            "print('done', flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE9\n")
        record += ("bridge=1.21\nbridge-uses=\nbridge-optional=dsi,net,spp,wifi\n"
                   "bridge-net=tcp:5277@uap0+wfd0\n"
                   "bridge-dsi=BSS_GAP.SGBluetoothGap:35.0:13+18+2e-2f:80000000-80000001+80000007-8000000b\n")
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "done" in self.app_log(), seconds=15)
        out = self.app_log()
        self.assertIn("wifi 0: 81 up 1 ssid BMW NBT AP passes nbttestpass ip 127.0.0.1 if lo\n", out)
        self.assertIn("wifi 1: 81 up 0 ssid  passes  ip 0.0.0.0 if nbtnone0\n", out)
        self.assertIn("devlist: 84 80000028 01020000\n", out)
        self.assertIn("svclist: 84 8000002d 0\n", out)
        self.assertIn("refused: 85 why 5 id 00000014\n", out)
        self.assertIn("reg: 84 80000043 00000000\n", out)
        self.assertIn("req 0: 84 80000009 mod4 0\n", out)
        self.assertIn("req 1: 84 80000009 mod4 0\n", out)
        self.assertIn("nodes: 01\n", out)
        self.assertIn("opened: 82 node 0 why 0 fds 1\n", out)
        self.assertIn("dereg: 84 80000044 00000000\n", out)
        fw_lines = fwlog.read_text().splitlines()
        self.assertIn("app open test uap0 5277", fw_lines)
        self.assertFalse(any("wfd0" in line for line in fw_lines))
        calls = dsi_log.read_text().splitlines()
        self.assertEqual(calls[0], "CLIENT BSS_GAP.SGBluetoothGap 23.1")
        self.assertIn("REQUEST BSS_GAP.SGBluetoothGap 11 0102", calls)
        self.assertTrue(any(l.startswith("REQUEST BSS_GAP.SGBluetoothGap 16 ") for l in calls))
        self.assertTrue(any(l.startswith("REQUEST BSS_GAP.SGBluetoothGap 2c ") for l in calls))
        self.assertIn("NOTIFY BSS_GAP.SGBluetoothGap 80000009", calls)
        connects = [l for l in calls if l.startswith("REQUEST BSS_GAP.SGBluetoothGap 18 ")]
        self.assertEqual(len(connects), 1)
        connect_hex = bytes.fromhex(connects[0].split()[3])
        self.assertIn(b"BtCtrl\x00", connect_hex)
        self.assertIn(b"btspp0\x00", connect_hex)
        self.assertIn(b"AA:BB:CC:DD:EE:FF\x00", connect_hex)
        self.assertIn(service.encode() + b"\x00", connect_hex)
        self.assertNotIn(b"HFPGW\x00", connect_hex)
        self.assertTrue(any(l.startswith("REQUEST BSS_GAP.SGBluetoothGap 2d ") for l in calls))
        self.wait_for(lambda: "host test: ended" in debug.read_text())
        debug_text = debug.read_text()
        self.assertIn(f"ServiceConnect '{service}' error 0", debug_text)
        self.assertNotIn("nbttestpass", debug_text)
        self.assertNotIn("AA:BB:CC:DD:EE:FF", debug_text)
        self.assertIn("gone: 00\n", self.app_log())
        # Wireless evidence (docs/original-nbt.md, Wireless log), in this order.
        request = ("bt request svc=AA ours=yes" if service == "AA"
                   else f"bt request svc={service} ours=yes via=AA")
        wireless = [l.split("wireless: ", 1)[1] for l in debug_text.splitlines() if "wireless: " in l]
        steps = [re.sub(r"^\+\d+ ", "", w) for w in wireless]
        self.assertTrue(all(re.match(r"^\+\d+ ", w) for w in wireless), wireless)
        expected = ["pf uap0:5277 added rule=0/1 filter=on",
                    "pf wfd0:5277 skipped (no Wi-Fi Direct)",
                    "bt gap start 23.1 (app 35.0) ok",
                    "bt gap attached 23.1",
                    "bt spp register name=AA type=0",
                    "bt spp register err=0 NONE in=",
                    "bt request svc=HFPGW ours=no",
                    request,
                    f"bt connect svc={service} node=btspp0 sent=ok",
                    "spp nodes=0x01",
                    "spp open btspp0 ok file ready=inout",
                    "spp nodes=0x00",
                    "bt spp deregister name=AA",
                    "bt spp deregister err=0 NONE in=",
                    "bt gap closed"]
        # Two threads write these two: the device may be seen before its request is logged as sent.
        sent = expected.index("spp nodes=0x01")
        seen = [next((i for i, w in enumerate(steps) if w.startswith(want)), -1)
                for want in expected[sent - 1:sent + 1]]
        if seen[1] < seen[0]:
            expected[sent - 1:sent + 1] = reversed(expected[sent - 1:sent + 1])
        at = 0
        for want in expected:
            found = [i for i in range(at, len(steps)) if steps[i].startswith(want)]
            self.assertTrue(found, f"{want!r} after step {at} in {steps}")
            at = found[0] + 1
        # The fake answers ServiceConnect late: after the link opened (or was removed).
        connected = [i for i, w in enumerate(steps) if w.startswith(f"bt connect svc={service} err=0 NONE in=")]
        self.assertEqual(len(connected), 1, steps)
        self.assertRegex(steps[connected[0] + 1], r"^bt node btspp0 (file|absent)$")
        self.assertIn("wifi lo up creds=ok read=", "\n".join(steps))
        self.assertTrue(any(re.match(r"wifi lo ch=3 band=2\.4GHz mode=Manual bss=started sec=WPA2 "
                                     r"cipher=AES-CCMP read=\d+ms$", w) for w in steps), steps)
        for secret in ("nbttestpass", "BMW NBT AP", "AA:BB:CC:DD:EE:FF", "Phone"):
            self.assertFalse(any(secret in w for w in wireless), secret)
        # The same lines in the application's own log, as host notes.
        self.wait_for(lambda: "wireless: " in self.app_log() and "bt node btspp0" in self.app_log())
        notes = [l for l in self.app_log().splitlines() if "wireless: " in l]
        self.assertTrue(all(l.startswith("--- ") for l in notes), notes)
        self.assertTrue(any("pf uap0:5277 added" in l for l in notes), notes)
        self.assertTrue(any(request in l for l in notes), notes)

    def test_diag_finds_the_gateway_among_the_links_neighbours(self):
        """The usual gateway address does not answer on this car: the host
        tries who the head unit talks to on that link, takes the one that
        answers a tester present as the gateway, and uses it from then on."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{gateway.port}",  # nobody there
            "NBT_TEST_DIAG_LINK": "127.0.0.5,127.0.0.8,127.0.0.1"}))  # itself, nobody, the gateway
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 1)\n"
            "ask(0x12, bytes.fromhex('010c'), 2)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += "bridge=1.8\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:read\n"
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", log)
        self.assertIn("reply 2 status 0 via 1 410c1af8", log)
        # One tester present to the gateway's own address, then the requests.
        self.assertEqual([(dst, uds.hex()) for _, dst, uds in gateway.requests],
                         [(0x10, "3e00"), (0x12, "22f40c"), (0x12, "010c")])
        text = debug.read_text()
        self.assertIn(f"diag: gateway 127.0.0.9:{gateway.port} did not answer (errno ", text)
        self.assertIn("dwc0 is 127.0.0.5/255.255.0.0 up, neighbours 127.0.0.8 127.0.0.1", text)
        self.assertIn("diag: gateway found at 127.0.0.1", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_mhd_monitor_only_to_its_units(self):
        """Bridge 1.24 `mhd-monitor`: exactly 2C 88 01 reaches the units that
        declare it; read does not cover it, nor it anything else."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        monitor = "6c88" + "00" * 15 + "55" + "00" * 20  # 38 bytes, ethanol 85 % in byte 17
        gateway.ANSWERS = dict(FakeHsfzGateway.ANSWERS, **{"2c8801": monitor})
        self.enterContext(mock.patch.dict(os.environ, {"NBT_DIAG_GATEWAY": f"127.0.0.1:{gateway.port}"}))
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "ask(0x12, bytes.fromhex('2c8801'), 1)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 2)\n"
            "ask(0x12, bytes.fromhex('2c8802'), 3)\n"
            "ask(0x12, bytes.fromhex('2c880100'), 4)\n"
            "ask(0x13, bytes.fromhex('2c8801'), 5)\n"
            "ask(0x40, bytes.fromhex('2c8801'), 6)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += "bridge=1.24\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:mhd-monitor,40:read\n"
        (self.root / "state/test/installed").write_text(record)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 6 status" in self.app_log())
        log = self.app_log()
        self.assertEqual(len(bytes.fromhex(monitor)), 38)
        self.assertIn(f"reply 1 status 0 via 1 {monitor}\n", log)
        for ident in range(2, 7):
            self.assertIn(f"reply {ident} status 2 via 0 \n", log)
        self.assertEqual([(dst, uds.hex()) for _, dst, uds in gateway.requests if dst != 0x10],
                         [(0x12, "2c8801")])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_mhd_control_map_and_cooling_only_standing_still(self):
        """Bridge 1.27 `mhd-control`: MHD+'s exhaust flap at any speed; its map and
        Max Cooling only while the car stands still, though the rule has `drive`."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        gateway.ANSWERS = dict(FakeHsfzGateway.ANSWERS, **{
            "2f0201": "6f0201", "2f0101": "6f0101", "2f0301": "6f0301"})
        self.enterContext(mock.patch.dict(os.environ, {"NBT_DIAG_GATEWAY": f"127.0.0.1:{gateway.port}"}))
        go = self.root / "go"
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "asks = [(0x12, '2f0201'), (0x12, '2f0101'), (0x12, '2f0301'), (0x12, '2f0104'),\n"
            "        (0x12, '2f0400'), (0x29, '2f0201')]\n"
            "for ident, (ecu, uds) in enumerate(asks, 1):\n"
            "    ask(ecu, bytes.fromhex(uds), ident)\n"
            f"while not os.path.exists({str(go)!r}):\n"
            "    time.sleep(0.05)\n"
            "    os.write(3, b'R')\n"
            "ask(0x12, bytes.fromhex('2f0101'), 7)\n"
            "ask(0x12, bytes.fromhex('2f0301'), 8)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += ("bridge=1.27\nbridge-uses=\nbridge-optional=diag\n"
                   "bridge-diag=12:control+mhd-control+drive,29:control+drive\n")
        (self.root / "state/test/installed").write_text(record)
        speed = self.root / "nbt-bridge1-cds-driving.speedActual"
        speed.write_text('7 {"speedActual":12}\n')
        plugin = FakeSpeed(speed, sequence=7)
        self.addCleanup(plugin.close)
        plugin.set('{"speedActual":12}')
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 6 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 1 status 0 via 1 6f0201\n", log)  # moving: the flap alone
        for ident, status in ((2, 4), (3, 4), (4, 2), (5, 2), (6, 2)):
            self.assertIn(f"reply {ident} status {status} via 0 \n", log)
        plugin.set(FakeSpeed.ZERO)
        time.sleep(self.SEEN)
        go.touch()
        self.wait_for(lambda: "reply 8 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 7 status 0 via 1 6f0101\n", log)
        self.assertIn("reply 8 status 0 via 1 6f0301\n", log)
        self.assertEqual([(dst, uds.hex()) for _, dst, uds in gateway.requests if dst != 0x10],
                         [(0x12, "2f0201"), (0x12, "2f0101"), (0x12, "2f0301")])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def diag_reader_app(self):
        """An application with diag (DME read) that asks the DME twice."""
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 1)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 2)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += "bridge=1.8\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:read\n"
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        return debug

    def test_diag_finds_the_gateway_on_the_in_car_ethernet(self):
        """Nothing in the OBD port: the gateway is on the in-car Ethernet, at
        host 0x10 of the link's network, and refuses the usual tester address.
        The host finds it there with another tester address, remembers it, and
        the next start goes to it at once."""
        gateway = FakeHsfzGateway(host="127.0.0.16", refuse_testers={0xF4})
        self.addCleanup(gateway.close)
        # The manager's durable writes sync its directories off QNX: give it
        # the one a root made by setup has.
        (self.root / "apps/manager/bin").mkdir(parents=True)
        for part in ("apps/manager", "apps/manager/bin"):
            (self.root / part).chmod(0o700)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{gateway.port}",  # nobody there
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan73=127.0.0.6,127.0.0.7"}))  # itself, nobody
        debug = self.diag_reader_app()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", log)
        self.assertIn("reply 2 status 0 via 1 62f40c1af8", log)
        self.assertEqual(gateway.refused, [0xF4])
        self.assertEqual([(src, dst, uds.hex()) for src, dst, uds in gateway.requests],
                         [(0xF5, 0x10, "3e00"), (0xF5, 0x12, "22f40c"), (0xF5, 0x12, "22f40c")])
        text = debug.read_text()
        self.assertIn("diag: vlan73 is 127.0.0.6/255.255.0.0 up, neighbours 127.0.0.7", text)
        self.assertIn("tester present to 0x10 from tester 0xF4: refused (refusal 0x0040)", text)
        self.assertIn("diag: gateway found at 127.0.0.16 (in-car address on vlan73, tester 0xF5)", text)
        remembered = self.root / "state/manager/diag-gateway"
        self.assertEqual(remembered.read_text(), f"127.0.0.16:{gateway.port} F5\n")
        self.assertNotIn("cannot remember", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")
        # Next start: the gateway found before, without a search.
        self.enterContext(mock.patch.dict(os.environ, {"NBT_DIAG_GATEWAY": ""}))
        before = len(gateway.requests)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: self.app_log().count("started v1") == 2 and
                      "reply 2 status" in self.app_log().split("started v1")[-1])
        self.assertIn("reply 2 status 0 via 1 62f40c1af8", self.app_log().split("started v1")[-1])
        text = debug.read_text()
        self.assertIn(f"diagnostics through gateway 127.0.0.16:{gateway.port}, tester 0xF5 (found earlier)", text)
        self.assertEqual(text.count("did not answer"), 1)
        self.assertEqual(gateway.requests[before:before + 2], [(0xF5, 0x12, bytes.fromhex("22f40c"))] * 2)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_finds_the_gateway_that_answers_vehicle_identification(self):
        """A car whose gateway is neither at the usual address nor at host
        0x10: HSFZ vehicle identification on each link finds it."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        ident = FakeHsfzIdent()
        self.addCleanup(ident.close)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{gateway.port}",  # nobody there
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan80=127.0.0.6",
            "NBT_TEST_DIAG_IDENT_PORT": str(ident.port)}))
        debug = self.diag_reader_app()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", self.app_log())
        self.assertEqual(ident.asked, [(b"\0\0\0\0\0\x11", "127.0.0.6")])
        text = debug.read_text()
        self.assertIn("diag: 127.0.0.1 answers HSFZ vehicle identification on vlan80 (diagnostic address 0x10)", text)
        self.assertIn("diag: gateway found at 127.0.0.1 (identified on vlan80, tester 0xF4)", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_finds_a_doip_gateway_on_the_in_car_ethernet(self):
        """The gateway at host 0x10 of the in-car network speaks DoIP, not
        HSFZ, and activates routing only for another tester address: the host
        finds it, reads the DME through it and remembers it as DoIP."""
        gateway = FakeDoipGateway(host="127.0.0.16", accept_testers={0x00F2})
        self.addCleanup(gateway.close)
        (self.root / "apps/manager/bin").mkdir(parents=True)
        for part in ("apps/manager", "apps/manager/bin"):
            (self.root / part).chmod(0o700)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": "127.0.0.9:1",  # nobody there
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan73=127.0.0.6",
            "NBT_TEST_DIAG_DOIP_PORT": str(gateway.port)}))
        debug = self.diag_reader_app()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", self.app_log())
        self.assertIn("reply 2 status 0 via 1 62f40c1af8", self.app_log())
        self.assertEqual(gateway.activations[:2], [0x00F4, 0x00F2])
        self.assertEqual([(src, dst, uds.hex()) for src, dst, uds in gateway.requests],
                         [(0x00F2, 0x10, "3e00"), (0x00F2, 0x12, "22f40c"), (0x00F2, 0x12, "22f40c")])
        text = debug.read_text()
        self.assertIn("refuses DoIP tester 0x00F4 (routing activation 0x00)", text)
        self.assertIn("diag: gateway found at 127.0.0.16 (in-car address on vlan73, DoIP tester 0x00F2)", text)
        self.assertEqual((self.root / "state/manager/diag-gateway").read_text(),
                         f"127.0.0.16:{gateway.port} 00F2 doip\n")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_finds_the_gateway_that_answers_doip_identification(self):
        """DoIP vehicle identification on the in-car links names the gateway."""
        gateway = FakeDoipGateway(ident=True)
        self.addCleanup(gateway.close)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": "127.0.0.9:1",  # nobody there
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan80=127.0.0.6",
            "NBT_TEST_DIAG_DOIP_PORT": str(gateway.port)}))
        debug = self.diag_reader_app()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", self.app_log())
        self.assertEqual(gateway.asked[0], (b"\x02\xfd\x00\x01\x00\x00\x00\x00", "127.0.0.6"))
        text = debug.read_text()
        self.assertIn("diag: 127.0.0.1 answers DoIP vehicle identification on vlan80 (diagnostic address 0x10)", text)
        self.assertIn("diag: gateway found at 127.0.0.1 (identified by DoIP on vlan80, DoIP tester 0x00F4)", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_takes_a_host_that_forwards_to_the_engine_computer(self):
        """A host on the in-car network takes HSFZ but does not answer for the
        gateway (0x10): it answers for the engine computer, so it is used."""
        gateway = FakeHsfzGateway(silent_targets={0x10})
        self.addCleanup(gateway.close)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{gateway.port}",  # nobody there
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan73=127.0.0.6,127.0.0.1"}))
        debug = self.diag_reader_app()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 2 status" in self.app_log())
        self.assertIn("reply 1 status 0 via 1 62f40c1af8", self.app_log())
        self.assertEqual([(dst, uds.hex()) for _, dst, uds in gateway.requests][:3],
                         [(0x10, "3e00"), (0x12, "3e00"), (0x12, "22f40c")])
        text = debug.read_text()
        self.assertIn("tester present to 0x10 from tester 0xF4: no answer", text)
        self.assertIn("tester present to 0x12 from tester 0xF4: answered", text)
        self.assertIn("diag: gateway found at 127.0.0.1 (neighbour on vlan73, tester 0xF4)", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_through_the_most_tunnel_without_a_gateway(self):
        """No gateway answers: the host registers for the head unit's MOST
        diagnosis tunnel and sends the requests through it (docs/diag-bridge.md);
        requests longer than the 16 bytes known to be carried are attempted up
        to 64 bytes, a unit the tunnel refuses gets no route, and a request
        longer than 64 bytes is refused locally with no route."""
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": "127.0.0.9:1",  # nobody there
            "NBT_TEST_DIAG_LINK": "127.0.0.5"}))  # the head unit alone

        def frame(ecu, uds):
            return (bytes([0x63, 0xF0, 0x31, 0x01, 0x0F, 0x0B, ecu]) + struct.pack(">H", len(uds))
                    + uds).hex()

        def report(data):
            return self.most_message(0x050, data, fblock=0x06, inst=0xF0)

        def answer(ecu, uds):
            return report(bytes([0xF0, 0x63, 0x71, 0x01, 0x0F, 0x0B, ecu])
                          + struct.pack(">H", len(uds)) + uds)

        read, codes, obd = bytes.fromhex("22f40c"), bytes.fromhex("1902ff"), bytes.fromhex("010c")
        speed = bytes.fromhex("22f40d")
        long_read = bytes.fromhex("22" + "f40c" * 8)  # 17 bytes: attempted, not refused locally
        longest = bytes.fromhex("1902" + "ff" * 62)  # 64 bytes: the longest attempted
        self.most_environment([
            "ID c0000001 " + struct.pack("<IHH", 1, 0x0102, 0x06F0).hex(),
            f"ON {frame(0x12, read)} {answer(0x12, bytes.fromhex('62f40c1af8'))}",
            f"ON1 {frame(0x12, codes)} {report(bytes.fromhex('f0637f3178'))}",  # still working
            f"ON1 {frame(0x12, codes)} {answer(0x12, bytes.fromhex('5902ff'))}",
            f"ON {frame(0x19, read)} {report(bytes.fromhex('f0637f3131'))}",  # no route there
            f"ON {frame(0x12, long_read)} {answer(0x12, bytes.fromhex('62f40c1af8'))}",
            f"ON {frame(0x12, obd)} {answer(0x12, bytes.fromhex('410c1af8'))}",
            # Busy (31 21), still waiting for an earlier unit: asked again.
            f"ON1 {frame(0x12, speed)} {report(bytes.fromhex('f0637f3121'))}",
            f"ON {frame(0x12, speed)} {answer(0x12, bytes.fromhex('62f40d32'))}",
            f"ON {frame(0x12, longest)} {answer(0x12, bytes.fromhex('5902ff'))}",
        ])
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "time.sleep(0.5)\n"
            "def ask(ecu, uds, ident):\n"
            "    os.write(3, b'R')\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d via %d %s' % (ident, reply[4], reply[5], reply[6:].hex()), flush=True)\n"
            "ask(0x12, bytes.fromhex('22f40c'), 1)\n"
            "ask(0x12, bytes.fromhex('1902ff'), 2)\n"
            "ask(0x19, bytes.fromhex('22f40c'), 3)\n"
            "ask(0x12, bytes.fromhex('22' + 'f40c' * 8), 4)\n"  # 17 bytes
            "ask(0x18, bytes.fromhex('22f40c'), 5)\n"  # nobody answers
            "ask(0x12, bytes.fromhex('010c'), 6)\n"
            "ask(0x12, bytes.fromhex('22f40d'), 7)\n"
            "ask(0x12, bytes.fromhex('1902' + 'ff' * 62), 8)\n"  # 64 bytes
            "ask(0x12, bytes.fromhex('1902' + 'ff' * 63), 9)\n"  # 65 bytes: refused locally
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.8\nbridge-uses=\nbridge-optional=diag\n"
            "bridge-diag=12:read+codes,18:read,19:read\n")
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 9 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 1 status 0 via 2 62f40c1af8", log)
        self.assertIn("reply 2 status 0 via 2 5902ff", log)
        self.assertIn("reply 3 status 3 via 2 \n", log)
        self.assertIn("reply 4 status 0 via 2 62f40c1af8", log)
        self.assertIn("reply 5 status 1 via 2 \n", log)
        self.assertIn("reply 6 status 0 via 2 410c1af8", log)
        self.assertIn("reply 7 status 0 via 2 62f40d32", log)
        self.assertIn("reply 8 status 0 via 2 5902ff", log)
        self.assertIn("reply 9 status 3 via 2 \n", log)
        dsi = self.dsi_log()
        # Registered for the tunnel (key 06F0), then each request to its node 0102.
        self.assertIn("REQUEST 1 0700000001000000f0060000", dsi)  # padded to 4 bytes
        sent = [line.split()[2] for line in dsi if line.startswith("REQUEST 2 ")]
        # The 65-byte request is absent: refused locally, never sent.
        self.assertEqual([s[72:] for s in sent],
                         [frame(0x12, read), frame(0x12, codes), frame(0x19, read),
                          frame(0x12, long_read), frame(0x18, read), frame(0x12, obd),
                          frame(0x12, speed), frame(0x12, speed), frame(0x12, longest)])
        self.assertTrue(all(s[32:48] == "0201" "3412" "06f0" "5000" for s in sent))
        text = debug.read_text()
        self.assertIn("diag: no gateway; through the head unit's MOST tunnel", text)
        self.assertIn("diag: the MOST tunnel refuses 22 to 19 (31 31)", text)
        self.assertIn("diag: 19 to 12 not sent through the MOST tunnel (65 bytes, at most 64;",
                      text)
        self.assertIn("diag: the MOST tunnel was busy; 22 to 12 asked 2 times, then answered", text)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_19_diag_control_waits_for_parked_unless_drive(self):
        """`control` (bridge 1.9): writes, input/output control and routines reach
        the ECU only standing still, unless the rule also has `drive`; security
        access stays refused (docs/diag-bridge.md)."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        self.enterContext(mock.patch.dict(os.environ,
                                          {"NBT_DIAG_GATEWAY": f"127.0.0.1:{gateway.port}"}))
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "def ask(ecu, uds, ident):\n"
            "    link.send(bytes([1, ecu]) + struct.pack('<HH', ident, 0) + uds)\n"
            "    reply = link.recv(8192)\n"
            "    print('reply %d status %d' % (ident, reply[4]), flush=True)\n"
            "ask(0x12, bytes.fromhex('2f60500301'), 1)\n"
            "ask(0x29, bytes.fromhex('2f60500301'), 2)\n"
            "ask(0x29, bytes.fromhex('31010f0b'), 3)\n"
            "ask(0x12, bytes.fromhex('2701'), 4)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.9\nbridge-uses=\nbridge-optional=diag\n"
            "bridge-diag=12:control+drive,29:read+control\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply 4 status" in self.app_log())
        log = self.app_log()
        self.assertIn("reply 1 status 0", log)  # while moving: `drive`
        self.assertIn("reply 2 status 4", log)  # not known to stand still
        self.assertIn("reply 3 status 4", log)
        self.assertIn("reply 4 status 2", log)  # security access: never
        self.assertEqual([(dst, uds.hex()) for _, dst, uds in gateway.requests],
                         [(0x12, "2f60500301")])
        self.assertEqual(command("STOP test"), "OK")
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_uses_the_gateway_other_tools_are_set_to(self):
        """/var/opt/hmi/data/ID5/gateway-ip.txt, which other diagnostic tools on
        the head unit read, names the gateway when it is set (docs/diag-bridge.md)."""
        gateway = FakeHsfzGateway()
        self.addCleanup(gateway.close)
        shared = Path(self.tmp.name) / "gateway-ip.txt"
        shared.write_text(f" 127.0.0.1:{gateway.port}\n")
        self.enterContext(mock.patch.dict(os.environ, {"NBT_DIAG_GATEWAY": "",
                                                       "NBT_DIAG_GATEWAY_FILE": str(shared)}))
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "link.send(bytes([1, 0x12]) + struct.pack('<HH', 1, 0) + bytes.fromhex('22f40c'))\n"
            "reply = link.recv(8192)\n"
            "print('reply status %d via %d' % (reply[4], reply[5]), flush=True)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.8\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:read\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "reply status" in self.app_log())
        self.assertIn("reply status 0 via 1", self.app_log())
        self.assertEqual([uds.hex() for _, _, uds in gateway.requests], ["22f40c"])
        self.assertEqual(command("STOP test"), "OK")
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_19_service_outlives_its_application_and_restarts(self):
        """Bridge 1.9 `service`: starting the application starts its service,
        the same executable with NBT_ROLE=service and neither screen nor input;
        it keeps running after the application ends, starts again when it ends
        on its own (after 1, 5 and 30 s) and stops with the application."""
        runs = self.root / "data/test/runs"
        self.script_app(
            "role = os.environ.get('NBT_ROLE', 'absent')\n"
            "print('role=%s caps=%s surface=%s nice=%d' % (role, os.environ.get('NBT_BRIDGE_CAPS'),\n"
            "      os.environ.get('NBT_SURFACE', 'absent'), os.nice(0)), flush=True)\n"
            "os.write(3, b'R')\n"
            "if role == 'app':\n    time.sleep(1.0)\n    sys.exit(0)\n"
            f"with open({str(runs)!r}, 'a') as out:\n    out.write('run\\n')\n"
            f"short = open({str(runs)!r}).read().count('run') <= 2\n"
            "end = time.monotonic() + (1.0 if short else 600)\n"
            "while time.monotonic() < end:\n    time.sleep(0.3)\n    os.write(3, b'R')\n"
            "sys.exit(3)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.9\nbridge-uses=show\nbridge-optional=service,companion\n")
        service_lock = self.root / "state/test/service.lock"
        service_log = self.root / "state/test/service.log"
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: lock_holder(service_lock))
        self.wait_for(lambda: "role=service" in (service_log.read_text() if service_log.exists() else ""))
        self.assertIn(f"role=app caps=show,service surface=1291 nice={os.nice(0)}", self.app_log())
        # The phone page is the service's (docs/companion-bridge.md). Its
        # priority is its host's, as the application's (docs/service-bridge.md).
        self.assertIn(f"role=service caps=service,companion surface=absent nice={os.nice(0)}",
                      service_log.read_text())
        # The application ends; its service runs on, and is listed as such.
        self.wait_for(lambda: not lock_holder(self.host_lock))
        self.assertTrue(lock_holder(service_lock))
        self.assertEqual(command("RUNNING"), "RUNNING\t0")
        self.assertEqual(command("SERVICES"), "SERVICES\t1\ttest")
        # Ended on its own twice: started again after 1 s, then 5 s.
        self.wait_for(lambda: runs.exists() and runs.read_text().count("run") == 3, seconds=20)
        log = service_log.read_text()
        self.assertIn("service ended; starting it again in 1 s", log)
        self.assertIn("service ended; starting it again in 5 s", log)
        self.assertFalse((self.root / "state/test/fault-guard").exists())
        # Stopped with its application.
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not lock_holder(service_lock))
        self.assertIn("stopped by the manager", service_log.read_text())
        self.assertEqual(command("SERVICES"), "SERVICES\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_service_starting_leaves_the_application_its_lease(self):
        """HA Bridge opened and its window never came (simulator, 25 Dec 2026): the host of its service
        held the application's lease, to recover an update, as the application's process took it."""
        self.script_app("os.write(3, b'R')\nwhile True:\n    time.sleep(0.3)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.9\nbridge-uses=show\nbridge-optional=service\n")
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_SERVICE_RECOVERY_MS": "1500"}))
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK screen")
        self.wait_for(lambda: "started" in self.service_log())
        self.wait_for(lambda: lock_holder(self.lease))
        self.assertNotIn("exited", self.app_log())
        self.assertEqual(command("STOP test"), "OK")
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_110_touch_reaches_the_shown_app_on_fd_12(self):
        self.script_app(
            "import socket\n"
            "s = socket.socket(fileno=int(os.environ['NBT_TOUCH_FD']))\n"
            "assert s.fileno() == 12\ns.settimeout(0.1)\n"
            "while True:\n    os.write(3, b'R')\n"
            "    try: print('touch=' + s.recv(64).hex(), flush=True)\n"
            "    except socket.timeout: pass\n")
        state = self.root / "state/test"
        record = (state / "installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (state / "installed").write_text(record + "bridge=1.10\nbridge-uses=show,touch\nbridge-optional=\n")
        _, command = self.worker()
        self.assertIn(command("START test"), ("OK", "OK screen"))
        endpoint = state / "touch"
        self.wait_for(endpoint.is_fifo)
        # No socket with a name, whose removal can hang the head unit's io-pkt.
        self.assertFalse([path for path in state.iterdir() if path.is_socket()])
        frames = [self.touch_frame(n, n == 1) for n in range(1, 4)]
        with open(endpoint, "wb", buffering=0) as sender:
            sender.write(b"no frame of the manager's")
            time.sleep(0.3)
            sender.write(b"".join(frames))  # one datagram each, whatever a read returns
            self.wait_for(lambda: self.app_log().count("touch=") == 3)
        # The next writer, after the first one closed.
        with open(endpoint, "wb", buffering=0) as sender:
            sender.write(self.touch_frame(4))
            self.wait_for(lambda: self.app_log().count("touch=") == 4)
        self.assertEqual([line[6:] for line in self.app_log().splitlines() if line.startswith("touch=")],
                         [frame.hex() for frame in frames + [self.touch_frame(4)]])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not endpoint.exists())

    @staticmethod
    def touch_frame(sequence, contact=False):
        """A sample as the manager encodes it: a finger down, or none."""
        header = struct.pack("<BBBBIHH", 84, 1, int(contact), 0, sequence, 1440, 540)
        return header + (struct.pack("<BBHH", 0, 1, 100, 200) if contact else b"")

    def test_touch_waits_for_a_slow_app_and_ends_with_it(self):
        """More samples than a socket holds reach an application that was busy;
        once it is gone its writer is told."""
        release = self.root / "go"
        self.script_app(
            "import socket\n"
            "s = socket.socket(fileno=int(os.environ['NBT_TOUCH_FD']))\n"
            "s.settimeout(0.1)\nlast = 0\nwaited = 0\n"
            "while True:\n    os.write(3, b'R')\n"
            "    if waited < 5: time.sleep(0.1); waited += os.path.exists(%r); continue\n"
            "    try: last = int.from_bytes(s.recv(64)[4:8], 'little')\n"
            "    except socket.timeout: pass\n"
            "    else: print('n=%%d' %% last, flush=last == 400)\n"
            % str(release))
        state = self.root / "state/test"
        record = (state / "installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (state / "installed").write_text(record + "bridge=1.10\nbridge-uses=show,touch\nbridge-optional=\n")
        # Left behind by a manager before 0.54.1: never removed.
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as old:
            old.bind(str(state / "touch.sock"))
        _, command = self.worker()
        self.assertIn(command("START test"), ("OK", "OK screen"))
        endpoint = state / "touch"
        self.wait_for(endpoint.is_fifo)
        with open(endpoint, "wb", buffering=0) as sender:
            for n in range(1, 401):
                sender.write(self.touch_frame(n))
            release.touch()
            self.wait_for(lambda: "n=400" in self.app_log())
            self.assertEqual(self.app_log().count("n="), 400)
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: not endpoint.exists())
            with self.assertRaises(BrokenPipeError):
                sender.write(self.touch_frame(401))
        self.assertTrue((state / "touch.sock").is_socket())

    def test_bridge_114_touch_reaches_a_held_app_while_idrive_is_held(self):
        """Bridge 1.14: an application with `hold` and `touch` (its own surface)
        gets the touch screen on fd 12 from its host while iDrive is held for it
        (its request `hold`, the plugin's answer `held`); a frame without
        contacts when iDrive takes it back."""
        self.script_app(
            "import socket\n"
            "s = socket.socket(fileno=int(os.environ['NBT_TOUCH_FD']))\n"
            "s.settimeout(0.1)\n"
            "os.write(3, b'R')\nos.pwrite(9, b'1 hold\\n', 0)\n"
            "while True:\n    os.write(3, b'R')\n"
            "    try: print('touch=' + s.recv(64).hex(), flush=True)\n"
            "    except socket.timeout: pass\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.14\nbridge-uses=\nbridge-optional=hold,touch\n")
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()

        def car_touch(x, y, state, finger=0):
            """One touch message as the touch controller sends it: 12 records."""
            stream = bytes([0x40, 1]) + x.to_bytes(2, "big") + y.to_bytes(2, "big") + bytes(
                [8, state << 4 | finger])
            data = bytes(16) + stream + bytes(32 - len(stream))
            records = b"".join(bytes([0, 0xC5 if r == 0 else 0xC3 if r == 11 else 0xC1, 0x40, r])
                               + data[4 * r:4 * r + 4] for r in range(12))
            return b"\xB0\x04\x80\x02" + (8 + len(records)).to_bytes(4, "big") + bytes(8) + records

        answer = self.root / "nbt-bridge1-test.hmi"
        with mock.patch.dict(os.environ, {"NBT_TEST_TOUCH_PORT": str(port),
                                          "NBT_TEST_PANEL": "1440x540"}):
            # A `held` left from before this hold began counts for nothing.
            answer.write_text("%d held\n" % int(time.monotonic() * 1000 - 60000))
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: (self.root / "state/test/touch").is_fifo())
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as car:
                car.sendto(car_touch(100, 200, 1), ("127.0.0.1", port))
                time.sleep(0.5)
                self.assertNotIn("touch=", self.app_log())  # not held (an old answer): iDrive's
                # The plugin numbers its answers by its monotonic clock (ms).
                answer.write_text("%d held\n" % int(time.monotonic() * 1000 + 1000))
                self.wait_for(lambda: "touch=5401000001000000a0051c02" in self.app_log())
                self.wait_for(lambda: car.sendto(car_touch(100, 200, 1), ("127.0.0.1", port)) and
                              "touch=5401010002000000a0051c0200016400c800" in self.app_log())
                answer.write_text("%d aside\n" % int(time.monotonic() * 1000 + 2000))
                self.wait_for(lambda: self.app_log().count("a0051c02\n") >= 2)
            self.assertEqual(command("STOP test"), "OK")
            self.assertEqual(command("QUIT"), "OK")

    def test_bridge_115_controller_reaches_a_held_app_while_idrive_is_held(self):
        """Bridge 1.15: an application with `hold` and `controller` (its own
        surface) gets the controller's states while iDrive is held for it, and
        a released, disconnected state when iDrive takes the screen back."""
        knob = lambda pos: self.most_message(
            0xC46, bytes([0x4c, pos >> 8, pos & 0xff, 0, 0, 0, 0, 0xff]), fblock=0xE5, inst=3)
        self.most_environment([
            "WAIT 400", knob(0x8001), knob(0x8003),
            self.most_message(0xC47, bytes([0, 0, 1, 0, 0, 0, 0]), fblock=0xE5, inst=3),
        ])
        self.controller_app("", optional="hold,controller", bridge="1.15")
        answer = self.root / "nbt-bridge1-test.hmi"
        # A `held` left from before this hold began counts for nothing.
        answer.write_text("%d held\n" % int(time.monotonic() * 1000 - 60000))
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "controller=8" in self.events())
        time.sleep(1.0)
        self.assertEqual([e for e in self.events() if e.startswith("state")], [])  # iDrive's
        # The plugin numbers its answers by its monotonic clock (ms).
        answer.write_text("%d held\n" % int(time.monotonic() * 1000 + 1000))
        # OPTION (slot 2) held, two detents clockwise, link up.
        self.wait_for(lambda: "state 16 1 00000008 2" in self.events())
        answer.write_text("%d aside\n" % int(time.monotonic() * 1000 + 2000))
        self.wait_for(lambda: self.events()[-1] == "state 16 0 00000000 2")
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "exit" in self.events())
        self.assertEqual(command("QUIT"), "OK")

    def display_host(self, profile):
        self.script_app("os.write(3, b'R')\nwhile True:\n    time.sleep(0.25)\n    os.write(3,b'R')\n")
        path = self.root / "state/test/installed"
        path.write_text(path.read_text().replace("NBTSTATE1\n", "NBTSTATE2\n") +
                        "bridge=1.25\nbridge-uses=\nbridge-optional=hud\n")
        _, command = self.worker()
        self.assertEqual(command("SET manager hud " + profile), "OK")
        self.assertEqual(command("START test"), "OK")
        route = self.root / "nbt-bridge1-cds-navigation.guidanceStatus"
        features = self.root / "nbt-bridge1-display.features"
        self.wait_for(lambda: features.exists() and features.stat().st_size == 113)
        self.assertEqual(features.read_bytes()[2], 0)
        route.write_text('1 {"guidanceStatus":0}\n')
        self.wait_for(lambda: features.read_bytes()[2:3] not in (b'', b'\x00'))
        return command, route, features

    def test_display_guidance(self):
        cluster = FakeKombi()
        self.addCleanup(cluster.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{cluster.port}"}))
        command, route, features = self.display_host("j29")
        slot = self.root / "nbt-bridge1-example.hud"
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 2, 6, 0, time.monotonic_ns()//1000000, 3200, b""))
        self.wait_for(lambda: len(cluster.messages) >= 8)
        self.assertTrue(any("3200 RPM".encode("utf-16-be") in m[4] for m in cluster.messages))
        self.wait_for(lambda: len(cluster.messages) >= 12)
        self.assertTrue(all(m[0] == 0xb006 and m[1] in (2, 3, 4, 9, 10, 12, 14) for m in cluster.messages))
        route.write_text('2 {"guidanceStatus":1}\n')
        self.wait_for(lambda: features.read_bytes()[2:3] == b'\x00')
        before = len(cluster.messages)
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 3, 7, 0, time.monotonic_ns()//1000000, 150, b"Oak"))
        time.sleep(0.4)
        self.assertEqual(len(cluster.messages), before)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())

    def test_display_guidance_returns_after_a_pause(self):
        """RPM and gear gone for good after reversing (discussion #7): the cluster
        shows a guidance only when the one before it was ended as iDrive ends it."""
        cluster = GuidanceKombi()
        self.addCleanup(cluster.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{cluster.port}"}))
        command, _, features = self.display_host("g30")
        slot = self.root / "nbt-bridge1-example.hud"

        def record(kind, gear, rpm):
            slot.with_suffix(".new").write_bytes(struct.pack(
                "<BBBBQI97s", 1, kind, gear, 0, time.monotonic_ns() // 1000000, rpm, b""))
            slot.with_suffix(".new").replace(slot)

        def shows(rpm):
            def check():
                record(2, 6, rpm)
                return cluster.panel() == "%d RPM D3" % rpm
            return check
        for rpm in (3200, 1500, 900):
            self.wait_for(shows(rpm))
            slot.unlink()  # reverse: the application is held, its record goes
            self.wait_for(lambda: cluster.ended())
            self.assertIsNone(cluster.panel())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())

    def test_display_guidance_goes_when_an_answer_never_comes(self):
        self.display_missed_answer(None)

    def test_display_guidance_goes_when_an_answer_comes_late(self):
        self.display_missed_answer(0.2)

    def test_display_guidance_goes_when_the_car_is_silent_for_a_while(self):
        """More than one answer missed (simulator, 25 Dec 2026): the text's removal went unanswered too,
        and the next text began a guidance the cluster no longer showed."""
        self.display_missed_answer(None, silent=1.2)

    def display_missed_answer(self, wait, silent=0.0):
        """The text stayed on the cluster while the car reversed: one answer was missed as iDrive took
        the screen, and the process that shows the text ended without taking it off."""
        cluster, shows, missed = self.missing_cluster(wait, silent)
        command, _, features = self.display_host("g30")
        self.wait_for(lambda: shows(3200))
        self.wait_for(lambda: shows(1500) or missed)
        self.hud_record().unlink()  # reverse: the application is held, its record goes
        self.wait_for(lambda: cluster.ended())
        self.assertIsNone(cluster.panel())
        self.wait_for(lambda: shows(900), 15)  # and the next text is seen again
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())
        self.assertIsNone(cluster.panel())

    def test_display_guidance_is_ended_by_the_next_process(self):
        """The process that shows the text is killed: the one after it ends that guidance first."""
        cluster, shows, _ = self.missing_cluster(0, 0.0)
        command, _, features = self.display_host("g30")
        self.wait_for(lambda: shows(3200))
        display = [int(p.name) for p in Path("/proc").iterdir() if p.name.isdigit()
                   and f"--display\0{self.root}\0".encode() in self.command_line(p)]
        self.assertEqual(len(display), 1)
        os.kill(display[0], signal.SIGKILL)
        self.assertEqual(cluster.panel(), "3200 RPM D3")
        self.wait_for(lambda: shows(900), 15)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())
        self.assertIsNone(cluster.panel())

    @staticmethod
    def command_line(process):
        try:
            return (process / "cmdline").read_bytes()
        except OSError:
            return b""

    def hud_record(self):
        return self.root / "nbt-bridge1-example.hud"

    def missing_cluster(self, wait, silent):
        """A cluster that answers the text "1500 RPM" after `wait` s (None: never), and nothing at all
        for `silent` s from then on; what writes and asks for a text; the answers missed."""
        cluster, missed = GuidanceKombi(), []

        def delay(body):
            if "1500 RPM".encode("utf-16-be") in body and not missed:
                missed.append(time.monotonic())
                return wait
            return None if missed and time.monotonic() < missed[0] + silent else 0

        def shows(rpm):
            slot = self.hud_record()
            slot.with_suffix(".new").write_bytes(struct.pack(
                "<BBBBQI97s", 1, 2, 6, 0, time.monotonic_ns() // 1000000, rpm, b""))
            slot.with_suffix(".new").replace(slot)
            return cluster.panel() == "%d RPM D3" % rpm
        cluster.delay = delay
        self.addCleanup(cluster.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{cluster.port}"}))
        return cluster, shows, missed

    def test_display_bitmap(self):
        registry = struct.pack("<IHH", 1, 0x0101, 0x8202)
        rules = ["ID c0000001 " + registry.hex()]
        for part in range(1, 13):
            match = "002c0000000081%02x" % part
            reply = self.most_message(0xc05, bytes([0, 44, 0, part]), fblock=0x82, inst=2, op=13)
            rules.append(f"ON {match} {reply}")
        self.most_environment(rules)
        command, _, features = self.display_host("6wb-nbt")
        self.assertEqual(features.read_bytes()[2], 26)
        slot = self.root / "nbt-bridge1-example.hud"
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 6, 0, 0, time.monotonic_ns()//1000000, 0, b"")
                         + bytes(3840))
        self.wait_for(lambda: any("8202070c" in row for row in self.dsi_log()))
        chunks = [bytes.fromhex(row.split()[2])[36:] for row in self.dsi_log()
                  if row.startswith("REQUEST 2 ") and "8202050c" in row]
        self.assertEqual([c[7] for c in chunks], list(range(1, chunks[0][8] + 1)))
        self.assertEqual(chunks[0][10:14], struct.pack(">HH", 184, 89))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())

    def test_display_bitmap_draws_rpm_and_gear_on_6wb(self):
        self.bitmap_instruments("6wb", 0, (19, 20), (250, 116))

    def test_display_bitmap_draws_rpm_and_gear_on_6wb_nbt(self):
        self.bitmap_instruments("6wb-nbt", 2, (44, 45), (184, 89))

    def bitmap_instruments(self, profile, inst, buffers, size):
        """6WB takes pictures only: the instruments' record becomes one."""
        registry = struct.pack("<IHH", 1, 0x0101, 0x8200 + inst)
        rules = ["ID c0000001 " + registry.hex()]
        for buffer in buffers:
            for part in range(1, 65):
                reply = self.most_message(0xc05, bytes([0, buffer, 0, part]), fblock=0x82, inst=inst, op=13)
                rules.append("ON 00%02x0000000081%02x %s" % (buffer, part, reply))
        self.most_environment(rules)
        command, _, features = self.display_host(profile)
        self.assertEqual(features.read_bytes()[2], 26)
        slot = self.root / "nbt-bridge1-example.hud"
        shows = lambda: sum("82%02x070c" % inst in row for row in self.dsi_log())

        def show(rpm, gear, pictures):
            """The record, refreshed as an application does, until `pictures` were shown."""
            def shown():
                now = time.monotonic_ns() // 1000000
                slot.with_suffix(".new").write_bytes(struct.pack("<BBBBQI97s", 1, 2, gear, 0, now, rpm, b""))
                slot.with_suffix(".new").replace(slot)
                return shows() == pictures
            self.wait_for(shown)

        def picture():
            chunks = [bytes.fromhex(row.split()[2])[36:] for row in self.dsi_log()
                      if row.startswith("REQUEST 2 ") and "82%02x050c" % inst in row]
            last = max(i for i, c in enumerate(chunks) if c[7] == 1)
            data = b"".join(c[10:] for c in chunks[last:])
            self.assertEqual(struct.unpack(">HH", data[:4]), size)
            pixels, at = [], 4
            while len(pixels) < size[0] * size[1]:
                self.assertGreater(data[at], 128)
                pixels += [data[at + 1:at + 5].hex()] * (data[at] - 128)
                at += 5
            self.assertEqual(len(pixels), size[0] * size[1])
            return [pixels[y * size[0]:(y + 1) * size[0]] for y in range(size[1])]

        show(3210, 6, 1)
        both = picture()
        half = size[1] // 2 - 2  # RPM above, the gear below
        self.assertEqual({p for row in both[:half] for p in row}, {"ff000000", "ffffffff", "ffffee00"})
        self.assertEqual({p for row in both[half:] for p in row}, {"ff000000", "ffffffff"})
        for row in both:  # clear of both sides
            self.assertEqual(set(row[:10] + row[-10:]), {"ff000000"})
        for _ in range(5):  # still 3200: no second transfer
            show(3190, 6, 1)
            time.sleep(0.1)
        self.assertEqual(shows(), 1)
        show(0xFFFFFFFF, 2, 2)  # R alone, in the middle
        gear = picture()
        self.assertEqual({p for row in gear for p in row}, {"ff000000", "ffffffff"})
        self.assertEqual({p for row in gear[:size[1] // 5] + gear[-size[1] // 5:] for p in row}, {"ff000000"})
        show(12340, 15, 3)  # the widest: 12350 RPM, D12
        for row in picture():
            self.assertEqual({row[0], row[-1]}, {"ff000000"})
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())

    def display_log(self, rules, profile="6wb"):
        """The debug log of a display process on a car with `rules`, an RPM record waiting."""
        self.most_environment(rules)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.script_app("os.write(3, b'R')\nwhile True:\n    time.sleep(0.25)\n    os.write(3,b'R')\n")
        path = self.root / "state/test/installed"
        path.write_text(path.read_text().replace("NBTSTATE1\n", "NBTSTATE2\n") +
                        "bridge=1.25\nbridge-uses=\nbridge-optional=hud\n")
        _, command = self.worker()
        self.assertEqual(command("SET manager hud " + profile), "OK")
        self.assertEqual(command("START test"), "OK")
        (self.root / "nbt-bridge1-cds-navigation.guidanceStatus").write_text('1 {"guidanceStatus":0}\n')
        slot = self.root / "nbt-bridge1-example.hud"

        def says(text):
            """Whether the log holds `text`; the record refreshed as an application does."""
            slot.with_suffix(".new").write_bytes(struct.pack(
                "<BBBBQI97s", 1, 2, 6, 0, time.monotonic_ns() // 1000000, 3200, b""))
            slot.with_suffix(".new").replace(slot)
            return text in debug.read_text()
        return command, says

    def test_display_picture_of_rpm_and_gear_is_sent_in_few_commands_on_6wb_nbt(self):
        """Manager #32: 14 to 21 commands for each, one answer after the other: RPM 2.5 s late."""
        self.assertLessEqual(self.picture_commands("6wb-nbt", 2, 44), 16)  # was 23

    def test_display_picture_of_rpm_and_gear_is_sent_in_few_commands_on_6wb(self):
        self.assertLessEqual(self.picture_commands("6wb", 0, 19), 19)  # was 29

    def picture_commands(self, profile, inst, buffer):
        rules = ["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8200 + inst).hex()]
        for part in range(1, 65):
            reply = self.most_message(0xc05, bytes([0, buffer, 0, part]), fblock=0x82, inst=inst, op=13)
            rules.append("ON 00%02x0000000081%02x %s" % (buffer, part, reply))
        command, says = self.display_log(rules, profile)
        self.wait_for(lambda: says("display: picture 1 complete"))
        log = (self.root / "manager/debug.log").read_text()
        self.assertEqual(command("STOP test"), "OK")
        return int(re.search(r"picture 1 complete: (\d+) commands", log).group(1))

    def test_display_log_names_the_terminals_of_the_car(self):
        """Nothing in the HUD (discussion #7): the log tells a car without the profile's terminal."""
        command, says = self.display_log(["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8202).hex()])
        self.wait_for(lambda: says("HUD terminals in the car: 82/02 at 0101; this profile uses 82/00"))
        self.wait_for(lambda: says("display: guidance idle, features 0, applications send"))
        self.assertEqual(command("STOP test"), "OK")

    def test_display_log_tells_a_silent_terminal(self):
        command, says = self.display_log(["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8200).hex()])
        self.wait_for(lambda: says("guidance idle, features 26, applications send RPM and gear"))
        self.wait_for(lambda: says("display: no answer to part 1 of "))
        self.assertEqual(command("STOP test"), "OK")

    def test_display_log_tells_a_refusal(self):
        refusal = self.most_message(0xc05, bytes([0, 19, 0x20]), fblock=0x82, inst=0, op=15)
        command, says = self.display_log(["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8200).hex(),
                                          "ON 0013000000008101 " + refusal])
        self.wait_for(lambda: says("display: terminal answers C05 op 15: 001320"))
        self.wait_for(lambda: says("display process ended (status 100)"))
        self.assertEqual(command("STOP test"), "OK")

    def test_display_log_tells_a_complete_picture(self):
        rules = ["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8200).hex()]
        for part in range(1, 65):
            reply = self.most_message(0xc05, bytes([0, 19, 0, part]), fblock=0x82, inst=0, op=13)
            rules.append("ON 00130000000081%02x %s" % (part, reply))
        command, says = self.display_log(rules)
        self.wait_for(lambda: says("display: picture 1 complete: "))
        self.assertFalse(says("terminal answers"))
        self.assertEqual(command("STOP test"), "OK")

    def test_display_rejects_wrong_segment_and_suppresses_stale_bitmap(self):
        registry = struct.pack("<IHH", 1, 0x0101, 0x8200)
        wrong = self.most_message(0xc05, bytes([0, 19, 0, 2]), fblock=0x82, op=13)
        self.most_environment(["ID c0000001 " + registry.hex(), "ON 0013000000008101 " + wrong])
        command, _, features = self.display_host("6wb")
        slot = self.root / "nbt-bridge1-example.hud"
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 7, 1, 0, time.monotonic_ns()//1000000, 0,
                                     bytes([0, 0, 159, 95, 2, 0])))
        self.wait_for(lambda: any("8200050c" in row for row in self.dsi_log()))
        time.sleep(1.5)
        rows = self.dsi_log()
        self.assertEqual(sum("8200050c" in row for row in rows), 1)
        self.assertFalse(any("8200070c" in row for row in rows))
        self.assertEqual(command("SET manager hud off"), "OK")
        self.wait_for(lambda: not features.exists())
        self.assertEqual(command("STOP test"), "OK")

    def test_display_vectors(self):
        registry = struct.pack("<IHH", 1, 0x0101, 0x8200)
        self.most_environment(["ID c0000001 " + registry.hex()])
        command, route, features = self.display_host("6wa")
        self.assertEqual(features.read_bytes()[2], 23)
        slot = self.root / "nbt-bridge1-example.hud"
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 7, 1, 0, time.monotonic_ns()//1000000, 0,
                                     bytes([0, 0, 159, 95, 1, 1])))
        self.wait_for(lambda: any("82001d02" in row for row in self.dsi_log()))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())

    def second_app(self, name, body, record):
        """Another application next to `test`, started by the same worker."""
        app, state = self.root / f"apps/{name}/bin/app", self.root / f"state/{name}"
        for folder in (app.parent, state, self.root / f"data/{name}"):
            folder.mkdir(parents=True, mode=0o700)
        app.parent.parent.chmod(0o700)
        app.write_text("#!/usr/bin/python3\nimport fcntl, os, signal, socket, struct, sys, time\n"
                       "fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)\n" + body)
        app.chmod(0o700)
        (state / "installed").write_text(
            f"NBTSTATE{8 if 'someip' in record else 3}\nsequence=00000000000000000001\n"
            "highwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(app.read_bytes()).hexdigest()}\n" + record)
        (self.root / f"trust/apps/{name}.conf").write_text("NBTAPP1\ncompat=demo-1\n")
        for path in (state / "installed", self.root / f"trust/apps/{name}.conf"):
            path.chmod(0o600)

        def gone():
            pid = lock_holder(state / "host.lock")
            if pid:
                os.kill(pid, signal.SIGKILL)
            self.wait_for(lambda: not lock_holder(state / "lease"), fail=False)
        self.addCleanup(gone)

    def rpm_record(self, rpm):
        """Gauges' record, as its host refreshes it."""
        slot = self.hud_record()
        slot.with_suffix(".new").write_bytes(struct.pack(
            "<BBBBQI97s", 1, 2, 6, 0, time.monotonic_ns() // 1000000, rpm, b""))
        slot.with_suffix(".new").replace(slot)

    def guiding_app(self, channel, draw, clear, before=""):
        """What draws on the cluster itself, as Android Auto: nothing at first, `draw`
        once the file `draw` is there, then `clear` once the file `clear` is."""
        return ("os.write(3, b'R')\n"
                f"link = socket.socket(fileno={channel})\n" + before +
                f"steps = [({str(self.root / 'draw')!r}, {draw!r}), ({str(self.root / 'clear')!r}, {clear!r})]\n"
                "while True:\n"
                "    os.write(3, b'R')\n"
                "    if steps and os.path.exists(steps[0][0]):\n"
                "        for part in steps.pop(0)[1]:\n"
                "            link.send(part)\n"
                "    time.sleep(0.05)\n")

    def takes_turns(self, command, rpm_shown, guidance_shown, cleared_before_guidance):
        """RPM shows while the guiding application is silent, goes before its first
        drawing, stays away while that stands, and comes back after its end."""
        value = [3000]

        def shows():
            value[0] += 100 if value[0] < 6000 else -3000
            self.rpm_record(value[0])
            time.sleep(0.05)
            return rpm_shown(value[0])
        self.assertEqual(command("START guide"), "OK")
        self.wait_for(lambda: lock_holder(self.root / "state/guide/host.lock"))
        time.sleep(0.5)  # its host has polled
        self.wait_for(shows)
        (self.root / "draw").touch()

        def guides():
            self.rpm_record(3000)
            return guidance_shown()
        self.wait_for(guides)
        self.assertTrue(cleared_before_guidance())
        end = time.monotonic() + 1.5
        while time.monotonic() < end:
            self.assertFalse(shows())
        self.assertTrue(guidance_shown())
        (self.root / "clear").touch()
        self.wait_for(shows)
        self.assertEqual(command("STOP guide"), "OK")
        self.wait_for(lambda: command("STOP test") == "OK")  # once the first stop is done

    def test_rpm_shows_on_the_terminal_until_an_application_draws_there(self):
        """Manager #32: Android Auto in the background, without a route, kept RPM and gear off the HUD."""
        self.most_environment(["ID c0000001 " + struct.pack("<IHH", 1, 0x0101, 0x8200).hex()])

        def send(fkt, data):
            return self.most_send(1, 0x82, 0, fkt, 6, data, dst=0x0101)
        text = bytes([0, 2, 0]) + "Oak Street".encode("utf-16-be")
        self.second_app("guide", self.guiding_app(
            6, [send(0x204, bytes([0, 21, 0])), send(0x210, text), send(0x204, bytes([0, 1, 1]))],
            [send(0x204, bytes([0, 1, 0])), send(0x220, bytes([0, 6])), send(0x204, bytes([0, 21, 1]))],
            "while link.recv(9000)[1] != 2:\n    pass\n"),  # until the bus's devices are known
            "bridge=1.25\nbridge-uses=\nbridge-optional=most,hud\nbridge-most=rx:82.00.*,tx:82.00.*\n")
        command, _, _ = self.display_host("6wa")
        oak = "Oak Street".encode("utf-16-be").hex()

        def requests():
            return [bytes.fromhex(row.split()[2]) for row in self.dsi_log() if row.startswith("REQUEST 2 ")]

        def calls():
            """(function, data) of every command to 82/00 in order, from both."""
            out = []
            for raw in requests():
                at = raw.find(b"\x82\0", 16, 36)
                if at >= 0:
                    out.append((struct.unpack_from("<H", raw, at + 2)[0], raw[36:]))
            return out

        def rpm_shown(value):
            drawn = [d for f, d in calls() if f == 0x210]
            return bool(drawn) and any(f"{value} RPM".encode("utf-16-be") in d for d in drawn[-3:])

        def guidance_shown():
            return any(oak in d.hex() for _, d in calls())

        def cleared():
            rows = calls()
            first = next(i for i, (_, d) in enumerate(rows) if oak in d.hex())
            frames = [d[2] for f, d in rows[:first] if f == 0x204 and d[:2] == b"\0\1"]
            return frames[-1] == 0
        self.takes_turns(command, rpm_shown, guidance_shown, cleared)

    def test_rpm_shows_on_the_kombi_until_an_application_guides_there(self):
        """The same over SOME/IP: the cluster shows a guidance only after the one before it ended whole."""
        cluster = GuidanceKombi()
        self.addCleanup(cluster.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{cluster.port}"}))

        def put(kind, payload=b""):
            return bytes([1, kind, 0, 0]) + payload

        def request(method, body):
            return put(2, struct.pack(">HHIHHBBBB", 0xb006, method, 8 + len(body), 0x77, 1, 1, 1, 0, 0) + body)

        def state(value):
            return request(9, bytes([0, 0, 0, 200, 33]) + bytes(25) + bytes([value]) + bytes(28))
        road = request(3, bytes([0, 0, 0, 200, 3]) + bytes(23) + "Oak".encode("utf-16-be") + b"\0\0")
        listed = lambda n: request(12, bytes([0, 0, 0, 200, 32]) + bytes(17) + struct.pack(">I", n) + bytes(16))
        flush, destination = request(4, bytes(4)), request(9, bytes([0, 0, 0, 200, 17]) + bytes(70))
        self.second_app("guide", self.guiding_app(
            14, [destination, state(1), destination, request(2, bytes([3, 0, 0, 0, 3])), road, listed(1), flush, state(2)],
            [state(7), state(5), state(0), listed(0), flush, destination], f"link.send({put(1, b'kombi')!r})\n"),
            "bridge=1.25\nbridge-uses=\nbridge-optional=someip,hud\n"
            "bridge-someip=kombi:b006:0002-0004+0009-000c+000e+0010\n")
        command, _, _ = self.display_host("g30")

        def cleared():
            steps = cluster.steps()
            return steps[:steps.index(("road", "Oak"))].count(("state", 0)) >= 1
        self.takes_turns(command, lambda rpm: (cluster.panel() or "").startswith(f"{rpm} RPM"),
                         lambda: cluster.panel() == "Oak", cleared)

    def test_hud_bridge_grants_only_the_channel_and_removes_the_last_frame(self):
        self.script_app(
            "import socket, struct\n"
            "assert os.environ['NBT_HUD_FD'] == '21' and 'NBT_MOST_FD' not in os.environ\n"
            "c = socket.socket(fileno=21)\n"
            "while True:\n"
            "    os.write(3, b'R')\n"
            "    c.send(struct.pack('<BBBBQI97s', 1, 2, 6, 0, time.monotonic_ns()//1000000, 3200, b''))\n"
            "    time.sleep(0.1)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.25\nbridge-uses=\nbridge-optional=hud\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        slot = self.root / "nbt-bridge1-test.hud"
        self.wait_for(lambda: slot.exists() and slot.stat().st_size == 113)
        self.assertEqual(slot.read_bytes()[:4], bytes([1, 2, 6, 0]))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not slot.exists())

    def test_bridge_122_capture_copies_the_favourites_bar_band(self):
        """Bridge 1.22: `capture` with the panel. COPY hands over a read-only
        copy of LayerManager's dump of surface 256 with only the favourites
        bar's band (64 of 540 rows) kept, the dump itself gone; BAR sets the
        bar surface's regions once, then its visibility; the bar is hidden
        when the application ends."""
        shm = self.root / "shm"
        shm.mkdir()
        self.enterContext(mock.patch.dict(os.environ, dict(self.lm_environment(),
                                                           NBT_TEST_CAPTURE_DIR=str(shm))))
        self.script_app(
            "import socket, struct\n"
            "print('fd=' + os.environ.get('NBT_CAPTURE_FD', '-') + ' panel=' + os.environ.get('NBT_PANEL', '-'), flush=True)\n"
            "os.write(3, b'R')\n"
            "c = socket.socket(fileno=20)\n"
            "c.send(bytes([1, 2, 1, 0])); d = c.recv(16); print('bar on: %02x %d' % (d[1], d[2]), flush=True)\n"
            "c.send(bytes([1, 1, 0, 0]))\n"
            "d, anc, _, _ = c.recvmsg(16, socket.CMSG_LEN(4))\n"
            "fds = [struct.unpack('i', a[2][:4])[0] for a in anc if a[1] == socket.SCM_RIGHTS]\n"
            "f = os.fdopen(fds[0], 'rb'); data = f.read()\n"
            "try:\n    os.write(fds[0], b'x'); writable = 1\n"
            "except OSError:\n    writable = 0\n"
            "w, h = struct.unpack('<ii', data[18:26]); row = w * 4\n"
            "bad = [r for r in range(h) if data[54 + row * r] != ((539 - r) % 200 + 1 if 539 - r < 64 else 0)]\n"
            "print('copied: %02x %d %dx%d bad %d writable %d' % (d[1], d[2], w, h, len(bad), writable), flush=True)\n"
            "c.send(bytes([1, 2, 0, 0])); d = c.recv(16); print('bar off: %02x %d' % (d[1], d[2]), flush=True)\n"
            "c.send(bytes([1, 2, 1, 0])); d = c.recv(16); print('bar on again: %02x %d' % (d[1], d[2]), flush=True)\n"
            "c.send(b'\\x01'); d = c.recv(16); print('malformed: %02x %d' % (d[1], d[2]), flush=True)\n"
            "print('done', flush=True)\n"
            "while True:\n    os.write(3, b'R'); time.sleep(0.05)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.22\nbridge-uses=\nbridge-optional=hold,panel,capture\n")
        self.write_lm({"order": [256], "visible": {}, "windows": [1281, 1282, 1283]})
        debug = self.debug_log()
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "done" in self.app_log(), seconds=15)
        out = self.app_log()
        self.assertIn("fd=20 panel=1282,1281,1283", out)
        self.assertIn("bar on: 82 0\n", out)
        self.assertIn("copied: 81 0 1440x540 bad 0 writable 0\n", out)
        self.assertIn("bar off: 82 0\n", out)
        self.assertIn("bar on again: 82 0\n", out)
        self.assertIn("malformed: 81 3\n", out)
        self.assertEqual(list(shm.iterdir()), [])  # the dump and the copy are gone
        calls = [line.split(" ", 1)[1] for line in (self.root / "lm.log").read_text().splitlines()]
        self.assertEqual(calls.count("set surface 1283 source region 0 0 1440 540"), 1)
        self.assertEqual(calls.count("set surface 1283 destination region 0 0 1440 540"), 1)
        self.assertEqual(self.lm()["visible"].get("1283"), 1)
        self.assertIn("host test: iDrive's favourites bar copied (64 of 540 rows)", debug.read_text())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: self.lm()["visible"].get("1283") == 0)
        self.assertEqual(command("QUIT"), "OK")

    def test_bridge_122_capture_needs_the_panel(self):
        """Without the panel (another application holds it), `capture` copies
        nothing and shows nothing."""
        claim = self.enterContext(open(self.surface_lock, "a+b"))
        fcntl.lockf(claim, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 1)
        self.enterContext(mock.patch.dict(os.environ, self.lm_environment()))
        self.script_app(
            "import socket\n"
            "print('panel=' + os.environ.get('NBT_PANEL', '-'), flush=True)\n"
            "os.write(3, b'R')\n"
            "c = socket.socket(fileno=20)\n"
            "c.send(bytes([1, 1, 0, 0])); d = c.recv(16); print('copy: %02x %d' % (d[1], d[2]), flush=True)\n"
            "c.send(bytes([1, 2, 1, 0])); d = c.recv(16); print('bar: %02x %d' % (d[1], d[2]), flush=True)\n"
            "os._exit(0)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.22\nbridge-uses=\nbridge-optional=hold,panel,capture\n")
        self.write_lm({"order": [256], "visible": {}, "windows": [1281, 1282, 1283]})
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "bar:" in self.app_log(), seconds=15)
        out = self.app_log()
        self.assertIn("panel=-", out)
        self.assertIn("copy: 81 1\n", out)
        self.assertIn("bar: 82 1\n", out)
        calls = (self.root / "lm.log").read_text() if (self.root / "lm.log").exists() else ""
        self.assertNotIn("dump", calls)
        self.assertNotIn("1283", calls)
        self.assertEqual(command("QUIT"), "OK")

    def panel_app(self, lm):
        """A `hold` and `panel` application that prints NBT_PANEL and writes the
        word in `word` (hold, peek, release) as its focus-hold request, with
        the fake LayerManager in `lm` (its windows the panel's)."""
        word = self.root / "word"
        self.script_app(
            "print('panel=' + os.environ.get('NBT_PANEL', '-'), flush=True)\n"
            "seen, n = '', 0\n"
            "while True:\n    os.write(3, b'R')\n"
            f"    try: w = open({str(word)!r}).read().strip()\n"
            "    except OSError: w = ''\n"
            "    if w and w != seen:\n"
            "        seen, n = w, n + 1\n"
            "        os.ftruncate(9, 0)\n"
            "        os.pwrite(9, b'%d %s\\n' % (n, w.encode()), 0)\n"
            "    time.sleep(0.05)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.17\nbridge-uses=\nbridge-optional=hold,panel\n")
        self.write_lm(lm)
        return word

    def write_lm(self, lm):
        state = self.root / "lm.json"
        (self.root / "lm.next").write_text(json.dumps(lm))
        os.replace(self.root / "lm.next", state)

    def lm(self):
        return json.loads((self.root / "lm.json").read_text())

    def lm_environment(self):
        return {"NBT_TEST_LAYER_MANAGER": str(FAKE_LM),
                "NBT_FAKE_LM_STATE": str(self.root / "lm.json"),
                "NBT_FAKE_LM_LOG": str(self.root / "lm.log")}

    def test_wal_projection_yields_to_camera_and_releases_only_its_window(self):
        from test_car_screen import TABLE, fake_wal, notice, table_text
        word = self.panel_app({})
        picture = 0x1282
        windows = TABLE + [(picture, picture, False)]
        env = fake_wal(self.root, windows)
        env["NBT_TEST_PLATFORM"] = "qnx6.5-x86"
        log = Path(env["NBT_FAKE_WAL_LOG"])
        table = Path(env["NBT_FAKE_WAL_TABLE"])
        def count(action):
            return log.read_text().splitlines().count(f"{picture} visible {action}") if log.exists() else 0
        with mock.patch.dict(os.environ, env):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "panel=1282,0,0" in self.app_log())
            word.write_text("hold")
            self.wait_for(lambda: count(1) == 1)
            table.write_text(table_text([(i, z, v or i == 0x400) for i, z, v in windows]))
            notice(env["NBT_TEST_WAL_EVENTS"], "visibility changed 1024=EARLYVIDEO: 0 => 1")
            self.wait_for(lambda: count(0) >= 1)
            time.sleep(0.35)
            self.assertEqual(count(1), 1)
            table.write_text(table_text(windows))
            notice(env["NBT_TEST_WAL_EVENTS"], "visibility changed 1024=EARLYVIDEO: 1 => 0")
            self.wait_for(lambda: count(1) == 2)
            before = count(0)
            word.write_text("release")
            self.wait_for(lambda: count(0) > before)
            for other in (0x1290, 0x1291, 0x400, 0x41c):
                self.assertNotIn(f"{other} visible", log.read_text())

    def test_bridge_117_panel_composed_as_the_hold_request_says(self):
        """Bridge 1.17: an application with `hold` and `panel` gets NBT_PANEL
        (byte 1 of the surface lock, for its host's life) and its host composes
        layer 0x80000000 as its request says: `hold` the overlay over the
        picture with 256 hidden, `peek` the bar between them and 256 behind,
        `release` 256 alone again. The manager's window keeps the layer; when
        the application stops, iDrive has the panel back first."""
        word = self.panel_app({"order": [256], "visible": {}, "windows": [1281, 1282, 1283]})
        debug = self.debug_log()
        with mock.patch.dict(os.environ, self.lm_environment()):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "panel=1282,1281,1283" in self.app_log())
            host = lock_holder(self.host_lock)
            self.assertEqual(byte_lock_holder(self.surface_lock, 1), host)
            self.assertEqual(byte_lock_holder(self.surface_lock, 0), 0)  # no NBT_SURFACE
            self.assertEqual(self.lm()["order"], [256])  # nothing asked yet

            word.write_text("hold")
            self.wait_for(lambda: self.lm()["order"] == [0x501, 0x502] and
                          self.lm()["visible"].get("256") == 0)
            self.assertEqual(self.lm()["visible"].get("1282"), 1)
            self.assertEqual(self.lm()["visible"].get("1281"), 1)
            calls = [line.split(" ", 1)[1] for line in
                     (self.root / "lm.log").read_text().splitlines()]
            # The picture up before the order changes, 256 down after: no empty panel.
            self.assertLess(calls.index("set surface 1282 visibility 1"),
                            calls.index("set layer 0x80000000 render order 0x501,0x502"))
            self.assertLess(calls.index("set layer 0x80000000 render order 0x501,0x502"),
                            calls.index("set surface 256 visibility 0"))
            self.assertIn("set surface 1282 source region 0 0 1440 540", calls)

            word.write_text("peek")
            self.wait_for(lambda: "panel shown under iDrive's favourites bar (" in debug.read_text())
            self.assertEqual(self.lm()["order"], [0x501, 0x503, 0x502, 256])
            self.assertEqual(self.lm()["visible"].get("256"), 1)

            # The manager's window took the layer: it keeps it.
            self.write_lm(dict(self.lm(), order=[1290]))
            word.write_text("hold")
            self.wait_for(lambda: "the manager's window has the screen" in debug.read_text())
            time.sleep(1.2)
            self.assertEqual(self.lm()["order"], [1290])
            self.write_lm(dict(self.lm(), order=[256]))
            self.wait_for(lambda: self.lm()["order"] == [0x501, 0x502])

            word.write_text("release")
            self.wait_for(lambda: self.lm()["order"] == [256] and
                          self.lm()["visible"].get("256") == 1 and
                          self.lm()["visible"].get("1282") == 0)
            self.assertEqual(self.lm()["visible"].get("1281"), 1)  # out of the order, up for good

            # The application made its windows again: their surfaces start over.
            self.write_lm(dict(self.lm(), native={"1282": 5000, "1281": 5001},
                               visible=dict(self.lm()["visible"], **{"1281": 0})))
            word.write_text("hold")
            self.wait_for(lambda: self.lm()["order"] == [0x501, 0x502])
            self.assertEqual(self.lm()["visible"].get("1281"), 1)
            calls = [line.split(" ", 1)[1] for line in
                     (self.root / "lm.log").read_text().splitlines()]
            self.assertEqual(calls.count("set surface 1282 source region 0 0 1440 540"), 2)
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: not lock_holder(self.host_lock))
            self.assertEqual(self.lm()["order"], [256])
            self.assertEqual(self.lm()["visible"].get("256"), 1)
            self.assertEqual(self.lm()["visible"].get("1282"), 0)
            self.assertEqual(command("QUIT"), "OK")

    def test_bridge_117_panel_goes_on_without_an_overlay_layer_manager_refuses(self):
        """An overlay LayerManager leaves out of the order: the picture alone,
        for the rest of the run; nothing composed before the picture's window
        is bound."""
        word = self.panel_app({"order": [256], "visible": {}, "windows": [1281, 1282],
                               "bound_after": 3, "unplaceable": [1281]})
        with mock.patch.dict(os.environ, self.lm_environment()):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            word.write_text("hold")
            self.wait_for(lambda: self.lm()["order"] == [0x502] and
                          self.lm()["visible"].get("256") == 0)
            time.sleep(0.5)
            self.assertEqual(self.lm()["order"], [0x502])
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: self.lm()["order"] == [256])
            self.assertEqual(command("QUIT"), "OK")

    def test_bridge_116_microphone_reaches_a_held_app_only_on_screen(self):
        """Bridge 1.16 `mic`: an application that holds iDrive asks for the
        microphone on fd 13; the host connects to the mixer ("NBTMIXM") and
        relays what it records only while iDrive is held for the
        application, and lets it go (the mixer stops recording) otherwise."""
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % listener.getsockname()[1]
        listener.close()
        marks = Path(self.tmp.name) / "mixer-mic"
        runner = Path(self.tmp.name) / "runner"
        runner.write_text("#!/usr/bin/python3\n"
                          "import socket, struct, sys, threading, time\n"
                          f"marks = {str(marks)!r}\n"
                          "def note(text):\n"
                          "    with open(marks, 'a') as out:\n        out.write(text + '\\n')\n"
                          "host, port = sys.argv[2].rsplit(':', 1)\n"
                          "s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)\n"
                          "s.bind((host, int(port))); s.listen(4)\n"
                          "def serve(c):\n"
                          "    hello = c.recv(8)\n"
                          "    if hello == b'NBTMIXH\\n':\n"
                          "        c.sendall(b'NBTMIXH 1\\n'); c.recv(1); return\n"
                          "    if hello != b'NBTMIXM\\n':\n        c.close(); return\n"
                          "    note('mic on'); c.sendall(b'NBTMIXM 16000\\n')\n"
                          "    try:\n"
                          "        while True:\n"
                          "            c.sendall(b'M\\x00\\x08\\x00' + struct.pack('<4h', 1, -2, 3, -4))\n"
                          "            time.sleep(0.05)\n"
                          "    except OSError:\n        note('mic off')\n"
                          "while True:\n"
                          "    c, _ = s.accept()\n"
                          "    threading.Thread(target=serve, args=(c,), daemon=True).start()\n")
        runner.chmod(0o700)
        self.trace = self.root / "app-events"
        self.trace.write_text("")
        program = r"""#!/usr/bin/python3
import fcntl, os, signal, socket, struct, time
path = @LOG@
stopping = False
def event(text):
    with open(path, "a") as output:
        output.write(text + "\n")
def stop(number, frame):
    global stopping
    stopping = True
signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGUSR1, lambda n, f: None)
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
event("mic=" + os.environ.get("NBT_MIC_FD", "absent"))
mic = socket.socket(fileno=13)
mic.setblocking(False)
mic.send(b"m\x01\x01\x00")
os.pwrite(9, b"1 hold\n", 0)
last, shown = 0, None
while not stopping:
    now = time.monotonic()
    if now - last >= 0.5:
        os.write(3, b"R")
        last = now
    while True:
        try:
            r = mic.recv(8192)
        except BlockingIOError:
            break
        on, reason, rate, samples = r[2], r[3], *struct.unpack_from("<HH", r, 4)
        if samples:
            if shown != "samples":
                event("samples %d %s" % (samples, struct.unpack_from("<%dh" % samples, r, 12)))
                shown = "samples"
        else:
            event("state %d %d %d" % (on, reason, rate))
            shown = None
    time.sleep(0.01)
event("exit")
""".replace("@LOG@", repr(str(self.trace)))
        active = self.root / "apps/test/bin/app"
        active.write_text(program)
        active.chmod(0o700)
        (self.root / "state/test/installed").write_text(
            "NBTSTATE2\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            f"version=v1\nsha256={hashlib.sha256(active.read_bytes()).hexdigest()}\n"
            "bridge=1.16\nbridge-uses=\nbridge-optional=hold,mic\n")
        answer = self.root / "nbt-bridge1-test.hmi"
        answer.write_text("%d aside\n" % int(time.monotonic() * 1000 - 60000))

        def noted():
            return marks.read_text().splitlines() if marks.exists() else []

        with mock.patch.dict(os.environ, {"NBT_TEST_RUNNER": str(runner),
                                          "NBT_TEST_MIXER_ADDRESS": address}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "state 0 1 0" in self.events())  # asked, not on screen
            self.assertIn("mic=13", self.events())
            time.sleep(0.5)
            self.assertEqual(noted(), [])  # nothing records
            answer.write_text("%d held\n" % int(time.monotonic() * 1000 + 1000))
            self.wait_for(lambda: "samples 4 (1, -2, 3, -4)" in self.events())
            self.assertIn("state 1 0 16000", self.events())
            self.assertEqual(noted(), ["mic on"])
            answer.write_text("%d aside\n" % int(time.monotonic() * 1000 + 2000))
            self.wait_for(lambda: self.events()[-1] == "state 0 1 0")
            self.wait_for(lambda: noted() == ["mic on", "mic off"])
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: "exit" in self.events())
            self.assertEqual(command("QUIT"), "OK")
        subprocess.run(["pkill", "-f", f"{runner} --mixer"], check=False)

    def test_bridge_19_companion_page_and_events_reach_the_phone(self):
        """Bridge 1.9 `companion` (docs/companion-bridge.md): the application
        writes its page on fd 11, a paired phone reads it and sends events,
        which the application reads from NBT_COMPANION_EVENTS; both files go
        when it ends."""
        self.script_app(
            "print('fd=%s events=%s' % (os.environ.get('NBT_COMPANION_FD', 'absent'),\n"
            "      os.environ.get('NBT_COMPANION_EVENTS', 'absent')), flush=True)\n"
            "os.write(3, b'R')\n"
            "page = b'7\\ntitle\\tHello\\nbutton\\tgo\\tGo\\n'\n"
            "os.pwrite(11, page, 0)\nos.ftruncate(11, len(page))\n"
            "seen = ''\n"
            "while True:\n    time.sleep(0.2)\n    os.write(3, b'R')\n"
            "    try:\n        text = open(os.environ['NBT_COMPANION_EVENTS']).read()\n"
            "    except OSError:\n        continue\n"
            "    if text != seen:\n        seen = text\n        print('events=' + repr(text), flush=True)\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE2\n")
        (self.root / "state/test/installed").write_text(
            record + "bridge=1.9\nbridge-uses=\nbridge-optional=companion\n")
        _, command = self.worker()
        from phone_client import SoftwarePhone
        host = command("SESSION lo 0").split("\t")[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(command, host)
        page = lambda body=b"test\n": phone.request(host, "POST", "/v1/companion", body)
        event = lambda body: phone.request(host, "POST", "/v1/companion/event", body)
        self.assertEqual(page(), (200, b"COMPANION\toff\n"))
        self.assertEqual(event(b"test\tgo\t\n")[0], 409)
        self.assertEqual(command("START test"), "OK")
        ready = b"COMPANION\tready\n7\ntitle\tHello\nbutton\tgo\tGo\n"
        self.wait_for(lambda: page() == (200, ready))
        self.assertIn(f"fd=11 events={self.root}/nbt-bridge1-test.events", self.app_log())
        self.assertEqual(event(b"test\tgo\t\n"), (200, b"OK\n"))
        self.assertEqual(event(b"test\tmode\tfast\n"), (200, b"OK\n"))
        self.wait_for(lambda: "events='1\\tgo\\t\\n2\\tmode\\tfast\\n'" in self.app_log())
        for bad in (b"test\tGo\t\n", b"test\tgo\n", b"test\tgo\ta,b\n", b"test\tgo\t\x01\n",
                    b"manager\tgo\t\n", b"test\n", b""):
            self.assertEqual(event(bad)[0], 400, bad)
        self.assertEqual(event(b"missing\tgo\t\n")[0], 404)
        self.assertEqual(page(b"missing\n")[0], 404)
        self.assertEqual(page(b"test")[0], 400)
        for _ in range(16):
            self.assertEqual(event(b"test\tgo\t1\n")[0], 200)
        events = self.root / "nbt-bridge1-test.events"
        lines = events.read_text().splitlines()
        self.assertEqual((len(lines), lines[0], lines[-1]), (16, "3\tgo\t1", "18\tgo\t1"))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not (self.root / "nbt-bridge1-test.page").exists())
        self.assertFalse(events.exists())
        self.assertEqual(page(), (200, b"COMPANION\toff\n"))
        self.assertEqual(command("QUIT"), "OK")

    def test_the_audio_mixer_starts_once_and_is_named_to_the_application(self):
        """docs/audio-mixer.md: the host starts the release's nbt-runner as the
        mixer, with the application's environment, unless one answers, and
        names it in NBT_AUDIO_MIXER."""
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % listener.getsockname()[1]
        listener.close()
        marks = Path(self.tmp.name) / "mixer-starts"
        runner = Path(self.tmp.name) / "runner"
        runner.write_text("#!/usr/bin/python3\n"
                          "import os, socket, sys, time\n"
                          f"open({str(marks)!r}, 'a').write(' '.join(sys.argv[1:]) + ' ' + "
                          "os.environ.get('NBT_DATA_DIR', 'absent') + '\\n')\n"
                          "host, port = sys.argv[2].rsplit(':', 1)\n"
                          "s = socket.socket(); s.bind((host, int(port))); s.listen(4)\n"
                          "time.sleep(20)\n")
        runner.chmod(0o700)
        self.script_app("print('mixer=' + os.environ.get('NBT_AUDIO_MIXER', 'absent'), flush=True)\n"
                        "os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        with mock.patch.dict(os.environ, {"NBT_TEST_RUNNER": str(runner),
                                          "NBT_TEST_MIXER_ADDRESS": address}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: f"mixer={address}" in self.app_log())
            self.wait_for(lambda: marks.exists() and "--mixer" in marks.read_text())
            self.assertEqual(marks.read_text(), f"--mixer {address} {self.root / 'data/test'}\n")
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
            # Started again: the mixer answers, so none is started.
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: self.app_log().count(f"mixer={address}") == 2)
            self.assertEqual(marks.read_text().count("--mixer"), 1)
            self.assertEqual(command("STOP test"), "OK")
            self.assertEqual(command("QUIT"), "OK")
        subprocess.run(["pkill", "-f", f"{runner} --mixer"], check=False)

    def test_the_host_holds_the_mixer_while_its_application_runs(self):
        """docs/audio-mixer.md: the mixer ends 30 s after its last client, so the
        host holds it ("NBTMIXH") while its application runs, takes it again when
        the mixer went away, and lets it go when the application stops."""
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % listener.getsockname()[1]
        listener.close()
        marks = Path(self.tmp.name) / "mixer-holds"
        runner = Path(self.tmp.name) / "runner"
        runner.write_text("#!/usr/bin/python3\n"
                          "import socket, sys, threading\n"
                          f"marks = {str(marks)!r}\n"
                          "def note(text):\n"
                          "    with open(marks, 'a') as out:\n        out.write(text + '\\n')\n"
                          "host, port = sys.argv[2].rsplit(':', 1)\n"
                          "s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)\n"
                          "s.bind((host, int(port))); s.listen(4)\n"
                          "def serve(c):\n"
                          "    if c.recv(8) != b'NBTMIXH\\n':\n        c.close(); return\n"
                          "    c.sendall(b'NBTMIXH 1\\n'); note('held')\n"
                          "    if c.recv(1) == b'':\n        note('let go')\n"
                          "while True:\n"
                          "    c, _ = s.accept()\n"
                          "    threading.Thread(target=serve, args=(c,), daemon=True).start()\n")
        runner.chmod(0o700)
        self.script_app("os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")

        def noted():
            return marks.read_text().splitlines() if marks.exists() else []

        with mock.patch.dict(os.environ, {"NBT_TEST_RUNNER": str(runner),
                                          "NBT_TEST_MIXER_ADDRESS": address}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: noted() == ["held"])
            # The mixer went away: held again once one answers.
            subprocess.run(["pkill", "-f", f"{runner} --mixer"], check=False)
            time.sleep(0.5)
            revived = subprocess.Popen([str(runner), "--mixer", address])
            self.addCleanup(revived.wait)
            self.addCleanup(revived.kill)
            self.wait_for(lambda: noted() == ["held", "held"], seconds=10)
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: noted() == ["held", "held", "let go"])
            self.assertEqual(command("QUIT"), "OK")
        subprocess.run(["pkill", "-f", f"{runner} --mixer"], check=False)

    def test_a_stop_right_after_a_start_stops_the_application(self):
        """START answers once the application's host holds its lock, so a STOP
        sent at once finds it running and stops it. It used to answer
        "Application stopped" while the host came up, which then ran on and
        refused the next START ("ERR running")."""
        self.script_app("os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        _, command = self.worker()
        for _ in range(3):
            self.assertEqual(command("START test"), "OK")
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
            # Time for a host that was still coming up to hold its lock.
            time.sleep(0.5)
            self.assertEqual(lock_holder(self.host_lock), 0)
            self.assertEqual(lock_holder(self.lease), 0)
        self.assertEqual(command("QUIT"), "OK")

    def test_a_changed_audio_connection_starts_a_new_mixer_when_nobody_plays(self):
        """The mixer keeps the audio connection it was started with: after the
        Native audio setting changed, the host asks it to end ("NBTMIXE") and
        starts another, unless somebody still plays through it."""
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % listener.getsockname()[1]
        listener.close()
        marks = Path(self.tmp.name) / "mixer-starts"
        busy = Path(self.tmp.name) / "mixer-busy"
        runner = Path(self.tmp.name) / "runner"
        # A mixer counts once it listens: until then the host cannot see it.
        runner.write_text("#!/usr/bin/python3\n"
                          "import os, socket, sys\n"
                          "host, port = sys.argv[2].rsplit(':', 1)\n"
                          "s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)\n"
                          "s.bind((host, int(port))); s.listen(4)\n"
                          f"open({str(marks)!r}, 'a').write(os.environ.get('NBT_AUDIO_CONN', 'default') + '\\n')\n"
                          "while True:\n"
                          "    c, _ = s.accept()\n"
                          "    c.settimeout(0.5)\n"
                          "    try:\n        asked = c.recv(8)\n"
                          "    except OSError:\n        asked = b''\n"
                          "    if asked == b'NBTMIXE\\n':\n"
                          f"        stays = os.path.exists({str(busy)!r})\n"
                          "        c.sendall(b'NBTMIXE 0\\n' if stays else b'NBTMIXE 1\\n')\n"
                          "        if not stays:\n            sys.exit(0)\n"
                          "    c.close()\n")
        runner.chmod(0o700)
        self.script_app("os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        route = Path(self.tmp.name) / "mixer-route"

        def cycle(command, starts):
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: marks.exists() and marks.read_text().splitlines() == starts)
            self.assertEqual(command("STOP test"), "OK")
            self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")

        self.addCleanup(subprocess.run, ["pkill", "-f", f"{runner} --mixer"], check=False)
        with mock.patch.dict(os.environ, {"NBT_TEST_RUNNER": str(runner),
                                          "NBT_TEST_MIXER_ADDRESS": address,
                                          "NBT_TEST_MIXER_ROUTE": str(route)}):
            _, command = self.worker()
            cycle(command, ["default"])
            cycle(command, ["default"])  # the same connection: the mixer stays
            self.assertEqual(command("SET manager native_audio media"), "OK")
            cycle(command, ["default", "0x1d0"])
            self.assertEqual(route.read_text(), "0x1d0\n")
            # Somebody still plays through it: it stays, with its connection.
            busy.write_text("")
            self.assertEqual(command("SET manager native_audio interrupt"), "OK")
            cycle(command, ["default", "0x1d0"])
            busy.unlink()
            cycle(command, ["default", "0x1d0", "default"])
            self.assertEqual(command("QUIT"), "OK")

    def test_native_audio_media_names_the_connection(self):
        """The manager's native_audio setting: `media` gives a user launch
        NBT_AUDIO_CONN=0x1d0 (the media player's online stream source) and
        NBT_AUDIO_A2I=input_stereo_0 (the io-amp input it plays) and the note the
        capture shim hides that connection from iDrive by, with the table the
        shim publishes; `interrupt`, the default, leaves the application's own
        default."""
        self.script_app("print('conn=' + os.environ.get('NBT_AUDIO_CONN', 'absent') + ' input=' + "
                        "os.environ.get('NBT_AUDIO_A2I', 'absent') + ' note=' + "
                        "os.environ.get('NBT_AUDIO_ROUTE_NOTE', 'absent') + ' table=' + "
                        "os.environ.get('NBT_AUDIO_TABLE', 'absent'), flush=True)\n"
                        "os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        no_shim = self.root / "no-shim"
        os.environ["NBT_TEST_NO_SHIM"] = str(no_shim)
        self.addCleanup(os.environ.pop, "NBT_TEST_NO_SHIM", None)
        _, command = self.worker()
        row = "native_audio|Native audio|%s|interrupt,media"
        self.assertIn(row % "interrupt", command("SETTINGS manager"))
        self.assertEqual(command("SET manager native_audio media"), "OK")
        self.assertEqual((self.root / "manager/native-audio").read_text(), "media\n")
        self.assertIn(row % "media", command("SETTINGS manager"))
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "conn=0x1d0 input=input_stereo_0 note=/dev/shmem/nbt-audio-route "
                      "table=/dev/shmem/nbt-audio-table" in self.app_log())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        # A start of iDrive without the capture shim: nothing would hide the
        # media connection, so the launch gets the interrupt input.
        no_shim.touch()
        before = len(self.app_log())
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "conn=absent input=absent note=absent table=absent"
                      in self.app_log()[before:])
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        no_shim.unlink()
        self.assertNotEqual(command("SET manager native_audio browser"), "OK")
        self.assertEqual(command("SET manager native_audio interrupt"), "OK")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "conn=absent input=absent note=absent table=absent" in self.app_log())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_native_audio_media_on_the_original_nbt_keeps_the_interrupt_input(self):
        """The original NBT has no capture shim (docs/original-nbt.md): nothing
        would hide the media connection from iDrive, so `media` gives a launch
        the interrupt input there, without looking for iDrive's libraries."""
        self.script_app("print('conn=' + os.environ.get('NBT_AUDIO_CONN', 'absent') + ' note=' + "
                        "os.environ.get('NBT_AUDIO_ROUTE_NOTE', 'absent'), flush=True)\n"
                        "os.write(3, b'R')\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        os.environ["NBT_TEST_PLATFORM"] = "qnx6.5-x86"
        self.addCleanup(os.environ.pop, "NBT_TEST_PLATFORM", None)
        os.environ["NBT_TEST_NO_SHIM"] = str(self.root / "no-shim")  # absent: Evo would build it
        self.addCleanup(os.environ.pop, "NBT_TEST_NO_SHIM", None)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("SET manager native_audio media"), "OK")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "conn=absent note=absent" in self.app_log())
        self.wait_for(lambda: "native audio: no capture shim" in debug.read_text())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

    def test_output_and_a_crash_reach_the_application_log(self):
        self.script_app("print('hello from stdout', flush=True)\n"
                        "print('hello from stderr', file=sys.stderr)\n"
                        "os.write(3, b'R')\n"
                        "time.sleep(0.3)\n"
                        "os.kill(os.getpid(), signal.SIGSEGV)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "ended by signal" in self.app_log())
        lines = self.app_log().splitlines()
        self.assertRegex(lines[0], r"^--- \d{4}-\d\d-\d\d \d\d:\d\d:\d\d started v1 \(pid \d+\)$")
        self.assertIn("hello from stdout", lines)
        self.assertIn("hello from stderr", lines)
        self.assertRegex(lines[-1], r"ended by signal 11 \(SIGSEGV, invalid memory access\)$")
        self.assertEqual((self.root / "state/test/output.log").stat().st_mode & 0o777, 0o600)
        # Exercise the producer and signed HTTP reader together, not a seeded log file.
        from phone_client import SoftwarePhone
        host = command("SESSION lo 0").split("\t")[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(command, host)
        self.assertEqual(phone.request(host, "POST", "/v1/logs/app", b"test\n"),
                         (200, self.app_log().encode()))
        self.assertEqual(command("QUIT"), "OK")

    def test_a_crash_leaves_a_report_a_phone_reads_and_clears(self):
        # PROTOCOL.md, "Crash reports": a file of its own, kept after later runs.
        sloginfo = Path(self.tmp.name) / "sloginfo"
        sloginfo.write_text("#!/bin/sh\n"
                            "echo 'Nov 22 14:03:10 2 14 0 something else'\n"
                            "echo 'Nov 22 14:03:11 2 14 0 run fault pid 4242 tid 1 why 11 what 1 "
                            "ip 0x8104 /var/opt/nbt-manager/apps/test/bin/app'\n"
                            "echo 'Nov 22 14:03:12 2 14 0 and more'\n")
        sloginfo.chmod(0o700)
        self.script_app("print('before the crash', flush=True)\n"
                        "os.write(3, b'R')\n"
                        "time.sleep(0.3)\n"
                        "sys.stderr.write('[test] FATAL sig=11 pc=0x8104\\n')\n"
                        "sys.stderr.flush()\n"
                        "os.kill(os.getpid(), signal.SIGSEGV)\n")
        car = self.root.parent / "car"  # the head unit's build (nbt/log/head_unit.hpp)
        (car / "opt/sys/etc").mkdir(parents=True)
        (car / "opt/sys/etc/nbt_version.txt").write_bytes(b"NBTevo_Y21432J\r\n")
        with mock.patch.dict(os.environ, {"NBT_TEST_SLOGINFO": str(sloginfo),
                                          "NBT_TEST_CAR_ROOT": str(car)}):
            _, command = self.worker()
        report = self.root / "state/test/crash.0"
        began = time.monotonic()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: report.exists() and "fault lines" in report.read_text())
        took = time.monotonic() - began  # a busy machine is slower than the 0.3 s it runs
        text = report.read_text()
        header, _, body = text.partition("\n\n")
        fields = header.splitlines()
        self.assertEqual(fields[:5], ["NBT Manager crash report", "Application: test", "Version: v1",
                                      "Sequence: 1", "Report: 1"])
        self.assertRegex(fields[5], r"^Time: \d{4}-\d\d-\d\d \d\d:\d\d:\d\d$")
        self.assertEqual(fields[6], "Started: by hand")
        self.assertRegex(fields[7], r"^Process: \d+$")
        self.assertRegex(fields[8], r"^Ran: \d+\.\d s$")
        self.assertTrue(0.3 <= float(fields[8].split()[1]) <= took, (fields[8], took))
        self.assertEqual(fields[9], "Ended: ended by signal 11 (SIGSEGV, invalid memory access)")
        # The car's random id, kept for the next reports (PROTOCOL.md, "Crash reports").
        car_id = (self.root / "state/manager/car-id").read_text()
        self.assertRegex(car_id, r"^[0-9a-f]{32}\n$")
        self.assertEqual(fields[10], "Firmware: NBTevo_Y21432J")
        self.assertEqual(fields[11], "Car ID: " + car_id.strip())
        self.assertEqual(len(fields), 12, fields)
        output, _, system = body.partition("\n\n")
        self.assertIn("before the crash", output.splitlines())
        self.assertIn("[test] FATAL sig=11 pc=0x8104", output.splitlines())
        self.assertRegex(output.splitlines()[1], r"started v1 \(pid \d+\)$")
        self.assertEqual(system.splitlines(), [
            "The system log's newest fault lines (sloginfo, any process):",
            "Nov 22 14:03:11 2 14 0 run fault pid 4242 tid 1 why 11 what 1 ip 0x8104 "
            "/var/opt/nbt-manager/apps/test/bin/app"])
        from phone_client import SoftwarePhone
        host = command("SESSION lo 0").split("\t")[1]
        phone = SoftwarePhone(self.tmp.name)
        phone.pair(command, host)
        time_line = next(f for f in fields if f.startswith("Time: "))[6:]
        listed = ("CRASHES\t1\ntest\t0\t1\t%s\tv1\tended by signal 11 (SIGSEGV, invalid memory access)\n"
                  % time_line).encode()
        self.assertEqual(phone.request(host, "POST", "/v1/crashes"), (200, listed))
        self.assertEqual(phone.request(host, "POST", "/v1/crashes", b"test\n"), (200, listed))
        self.assertEqual(phone.request(host, "POST", "/v1/crashes", b"manager\n"), (200, b"CRASHES\t0\n"))
        self.assertEqual(phone.request(host, "POST", "/v1/crashes/read", b"test\t0\n"),
                         (200, report.read_bytes()))
        self.assertEqual(phone.request(host, "POST", "/v1/crashes/read", b"test\t1\n")[0], 409)
        for body in (b"test\t5\n", b"test\t0", b"missing\t0\n", b"../x\t0\n", b"test\n", b""):
            self.assertEqual(phone.request(host, "POST", "/v1/crashes/read", body)[0], 400, body)
        for body in (b"missing\n", b"test", b"x\ty\n"):
            self.assertEqual(phone.request(host, "POST", "/v1/crashes", body)[0], 400, body)
            self.assertEqual(phone.request(host, "POST", "/v1/crashes/clear", body)[0], 400, body)
        self.assertEqual(phone.request(host, "POST", "/v1/crashes/clear", b"test\n"), (200, b"OK\n"))
        self.assertFalse(report.exists())
        self.assertEqual(phone.request(host, "POST", "/v1/crashes"), (200, b"CRASHES\t0\n"))
        # The application's own log is untouched by both.
        self.assertIn("before the crash", self.app_log())
        self.assertEqual(command("QUIT"), "OK")

    def test_an_ordinary_exit_leaves_no_crash_report(self):
        self.script_app("os.write(3, b'R')\nsys.exit(3)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "exited with status 3" in self.app_log())
        self.assertEqual(sorted(p.name for p in (self.root / "state/test").glob("crash*")), [])
        self.assertEqual(command("QUIT"), "OK")

    def debug_log(self):
        debug = self.root / "manager/debug.log"
        (self.root / "manager").mkdir(mode=0o700, exist_ok=True)
        if not debug.exists():
            debug.touch(mode=0o600)
        return debug

    def test_an_unwritable_application_log_is_explained_in_the_debug_log(self):
        # dev74 in the car: "application log open failed (errno 89)" and
        # nothing else. A log that cannot be a file is said so, with how the
        # application ended, since that note was in the log that failed.
        debug = self.debug_log()
        log = self.root / "state/test/output.log"
        log.unlink(missing_ok=True)
        log.mkdir(mode=0o700)
        self.script_app("os.write(3, b'R')\nsys.exit(3)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "application exited" in debug.read_text())
        text = debug.read_text()
        self.assertRegex(text, r"host test: application log \S+/state/test/output.log: checked open "
                               r"failed \(errno \d+\); not a regular file \(mode 40700\)")
        self.assertIn("host test: application log open failed", text)
        self.assertIn("host test: application exited (status 3, signal 0, fault 0)", text)
        self.assertEqual(command("QUIT"), "OK")

    def test_the_application_log_does_not_depend_on_the_checked_open(self):
        # dev74/dev75 in the car: the checked open failed on every start, for a
        # cause not established. A plain append open takes over.
        debug = self.debug_log()
        self.script_app("print('hello from the app', flush=True)\nos.write(3, b'R')\nsys.exit(0)\n")
        with mock.patch.dict(os.environ, {"NBT_TEST_APP_LOG_CHECKED_FAILS": "1"}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "exited with status 0" in self.app_log())
        self.assertIn("hello from the app", self.app_log())
        self.assertRegex(debug.read_text(), r"host test: application log \S+/output.log: checked open "
                                            r"failed \(errno \d+\); opened with a plain append open")
        self.assertEqual((self.root / "state/test/output.log").stat().st_mode & 0o777, 0o600)
        self.assertEqual(command("QUIT"), "OK")

    def test_the_application_log_without_append_mode_writes_at_the_end(self):
        # If O_APPEND is refused too, each write seeks to the end: a log
        # emptied meanwhile (the phone's Clear) gets no hole of zero bytes.
        debug = self.debug_log()
        self.script_app("print('before', flush=True)\nos.write(3, b'R')\ntime.sleep(1.5)\n"
                        "print('after', flush=True)\nsys.exit(0)\n")
        with mock.patch.dict(os.environ, {"NBT_TEST_APP_LOG_CHECKED_FAILS": "1",
                                          "NBT_TEST_APP_LOG_NO_APPEND": "1"}):
            _, command = self.worker()
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: "before" in self.app_log())
            os.truncate(self.root / "state/test/output.log", 0)
            self.wait_for(lambda: "exited with status 0" in self.app_log())
        data = (self.root / "state/test/output.log").read_bytes()
        self.assertNotIn(b"\0", data)
        self.assertTrue(data.startswith(b"after\n"), data)
        self.assertIn("opened with a plain write open", debug.read_text())
        self.assertEqual(command("QUIT"), "OK")

    def test_what_an_application_writes_as_it_stops_is_kept(self):
        # dev122: Android Auto's adapter copies its daemon's log as it ends;
        # the host stopped reading, the pipe filled and the end was lost.
        self.script_app(
            "import signal\n"
            "def stop(number, frame):\n"
            "    for i in range(1400):\n"  # beyond a Linux pipe's 64 KiB
            "        print('closing line %04d ' % i + 'x' * 40)\n"
            "    print('LAST LINE', flush=True)\n"
            "    sys.exit(0)\n"
            "signal.signal(signal.SIGTERM, stop)\n"
            "while True:\n    os.write(3, b'R')\n    time.sleep(0.5)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "stopped by the manager" in self.app_log())
        self.assertIn("closing line 1399", self.app_log())
        self.assertIn("LAST LINE", self.app_log())
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_an_application_its_host_left_waiting_is_not_stopped_as_silent(self):
        # Car, 0.40.4 to 0.44.0: a host held up in its loop (a slow fsync, a
        # call to iDrive) dated the heartbeats read after it too early and
        # stopped applications as silent. Away more than 1 s, the host gives
        # the application its 3 s again; a silent one is still stopped.
        stall = Path(self.tmp.name) / "stall"
        previous = os.environ.get("NBT_TEST_HOST_STALL")
        os.environ["NBT_TEST_HOST_STALL"] = str(stall)
        self.addCleanup(lambda: os.environ.__setitem__("NBT_TEST_HOST_STALL", previous)
                        if previous is not None else os.environ.pop("NBT_TEST_HOST_STALL", None))
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.script_app(
            f"stall = {str(stall)!r}\n"
            "for i in range(5):\n    os.write(3, b'R')\n    time.sleep(0.25)\n"
            "with open(stall + '.next', 'w') as f:\n    f.write('3500')\n"
            "os.write(3, b'R')\n"
            "os.rename(stall + '.next', stall)\n"  # the host stalls 3.5 s within 0.2 s
            "time.sleep(5.0)\n"                    # silent all along, and 1.5 s after
            "for i in range(8):\n    os.write(3, b'R')\n    time.sleep(0.25)\n"
            "print('still running', flush=True)\n"
            "time.sleep(30)\n")                     # silent for good
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "still running" in self.app_log(), seconds=20)
        self.assertFalse(stall.exists())
        self.assertNotIn("stopped:", self.app_log())
        self.assertRegex(debug.read_text(), r"host test: away (3[5-9]|4[0-9])[0-9]{2} ms")
        self.wait_for(lambda: "stopped: no heartbeat ('R' on fd 3) for 3 s" in self.app_log(),
                      seconds=10)
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_the_time_to_signal_ready_counts_from_the_spawn(self):
        # Car, 0.40.4: services restarted after a slow prepare were stopped as
        # not ready 0.2 s after they started; the time now counts from the spawn.
        previous = os.environ.get("NBT_TEST_HOST_PREPARE_MS")
        os.environ["NBT_TEST_HOST_PREPARE_MS"] = "3000"
        self.addCleanup(lambda: os.environ.__setitem__("NBT_TEST_HOST_PREPARE_MS", previous)
                        if previous is not None else os.environ.pop("NBT_TEST_HOST_PREPARE_MS", None))
        self.script_app("time.sleep(3.0)\n"
                        "os.write(3, b'R')\n"
                        "print('ready after 3 s', flush=True)\n"
                        "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "ready after 3 s" in self.app_log(), seconds=12)
        time.sleep(1.0)
        self.assertNotIn("stopped:", self.app_log())
        self.assertTrue(app_holder(self.lease))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "stopped by the manager" in self.app_log())
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_an_application_that_starts_slowly_runs_and_counts_no_fault(self):
        # Its files read from a disk that stood still: ended after 5 s, and blocked at the third
        # time (crash-intake #17, #26, #29, #34, #35).
        self.script_app("time.sleep(7.0)\n"
                        "print('ready after 7 s', flush=True)\n"
                        "while True:\n    os.write(3, b'R')\n    time.sleep(0.5)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "ready after 7 s" in self.app_log(), seconds=12)
        time.sleep(1.0)
        self.assertNotIn("stopped:", self.app_log())
        self.assertTrue(app_holder(self.lease))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("QUIT"), "OK")

    def test_a_broken_contract_and_a_stop_are_explained(self):
        self.script_app("print('starting, but never ready', flush=True)\ntime.sleep(30)\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "stopped:" in self.app_log(), seconds=25)
        self.assertIn("starting, but never ready", self.app_log())
        self.assertIn("it did not signal ready (write 'R' to fd 3) within 15 s", self.app_log())
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        # A healthy application the manager stops, then one that exits.
        self.script_app("while True:\n    os.write(3, b'R')\n    time.sleep(0.5)\n")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: "stopped by the manager" in self.app_log())
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.script_app("os.write(3, b'R')\nsys.exit(4)\n")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "exited with status 4" in self.app_log())
        self.assertEqual(command("QUIT"), "OK")

    def test_the_application_log_is_bounded(self):
        # 200 KiB of output: the log keeps the newest, in two files of at most 64 KiB.
        self.script_app("os.write(3, b'R')\n"
                        "for i in range(2000):\n"
                        "    sys.stdout.write('line %05d %s\\n' % (i, 'x' * 90))\n"
                        "sys.stdout.flush()\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "exited with status 0" in self.app_log())
        current = self.root / "state/test/output.log"
        old = self.root / "state/test/output.log.1"
        self.assertLessEqual(current.stat().st_size, 64 * 1024)
        self.assertLessEqual(old.stat().st_size, 64 * 1024)
        self.assertIn("line 01999", current.read_text())
        self.assertNotIn("line 00000", old.read_text() + current.read_text())
        self.assertEqual(command("QUIT"), "OK")

    def test_fault_quarantine_blocks_repeat_failures_and_unblocks(self):
        # Three consecutive early crashes quarantine the application; UNBLOCK clears it.
        self.script_app("os.write(3, b'R')\n"
                        "os.kill(os.getpid(), signal.SIGSEGV)\n")
        _, command = self.worker()
        guard = self.root / "state/test/fault-guard"
        for expected in (1, 2, 3):
            self.assertEqual(command("START test"), "OK")
            self.wait_for(lambda: f"faults={expected}\n" in (guard.read_text() if guard.exists() else ""))
            self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertEqual(command("START test"), "ERR quarantined")
        self.assertEqual(command("UNBLOCK test"), "OK")
        self.assertIn("faults=0\n", guard.read_text())
        # Forced fault-stop also increments the fault counter, while healthy running clears it.
        self.script_app("while True:\n    os.write(3, b'R')\n    time.sleep(0.5)\n")
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: app_holder(self.lease))
        self.assertEqual(command("STOP test fault"), "OK")
        self.wait_for(lambda: command("RUNNING") == "RUNNING\t0")
        self.assertIn("faults=1\n", guard.read_text())
        self.assertEqual(command("QUIT"), "OK")

    def test_diag_gateway_search_respects_budget_and_aborts_on_stop(self):
        import re
        import threading

        def open_silent(hosts):
            socks = []
            conns = []
            running = [True]
            port = 0
            for host in hosts:
                s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                s.bind((host, port))
                s.listen(4)
                if port == 0:
                    port = s.getsockname()[1]
                socks.append(s)

                def accept_loop(sock=s):
                    while running[0]:
                        try:
                            c, _ = sock.accept()
                            conns.append(c)
                        except OSError:
                            return

                threading.Thread(target=accept_loop, daemon=True).start()

            def close_all():
                running[0] = False
                for s in socks:
                    s.close()
                for c in conns:
                    try:
                        c.close()
                    except OSError:
                        pass

            self.addCleanup(close_all)
            return port

        # 1. Five silent neighbours: overall findGateway() stalls at its budget instead of >15 s.
        hosts = ["127.0.0.2", "127.0.0.3", "127.0.0.4", "127.0.0.5", "127.0.0.6"]
        port = open_silent(hosts)
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{port}",
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan73=127.0.0.1," + ",".join(hosts)}))
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "t0 = time.monotonic()\n"
            "link.send(bytes([1, 0x12]) + struct.pack('<HH', 1, 0) + bytes.fromhex('22f40c'))\n"
            "reply = link.recv(8192)\n"
            "ms = int((time.monotonic() - t0) * 1000)\n"
            "print('done %d status %d' % (ms, reply[4]), flush=True)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += "bridge=1.8\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:read\n"
        (self.root / "state/test/installed").write_text(record)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "done " in self.app_log(), seconds=6)
        match = re.search(r"done (\d+) status (\d+)", self.app_log())
        self.assertIsNotNone(match, self.app_log())
        self.assertEqual(int(match.group(2)), 3)
        self.assertLess(int(match.group(1)), 3500)
        self.assertIn("gateway search budget exhausted", debug.read_text())
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped")
        self.assertEqual(command("QUIT"), "OK")

        # 2. Stopping the application aborts an in-flight gateway search immediately.
        port2 = open_silent(["127.0.0.20"])
        self.enterContext(mock.patch.dict(os.environ, {
            "NBT_DIAG_GATEWAY": f"127.0.0.9:{port2}",
            "NBT_TEST_DIAG_LINK": "",
            "NBT_TEST_DIAG_LINKS": "vlan73=127.0.0.1,127.0.0.20"}))
        self.script_app(
            "import socket, struct\n"
            "os.write(3, b'R')\n"
            "link = socket.socket(fileno=10)\n"
            "print('asking', flush=True)\n"
            "link.send(bytes([1, 0x12]) + struct.pack('<HH', 1, 0) + bytes.fromhex('22f40c'))\n"
            "link.recv(8192)\n"
            "while True:\n    time.sleep(0.5)\n    os.write(3, b'R')\n")
        record = (self.root / "state/test/installed").read_text().replace("NBTSTATE1\n", "NBTSTATE6\n")
        record += "bridge=1.8\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:read\n"
        (self.root / "state/test/installed").write_text(record)
        debug.write_text("")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        self.wait_for(lambda: "asking" in self.app_log())
        self.wait_for(lambda: "did not answer" in debug.read_text())
        stop_started = time.monotonic()
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: command("STATUS").split("\t")[7] == "Application stopped", seconds=3)
        self.assertLess(time.monotonic() - stop_started, 1.5)
        self.assertIn("diag: gateway search stopped", debug.read_text())
        self.assertEqual(command("QUIT"), "OK")


if __name__ == "__main__":
    unittest.main()
