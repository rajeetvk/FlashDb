#!/usr/bin/env python3
"""End-to-end tests: start the real flashdb-server binary and talk to it over TCP.

Only uses the Python standard library, so it runs anywhere CMake/CTest runs.
Usage: python3 tests/integration_test.py path/to/flashdb-server
"""
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

SERVER = None


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def encode(*args):
    out = b"*%d\r\n" % len(args)
    for a in args:
        a = a if isinstance(a, bytes) else str(a).encode()
        out += b"$%d\r\n%s\r\n" % (len(a), a)
    return out


class Conn:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.buf = b""

    def _line(self):
        while b"\r\n" not in self.buf:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("server closed the connection")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\r\n", 1)
        return line

    def _exact(self, n):
        while len(self.buf) < n:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("server closed the connection")
            self.buf += chunk
        data, self.buf = self.buf[:n], self.buf[n:]
        return data

    def reply(self):
        line = self._line()
        t, rest = line[:1], line[1:]
        if t == b"+":
            return rest.decode()
        if t == b"-":
            return Exception(rest.decode())
        if t == b":":
            return int(rest)
        if t == b"$":
            n = int(rest)
            if n < 0:
                return None
            data = self._exact(n + 2)[:-2]
            return data
        if t == b"*":
            return [self.reply() for _ in range(int(rest))]
        raise ValueError("bad reply %r" % line)

    def cmd(self, *args):
        self.sock.sendall(encode(*args))
        return self.reply()

    def close(self):
        self.sock.close()


class ServerProcess:
    def __init__(self, aof=None, maxkeys=0):
        self.port = free_port()
        args = [SERVER, "--port", str(self.port)]
        args += ["--aof", aof] if aof else ["--no-aof"]
        if maxkeys:
            args += ["--maxkeys", str(maxkeys)]
        self.proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        deadline = time.time() + 10
        while time.time() < deadline:
            try:
                socket.create_connection(("127.0.0.1", self.port), timeout=0.2).close()
                return
            except OSError:
                time.sleep(0.05)
        self.stop()
        raise RuntimeError("server did not start")

    def conn(self):
        return Conn(self.port)

    def stop(self):
        self.proc.kill()
        self.proc.wait()


