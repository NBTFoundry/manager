# SPDX-License-Identifier: MPL-2.0
import http.client
import os
from pathlib import Path
import resource
import signal
import socket
import subprocess
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
DAEMON = BUILD / "managerd-test"
GUI = BUILD / "manager-gui-host"


class DaemonRobustnessTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "managed"
        (self.root / "state/manager").mkdir(parents=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            if path.is_dir():
                path.chmod(0o700)
        (self.root / "trust").mkdir(mode=0o700)
        try:
            self.parent, child = socket.socketpair()
            self.parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            self.parent.close()
            child.close()
            self.tmp.cleanup()
            self.skipTest("sandbox blocks local socket traffic")
        self.parent.settimeout(5)

        def limit_descriptors():
            resource.setrlimit(resource.RLIMIT_NOFILE, (32, 32))

        self.daemon = subprocess.Popen(
            [DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
            pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            preexec_fn=limit_descriptors)
        child.close()
        self.stream = self.parent.makefile("rb")
        self.peers = []
        self.assertEqual(self.command("HELLO 1"), "HELLO\t1")

    def tearDown(self):
        for peer in self.peers:
            peer.close()
        if self.daemon.poll() is None:
            try:
                self.command("QUIT")
            except (OSError, ValueError):
                pass
        self.stream.close()
        self.parent.close()
        if self.daemon.poll() is None:
            self.daemon.kill()
        _, stderr = self.daemon.communicate(timeout=5)
        self.tmp.cleanup()
        self.assertEqual(stderr, b"")

    def command(self, line):
        self.parent.sendall(line.encode() + b"\n")
        reply = self.stream.readline()
        self.assertNotEqual(reply, b"")
        return reply.decode().rstrip("\n")

    def peer(self):
        address, port = self.host.rsplit(":", 1)
        connection = socket.create_connection((address, int(port)), timeout=2)
        connection.settimeout(2)
        self.peers.append(connection)
        return connection

    def test_hostile_http_peers_do_not_block_new_requests(self):
        fields = self.command("SESSION lo 0").split("\t")
        self.assertEqual(fields[0], "SESSION")
        self.host = fields[1]
        self.peer()  # Half-open: connect without sending a request.
        slow = self.peer()
        slow.sendall(("GET / HTTP/1.1\r\nHost: " + self.host + "\r\n").encode())

        for request in (b"garbage\r\n\r\n",
                        b"GET /" + b"x" * 9000 + b" HTTP/1.1\r\nHost: " + self.host.encode() + b"\r\n\r\n"):
            client = self.peer()
            client.sendall(request)
            self.assertIn(b" 400 ", client.recv(4096))

        for _ in range(24):
            self.peer()
        self.assertEqual(self.command("STATUS").split("\t")[:3], ["STATUS", "1", "-"])
        self.assertIsNone(self.daemon.poll())

        for peer in self.peers:
            peer.close()
        self.peers = []
        deadline = time.monotonic() + 5
        while True:
            try:
                connection = http.client.HTTPConnection(self.host, timeout=2)
                connection.request("GET", "/v1/nonce")
                response = connection.getresponse()
                body = response.read()
                connection.close()
                self.assertEqual(response.status, 200)
                self.assertEqual(body, b"NBT-REQ-1\n")
                break
            except (ConnectionError, OSError):
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.05)
        self.assertEqual(self.command("STATUS").split("\t")[:3], ["STATUS", "1", "-"])

    def test_fragmented_and_unknown_control_commands_keep_the_session_alive(self):
        self.parent.sendall(b"STAT")
        self.parent.sendall(b"US\nGARBAGE command\nSTATUS\n")
        self.assertTrue(self.stream.readline().startswith(b"STATUS\t"))
        self.assertEqual(self.stream.readline(), b"ERR invalid-command\n")
        self.assertTrue(self.stream.readline().startswith(b"STATUS\t"))
        self.assertIsNone(self.daemon.poll())


class WorkerWatchdogTests(unittest.TestCase):
    def test_stopped_worker_ends_the_gui(self):
        # A hung worker times out the GUI's request; the GUI ends instead of
        # starting another worker (the launcher restarts both).
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "root"
            (root / "manager").mkdir(parents=True, mode=0o700)
            root.chmod(0o700)
            worker = Path(directory) / "worker"
            worker.write_text('''#!/usr/bin/python3
import os, signal, sys
fd = int(sys.argv[2])
root = sys.argv[4]
with open(root + "/starts", "a") as output:
    output.write(str(os.getpid()) + "\\n")
request = b""
while not request.endswith(b"\\n"):
    data = os.read(fd, 1)
    if not data:
        sys.exit(1)
    request += data
if request != b"HELLO 1\\n":
    sys.exit(1)
os.write(fd, b"HELLO\\t1\\n")
while os.read(fd, 1) != b"\\n":  # LIST
    pass
os.kill(os.getpid(), signal.SIGSTOP)
''')
            worker.chmod(0o700)
            from test_layer_manager import fake_layer_manager
            env = dict(os.environ, NBT_FAKE_SCREEN_LOG=str(Path(directory) / "screen.log"),
                       **fake_layer_manager(directory, bound_after=1))
            process = subprocess.Popen([GUI, "--test-root", root, "--test-worker", worker], env=env)
            stopped = 0
            try:
                self.assertEqual(process.wait(timeout=15), 1)  # 5 s for the first answer
                starts = (root / "starts").read_text().splitlines()
                stopped = int(starts[0])
                self.assertEqual(len(starts), 1)
            finally:
                if process.poll() is None:
                    process.terminate()
                process.wait(timeout=10)
                # Left stopped by a GUI that did not end it, it would hold the test's output.
                left = Path(f"/proc/{stopped}/cmdline")
                if stopped and left.exists() and directory.encode() in left.read_bytes():
                    os.kill(stopped, signal.SIGKILL)


if __name__ == "__main__":
    unittest.main()
