#!/usr/bin/env bash
# Three virtual computers: host and client can each reach the relay, but not each other.
# Runs without sudo: it creates its own user and network namespaces, which vanish at the end.
set -euo pipefail

usage() {
    echo "Usage: tests/lab/lab.sh check [directory with reco and reco-relay]"
    exit 1
}
[ "${1:-}" = check ] || usage
LAB_DIR=$(cd "$(dirname "$0")" && pwd)
BIN=$(cd "${2:-$LAB_DIR/../../build/debug}" && pwd)

if [ -z "${RECO_LAB:-}" ]; then
    RECO_LAB=1 exec unshare --map-root-user --net --mount --pid --fork --mount-proc "$0" check "$BIN"
fi

for tool in ip ping python3 tcpdump nft sysctl; do
    command -v "$tool" >/dev/null || { echo "$tool is missing"; exit 1; }
done
[ -x "$BIN/reco" ] && [ -x "$BIN/reco-relay" ] || { echo "programs are missing, run make first"; exit 1; }

mount -t tmpfs none /run
TMP=$(mktemp -d)
HOST="ip netns exec reco-host"
CLIENT="ip netns exec reco-client"
RELAY="ip netns exec reco-relay"

computer() { # name, its address, address of the relay on that link
    ip netns add "reco-$1"
    ip -n "reco-$1" link set lo up
    ip link add "to-$1" netns reco-relay type veth peer name eth0 netns "reco-$1"
    ip -n reco-relay addr add "$3/24" dev "to-$1"
    ip -n reco-relay link set "to-$1" up
    ip -n "reco-$1" addr add "$2/24" dev eth0
    ip -n "reco-$1" link set eth0 up
}
ip netns add reco-relay
ip -n reco-relay link set lo up
computer host 192.0.2.2 192.0.2.1
computer client 198.51.100.2 198.51.100.1
computer attacker 203.0.113.2 203.0.113.1
ip netns exec reco-attacker ip route add default via 203.0.113.1
ip netns exec reco-relay sysctl -qw net.ipv4.conf.all.rp_filter=0 net.ipv4.conf.default.rp_filter=0
for link in to-host to-client to-attacker; do
    ip netns exec reco-relay sysctl -qw "net.ipv4.conf.$link.rp_filter=0"
done
ATTACKER="ip netns exec reco-attacker"

# a network behind the host: a shared device .50 and one that is not shared .51
ip netns add reco-lan
ip -n reco-lan link set lo up
ip link add lan netns reco-host type veth peer name eth0 netns reco-lan
ip -n reco-host addr add 192.168.77.1/24 dev lan
ip -n reco-host link set lan up
ip -n reco-lan addr add 192.168.77.50/24 dev eth0
ip -n reco-lan addr add 192.168.77.51/24 dev eth0
ip -n reco-lan link set eth0 up
LAN="ip netns exec reco-lan"

