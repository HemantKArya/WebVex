#!/usr/bin/env bash
set -euo pipefail

# Builds a GitHub Pages APT repository + universal installer bundle.
# Inputs (env):
#   APT_OUT_DIR          Target output directory (e.g. /tmp/gh-pages)
#   DEB_FILE             Path to webvex_<version>_amd64.deb
#   GITHUB_REPOSITORY    Optional owner/repo slug (auto-set in GitHub Actions)
#   WEBVEX_PAGES_URL     Optional override for published GitHub Pages base URL
#   APT_GPG_PRIVATE_KEY  Optional ASCII-armored GPG private key for signing InRelease/Release.gpg
#   APT_GPG_PASSPHRASE   Optional passphrase for APT_GPG_PRIVATE_KEY

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APT_OUT_DIR="${APT_OUT_DIR:?APT_OUT_DIR is required}"
DEB_FILE="${DEB_FILE:?DEB_FILE is required}"
REPO_SLUG="${GITHUB_REPOSITORY:-HemantKArya/WebVex}"
PAGES_URL="${WEBVEX_PAGES_URL:-}"
ARCH="amd64"

if [ ! -f "${DEB_FILE}" ]; then
    echo "Error: DEB_FILE not found: ${DEB_FILE}" >&2
    exit 1
fi

for cmd in dpkg-scanpackages apt-ftparchive gzip; do
    if ! command -v "${cmd}" >/dev/null 2>&1; then
        echo "Error: required tool '${cmd}' is not installed." >&2
        exit 1
    fi
done

if [ -z "${PAGES_URL}" ] && [ -n "${REPO_SLUG}" ]; then
    OWNER="${REPO_SLUG%%/*}"
    NAME="${REPO_SLUG#*/}"
    OWNER_LOWER="$(printf '%s' "${OWNER}" | tr '[:upper:]' '[:lower:]')"
    NAME_LOWER="$(printf '%s' "${NAME}" | tr '[:upper:]' '[:lower:]')"
    if [ "${NAME_LOWER}" = "${OWNER_LOWER}.github.io" ]; then
        PAGES_URL="https://${OWNER_LOWER}.github.io"
    else
        PAGES_URL="https://${OWNER_LOWER}.github.io/${NAME}"
    fi
fi

if [ -z "${PAGES_URL}" ]; then
    PAGES_URL="https://example.github.io/webvex"
fi
PAGES_URL="${PAGES_URL%/}"

POOL_DIR="${APT_OUT_DIR}/pool/main/w/webvex"
DIST_DIR="${APT_OUT_DIR}/dists/stable"
BIN_DIR="${DIST_DIR}/main/binary-${ARCH}"

mkdir -p "${POOL_DIR}" "${BIN_DIR}"
cp -f "${DEB_FILE}" "${POOL_DIR}/"

