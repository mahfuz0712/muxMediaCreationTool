#!/bin/sh
# build-deb.sh <build-dir> <version> <out-dir>
# Stages `cmake --install` into a package tree and writes muxMediaCreationTool-x86-64-<version>.deb
set -eu
BUILD=$1; VER=$2; OUT=$3
ROOT=$(mktemp -d)
cmake --install "$BUILD" --prefix /usr --destdir "$ROOT" 2>/dev/null || DESTDIR="$ROOT" cmake --install "$BUILD" --prefix /usr
mkdir -p "$ROOT/DEBIAN" "$OUT"
SIZE=$(du -sk "$ROOT" | cut -f1)
cat > "$ROOT/DEBIAN/control" <<CTL
Package: mux-media-creation-tool
Version: $VER
Section: utils
Priority: optional
Architecture: amd64
Depends: libc6, libstdc++6, libqt6core6t64 | libqt6core6, libqt6gui6t64 | libqt6gui6, libqt6widgets6t64 | libqt6widgets6, libqt6network6t64 | libqt6network6, polkitd | policykit-1, pkexec | policykit-1
Recommends: udisks2
Installed-Size: $SIZE
Maintainer: MUXOS Project <noreply@users.noreply.github.com>
Homepage: https://github.com/mahfuz0712/muxMediaCreationTool
Description: MUX Media Creation Tool
 Creates bootable muxOS USB drives. Verifies the image, refuses system disks,
 and writes through a privileged helper started with pkexec.
CTL
chmod 0755 "$ROOT/DEBIAN"
find "$ROOT/usr" -type d -exec chmod 0755 {} +
dpkg-deb --root-owner-group --build "$ROOT" "$OUT/muxMediaCreationTool-x86-64-$VER.deb"
rm -rf "$ROOT"
