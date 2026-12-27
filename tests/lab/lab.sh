#!/usr/bin/env bash
set -euo pipefail

usage() {
    echo "Usage: sudo tests/lab/lab.sh <command>"
    echo "  up                          create the two computers"
    echo "  run <host|client> <cmd...>  run a program on one of them"
    echo "  check [program]             test the tunnel: ping, RDP port, plaintext"
    echo "  down                        remove everything"
    exit 1
}
[ $# -ge 1 ] || usage
[ "$(id -u)" -eq 0 ] || { echo "The lab needs root: sudo tests/lab/lab.sh $*"; exit 1; }

LAB_DIR=$(cd "$(dirname "$0")" && pwd)
HOST="ip netns exec reco-host"
CLIENT="ip netns exec reco-client"

lab_up() {
    ip netns add reco-host
    ip netns add reco-client
    ip link add veth-h netns reco-host type veth peer name veth-c netns reco-client
    ip -n reco-host addr add 192.0.2.1/24 dev veth-h
    ip -n reco-client addr add 192.0.2.2/24 dev veth-c
    ip -n reco-host link set lo up
    ip -n reco-host link set veth-h up
    ip -n reco-client link set lo up
    ip -n reco-client link set veth-c up
}
lab_down() {
    for ns in reco-host reco-client; do ip netns del "$ns" 2>/dev/null || true; done
}

PIDS=()
LOGS=""
check() {
    local reco=${1:-build/debug/reco} tmp failed=0
    [ -x "$reco" ] || { echo "$reco is missing, run make first"; exit 1; }
    for tool in python3 tcpdump ping; do
        command -v "$tool" >/dev/null || { echo "$tool is missing"; exit 1; }
    done
    tmp=$(mktemp -d)
    LOGS=$tmp
    grep -q '^reco-host' <<<"$(ip netns list)" || lab_up
    trap 'kill "${PIDS[@]}" 2>/dev/null; wait 2>/dev/null; echo "Logs: $LOGS"' EXIT
    result() {
        if [ "$1" -eq 0 ]; then echo "  ok    $2"; else echo "  FAIL  $2"; failed=1; fi
    }

    $HOST "$reco" --address 10.77.0.1/24 >"$tmp/host.log" 2>&1 & PIDS+=($!)
    $CLIENT "$reco" --address 10.77.0.2/24 --peer 192.0.2.1:51820 --listen 0 >"$tmp/client.log" 2>&1 & PIDS+=($!)
    sleep 1
    for side in 0 1; do
        if ! kill -0 "${PIDS[$side]}" 2>/dev/null; then
            echo "The tunnel program stopped right away:"
            cat "$tmp/host.log" "$tmp/client.log"
            if grep -q "not implemented" "$tmp/host.log"; then
                echo "This is expected until the TUN step is done, see docs/roadmap.md"
            fi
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

    kill -TERM "${PIDS[0]}" "${PIDS[1]}" 2>/dev/null || true
    wait "${PIDS[0]}" "${PIDS[1]}" 2>/dev/null || true
    r=0
    if grep -E 'Sanitizer|runtime error' "$tmp/host.log" "$tmp/client.log"; then r=1; fi
    result $r "no memory errors reported"
    return $failed
}

case "$1" in
up)
    lab_up
    echo "Lab is up: host 192.0.2.1, client 192.0.2.2"
    ;;
down)
    lab_down
    echo "Lab is down"
    ;;
run)
    [ $# -ge 3 ] || usage
    case "$2" in host | client) ;; *) usage ;; esac
    ns="reco-$2"
    shift 2
    exec ip netns exec "$ns" "$@"
    ;;
check)
    shift
    check "$@"
    ;;
*) usage ;;
esac
