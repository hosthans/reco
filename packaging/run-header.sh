#!/bin/sh
# reco installer. Run it with: sh reco-VERSION-linux-ARCH.run
set -eu
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
start=$(awk '/^__ARCHIVE__$/ { print NR + 1; exit }' "$0")
tail -n "+$start" "$0" | tar -xz --no-same-owner -C "$dir"
cd "$dir"/reco-*
# With a screen a window asks, without one (a server) or with arguments the terminal does.
if [ $# -eq 0 ] && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && [ "$(id -u)" -ne 0 ] &&
    command -v pkexec >/dev/null 2>&1 && ./bin/reco-setup --check >/dev/null 2>&1 && ./bin/reco-setup; then
    :
elif [ "$(id -u)" -eq 0 ] || [ "${1:-}" = --help ]; then
    ./install.sh "$@"
else
    sudo ./install.sh "$@"
fi
exit 0
__ARCHIVE__
