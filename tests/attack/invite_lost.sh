#!/usr/bin/env bash
set -euo pipefail
BIN=$(cd "${1:-$(dirname "$0")/../../build/debug}" && pwd)
[ -x "$BIN/reco" ] && [ -x "$BIN/reco-relay" ] || { echo "programs are missing, run make first"; exit 2; }
TMP=$(mktemp -d)
RELAY_PID=""
HOST_PID=""
stop() {
    for pid in $HOST_PID $RELAY_PID; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    HOST_PID=""
    RELAY_PID=""
}
trap 'stop; rm -rf "$TMP"' EXIT

invite() {
    "$BIN/reco-relay" invite --state "$TMP/$1/relay" 2>/dev/null |
        grep -oE '[0-9A-Z]{4}-[0-9A-Z]{4}-[0-9A-Z]{4}' | head -1
}
join() { "$BIN/reco" join 127.0.0.1:51820 "$2" --state "$TMP/$1/$3" </dev/null >"$TMP/$1/$3.log" 2>&1; }

start() {
    mkdir -p "$TMP/$1"
    "$BIN/reco-relay" --state "$TMP/$1/relay" >"$TMP/$1/relay.log" 2>&1 & RELAY_PID=$!
    for _ in $(seq 100); do
        grep -q listening "$TMP/$1/relay.log" && break
        sleep 0.1
    done
    grep -q listening "$TMP/$1/relay.log" || { cat "$TMP/$1/relay.log"; exit 2; }
    join "$1" "$(invite "$1")" first || { echo "the first join fails"; cat "$TMP/$1"/*.log; exit 2; }
}

second_join() {
    local code
    code=$(invite "$1")
    "$2"
    if [ -f "$TMP/$1/relay/invite" ]; then kept=yes; else kept=no; fi
    if join "$1" "$code" second; then joined=yes; else joined=no; fi
    echo "$3: invite file kept: $kept, second host joined: $joined"
}

nothing() { sleep 1; }
one_byte() { printf x >/dev/udp/127.0.0.1/51820; sleep 1; }
host_online() {
    "$BIN/reco" host --test --state "$TMP/online/first" </dev/null >"$TMP/online/host.log" 2>&1 & HOST_PID=$!
    sleep 40
}

start control
second_join control nothing "control, nothing else happens"
[ "$joined" = yes ] || { echo "the control run fails, nothing is shown"; exit 2; }
stop

found=0
start byte
second_join byte one_byte "one byte from anybody"
[ "$joined" = yes ] || found=1
stop

start online
second_join online host_online "a host that is online and only pings"
[ "$joined" = yes ] || found=1
stop

if [ "$found" -ne 0 ]; then
    echo "CONFIRMED  a running relay deletes later invites as soon as any packet arrives"
    exit 1
fi
echo "not reproduced: later invites survive"
