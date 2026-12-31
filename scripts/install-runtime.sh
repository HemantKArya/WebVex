#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${WEBVEX_VERSION:-0.0.2}"
INSTALL_BASE="${XDG_DATA_HOME:-$HOME/.local/share}/webvex/runtime"
TARGET_DIR="${INSTALL_BASE}/${VERSION}"
CURRENT_LINK="${INSTALL_BASE}/current"
TMP_LINK="${INSTALL_BASE}/.current.tmp.$$"
BUILD_DIR="${ROOT_DIR}/runtime/build"
CEF_DIR="${ROOT_DIR}/runtime/third_party/cef"

echo "Installing WebVex Evergreen Runtime v${VERSION} to ${TARGET_DIR}..."
mkdir -p "${INSTALL_BASE}"
rm -rf "${TARGET_DIR}"
mkdir -p "${TARGET_DIR}/locales"

cp -f "${BUILD_DIR}/libwebvex_runtime.so" "${TARGET_DIR}/"
cp -f "${BUILD_DIR}/webvex-subprocess" "${TARGET_DIR}/"

# Copy all CEF Release runtime artifacts dynamically so optional files like
# libEGL.so, libGLESv2.so, or snapshot_blob.bin are never missed across CEF branches.
shopt -s nullglob
for f in "${CEF_DIR}/Release/"lib*.so* "${CEF_DIR}/Release/"*.bin "${CEF_DIR}/Release/"*.json; do
    cp -af "${f}" "${TARGET_DIR}/"
done
[ -f "${CEF_DIR}/Release/chrome-sandbox" ] && cp -f "${CEF_DIR}/Release/chrome-sandbox" "${TARGET_DIR}/"
shopt -u nullglob

cp -f "${CEF_DIR}/Resources/icudtl.dat" "${TARGET_DIR}/"
cp -f "${CEF_DIR}/Resources/resources.pak" "${TARGET_DIR}/"
cp -f "${CEF_DIR}/Resources/chrome_100_percent.pak" "${TARGET_DIR}/"
cp -f "${CEF_DIR}/Resources/chrome_200_percent.pak" "${TARGET_DIR}/"
cp -f "${CEF_DIR}/Resources/locales/"*.pak "${TARGET_DIR}/locales/"

# Strip debug symbols from copied CEF shared libraries (preserving symlinks).
if command -v strip >/dev/null 2>&1; then
    echo "Stripping debug symbols from installed CEF shared libraries..."
    shopt -s nullglob
    for so in "${TARGET_DIR}/"lib*.so*; do
        [ -f "${so}" ] && [ ! -L "${so}" ] || continue
        case "$(basename "${so}")" in
            libwebvex_runtime.so) continue ;;
        esac
        strip --strip-debug "${so}" || true
    done
    shopt -u nullglob
fi

chmod +x "${TARGET_DIR}/webvex-subprocess"
[ -f "${TARGET_DIR}/chrome-sandbox" ] && chmod +x "${TARGET_DIR}/chrome-sandbox"

# Read actual Chromium/CEF version from cef_version.h instead of hardcoding.
CHROME_MAJOR="$(sed -n 's/^#define CHROME_VERSION_MAJOR[[:space:]]*\([0-9]*\).*/\1/p' "${CEF_DIR}/include/cef_version.h" | head -n1)"
CEF_VER="$(sed -n 's/^#define CEF_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "${CEF_DIR}/include/cef_version.h" | head -n1)"
ENGINE_TAG="cef-chromium-${CHROME_MAJOR:-unknown}"

sha256_of() {
    sha256sum "$1" | awk '{print $1}'
}

cat > "${TARGET_DIR}/manifest.json" <<EOF
{
  "webvex_version": "${VERSION}",
  "abi_version": 2,
  "channel": "evergreen-stable",
  "engine": "${ENGINE_TAG}",
  "cef_version": "${CEF_VER:-unknown}",
  "installed_at": "$(date -u +"%Y-%m-%dT%H:%M:%SZ")",
  "sha256": {
    "libwebvex_runtime.so": "$(sha256_of "${TARGET_DIR}/libwebvex_runtime.so")",
    "webvex-subprocess": "$(sha256_of "${TARGET_DIR}/webvex-subprocess")",
    "libcef.so": "$(sha256_of "${TARGET_DIR}/libcef.so")",
    "icudtl.dat": "$(sha256_of "${TARGET_DIR}/icudtl.dat")",
    "resources.pak": "$(sha256_of "${TARGET_DIR}/resources.pak")"
  }
}
EOF

# Record previous version for rollback if present
if [ -L "${CURRENT_LINK}" ]; then
    PREV_TARGET="$(readlink -f "${CURRENT_LINK}" || true)"
    if [ -n "${PREV_TARGET}" ] && [ "${PREV_TARGET}" != "${TARGET_DIR}" ]; then
        ln -sfn "${PREV_TARGET}" "${INSTALL_BASE}/previous"
    fi
fi

# Atomic symlink swap
ln -sfn "${TARGET_DIR}" "${TMP_LINK}"
mv -Tf "${TMP_LINK}" "${CURRENT_LINK}"

echo "Installed atomically: ${CURRENT_LINK} -> ${TARGET_DIR} (${ENGINE_TAG})"
du -sh "${TARGET_DIR}"
ls -lh "${TARGET_DIR}/libwebvex_runtime.so" "${TARGET_DIR}/webvex-subprocess" "${TARGET_DIR}/libcef.so"
