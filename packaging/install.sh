#!/bin/sh
# Installs and removes reco. Runs from a release archive (./bin) or from a source tree after
# `make release`. Without arguments it asks what to do.
set -eu

PREFIX=${PREFIX:-/usr/local}
BINDIR=$PREFIX/bin
HERE=$(cd "$(dirname "$0")" && pwd)
SELF=$HERE/$(basename "$0")
if [ -d "$HERE/bin" ]; then
    BIN=$HERE/bin GUI=$HERE/bin/reco-gui
else
    BIN=$HERE/../build/release GUI=$HERE/../rust/target/release/reco-gui
fi

usage() {
    cat <<TEXT
Usage: sudo ./install.sh                          ask what to do
       sudo ./install.sh endpoint [--share] [--user NAME]
                                                  this computer as host or client;
                                                  --share: give access to devices in its network
       sudo ./install.sh relay [name or address] [port]
                                                  the server, as a systemd service
       sudo ./install.sh uninstall                remove the programs, keys stay
TEXT
    exit 1
}

fail() {
    echo "error: $*" >&2
    exit 1
}
has() { command -v "$1" >/dev/null 2>&1; }
unit() { sed "s|@BINDIR@|$BINDIR|g" "$HERE/$1" >"$2" && chmod 644 "$2"; }
firewall_is_on() { has ufw && ufw status 2>/dev/null | grep -q '^Status: active'; }

# Installs only what is missing.
dependencies() { # program or library that needs them
    missing=""
    ldd "$1" 2>/dev/null | grep -q 'libsodium.*not found' && missing="sodium"
    for tool in $2; do
        has "$tool" || missing="$missing $tool"
    done
    [ -n "$missing" ] || return 0
    echo "Installing what is missing:$missing"
    packages=""
    for item in $missing; do
        if has apt-get; then
            case $item in
            sodium) packages="$packages libsodium23" ;;
            setcap) packages="$packages libcap2-bin" ;;
            setfacl) packages="$packages acl" ;;
            nft) packages="$packages nftables" ;;
            esac
        else
            case $item in
            sodium) packages="$packages libsodium" ;;
            setcap) packages="$packages libcap" ;;
            setfacl) packages="$packages acl" ;;
            nft) packages="$packages nftables" ;;
            esac
        fi
    done
    # shellcheck disable=SC2086
    if has pacman; then
        pacman -S --needed --noconfirm $packages
    elif has apt-get; then
        apt-get install -y $packages || { apt-get update && apt-get install -y $packages; }
    elif has dnf; then
        dnf install -y $packages
    else
        fail "unknown distribution, install these packages yourself: $packages"
    fi
}

# The window loads these while it runs, ldd does not show them. pkexec is for the setup window.
window_dependencies() {
    packages=""
    for entry in \
        libxkbcommon.so.0:libxkbcommon0:libxkbcommon:libxkbcommon \
        libxkbcommon-x11.so.0:libxkbcommon-x11-0:libxkbcommon-x11:libxkbcommon-x11 \
        libwayland-client.so.0:libwayland-client0:wayland:libwayland-client \
        libX11.so.6:libx11-6:libx11:libX11 \
        libXcursor.so.1:libxcursor1:libxcursor:libXcursor \
        libXi.so.6:libxi6:libxi:libXi \
        libEGL.so.1:libegl1:libglvnd:libglvnd-egl \
        libGL.so.1:libgl1:libglvnd:libglvnd-glx \
        libvulkan.so.1:libvulkan1:vulkan-icd-loader:vulkan-loader; do
        IFS=: read -r library apt pacman dnf <<NAMES
$entry
NAMES
        ldconfig -p | grep -q "$library " && continue
        if has pacman; then
            packages="$packages $pacman"
        elif has apt-get; then
            packages="$packages $apt"
        else
            packages="$packages $dnf"
        fi
    done
    if ! has pkexec; then
        if has apt-get && apt-cache show pkexec >/dev/null 2>&1; then
            packages="$packages pkexec"
        elif has apt-get; then
            packages="$packages policykit-1"
        else
            packages="$packages polkit"
        fi
    fi
    [ -n "$packages" ] || return 0
    echo "Installing what the window needs:$packages"
    # shellcheck disable=SC2086
    if has pacman; then
        pacman -S --needed --noconfirm $packages
    elif has apt-get; then
        apt-get install -y $packages || { apt-get update && apt-get install -y $packages; }
    elif has dnf; then
        dnf install -y $packages
    else
        false
    fi || echo "Install these yourself, the window needs them:$packages"
}

runs_here() {
    [ -x "$1" ] || fail "$1 is missing, run: make release"
    "$1" $2 >/dev/null 2>&1 ||
        fail "$1 does not run on this system, it may need a newer C library. Build it here: make release"
}

