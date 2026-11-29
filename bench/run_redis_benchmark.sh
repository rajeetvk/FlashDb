#!/usr/bin/env bash
# Benchmarks FlashDb against a real redis-server on the same machine using
# the official redis-benchmark tool. Needs: redis-server, redis-benchmark.
#
#   cmake -S . -B build && cmake --build build
#   ./bench/run_redis_benchmark.sh            # writes bench/results.csv
#
# Each config: 200k requests, 50 clients, 100k random keys, 3 runs,
# without pipelining (-P 1) and with 16 commands per round trip (-P 16).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SERVER="${SERVER:-$ROOT/build/flashdb-server}"
OUT="${OUT:-$ROOT/bench/results.csv}"
TMP="$(mktemp -d)"
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$TMP"' EXIT

"$SERVER" --port 7101 --no-aof >/dev/null 2>&1 &
"$SERVER" --port 7102 --aof "$TMP/flashdb.aof" >/dev/null 2>&1 &
redis-server --port 7103 --save "" --appendonly no >/dev/null 2>&1 &
redis-server --port 7104 --save "" --appendonly yes --appendfsync everysec --dir "$TMP" >/dev/null 2>&1 &
sleep 1

run() {
  local label=$1 port=$2
  for P in 1 16; do
    for i in 1 2 3; do
      redis-benchmark -p "$port" -t set,get -n 200000 -c 50 -P "$P" -r 100000 --csv 2>/dev/null \
        | grep -v '^"test"' | sed "s/^/$label,P$P,run$i,/"
    done
  done
}

echo 'server,pipeline,run,test,rps,avg_ms,min_ms,p50_ms,p95_ms,p99_ms,max_ms' > "$OUT"
run flashdb-mem 7101 >> "$OUT"
run flashdb-aof 7102 >> "$OUT"
run redis-mem   7103 >> "$OUT"
run redis-aof   7104 >> "$OUT"
echo "wrote $OUT"
