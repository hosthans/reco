#!/bin/sh
# Builds a static libsodium for old macOS versions too, Homebrew's one only fits the build machine.
# Prints the directory for PKG_CONFIG_PATH.
set -eu
cd "$(dirname "$0")/../.."

VERSION=1.0.23
SHA=7a43b97568d3a6b6dbfe1ccef8f13a7a0a04d8ec06499c0353014d5bfe47adf4
URL=https://github.com/jedisct1/libsodium/releases/download/$VERSION-RELEASE/libsodium-$VERSION.tar.gz

out=$PWD/build/libsodium
mkdir -p "$out"
curl -fsSL -o "$out/source.tar.gz" "$URL"
echo "$SHA  $out/source.tar.gz" | shasum -a 256 -c - >&2
tar -xzf "$out/source.tar.gz" -C "$out"
(cd "$out/libsodium-$VERSION" &&
    ./configure --prefix="$out/prefix" --disable-shared >&2 &&
    make -j4 install >&2)
echo "$out/prefix/lib/pkgconfig"