failed=0
result() {
    if [ "$1" -eq 0 ]; then echo "  ok    $2"; else echo "  FAIL  $2"; failed=1; fi
}
wait_for() { # file, pattern
    for _ in $(seq 100); do
        grep -q "$2" "$1" 2>/dev/null && return 0
        sleep 0.1
    done
    echo "timeout waiting for '$2' in $1:"
    cat "$TMP"/*.log
    exit 1
}
code_in() { grep -oE '[0-9A-Z]{4}-[0-9A-Z]{4}-[0-9A-Z]{4}' "$1" | head -1; }

export RECO_PASSWORD=lab-password

$RELAY "$BIN/reco-relay" --state "$TMP/relay" >"$TMP/relay.log" 2>&1 & RELAY_PID=$!
wait_for "$TMP/relay.log" listening
for link in host client; do
    $RELAY tcpdump -Z root -i "to-$link" -U -w "$TMP/record-$link.pcap" udp port 51820 \
        >"$TMP/record-$link.log" 2>&1 &
    echo $! >"$TMP/record-$link.pid"
done
sleep 1
$RELAY "$BIN/reco-relay" invite office --state "$TMP/relay" >"$TMP/invite.log" 2>&1
$HOST "$BIN/reco" join 192.0.2.1:51820 "$(code_in "$TMP/invite.log")" --state "$TMP/h" >"$TMP/join.log" 2>&1
result $? "host joins the relay"

mkfifo "$TMP/host.in"
exec 3<>"$TMP/host.in"
$HOST "$BIN/reco" host --events --route 192.168.77.50 --state "$TMP/h" <&3 >"$TMP/host.log" 2>&1 & HOST_PID=$!
wait_for "$TMP/host.log" '@event pair-code'
pair=$(grep '@event pair-code' "$TMP/host.log" | awk '{print $3}')
$CLIENT "$BIN/reco" connect 198.51.100.1:51820 "$pair" --events --route 192.168.77.0/24 --state "$TMP/c" </dev/null >"$TMP/client.log" 2>&1 & CLIENT_PID=$!
wait_for "$TMP/host.log" '@event approve'
sleep 1
! grep -q '@event connected' "$TMP/client.log"
result $? "nothing is connected before the host allows the client"
echo y >&3
wait_for "$TMP/client.log" '@event connected'
result 0 "client is paired and connected"
admin() { $RELAY "$BIN/reco-relay" "$@" --state "$TMP/relay"; }
admin list >"$TMP/list.log" 2>&1 && grep -q 'office' "$TMP/list.log" && grep -q 'client' "$TMP/list.log"
result $? "relay lists the host by its name, with its client"

r=0
for pid in "$HOST_PID" "$CLIENT_PID"; do
    grep -q '^CapEff:\s*0*$' "/proc/$pid/status" || r=1
done
result $r "host and client have given up all special rights"

r=0
$CLIENT ping -c 2 -W 1 192.0.2.2 >/dev/null 2>&1 && r=1
result $r "client cannot reach the host directly"

$RELAY tcpdump -Z root -i any -U -w "$TMP/wire.pcap" >"$TMP/tcpdump.log" 2>&1 & DUMP_PID=$!
sleep 1

r=0
$CLIENT ping -c 3 -W 2 10.77.0.1 >"$TMP/ping.log" 2>&1 || r=$?
result $r "ping through the tunnel"
r=0
$CLIENT ping -c 3 -W 2 -s 1252 -M do 10.77.0.1 >"$TMP/ping2.log" 2>&1 || r=$?
result $r "ping with a full packet of 1280 bytes"
r=0
$HOST ping -c 2 -W 1 10.77.0.2 >/dev/null 2>&1 && r=1
result $r "the host cannot ping the client"
$CLIENT python3 -m http.server 8080 --bind 10.77.0.2 >"$TMP/listen.log" 2>&1 & LISTEN_PID=$!
sleep 1
open_port='import socket; socket.create_connection(("10.77.0.2", 8080), 3)'
r=0
$CLIENT python3 -c "$open_port" >>"$TMP/listen.log" 2>&1 || r=$?
result $r "a program on the client listens on its tunnel address"
r=0
$HOST python3 -c "$open_port" >>"$TMP/listen.log" 2>&1 && r=1
result $r "the host cannot open a connection to it"
kill "$LISTEN_PID" 2>/dev/null || true

$HOST python3 "$LAB_DIR/echo.py" server >"$TMP/server.log" 2>&1 & SERVER_PID=$!
sleep 1
r=0
$CLIENT timeout 120 python3 "$LAB_DIR/echo.py" client >"$TMP/tcp.log" 2>&1 || r=$?
result $r "RDP port 3389: 20 MB there and back without an error"
sleep 1
kill "$DUMP_PID" && wait "$DUMP_PID" 2>/dev/null || true
r=0
[ "$(stat -c %s "$TMP/wire.pcap" 2>/dev/null || echo 0)" -gt 1000000 ] || r=1
result $r "the traffic was recorded at the relay"
r=0
grep -aq RECO-PLAINTEXT-MARKER "$TMP/wire.pcap" && r=1
result $r "content is not readable at the relay"

$HOST "$LAB_DIR/../../packaging/reco-share" on >"$TMP/share.log" 2>&1
result $? "host shares its network"
r=0
$CLIENT ping -c 2 -W 2 192.168.77.50 >"$TMP/lanping.log" 2>&1 || r=$?
result $r "client reaches a shared device behind the host"
for port in 3389 445; do
    $LAN python3 "$LAB_DIR/echo.py" server 192.168.77.50 "$port" >"$TMP/lan$port.log" 2>&1 & LAN_PID=$!
    sleep 1
    r=0
    $CLIENT timeout 120 python3 "$LAB_DIR/echo.py" client 192.168.77.50 "$port" >>"$TMP/lan$port.log" 2>&1 || r=$?
    result $r "port $port on the shared device: 20 MB there and back"
    kill "$LAN_PID" 2>/dev/null || true
done
r=0
$CLIENT ping -c 2 -W 1 192.168.77.51 >/dev/null 2>&1 && r=1
result $r "a device that is not shared stays unreachable"

for link in host client; do
    kill "$(cat "$TMP/record-$link.pid")" && wait "$(cat "$TMP/record-$link.pid")" 2>/dev/null || true
done
rss() { awk '/VmRSS/{print $2}' "/proc/$RELAY_PID/status"; }
before=$(rss)
$RELAY tcpdump -Z root -i to-attacker -c 1 -w "$TMP/spoofed.pcap" 'src net 198.51.100.0/24' \
    >"$TMP/spoofed.log" 2>&1 & SPOOF_PID=$!
sleep 1
r=0
$ATTACKER timeout 120 python3 "$LAB_DIR/attack.py" 192.0.2.1 51820 \
    "$TMP/record-host.pcap" "$TMP/record-client.pcap" >"$TMP/attack.log" 2>&1 || r=$?
result $r "attack on the relay: recorded, changed, forged and random packets"
r=0
timeout 5 tail --pid="$SPOOF_PID" -f /dev/null || r=1
kill "$SPOOF_PID" 2>/dev/null || true
result $r "forged sender addresses did reach the relay"
r=0
[ "$(rss)" -lt $((before + 20000)) ] || r=1
result $r "the relay does not grow under attack"
r=0
for _ in $(seq 60); do
    $CLIENT ping -c 1 -W 1 10.77.0.1 >/dev/null 2>&1 && break
    sleep 1
done
$CLIENT ping -c 3 -W 2 10.77.0.1 >"$TMP/after.log" 2>&1 || r=$?
result $r "the tunnel works after the attack"
r=0
kill -0 "$CLIENT_PID" "$HOST_PID" "$RELAY_PID" || r=1
result $r "relay, host and client are still running"

admin status >"$TMP/status.log" 2>&1 && grep -q 'office .* MB' "$TMP/status.log"
result $? "relay shows the open connection"
admin remove office >"$TMP/remove.log" 2>&1
result $? "host is removed while the relay runs"
sleep 1
r=0
$CLIENT ping -c 2 -W 1 10.77.0.1 >/dev/null 2>&1 && r=1
result $r "the removed host is not reachable any more"
admin list 2>&1 | grep -q 'no hosts yet'
result $? "relay list is empty again"

kill -TERM "$CLIENT_PID"
r=0; wait "$CLIENT_PID" || r=$?
result $r "client stops cleanly"
wait_for "$TMP/host.log" '@event disconnected'
kill -TERM "$HOST_PID"
r=0; wait "$HOST_PID" || r=$?
result $r "host stops cleanly"
kill -TERM "$RELAY_PID"
r=0; wait "$RELAY_PID" || r=$?
result $r "relay stops cleanly"
kill "$SERVER_PID" 2>/dev/null || true
r=0
grep -E 'Sanitizer|runtime error' "$TMP"/*.log && r=1
result $r "no memory errors reported"

if [ "$failed" -ne 0 ]; then tail -n 30 "$TMP"/*.log; fi
rm -rf "$TMP"
exit "$failed"
