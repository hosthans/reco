#!/bin/sh
# Builds build/windows/reco.exe. Runs in an MSYS2 UCRT64 shell with gcc and libsodium, or on
# another system with CC set to a MinGW cross compiler and SODIUM to its libsodium.
set -eu
cd "$(dirname "$0")/../.."

CC=${CC:-gcc}
SODIUM=${SODIUM:-/ucrt64}
out=build/windows
mkdir -p "$out"

"$CC" -std=c17 -O2 -Wall -Wextra -static -fstack-protector-strong \
    -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0A00 -DWIN32_LEAN_AND_MEAN -DSODIUM_STATIC \
    -Isrc/platform/windows/compat -Iinclude -Isrc -I"$SODIUM/include" \
    src/core/*.c src/core/*/*.c src/endpoint/*.c \
    src/platform/log.c src/platform/clock_windows.c src/platform/keys_windows.c \
    src/platform/state_windows.c src/platform/vault.c src/platform/keystore_windows.c \
    src/platform/signals_windows.c src/platform/udp_windows.c \
    src/platform/wait_windows.c src/platform/tun_windows.c src/platform/service_windows.c \
    src/platform/service_request.c src/platform/share_windows.c \
    -L"$SODIUM/lib" -lsodium -lws2_32 -liphlpapi -ladvapi32 -lwtsapi32 -lole32 -loleaut32 -lwbemuuid -lcrypt32 \
    -o "$out/reco.exe"
echo "$out/reco.exe"
