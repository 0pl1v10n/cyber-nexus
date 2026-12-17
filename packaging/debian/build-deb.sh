#!/usr/bin/env bash
# Build a Debian binary package (.deb) without debhelper.
#
# Usage:
#   VERSION=0.2.1 packaging/debian/build-deb.sh
#
# The default version comes from meson.build. The build is staged under a
# temporary root, given Debian metadata, and packed with dpkg-deb.
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd -- "$SCRIPT_DIR/../.." && pwd)

VERSION=${VERSION:-$(sed -n "s/^  version: '\([^']*\)',/\1/p" "$ROOT/meson.build" | head -n1)}

if [ -z "${VERSION}" ]; then
  echo "Cannot determine the package version" >&2
  exit 1
fi

ARCH=${ARCH:-$(dpkg --print-architecture)}
BUILD_DIR=$(mktemp -d)
PKGROOT=$(mktemp -d)
trap 'rm -rf "$BUILD_DIR" "$PKGROOT"' EXIT

meson setup "$BUILD_DIR" "$ROOT" \
  --prefix=/usr \
  --buildtype=release \
  -Dgithub_repo=0pl1v10n/ncpd
meson compile -C "$BUILD_DIR"
DESTDIR="$PKGROOT" meson install -C "$BUILD_DIR"

mkdir -p "$PKGROOT/DEBIAN"
chmod 755 "$PKGROOT" "$PKGROOT/DEBIAN"
INSTALLED_SIZE=$(du -sk "$PKGROOT/usr" | cut -f1)

# The t64 alternatives cover the Ubuntu 24.04+ ABI transition. Debian and
# older Ubuntu releases use the first name in each alternative.
DEPENDS="libc6 (>= 2.34), \
libgtk-3-0 | libgtk-3-0t64, \
libglib2.0-0 | libglib2.0-0t64, \
libjson-glib-1.0-0 | libjson-glib-1.0-0t64, \
libsoup-3.0-0 | libsoup-3.0-0t64, \
libarchive13 | libarchive13t64, \
libsecret-1-0 | libsecret-1-0t64, \
libsqlite3-0, \
desktop-file-utils, \
gtk-update-icon-cache, \
hicolor-icon-theme"

cat > "$PKGROOT/DEBIAN/control" <<EOF
Package: ncpd
Version: $VERSION
Section: games
Priority: optional
Architecture: $ARCH
Maintainer: 0pl1v10n <0pl1v10n@users.noreply.github.com>
Installed-Size: $INSTALLED_SIZE
Depends: $DEPENDS
Recommends: pkexec | policykit-1, xdg-utils
Homepage: https://github.com/0pl1v10n/ncpd
Description: Curated Cyberpunk 2077 mod pack manager
 NCPD is a native GTK3 manager for a curated Cyberpunk 2077 mod
 pack. It detects Steam/Proton installations, tracks the game build,
 validates dependencies, deploys and undeploys mods with a journal, and
 browses the Nexus Mods catalogue.
EOF

cat > "$PKGROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF

cat > "$PKGROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF

chmod 755 "$PKGROOT/DEBIAN/postinst" "$PKGROOT/DEBIAN/postrm"
(cd "$PKGROOT" && find usr -type f -exec md5sum {} + > DEBIAN/md5sums)

mkdir -p "$ROOT/dist"
dpkg-deb --build --root-owner-group "$PKGROOT" \
  "$ROOT/dist/ncpd_${VERSION}_${ARCH}.deb"
