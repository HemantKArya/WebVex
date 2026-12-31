#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${WEBVEX_VERSION:-0.0.2}"
ARCH="amd64"
DIST_DIR="${ROOT_DIR}/dist"
STAGE="${DIST_DIR}/webvex_${VERSION}_${ARCH}"

mkdir -p "${DIST_DIR}"
rm -rf "${STAGE}"

mkdir -p "${STAGE}/DEBIAN" "${STAGE}/usr/bin" "${STAGE}/usr/include" "${STAGE}/usr/lib/webvex" "${STAGE}/usr/lib/pkgconfig" "${STAGE}/etc/ld.so.conf.d"
chmod 0755 "${STAGE}/DEBIAN"

cp -f "${ROOT_DIR}/target/release/webvex" "${STAGE}/usr/bin/webvex"
cp -f "${ROOT_DIR}/include/webvex.h" "${STAGE}/usr/include/webvex.h"
cp -f "${ROOT_DIR}/include/webvex_gtk.h" "${STAGE}/usr/include/webvex_gtk.h"
cp -f "${ROOT_DIR}/packaging/webvex.pc" "${STAGE}/usr/lib/pkgconfig/webvex.pc"
echo "/usr/lib/webvex" > "${STAGE}/etc/ld.so.conf.d/webvex.conf"
[ -f "${ROOT_DIR}/loader/build/libwebvex_loader.a" ] && cp -f "${ROOT_DIR}/loader/build/libwebvex_loader.a" "${STAGE}/usr/lib/webvex/"
[ -f "${ROOT_DIR}/loader/build/libwebvex_loader.so" ] && cp -f "${ROOT_DIR}/loader/build/libwebvex_loader.so" "${STAGE}/usr/lib/webvex/"
[ -f "${ROOT_DIR}/loader/build/libwebvex_gtk.a" ] && cp -f "${ROOT_DIR}/loader/build/libwebvex_gtk.a" "${STAGE}/usr/lib/webvex/"

cat > "${STAGE}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v ldconfig >/dev/null 2>&1; then
    ldconfig
fi
EOF
chmod 0755 "${STAGE}/DEBIAN/postinst"

cat > "${STAGE}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v ldconfig >/dev/null 2>&1; then
    ldconfig
fi
EOF
chmod 0755 "${STAGE}/DEBIAN/postrm"

cat > "${STAGE}/DEBIAN/control" <<EOF
Package: webvex
Version: ${VERSION}
Section: devel
Priority: optional
Architecture: ${ARCH}
Maintainer: WebVex Maintainers <dev@webvex.local>
Provides: webvex-cli
Replaces: webvex-cli
Conflicts: webvex-cli
Depends: libc6 (>= 2.35), curl, ca-certificates, tar, zstd
Description: Shared Chromium WebView runtime CLI, loader, and C headers for Linux
 Lightweight shared Chromium runtime loader, CLI manager, pkg-config file,
 and C/GTK3 headers for Linux desktop and Tauri v2 applications.
EOF

dpkg-deb --build --root-owner-group "${STAGE}" "${DIST_DIR}/webvex_${VERSION}_${ARCH}.deb"
rm -rf "${STAGE}"
echo "Built: ${DIST_DIR}/webvex_${VERSION}_${ARCH}.deb"

if [ "${1:-}" = "--with-runtime" ]; then
    RT_SRC="${WEBVEX_RUNTIME_SRC:-${XDG_DATA_HOME:-$HOME/.local/share}/webvex/runtime/${VERSION}}"
    RT_STAGE="${DIST_DIR}/webvex-runtime_${VERSION}_${ARCH}"
    rm -rf "${RT_STAGE}"
    mkdir -p "${RT_STAGE}/DEBIAN" "${RT_STAGE}/opt/webvex/runtime/${VERSION}"
    chmod 0755 "${RT_STAGE}/DEBIAN"
    cp -a "${RT_SRC}/." "${RT_STAGE}/opt/webvex/runtime/${VERSION}/"
    ln -sfn "/opt/webvex/runtime/${VERSION}" "${RT_STAGE}/opt/webvex/runtime/current"
    cat > "${RT_STAGE}/DEBIAN/control" <<EOF
Package: webvex-runtime
Version: ${VERSION}
Section: libs
Priority: optional
Architecture: ${ARCH}
Maintainer: WebVex Maintainers <dev@webvex.local>
Depends: libc6 (>= 2.35), libnss3, libgbm1, libasound2t64 | libasound2, libatk1.0-0t64 | libatk1.0-0, libatk-bridge2.0-0t64 | libatk-bridge2.0-0, libcups2t64 | libcups2, libdrm2, libxkbcommon0, libxcomposite1, libxdamage1, libxfixes3, libxrandr2, libpango-1.0-0, libcairo2
Description: Shared Chromium runtime for WebVex Linux applications
 Install once on Linux and share across all WebVex and Tauri v2 applications.
EOF
    dpkg-deb --build --root-owner-group "${RT_STAGE}" "${DIST_DIR}/webvex-runtime_${VERSION}_${ARCH}.deb"
    rm -rf "${RT_STAGE}"
    echo "Built: ${DIST_DIR}/webvex-runtime_${VERSION}_${ARCH}.deb"
fi
