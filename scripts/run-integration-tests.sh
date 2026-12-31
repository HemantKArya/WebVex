#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LOG_FILE="/tmp/webvex_integration.log"
HEADLESS_PNG="/tmp/webvex_headless_check.png"

echo "=== 1. Zero-CEF / Zero-WebKitGTK Linkage Check ==="
LDD_OUT="$(ldd "${ROOT_DIR}/target/release/webvex")"
echo "${LDD_OUT}"
if echo "${LDD_OUT}" | grep -qiE "libcef|webkit|gtk"; then
    echo "[FAIL] Unexpected browser/GTK dependency in webvex CLI!"
    exit 1
fi
echo "[ OK ] webvex CLI has zero CEF/WebKitGTK/GTK linkage"

echo "=== 2. WebVex Doctor, Verify & JSON Status ==="
"${ROOT_DIR}/target/release/webvex" doctor
"${ROOT_DIR}/target/release/webvex" verify
"${ROOT_DIR}/target/release/webvex" status --json

export LIBC_FATAL_STDERR_=1

echo "=== 3. Headless OSR Smoke Test ==="
rm -f "${HEADLESS_PNG}" "${LOG_FILE}"
WEBVEX_NO_SANDBOX=1 WEBVEX_SOFTWARE_GL=1 xvfb-run -a -s "-screen 0 640x480x24" \
    "${ROOT_DIR}/target/release/webvex" run "data:text/html,<h1 style='color:#38bdf8;font-family:sans-serif'>WebVex v0.2 OK</h1>" \
    --headless --width 640 --height 480 --screenshot "${HEADLESS_PNG}" 2>"${LOG_FILE}"
test -s "${HEADLESS_PNG}"
if grep -qiE "stack smashing|segmentation fault|aborted" "${LOG_FILE}"; then
    echo "[FAIL] Crash message detected in headless stderr:"
    cat "${LOG_FILE}"
    exit 1
fi
echo "[ OK ] Headless OSR screenshot saved cleanly with zero crash messages"
echo "=== All Integration Checks Complete ==="
