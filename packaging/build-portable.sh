#!/bin/sh
# Builds the installer inside Ubuntu 22.04, so that it runs on Ubuntu 22.04, Debian 12 and anything
# newer. Needs no root and no container program: user namespaces with /etc/subuid, curl.
# libsodium is linked into the programs, so its version on the target does not matter.
set -eu

UBUNTU=ubuntu-base-22.04.5-base-amd64.tar.gz
UBUNTU_SHA=242cd8898b33ea806ef5f13b1076ed7c76f9f989d18384452f7166692438ff1a
UBUNTU_URL=https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release/$UBUNTU
RUSTUP_URL=https://static.rust-lang.org/rustup/dist/x86_64-unknown-linux-gnu/rustup-init
RUST=1.94.0

SOURCE=$(cd "$(dirname "$0")/.." && pwd)
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/reco-build
ROOT=$CACHE/ubuntu-22.04
space() { unshare --map-root-user --map-auto "$@"; }

[ "$(uname -m)" = x86_64 ] || { echo "only x86_64 for now"; exit 1; }
mkdir -p "$CACHE/download"
if [ ! -f "$ROOT/.ready" ]; then
    curl -fL -o "$CACHE/download/$UBUNTU" "$UBUNTU_URL"
    echo "$UBUNTU_SHA  $CACHE/download/$UBUNTU" | sha256sum -c -
    curl -fL -o "$CACHE/download/rustup-init" "$RUSTUP_URL"
    curl -fsSL "$RUSTUP_URL.sha256" |
        awk -v file="$CACHE/download/rustup-init" '{ print $1 "  " file }' | sha256sum -c -
    space rm -rf "$ROOT"
    mkdir -p "$ROOT"
    space tar -xzf "$CACHE/download/$UBUNTU" -C "$ROOT"
fi

# the sources as they are now, without build results
space rm -rf "$ROOT/src"
mkdir -p "$ROOT/src"
tar -C "$SOURCE" --exclude=./build --exclude=./rust/target --exclude=./.git -cf - . |
    tar -C "$ROOT/src" -xf -

cat >"$ROOT/build.sh" <<INSIDE
#!/bin/sh
set -eu
export HOME=/root PATH=/root/.cargo/bin:/usr/sbin:/usr/bin:/sbin:/bin LANG=C.UTF-8
if [ ! -f /.ready ]; then
    echo 'APT::Sandbox::User "root";' >/etc/apt/apt.conf.d/no-sandbox
    apt-get update
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \\
        build-essential pkg-config libsodium-dev ca-certificates
    /rustup-init -y --profile minimal --default-toolchain $RUST
    touch /.ready
fi
cd /src
STATIC="-Wl,-Bstatic -lsodium -Wl,-Bdynamic -lpthread"
# libsodium of this system is older, so the tests run here too
make --no-print-directory test SODIUM_LIBS="\$STATIC" | grep 'checks,'
make --no-print-directory installer SODIUM_LIBS="\$STATIC"
INSIDE
chmod +x "$ROOT/build.sh"
[ -f "$ROOT/.ready" ] || cp "$CACHE/download/rustup-init" "$ROOT/rustup-init"
[ -f "$ROOT/.ready" ] || chmod +x "$ROOT/rustup-init"

space --mount --pid --fork sh -c '
    set -eu
    root=$1
    mount -t proc proc "$root/proc"
    mount --rbind /dev "$root/dev"
    mount -t tmpfs tmpfs "$root/tmp"
    rm -f "$root/etc/resolv.conf"
    cp /etc/resolv.conf "$root/etc/resolv.conf"
    chroot "$root" /build.sh
' sh "$ROOT"

mkdir -p "$SOURCE/build/portable"
cp "$ROOT"/src/build/reco-*.run "$ROOT"/src/build/reco-*.run.sha256 "$SOURCE/build/portable/"
echo "build/portable/:"
ls "$SOURCE/build/portable"
