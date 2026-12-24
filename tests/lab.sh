#!/usr/bin/env bash
# Test lab: two network namespaces that behave like two separate computers.
#
#   client                                 host
#   192.0.2.2  <---- "the internet" ---->  192.0.2.1     real addresses
#   10.77.0.2  <======= tunnel =========>  10.77.0.1     addresses inside the tunnel
#   you sit here                           RDP server, port 3389
set -euo pipefail

usage() {
    echo "Usage: sudo tests/lab.sh <command>"
    echo "  up                          create the two computers"
    echo "  run <host|client> <cmd...>  run a program on one of them"
    echo "  check [program]             test the tunnel: ping, RDP port, plaintext"
    echo "  down                        remove everything"
    exit 1
}
[ $# -ge 1 ] || usage
[ "$(id -u)" -eq 0 ] || { echo "The lab needs root: sudo tests/lab.sh $*"; exit 1; }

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
check() {
    local reco=${1:-build/debug/reco} tmp failed=0
    [ -x "$reco" ] || { echo "$reco is missing, run make first"; exit 1; }
    for tool in python3 tcpdump ping; do
        command -v "$tool" >/dev/null || { echo "$tool is missing"; exit 1; }
    done
    tmp=$(mktemp -d)
    ip netns list | grep -q '^reco-host' || lab_up
    # shellcheck disable=SC2064
    trap 'kill "${PIDS[@]}" 2>/dev/null; wait 2>/dev/null; echo "Logs: '"$tmp"'"' EXIT
    result() { # exit code, text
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
                echo "This is expected until step 2 is done, see docs/roadmap.md"
            fi
            exit 1
        fi
    done
    $HOST tcpdump -i veth-h -U -w "$tmp/wire.pcap" >/dev/null 2>&1 & PIDS+=($!)
    sleep 1

    local r=0
    $CLIENT ping -c 3 -W 2 10.77.0.1 >"$tmp/ping.log" 2>&1 || r=$?
    result $r "ping through the tunnel"

    # Stands in for RDP: a TCP connection to port 3389 with traffic in both directions
    cat >"$tmp/echo.py" <<'PY'
import hashlib, os, socket, sys, threading
MARK = b"RECO-PLAINTEXT-MARKER"
SIZE = 20_000_000
if sys.argv[1] == "server":
    s = socket.create_server(("10.77.0.1", 3389))
    c, _ = s.accept()
    while data := c.recv(65536):
        c.sendall(data)
else:
    c = socket.create_connection(("10.77.0.1", 3389), timeout=10)
    block = (MARK + os.urandom(43)) * 1024
    payload = (block * (SIZE // len(block) + 1))[:SIZE]
    threading.Thread(target=lambda: (c.sendall(payload), c.shutdown(socket.SHUT_WR)), daemon=True).start()
    got = hashlib.sha256()
    n = 0
    while data := c.recv(65536):
        got.update(data)
        n += len(data)
    sys.exit(0 if n == SIZE and got.digest() == hashlib.sha256(payload).digest() else 1)
PY
    if [ $r -eq 0 ]; then
        $HOST python3 "$tmp/echo.py" server >"$tmp/server.log" 2>&1 & PIDS+=($!)
        sleep 1
        r=0
        $CLIENT timeout 60 python3 "$tmp/echo.py" client >"$tmp/tcp.log" 2>&1 || r=$?
        result $r "RDP port 3389: 20 MB there and back without an error"
        sleep 1
        if grep -aq RECO-PLAINTEXT-MARKER "$tmp/wire.pcap"; then
            echo "  open  not encrypted, content is readable on the wire (step 4)"
        else
            echo "  ok    content is not readable on the wire"
        fi
    fi

    # Stop both sides and look for reports of AddressSanitizer and UBSan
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
