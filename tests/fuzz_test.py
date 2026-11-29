#!/usr/bin/env python3
"""Differential fuzz test: FlashDb vs a tiny Python model built on OrderedDict.

Runs thousands of random SET / GET / DEL / EXPIRE commands against the real
server with a small maxkeys, so evictions happen all the time. After EVERY
step it checks that:
  1. GET returned the same value the model expects
  2. KEYS (LRU order, most recent first) matches the model exactly
  3. STATS (keys, hits, misses, evictions) matches the model exactly

Halfway through, the server is killed (no clean shutdown) and restarted from
its AOF. The model replays the same AOF file, and both must agree again.

Usage: python3 tests/fuzz_test.py path/to/flashdb-server
Env:   FLASHDB_FUZZ_STEPS (default 10000), FLASHDB_FUZZ_SEED (default random)
"""
import os
import random
import sys
import tempfile
import time
from collections import OrderedDict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import integration_test  # noqa: E402  (reuses ServerProcess and the RESP client)

CAPACITY = 4
KEY_POOL = ["k:%d" % i for i in range(16)]  # small pool -> lots of hits, misses and evictions


def now_ms():
    return int(time.time() * 1000)


class Model:
    """What FlashDb *should* do. Front of the OrderedDict = most recently used."""

    def __init__(self, capacity):
        self.capacity = capacity
        self.od = OrderedDict()  # key -> [value, expire_at_ms or 0]
        self.hits = self.misses = self.evictions = 0

    def _expired(self, key):
        exp = self.od[key][1]
        return exp != 0 and now_ms() >= exp

    def set(self, key, value):
        if key in self.od:
            self.od[key] = [value, 0]  # SET clears the TTL
            self.od.move_to_end(key, last=False)
            return
        if self.capacity and len(self.od) >= self.capacity:
            self.od.popitem(last=True)  # evict the LRU tail
            self.evictions += 1
        self.od[key] = [value, 0]
        self.od.move_to_end(key, last=False)

    def get(self, key):
        if key not in self.od or self._expired(key):
            self.od.pop(key, None)
            self.misses += 1
            return None
        self.od.move_to_end(key, last=False)
        self.hits += 1
        return self.od[key][0]

    def delete(self, key):
        self.od.pop(key, None)

    def expire_at(self, key, unix_ms):
        if key not in self.od or self._expired(key):
            self.od.pop(key, None)
            return False
        if unix_ms <= now_ms():
            del self.od[key]
        else:
            self.od[key][1] = unix_ms
        return True

    def keys(self):
        for k in [k for k in self.od if self._expired(k)]:
            del self.od[k]
        return list(self.od)

    def stats(self):
        return {"keys": len(self.keys()), "capacity": self.capacity,
                "hits": self.hits, "misses": self.misses, "evictions": self.evictions}

    def replay_aof(self, path):
        """Rebuild state the same way the server does on startup."""
        self.od.clear()
        self.hits = self.misses = self.evictions = 0
        for cmd in read_aof(path):
            name = cmd[0].decode().upper()
            if name == "SET":
                self.set(cmd[1], cmd[2])
            elif name == "DEL":
                self.delete(cmd[1])
            elif name == "PEXPIREAT":
                self.expire_at(cmd[1], int(cmd[2]))
            elif name == "PERSIST" and cmd[1] in self.od:
                self.od[cmd[1]][1] = 0
            elif name == "FLUSHALL":
                self.od.clear()


def read_aof(path):
    """The AOF is just RESP arrays back to back. Yields each one as a list of bytes."""
    with open(path, "rb") as f:
        data = f.read()
    pos = 0
    while pos < len(data):
        assert data[pos:pos + 1] == b"*", "unexpected AOF byte at %d" % pos
        end = data.index(b"\r\n", pos)
        count = int(data[pos + 1:end])
        pos = end + 2
        args = []
        for _ in range(count):
            end = data.index(b"\r\n", pos)
            n = int(data[pos + 1:end])
            pos = end + 2
            args.append(data[pos:pos + n])
            pos += n + 2
        yield args


