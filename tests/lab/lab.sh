#!/usr/bin/env bash
set -euo pipefail

usage() {
    echo "Usage: sudo tests/lab/lab.sh <command>"
    echo "  up                                create the three computers"
    echo "  run <host|client|relay> <cmd...>  run a program on one of them"
    echo "  relay-check [build directory]     connect host and client through the relay"
    echo "  check [build directory]           test the tunnel: ping, RDP port, plaintext"
    echo "  down                        remove everything"
    exit 1
}
[ $# -ge 1 ] || usage
[ "$(id -u)" -eq 0 ] || { echo "The lab needs root: sudo tests/lab/lab.sh $*"; exit 1; }

LAB_DIR=$(cd "$(dirname "$0")" && pwd)
HOST="ip netns exec reco-host"
CLIENT="ip netns exec reco-client"
RELAY="ip netns exec reco-relay"

lab_link() {
    local side=$1 net=$2 dev=veth-$3
    ip link add "$dev" netns "reco-$side" type veth peer name "$dev-r" netns reco-relay
    ip -n "reco-$side" addr add "$net.2/24" dev "$dev"
    ip -n reco-relay addr add "$net.1/24" dev "$dev-r"
    ip -n "reco-$side" link set lo up
    ip -n "reco-$side" link set "$dev" up
    ip -n reco-relay link set "$dev-r" up
    ip -n "reco-$side" route add default via "$net.1"
}
lab_up() {
    ip netns add reco-host
    ip netns add reco-client
    ip netns add reco-relay
    ip -n reco-relay link set lo up
    $RELAY sh -c 'echo 0 >/proc/sys/net/ipv4/ip_forward'
    lab_link host 10.1.0 h
    lab_link client 10.2.0 c
}
lab_down() {
    for ns in reco-host reco-client reco-relay; do ip netns del "$ns" 2>/dev/null || true; done
}

PIDS=()
LOGS=""
result() {
    if [ "$1" -eq 0 ]; then echo "  ok    $2"; else echo "  FAIL  $2"; failed=1; fi
}
prepare() {
    for program in "$1/reco" "$1/reco-relay"; do
        [ -x "$program" ] || { echo "$program is missing, run make first"; exit 1; }
    done
    LOGS=$(mktemp -d)
    grep -q '^reco-relay' <<<"$(ip netns list)" || lab_up
    trap 'kill "${PIDS[@]}" 2>/dev/null; wait 2>/dev/null; rm -rf "$LOGS"/relay "$LOGS"/host "$LOGS"/client; echo "Logs: $LOGS"' EXIT
}

# Connects the paired client and types the code that the host shows.
connect_client() {
    local build=$1 round=$2 code="" i pid status=0
    mkfifo "$LOGS/code$round"
    $CLIENT timeout 60 "$build/reco" connect --state "$LOGS/client" <"$LOGS/code$round" \
        >"$LOGS/client$round.log" 2>&1 &
    pid=$!
    exec 3>"$LOGS/code$round"
    for ((i = 0; i < 100; i++)); do
        code=$(sed -n 's/.*code for this connection: //p' "$LOGS/host.log" | sed -n "${round}p")
        [ -n "$code" ] && break
        sleep 0.1
    done
    echo "$code" >&3
    wait "$pid" || status=$?
    exec 3>&-
    return $status
}

# Starts the relay, joins the host and pairs the client with the codes that are shown.
pair_computers() {
    local build=$1 invite code="" i
    $RELAY "$build/reco-relay" --state "$LOGS/relay" >"$LOGS/relay.log" 2>&1 & PIDS+=($!)
    sleep 0.5
    invite=$("$build/reco-relay" invite --state "$LOGS/relay" | sed -n 's/^    //p')
    $HOST timeout 60 "$build/reco" join 10.1.0.1:51820 "$invite" --state "$LOGS/host" \
        >"$LOGS/join.log" 2>&1 || return 1
    $HOST "$build/reco" host --state "$LOGS/host" >"$LOGS/host.log" 2>&1 & PIDS+=($!)
    for ((i = 0; i < 100; i++)); do
        code=$(sed -n 's/.*pair code, valid for 5 minutes: //p' "$LOGS/host.log")
        [ -n "$code" ] && break
        sleep 0.1
    done
    $CLIENT timeout 60 "$build/reco" connect 10.2.0.1:51820 "$code" --state "$LOGS/client" \
        </dev/null >"$LOGS/pair.log" 2>&1
}

relay_check() {
    local build=${1:-build/debug} failed=0 r round
    command -v ping >/dev/null || { echo "ping is missing"; exit 1; }
    prepare "$build"

    r=0
    if $CLIENT ping -c 1 -W 1 10.1.0.2 >/dev/null 2>&1; then r=1; fi
    result $r "client cannot reach the host directly"

    r=0
    pair_computers "$build" || r=1
    grep -q '10000 answers received' "$LOGS/pair.log" || r=1
    result $r "join, pair and first connection: 10000 packets through the relay"

    for round in 1 2; do
        r=0
        connect_client "$build" "$round" || r=$?
        grep -q '10000 answers received' "$LOGS/client$round.log" || r=1
        result $r "connection $round: 10000 packets through the relay"
        r=0
        grep -q 'channel [0-9a-f]* closed' "$LOGS/client$round.log" || r=1
        result $r "connection $round: closed and confirmed"
    done

    kill -TERM "${PIDS[@]}" 2>/dev/null || true
    wait "${PIDS[@]}" 2>/dev/null || true
    PIDS=()
    r=0
    if grep -E 'Sanitizer|runtime error' "$LOGS"/*.log; then r=1; fi
    result $r "no memory errors reported"
    return $failed
}

check() {
    local build=${1:-build/debug} tmp failed=0
    for tool in python3 tcpdump ping; do
        command -v "$tool" >/dev/null || { echo "$tool is missing"; exit 1; }
    done
    prepare "$build"
    tmp=$LOGS

    pair_computers "$build" || { echo "pairing failed, see $tmp"; exit 1; }
    mkfifo "$tmp/code"
    $CLIENT "$build/reco" connect --state "$tmp/client" <"$tmp/code" >"$tmp/client.log" 2>&1 & PIDS+=($!)
    exec 3>"$tmp/code"
    sleep 1
    sed -n 's/.*code for this connection: //p' "$tmp/host.log" >&3
    sleep 1
    for side in 1 2; do
        if ! kill -0 "${PIDS[$side]}" 2>/dev/null; then
            echo "The tunnel program stopped right away:"
            cat "$tmp/host.log" "$tmp/client.log"
            echo "This is expected until the TUN step is done, see docs/roadmap.md"
            exit 1
        fi
    done
    $HOST tcpdump -i veth-h -U -w "$tmp/wire.pcap" >/dev/null 2>&1 & PIDS+=($!)
    sleep 1

    local r=0
    $CLIENT ping -c 3 -W 2 10.77.0.1 >"$tmp/ping.log" 2>&1 || r=$?
    result $r "ping through the tunnel"

    if [ $r -eq 0 ]; then
        $HOST python3 "$LAB_DIR/echo.py" server >"$tmp/server.log" 2>&1 & PIDS+=($!)
        sleep 1
        r=0
        $CLIENT timeout 60 python3 "$LAB_DIR/echo.py" client >"$tmp/tcp.log" 2>&1 || r=$?
        result $r "RDP port 3389: 20 MB there and back without an error"
        sleep 1
        if grep -aq RECO-PLAINTEXT-MARKER "$tmp/wire.pcap"; then
            echo "  open  not encrypted, content is readable on the wire (see the encryption step)"
        else
            echo "  ok    content is not readable on the wire"
        fi
    fi

    kill -TERM "${PIDS[1]}" "${PIDS[2]}" 2>/dev/null || true
    wait "${PIDS[1]}" "${PIDS[2]}" 2>/dev/null || true
    r=0
    if grep -E 'Sanitizer|runtime error' "$tmp/host.log" "$tmp/client.log"; then r=1; fi
    result $r "no memory errors reported"
    return $failed
}

case "$1" in
up)
    lab_up
    echo "Lab is up: host 10.1.0.2, client 10.2.0.2, relay 10.1.0.1 and 10.2.0.1"
    ;;
down)
    lab_down
    echo "Lab is down"
    ;;
run)
    [ $# -ge 3 ] || usage
    case "$2" in host | client | relay) ;; *) usage ;; esac
    ns="reco-$2"
    shift 2
    exec ip netns exec "$ns" "$@"
    ;;
relay-check)
    shift
    relay_check "$@"
    ;;
check)
    shift
    check "$@"
    ;;
*) usage ;;
esac
