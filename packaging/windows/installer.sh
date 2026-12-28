#!/bin/sh
# Builds build/reco-VERSION-windows-x86_64-setup.exe from reco.exe, the window and Wintun.
# Needs NSIS (makensis), curl and unzip.
set -eu
cd "$(dirname "$0")/../.."

WINTUN=wintun-0.14.1.zip
WINTUN_SHA=07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51

version=$(awk '/define RECO_VERSION_(MAJOR|MINOR|PATCH)/{v=v s $3; s="."} END{print v}' include/reco/reco.h)
out=build/windows
[ -f "$out/reco.exe" ] || { echo "run packaging/windows/build.sh first"; exit 1; }
[ -f "$out/reco-gui.exe" ] || { echo "$out/reco-gui.exe is missing"; exit 1; }

[ -f "$out/$WINTUN" ] || curl -fL -o "$out/$WINTUN" "https://www.wintun.net/builds/$WINTUN"
echo "$WINTUN_SHA  $out/$WINTUN" | sha256sum -c -
unzip -o -q -j "$out/$WINTUN" wintun/bin/amd64/wintun.dll wintun/LICENSE.txt -d "$out"
mv "$out/LICENSE.txt" "$out/wintun-license.txt"

cp packaging/windows/reco-share.ps1 packaging/windows/reco-share.cmd packaging/windows/path.ps1 "$out"
"${MAKENSIS:-makensis}" -V2 -DVERSION="$version" packaging/windows/reco.nsi
(cd build && sha256sum "reco-$version-windows-x86_64-setup.exe" \
    >"reco-$version-windows-x86_64-setup.exe.sha256")
echo "build/reco-$version-windows-x86_64-setup.exe"
