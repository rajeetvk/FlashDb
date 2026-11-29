# FlashDb

[![CI](https://github.com/rajeetvk/FlashDb/actions/workflows/ci.yml/badge.svg)](https://github.com/rajeetvk/FlashDb/actions/workflows/ci.yml)

FlashDb is a high-performance, in-memory key-value database engine written entirely in C++ from scratch. It is engineered to replicate the core architectural principles of industry-standard caching systems like Redis.

## The Name: FlashDb
The name "FlashDb" represents the database's primary architectural goal: lightning-fast, sub-millisecond data processing. By keeping the active dataset entirely in RAM and utilizing Non-Blocking I/O Multiplexing, the engine achieves read and write speeds comparable to a literal flash, bypassing the latency bottlenecks of traditional hard-drive-based databases.

## Architecture and Learnings
Every core Computer Science concept, Systems Architecture design pattern, and engineering trade-off I learned while building this database engine from scratch is thoroughly documented in this repository.

Please read [THEORY.md](./THEORY.md) for my complete learning notes and a comprehensive breakdown of the engine's mechanics, including:
* Non-Blocking I/O Multiplexing (Event Loops)
* Write-Ahead Logging (AOF Persistence)
* RESP (REdis Serialization Protocol) Implementation
* O(1) LRU (Least Recently Used) Cache Eviction
* Lazy Expiration (TTL) Memory Management

FlashDb speaks real RESP, so the official `redis-cli` and `redis-benchmark` work against it unchanged. It builds on Linux, macOS and Windows, and every push runs the unit and integration tests on all three in GitHub Actions.

## Supported Commands (Operations)
Command names are case-insensitive, and every reply is a proper RESP type (simple string, error, integer, bulk string or array).

| Command | Reply | Notes |
|---|---|---|
| `SET key value [EX s \| PX ms] [NX \| XX]` | `+OK`, or nil if NX/XX blocked it | Overwriting a key clears its TTL |
| `GET key` | bulk string, or nil | `O(1)`, also marks the key as recently used |
| `PEEK key` | bulk string, or nil | Reads a value without marking it as recently used, so looking at the cache doesn't change what gets evicted |
| `DEL key [key ...]` | integer: keys removed | |
| `EXISTS key [key ...]` | integer: keys present | |
| `EXPIRE key seconds` / `PEXPIRE key ms` | `1` if the TTL was set, `0` if the key is missing | |
| `EXPIREAT key unix_s` / `PEXPIREAT key unix_ms` | `1` if the TTL was set, `0` if the key is missing | A time in the past deletes the key |
| `TTL key` / `PTTL key` | remaining time, `-1` no TTL, `-2` no key | |
| `PERSIST key` | `1` if a TTL was removed | |
| `INCR` / `DECR` / `INCRBY` / `DECRBY` | the new integer | Keeps the key's TTL |
| `PING [msg]`, `ECHO msg` | `PONG` / the message | |
| `KEYS` / `KEYS *` | array of keys | In LRU order, most recently used first. No glob patterns yet |
| `STATS` | `+keys:N,capacity:N,hits:N,misses:N,evictions:N` | One-line cache stats |
| `DBSIZE`, `FLUSHALL`, `INFO` | | `INFO` shows commands processed, hits, misses, evictions and key count |
| `CONFIG GET`, `COMMAND`, `SELECT 0`, `QUIT` | | Just enough for `redis-cli` and `redis-benchmark` to connect cleanly |

Both RESP arrays (what real Redis clients send) and plain inline commands (`SET a 1\r\n`, what telnet sends) are accepted, and commands can be pipelined: a client can send many commands in one packet, or one command split across many packets.

## Configuration
```
flashdb-server [--port N] [--maxkeys N] [--aof FILE] [--no-aof]
  --port N      TCP port to listen on (default 6379)
  --maxkeys N   evict the least recently used key after N keys (default 0 = no limit)
  --aof FILE    append-only file used for persistence (default database.aof)
  --no-aof      keep everything in memory only
```

**LRU capacity.** Earlier versions were hardcoded to 4 keys so the eviction could be watched by hand. The limit is now a flag: by default there is no limit, and `--maxkeys 4` brings the old demo behaviour back.

**Persistence (AOF).** Every write is logged as a RESP array, so values with spaces or newlines survive a restart. TTLs are logged as an absolute time (`PEXPIREAT`), so a restart doesn't give keys a fresh lifetime. Commands from one batch are written to the file with a single `write()`, before the replies go out, so a client never gets `+OK` for a write that isn't in the log. If the server crashed in the middle of a write, the half-written command at the end of the file is dropped on the next start. Old AOF files in the `SET key value` line format still load.

## Build and Run (Linux, macOS, Windows)

**Prerequisites:** CMake 3.14+ and a C++17 compiler (g++, clang++ or MSVC). Python 3 is only needed for the integration tests.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

This builds three programs in `build/` (in `build/Release/` on Windows): `flashdb-server`, `flashdb-cli` and `flashdb-bench`.

**Start the server:**
```bash
./build/flashdb-server --port 6379
```

**Connect with the real redis-cli:**
```bash
$ redis-cli -p 6379
127.0.0.1:6379> SET name FlashDb
OK
127.0.0.1:6379> GET name
"FlashDb"
127.0.0.1:6379> EXPIRE name 60
(integer) 1
127.0.0.1:6379> TTL name
(integer) 60
```

**Or with the bundled interactive CLI** (no Redis install needed; supports `"quoted values"`):
```bash
$ ./build/flashdb-cli -p 6379
flashdb> SET greeting "hello world"
OK
flashdb> GET greeting
"hello world"
```

**Windows without CMake (MinGW):**
```bash
g++ -std=c++17 -O2 -Isrc src/main.cpp src/server.cpp src/database.cpp src/parser.cpp src/commands.cpp -o flashdb-server -lws2_32
```

## Tests
```bash
ctest --test-dir build --output-on-failure      # add --build-config Release on Windows
```
* **Unit tests** (`tests/test_*.cpp`, a tiny built-in test framework, no downloads): the RESP parser (including a command cut at every possible byte), LRU eviction order, lazy TTL expiry, AOF replay, crash-truncated AOF files and the old AOF format, and the exact RESP bytes of every command reply.
* **Integration tests** (`tests/integration_test.py`, Python standard library only): start the real server binary and test it over TCP: 5,000 pipelined commands, a command sent one byte at a time, a 1 MB binary value, 50 concurrent clients, protocol errors, `kill -9` then restart with the AOF, and `--maxkeys` eviction.
* **Differential fuzz test** (`tests/fuzz_test.py`): runs 10,000 random `SET`/`GET`/`DEL`/`EXPIRE` commands against the server with `--maxkeys 4` (so evictions happen constantly) and against a small Python model built on `collections.OrderedDict`. After every step it checks that the replies, the full LRU order (`KEYS`) and the hit/miss/eviction counters (`STATS`) match. At step 5,000 it kills the server, restarts it from the AOF, and checks that the recovered state matches the model replaying the same file. A failure prints the random seed, so `FLASHDB_FUZZ_SEED=<seed>` reproduces it exactly.
* **Redis client compatibility** (`tests/redis_cli_smoke.sh`): runs the official `redis-cli` and `redis-benchmark` against FlashDb.

CI (`.github/workflows/ci.yml`) runs the unit, integration and fuzz tests on Ubuntu, macOS and Windows, a second Linux build under AddressSanitizer and UndefinedBehaviorSanitizer, and the redis-cli smoke test.

## Benchmarks
Measured with the official `redis-benchmark`, against a real `redis-server` 7.0.15 on the same machine, so the two numbers are directly comparable.

**Setup:** 4 vCPU Intel Xeon @ 2.1 GHz cloud VM, Ubuntu 24.04, g++ 13 Release build. Each test is 200,000 requests from 50 clients over 100,000 random keys. Each number is the median of 3 runs. Raw data: [`bench/results-linux-2026-11.csv`](bench/results-linux-2026-11.csv). Reproduce with [`bench/run_redis_benchmark.sh`](bench/run_redis_benchmark.sh).

**One command per round trip (`-P 1`):**

| | FlashDb, memory only | FlashDb, AOF on | Redis, memory only | Redis, AOF everysec |
|---|---|---|---|---|
| SET req/s | 117,600 | 140,100 | 112,700 | 111,600 |
| GET req/s | 137,300 | 139,500 | 114,000 | 112,500 |
| p50 latency | 0.18 to 0.19 ms | 0.18 to 0.19 ms | 0.22 ms | 0.22 to 0.26 ms |

**16 pipelined commands per round trip (`-P 16`):**

| | FlashDb, memory only | FlashDb, AOF on | Redis, memory only | Redis, AOF everysec |
|---|---|---|---|---|
| SET req/s | 529,100 | 460,800 | 865,800 | 760,500 |
| GET req/s | 643,100 | 568,200 | 1,052,600 | 1,176,500 |

**What the numbers say:**
* Without pipelining, FlashDb and Redis are in the same range (run-to-run noise is about ±10%). At this point both servers spend most of their time in the kernel: one `recv()` and one `send()` per request over loopback, with `redis-benchmark` itself competing for the same 4 cores. The server's own code is not the bottleneck.
* With pipelining the kernel cost is shared by 16 commands, so the cost of the server's own code shows, and Redis is about 1.6 to 2x faster. A profile (`valgrind --tool=callgrind`) shows FlashDb spends about 30% of its instructions in `malloc`/`free`: every key and value is a fresh `std::string`, and the LRU list keeps a second copy of each key. Redis avoids most of that with its own string type, shared objects and jemalloc.
* The `THEORY.md` numbers (about 6K to 11K req/s) came from a PowerShell client and a thread-per-client C++ client on Windows. They are not comparable to the table above, because the machine, the OS and the client all changed. The client looks like the main limit: the same `flashdb-bench` tool gets about 78K req/s against FlashDb and 75K against real Redis on this machine, while `redis-benchmark` gets about 130K from both.
* FlashDb's AOF calls `write()` once per batch and leaves `fsync` to the OS. That is a weaker guarantee than Redis's `appendfsync everysec`, which also forces the data to disk once a second.

## Limitations and Next Steps
* Strings only. No lists, hashes or sets yet.
* Expiry is lazy only: an expired key stays in memory until something reads it. Redis also runs a background sampler; that is next on the list.
* The AOF is never compacted (no `BGREWRITEAOF`), so it grows forever.
* Sockets are blocking for writes: a client that stops reading its replies can stall the event loop. Non-blocking sockets with per-client output buffers would fix it.
* `poll()` scans every socket on each wake-up. `epoll` on Linux and `kqueue` on macOS would make that O(ready sockets).