class FlashDbIntegration(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = ServerProcess()

    @classmethod
    def tearDownClass(cls):
        cls.server.stop()

    def setUp(self):
        self.c = self.server.conn()
        self.c.cmd("FLUSHALL")

    def tearDown(self):
        self.c.close()

    def test_basic_commands(self):
        self.assertEqual(self.c.cmd("PING"), "PONG")
        self.assertEqual(self.c.cmd("SET", "name", "FlashDb"), "OK")
        self.assertEqual(self.c.cmd("GET", "name"), b"FlashDb")
        self.assertIsNone(self.c.cmd("GET", "missing"))
        self.assertEqual(self.c.cmd("DEL", "name"), 1)
        self.assertEqual(self.c.cmd("DEL", "name"), 0)

    def test_more_than_four_keys(self):
        for i in range(1000):
            self.c.cmd("SET", "k%d" % i, i)
        self.assertEqual(self.c.cmd("DBSIZE"), 1000)
        self.assertEqual(self.c.cmd("GET", "k0"), b"0")

    def test_binary_safe_values(self):
        value = b"hello world\r\nwith \x00 bytes"
        self.assertEqual(self.c.cmd("SET", "bin", value), "OK")
        self.assertEqual(self.c.cmd("GET", "bin"), value)

    def test_large_value(self):
        value = os.urandom(1024 * 1024)  # 1 MB, needs many recv() calls
        self.assertEqual(self.c.cmd("SET", "big", value), "OK")
        self.assertEqual(self.c.cmd("GET", "big"), value)

    def test_pipelining(self):
        n = 5000
        payload = b"".join(encode("SET", "p%d" % i, i) for i in range(n))
        payload += b"".join(encode("GET", "p%d" % i) for i in range(n))
        self.c.sock.sendall(payload)
        for _ in range(n):
            self.assertEqual(self.c.reply(), "OK")
        for i in range(n):
            self.assertEqual(self.c.reply(), str(i).encode())

    def test_command_split_byte_by_byte(self):
        self.c.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        for b in encode("SET", "slow", "drip"):
            self.c.sock.send(bytes([b]))
            time.sleep(0.001)
        self.assertEqual(self.c.reply(), "OK")
        self.assertEqual(self.c.cmd("GET", "slow"), b"drip")

    def test_inline_commands(self):
        self.c.sock.sendall(b"SET inline works\r\nGET inline\r\n")
        self.assertEqual(self.c.reply(), "OK")
        self.assertEqual(self.c.reply(), b"works")

    def test_ttl(self):
        self.c.cmd("SET", "t", "1", "PX", "100")
        self.assertGreater(self.c.cmd("PTTL", "t"), 0)
        time.sleep(0.2)
        self.assertIsNone(self.c.cmd("GET", "t"))
        self.assertEqual(self.c.cmd("TTL", "t"), -2)

    def test_many_concurrent_clients(self):
        errors = []

        def worker(i):
            try:
                c = self.server.conn()
                for j in range(200):
                    key = "c%d:%d" % (i, j)
                    assert c.cmd("SET", key, j) == "OK"
                    assert c.cmd("GET", key) == str(j).encode()
                c.close()
            except Exception as e:  # noqa
                errors.append(e)

        threads = [threading.Thread(target=worker, args=(i,)) for i in range(50)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        self.assertEqual(errors, [])
        self.assertEqual(self.c.cmd("DBSIZE"), 50 * 200)

    def test_client_disconnect_mid_command_does_not_crash(self):
        bad = self.server.conn()
        bad.sock.sendall(b"*3\r\n$3\r\nSET\r\n$1\r\na")
        bad.close()
        self.assertEqual(self.c.cmd("PING"), "PONG")

    def test_protocol_error_closes_only_that_client(self):
        bad = self.server.conn()
        bad.sock.sendall(b"*1\r\n+oops\r\n")
        self.assertIsInstance(bad.reply(), Exception)
        bad.close()
        self.assertEqual(self.c.cmd("PING"), "PONG")

    def test_quit(self):
        q = self.server.conn()
        self.assertEqual(q.cmd("QUIT"), "OK")
        self.assertEqual(q.sock.recv(10), b"")
        q.close()


class Persistence(unittest.TestCase):
    def test_restart_restores_data(self):
        with tempfile.TemporaryDirectory() as d:
            aof = os.path.join(d, "test.aof")
            s = ServerProcess(aof=aof)
            c = s.conn()
            c.cmd("SET", "keep", "value with spaces")
            c.cmd("SET", "drop", "x")
            c.cmd("DEL", "drop")
            c.cmd("SET", "ttl", "y", "EX", "1000")
            c.cmd("INCR", "counter")
            c.cmd("INCR", "counter")
            c.close()
            s.stop()  # kill -9 style, no clean shutdown

            s = ServerProcess(aof=aof)
            c = s.conn()
            self.assertEqual(c.cmd("GET", "keep"), b"value with spaces")
            self.assertIsNone(c.cmd("GET", "drop"))
            self.assertGreater(c.cmd("TTL", "ttl"), 990)
            self.assertEqual(c.cmd("GET", "counter"), b"2")
            c.close()
            s.stop()

    def test_maxkeys_lru(self):
        s = ServerProcess(maxkeys=100)
        c = s.conn()
        for i in range(150):
            c.cmd("SET", "k%d" % i, i)
        self.assertEqual(c.cmd("DBSIZE"), 100)
        self.assertIsNone(c.cmd("GET", "k0"))
        self.assertEqual(c.cmd("GET", "k149"), b"149")
        c.close()
        s.stop()


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    SERVER = os.path.abspath(sys.argv.pop(1))
    unittest.main(verbosity=2)
