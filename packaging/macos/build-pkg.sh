#!/bin/sh
# Builds build/reco-VERSION-macos-ARCH.dmg with the installer and the uninstaller.
# Needs a release build (make pkg does that) and sips, which is part of macOS.
set -eu
cd "$(dirname "$0")/../.."

version=$1
arch=$(uname -m)
minos=$(vtool -show-build build/release/reco | awk '$1 == "minos" { print $2; exit }')
src=packaging/macos
work=build/macos
name=reco-$version-macos-$arch

fill() { sed -e "s/@VERSION@/$version/g" -e "s/@MINOS@/$minos/g" -e "s/@ARCH@/$arch/g" "$1"; }

rm -rf "$work"
app=$work/root/Applications/reco.app/Contents
support="$work/root/Library/Application Support/reco"
mkdir -p "$app/MacOS" "$app/Resources" "$support" "$work/root/Library/LaunchDaemons" \
    "$work/icon.iconset" "$work/resources" "$work/dmg" "$work/empty"

install -m 755 build/release/reco rust/target/release/reco-gui "$app/MacOS"
fill $src/Info.plist >"$app/Info.plist"
install -m 644 LICENSE "$app/Resources"
install -m 644 packaging/notices/macos.txt "$app/Resources/THIRD-PARTY.txt"
for size in 16 32 128 256 512; do
    sips -z $size $size packaging/icons/reco-macos.png \
        --out "$work/icon.iconset/icon_${size}x$size.png" >/dev/null
    sips -z $((size * 2)) $((size * 2)) packaging/icons/reco-macos.png \
        --out "$work/icon.iconset/icon_${size}x$size@2x.png" >/dev/null
done
iconutil -c icns "$work/icon.iconset" -o "$app/Resources/reco.icns"
install -m 755 $src/reco-share "$support"
install -m 644 $src/org.reco.share.plist "$work/root/Library/LaunchDaemons"

# never "update" another copy of the app, for example one in a build directory
pkgbuild --analyze --root "$work/root" "$work/component.plist" >/dev/null
plutil -replace 0.BundleIsRelocatable -bool NO "$work/component.plist"

pkgbuild --root "$work/root" --component-plist "$work/component.plist" --identifier org.reco.app \
    --version "$version" --scripts $src/scripts-app --install-location / "$work/app.pkg" >/dev/null
pkgbuild --nopayload --identifier org.reco.share --version "$version" \
    --scripts $src/scripts-share "$work/share.pkg" >/dev/null
fill $src/distribution.xml >"$work/distribution.xml"
cp $src/welcome.html $src/conclusion.html "$work/resources"
cp packaging/notices/macos-page.html "$work/resources/license.html"
productbuild --distribution "$work/distribution.xml" --package-path "$work" \
    --resources "$work/resources" "$work/dmg/Install reco.pkg" >/dev/null
pkgbuild --nopayload --identifier org.reco.uninstall --version "$version" \
    --scripts $src/scripts-uninstall "$work/uninstall.pkg" >/dev/null
fill $src/uninstall.xml >"$work/uninstall.xml"
cp $src/uninstall.html "$work/resources"
productbuild --distribution "$work/uninstall.xml" --package-path "$work" \
    --resources "$work/resources" "$work/dmg/Uninstall reco.pkg" >/dev/null

hdiutil create -quiet -ov -volname reco -srcfolder "$work/dmg" -format UDZO "build/$name.dmg"
rm -rf "$work/root"
(cd build && shasum -a 256 "$name.dmg" >"$name.dmg.sha256")
echo "build/$name.dmg"