install_endpoint() { # share user
    share=$1 user=$2
    [ -x "$BIN/reco" ] || fail "$BIN/reco is missing, run: make release"
    tools="setcap setfacl"
    [ "$share" = no ] || tools="$tools nft"
    dependencies "$BIN/reco" "$tools"
    [ ! -x "$GUI" ] || window_dependencies
    runs_here "$BIN/reco" --version

    groupadd --force --system reco
    install -Dm750 -g reco "$BIN/reco" "$BINDIR/reco"
    # the only special right: create the network device, given up right after that
    setcap cap_net_admin+ep "$BINDIR/reco"
    install -Dm755 "$HERE/reco-share" "$BINDIR/reco-share"
    mkdir -p /etc/systemd/system "$PREFIX/share/applications" "$PREFIX/share/icons/hicolor/512x512/apps"
    unit reco-share.service /etc/systemd/system/reco-share.service
    install -Dm755 "$SELF" "$PREFIX/share/reco/install.sh"
    if [ -x "$GUI" ] && ldd "$GUI" 2>&1 | grep -q 'not found'; then
        echo "The window does not run on this system (older C library). Use the reco command,"
        echo "or build reco on this computer."
    elif [ -x "$GUI" ]; then
        install -Dm755 "$GUI" "$BINDIR/reco-gui"
        unit reco.desktop "$PREFIX/share/applications/reco.desktop"
        install -Dm644 "$HERE/reco.png" "$PREFIX/share/icons/hicolor/512x512/apps/reco.png"
        rm -f "$PREFIX/share/icons/hicolor/scalable/apps/reco.svg"
    fi
    systemctl daemon-reload

    if [ -n "$user" ] && [ "$user" != root ]; then
        usermod -aG reco "$user"
        # the access list works at once, the group only after the next login
        setfacl -m "u:$user:rx" "$BINDIR/reco" || echo "Log out and in again before you use reco."
    else
        echo "Allow a user with: sudo usermod -aG reco <user>"
    fi

    if [ "$share" = yes ]; then
        systemctl enable reco-share
        systemctl restart reco-share
        if firewall_is_on; then
            ufw route allow in on reco0
            echo "Firewall ufw: forwarding from reco0 is now allowed."
        fi
        echo "This computer can give access to its network. Choose the devices in reco."
    fi
    echo "reco is installed."
}

install_relay() { # public name or empty
    [ -x "$BIN/reco-relay" ] || fail "$BIN/reco-relay is missing, run: make release"
    has systemctl || fail "the relay needs systemd"
    dependencies "$BIN/reco-relay" ""
    runs_here "$BIN/reco-relay" --help
    id reco-relay >/dev/null 2>&1 ||
        useradd --system --no-create-home --shell /usr/sbin/nologin reco-relay
    install -Dm755 "$BIN/reco-relay" "$BINDIR/reco-relay"
    mkdir -p /etc/systemd/system
    unit reco-relay.service /etc/systemd/system/reco-relay.service
    install -Dm755 "$SELF" "$PREFIX/share/reco/install.sh"
    systemctl daemon-reload
    install -d -m700 -o reco-relay -g reco-relay /var/lib/reco-relay
    [ -z "${2:-}" ] || "$BINDIR/reco-relay" port "$2" --state /var/lib/reco-relay
    port=$(cat /var/lib/reco-relay/port 2>/dev/null || echo 51820)
    systemctl enable reco-relay
    systemctl restart reco-relay
    [ -z "$1" ] || "$BINDIR/reco-relay" address "$1"
    if firewall_is_on; then
        ufw allow "$port/udp"
        echo "Firewall ufw: UDP port $port is now open."
    else
        echo "Make sure that UDP port $port is open, also at your provider."
    fi
    echo "The relay is running."
    echo "  sudo reco-relay invite NAME     add a host"
    echo "  sudo reco-relay help            everything else"
}

uninstall() {
    for service in reco-share reco-relay; do
        if [ -f "/etc/systemd/system/$service.service" ]; then
            systemctl disable --now "$service" || true
            rm -f "/etc/systemd/system/$service.service"
        fi
    done
    systemctl daemon-reload || true
    rm -f "$BINDIR/reco" "$BINDIR/reco-gui" "$BINDIR/reco-relay" "$BINDIR/reco-share" \
        "$PREFIX/share/applications/reco.desktop" \
        "$PREFIX/share/icons/hicolor/scalable/apps/reco.svg" \
        "$PREFIX/share/icons/hicolor/512x512/apps/reco.png" "$PREFIX/share/reco/install.sh"
    echo "reco is removed. Keys and settings stay in ~/.config and /var/lib/reco-relay."
}

yes_no() { # question, default y or n
    printf '%s [%s] ' "$1" "$([ "$2" = y ] && echo Y/n || echo y/N)"
    read -r answer || answer=""
    case ${answer:-$2} in [yYjJ]*) return 0 ;; *) return 1 ;; esac
}

wizard() {
    echo "reco setup"
    echo
    echo "  1) this computer: connect to others or be connected to"
    echo "  2) the server: the relay both sides connect through"
    echo "  3) remove reco"
    printf 'Choose 1, 2 or 3: '
    read -r choice || choice=""
    case $choice in
    1)
        share=no
        yes_no "Should this computer give access to devices in its network?" n && share=yes
        install_endpoint "$share" "$user"
        ;;
    2)
        printf 'Public name or IPv4 address of this server (empty: decide later): '
        read -r address || address=""
        printf 'UDP port (empty: keep the current one, 51820 at first): '
        read -r port || port=""
        install_relay "$address" "$port"
        ;;
    3) yes_no "Remove reco?" n && uninstall ;;
    *) fail "nothing chosen" ;;
    esac
}

command=${1:-}
[ $# -eq 0 ] || shift
case $command in -h | --help | help) usage ;; esac
[ "$(id -u)" -eq 0 ] || fail "root is needed, run it with sudo"
user=${SUDO_USER:-}
[ -n "$user" ] || [ -z "${PKEXEC_UID:-}" ] || user=$(id -nu "$PKEXEC_UID")

case $command in
"") wizard ;;
endpoint)
    share=no
    while [ $# -gt 0 ]; do
        case $1 in
        --share) share=yes ;;
        --user) [ $# -gt 1 ] || usage; user=$2; shift ;;
        *) usage ;;
        esac
        shift
    done
    install_endpoint "$share" "$user"
    ;;
relay)
    [ $# -le 2 ] || usage
    install_relay "${1:-}" "${2:-}"
    ;;
uninstall) uninstall ;;
*) usage ;;
esac