def parse_stats(reply):
    out = {}
    for pair in reply.split(","):
        k, v = pair.split(":", 1)
        out[k] = int(v)
    return out


def check_state(conn, model, step, last_cmd):
    flash_keys = conn.cmd("KEYS")
    flash_stats = parse_stats(conn.cmd("STATS"))
    # KEYS / STATS don't change hits or LRU order, so asking is safe
    expected_keys = model.keys()
    if flash_keys != expected_keys:
        raise AssertionError("step %d (%s): KEYS mismatch\n  flashdb: %r\n  model:   %r"
                             % (step, last_cmd, flash_keys, expected_keys))
    if flash_stats != model.stats():
        raise AssertionError("step %d (%s): STATS mismatch\n  flashdb: %r\n  model:   %r"
                             % (step, last_cmd, flash_stats, model.stats()))


def run(server_path, steps, seed):
    integration_test.SERVER = server_path
    rng = random.Random(seed)
    print("fuzz: %d steps, seed %d, maxkeys %d" % (steps, seed, CAPACITY))
    counts = {"SET": 0, "GET": 0, "DEL": 0, "EXPIRE": 0}

    with tempfile.TemporaryDirectory() as d:
        aof = os.path.join(d, "fuzz.aof")
        server = integration_test.ServerProcess(aof=aof, maxkeys=CAPACITY)
        conn = server.conn()
        model = Model(CAPACITY)
        started = time.perf_counter()
        try:
            for step in range(1, steps + 1):
                key = rng.choice(KEY_POOL).encode()
                r = rng.random()
                if r < 0.40:
                    value = ("val_%d_%d" % (step, rng.randint(100, 999))).encode()
                    cmd = ("SET", key, value)
                    assert conn.cmd(*cmd) == "OK"
                    model.set(key, value)
                elif r < 0.75:
                    cmd = ("GET", key)
                    got = conn.cmd(*cmd)
                    want = model.get(key)
                    assert got == want, "step %d: GET %r returned %r, model says %r" % (step, key, got, want)
                elif r < 0.90:
                    cmd = ("DEL", key)
                    conn.cmd(*cmd)
                    model.delete(key)
                else:
                    seconds = rng.randint(60, 300)
                    cmd = ("EXPIRE", key, seconds)
                    got = conn.cmd(*cmd)
                    want = model.expire_at(key, now_ms() + seconds * 1000)
                    assert got == (1 if want else 0), "step %d: EXPIRE %r returned %r" % (step, key, got)
                counts[cmd[0]] += 1

                check_state(conn, model, step, cmd)

                if step == steps // 2:
                    # Simulate a crash: kill the process, no clean shutdown,
                    # then boot again from the same AOF.
                    conn.close()
                    server.stop()
                    print("fuzz: killed server at step %d (AOF is %d bytes), restarting"
                          % (step, os.path.getsize(aof)))
                    server = integration_test.ServerProcess(aof=aof, maxkeys=CAPACITY)
                    conn = server.conn()
                    model.replay_aof(aof)
                    check_state(conn, model, step, "restart")
                    print("fuzz: state after restart matches (%d keys)" % len(model.keys()))
        finally:
            conn.close()
            server.stop()

    elapsed = time.perf_counter() - started
    total = steps * 3  # each step = the command + KEYS + STATS
    print("fuzz: all %d steps passed in %.2fs (%d commands, %s)" % (steps, elapsed, total, counts))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    steps = int(os.environ.get("FLASHDB_FUZZ_STEPS", "10000"))
    seed = int(os.environ.get("FLASHDB_FUZZ_SEED", str(random.randrange(1 << 30))))
    try:
        run(os.path.abspath(sys.argv[1]), steps, seed)
    except AssertionError as e:
        print("FAILED (rerun with FLASHDB_FUZZ_SEED=%d)\n%s" % (seed, e))
        sys.exit(1)
