#!/usr/bin/env bash
# Checks that the real redis-cli and redis-benchmark can talk to FlashDb.
# Usage: tests/redis_cli_smoke.sh path/to/flashdb-server
set -euo pipefail

SERVER="${1:-build/flashdb-server}"
PORT=7399
"$SERVER" --port $PORT --no-aof >/dev/null 2>&1 &
PID=$!
trap 'kill $PID 2>/dev/null || true' EXIT
for _ in $(seq 50); do redis-cli -p $PORT PING >/dev/null 2>&1 && break; sleep 0.1; done

cli() { redis-cli -p $PORT "$@"; }
expect() {
  local want=$1; shift
  local got; got="$(cli "$@")"
  if [ "$got" != "$want" ]; then
    echo "FAIL: redis-cli $* -> '$got' (expected '$want')"; exit 1
  fi
  echo "ok: $* -> $got"
}

expect PONG          PING
expect OK            SET name FlashDb
expect FlashDb       GET name
expect ""            GET missing
expect OK            SET greeting "hello world"
expect "hello world" GET greeting
expect 1             EXPIRE name 100
expect 100           TTL name
expect 1             INCR hits
expect 2             DEL name greeting
expect 1             DBSIZE

echo "--- redis-benchmark"
out="$(redis-benchmark -p $PORT -t set,get,ping -n 20000 -c 20 -q 2>/dev/null | tr '\r' '\n' | grep 'requests per second')"
echo "$out"
[ "$(echo "$out" | wc -l)" -ge 3 ] || { echo "FAIL: redis-benchmark did not finish all tests"; exit 1; }
echo "redis-cli / redis-benchmark compatibility OK"