# Retain newest 15 .deb packages to keep gh-pages small.
if [ "$(find "${POOL_DIR}" -maxdepth 1 -name '*.deb' | wc -l)" -gt 15 ]; then
    ls -1t "${POOL_DIR}"/*.deb | tail -n +16 | xargs -r rm -f
fi

(
    cd "${APT_OUT_DIR}"
    dpkg-scanpackages --multiversion pool > "${BIN_DIR}/Packages"
    gzip -9c "${BIN_DIR}/Packages" > "${BIN_DIR}/Packages.gz"
    apt-ftparchive \
        -o APT::FTPArchive::Release::Origin="WebVex" \
        -o APT::FTPArchive::Release::Label="WebVex" \
        -o APT::FTPArchive::Release::Suite="stable" \
        -o APT::FTPArchive::Release::Codename="stable" \
        -o APT::FTPArchive::Release::Architectures="${ARCH}" \
        -o APT::FTPArchive::Release::Components="main" \
        release dists/stable > "${DIST_DIR}/Release"
)

SIGNED="false"
if [ -n "${APT_GPG_PRIVATE_KEY:-}" ]; then
    if ! command -v gpg >/dev/null 2>&1; then
        echo "Error: gpg is required when APT_GPG_PRIVATE_KEY is set." >&2
        exit 1
    fi
    GNUPG_TMP="$(mktemp -d)"
    chmod 700 "${GNUPG_TMP}"
    trap 'rm -rf "${GNUPG_TMP}"' EXIT

    export GNUPGHOME="${GNUPG_TMP}"
    PASS_ARGS=()
    if [ -n "${APT_GPG_PASSPHRASE:-}" ]; then
        PASS_ARGS=(--passphrase "${APT_GPG_PASSPHRASE}")
    fi

    KEY_FPR=""
    if printf '%s\n' "${APT_GPG_PRIVATE_KEY}" | tr -d '\r' | gpg --batch --yes --pinentry-mode loopback "${PASS_ARGS[@]}" --import >/dev/null 2>&1; then
        KEY_FPR="$(gpg --batch --with-colons --list-secret-keys 2>/dev/null | awk -F: '/^fpr:/ {print $10; exit}')"
    fi

    if [ -n "${KEY_FPR}" ] \
        && gpg --batch --yes --pinentry-mode loopback "${PASS_ARGS[@]}" --digest-algo SHA256 --local-user "${KEY_FPR}" \
            --clearsign -o "${DIST_DIR}/InRelease" "${DIST_DIR}/Release" 2>/dev/null \
        && gpg --batch --yes --pinentry-mode loopback "${PASS_ARGS[@]}" --digest-algo SHA256 --local-user "${KEY_FPR}" \
            -abs -o "${DIST_DIR}/Release.gpg" "${DIST_DIR}/Release" 2>/dev/null; then
        gpg --batch --yes --armor --export "${KEY_FPR}" > "${APT_OUT_DIR}/webvex.asc"
        gpg --batch --yes --export "${KEY_FPR}" > "${APT_OUT_DIR}/webvex.gpg"
        SIGNED="true"
        echo "Signed APT metadata with GPG key ${KEY_FPR}."
    else
        echo "::warning::APT_GPG_PRIVATE_KEY could not be imported or used for signing (check the key and APT_GPG_PASSPHRASE); publishing an unsigned APT index instead."
        rm -f "${DIST_DIR}/InRelease" "${DIST_DIR}/Release.gpg" "${APT_OUT_DIR}/webvex.asc" "${APT_OUT_DIR}/webvex.gpg"
    fi
    unset GNUPGHOME
else
    rm -f "${DIST_DIR}/InRelease" "${DIST_DIR}/Release.gpg" "${APT_OUT_DIR}/webvex.asc" "${APT_OUT_DIR}/webvex.gpg"
    echo "APT_GPG_PRIVATE_KEY not set; generated unsigned APT repository (test mode)."
fi

if [ "${SIGNED}" = "true" ]; then
    SOURCE_LINE="deb [arch=${ARCH} signed-by=/etc/apt/keyrings/webvex.asc] ${PAGES_URL} stable main"
    KEY_SETUP_BLOCK="mkdir -p /etc/apt/keyrings
curl -fsSL \"${PAGES_URL}/webvex.asc\" -o /etc/apt/keyrings/webvex.asc
chmod 0644 /etc/apt/keyrings/webvex.asc"
else
    SOURCE_LINE="deb [arch=${ARCH} trusted=yes] ${PAGES_URL} stable main"
    KEY_SETUP_BLOCK="echo \"Note: unsigned test APT repository (no APT_GPG_PRIVATE_KEY secret configured).\""
fi

cat > "${APT_OUT_DIR}/apt.sh" <<EOF
#!/bin/sh
set -eu

PAGES_URL="${PAGES_URL}"
REPO_SLUG="${REPO_SLUG}"
WITH_RUNTIME=0
REPO_ONLY=0

for arg in "\$@"; do
    case "\$arg" in
        --with-runtime) WITH_RUNTIME=1 ;;
        --repo-only) REPO_ONLY=1 ;;
        -h|--help)
            echo "Usage: curl -fsSL \${PAGES_URL}/apt.sh | sudo sh [-s -- [--with-runtime|--repo-only]]"
            exit 0
            ;;
    esac
done

if [ "\$(id -u)" -ne 0 ]; then
    echo "Error: run apt.sh with sudo (e.g. curl -fsSL \${PAGES_URL}/apt.sh | sudo sh)" >&2
    exit 1
fi

if ! command -v curl >/dev/null 2>&1; then
    apt-get update
    apt-get install -y curl ca-certificates
fi

${KEY_SETUP_BLOCK}
printf '%s\n' '${SOURCE_LINE}' > /etc/apt/sources.list.d/webvex.list

if [ -n "\${REPO_SLUG}" ]; then
    mkdir -p /etc/webvex
    printf '%s\n' "\${REPO_SLUG}" > /etc/webvex/repo
fi

if [ "\${REPO_ONLY}" -eq 1 ]; then
    echo "Configured WebVex APT repository at \${PAGES_URL}."
    echo "Install with: sudo apt update && sudo apt install webvex"
    exit 0
fi

if ! apt-get update -o Dir::Etc::sourcelist="sources.list.d/webvex.list" -o Dir::Etc::sourceparts="-" -o APT::Get::List-Cleanup="0"; then
    apt-get update
fi

if ! apt-get install -y webvex; then
    apt-get update
    apt-get install -y webvex
fi

if [ "\${WITH_RUNTIME}" -eq 1 ]; then
    if [ -n "\${SUDO_USER:-}" ] && [ "\${SUDO_USER}" != "root" ]; then
        su - "\${SUDO_USER}" -c "webvex install"
    else
        webvex install
    fi
else
    echo "Installed webvex. Run 'webvex install' as your user to download the shared runtime."
fi
EOF
chmod 0755 "${APT_OUT_DIR}/apt.sh"

python3 - "${ROOT_DIR}/scripts/install-webvex.sh" "${APT_OUT_DIR}/install.sh" "${REPO_SLUG}" <<'PY'
import sys
from pathlib import Path

src = Path(sys.argv[1]).read_text(encoding="utf-8")
dst = Path(sys.argv[2])
slug = sys.argv[3]
if slug:
    src = src.replace("__WEBVEX_DEFAULT_REPO__", slug)
dst.write_text(src, encoding="utf-8")
PY
chmod 0755 "${APT_OUT_DIR}/install.sh"

touch "${APT_OUT_DIR}/.nojekyll"

VER="$(dpkg-deb -f "${DEB_FILE}" Version 2>/dev/null || cat "${ROOT_DIR}/VERSION")"
cat > "${APT_OUT_DIR}/index.html" <<EOF
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>WebVex Linux Repository</title>
<style>
  body { font-family: system-ui, -apple-system, sans-serif; background: #0b0f17; color: #e2e8f0; max-width: 760px; margin: 48px auto; padding: 0 20px; line-height: 1.55; }
  h1 { color: #f8fafc; margin-bottom: 4px; }
  p.sub { color: #94a3b8; margin-top: 0; }
  h2 { font-size: 1rem; color: #38bdf8; margin-top: 28px; }
  pre { background: #111827; border: 1px solid #1e293b; border-radius: 8px; padding: 14px 16px; overflow-x: auto; font-size: 0.9rem; }
  code { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; color: #f8fafc; }
  .meta { color: #64748b; font-size: 0.85rem; margin-top: 32px; border-top: 1px solid #1e293b; padding-top: 14px; }
</style>
</head>
<body>
  <h1>WebVex</h1>
  <p class="sub">Shared Evergreen WebView runtime for Linux — APT &amp; universal installer endpoint (v${VER})</p>

  <h2>Debian / Ubuntu (APT)</h2>
  <pre><code>curl -fsSL ${PAGES_URL}/apt.sh | sudo sh -s -- --with-runtime</code></pre>
  <p>Or install the CLI/loader via APT first and pull the runtime separately:</p>
  <pre><code>curl -fsSL ${PAGES_URL}/apt.sh | sudo sh
webvex install</code></pre>

  <h2>Fedora / Arch / openSUSE / Rootless Linux</h2>
  <pre><code>curl -fsSL ${PAGES_URL}/install.sh | bash</code></pre>

  <p class="meta">APT suite: <code>stable main</code> (${ARCH}) · Signed: <code>${SIGNED}</code></p>
</body>
</html>
EOF

echo "Built APT repository at ${APT_OUT_DIR} (pages: ${PAGES_URL}, signed: ${SIGNED})."
