#!/usr/bin/env bash
set -euo pipefail

# Universal WebVex installer:
# - Inside a local repo checkout: installs locally built CLI and runtime.
# - Via curl | bash: downloads the matching GitHub Release, verifies SHA-256, and installs atomically.

DEFAULT_REPO="__WEBVEX_DEFAULT_REPO__"
VERSION="${WEBVEX_VERSION:-latest}"
BIN_DIR="${HOME}/.local/bin"
RT_BASE="${XDG_DATA_HOME:-$HOME/.local/share}/webvex/runtime"

SRC_PATH="${BASH_SOURCE[0]:-}"
ROOT_DIR=""
if [ -n "${SRC_PATH}" ] && [ -f "${SRC_PATH}" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${SRC_PATH}")" && pwd)"
    ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
fi

resolve_repo() {
    if [ -n "${WEBVEX_REPO:-}" ]; then
        printf '%s\n' "${WEBVEX_REPO}"
        return 0
    fi
    case "${DEFAULT_REPO}" in
        __WEBVEX_*) ;;
        "") ;;
        *)
            printf '%s\n' "${DEFAULT_REPO}"
            return 0
            ;;
    esac
    if [ -n "${ROOT_DIR}" ] && [ -d "${ROOT_DIR}/.git" ] && command -v git >/dev/null 2>&1; then
        local remote
        remote="$(git -C "${ROOT_DIR}" remote get-url origin 2>/dev/null || true)"
        if [ -n "${remote}" ]; then
            remote="${remote%.git}"
            case "${remote}" in
                https://github.com/*/*)
                    printf '%s\n' "${remote#https://github.com/}"
                    return 0
                    ;;
                git@github.com:*/*)
                    printf '%s\n' "${remote#git@github.com:}"
                    return 0
                    ;;
            esac
        fi
    fi
    echo "Error: set WEBVEX_REPO=<owner/repo> before running install-webvex.sh" >&2
    return 1
}

mkdir -p "${BIN_DIR}" "${RT_BASE}"

if [ -n "${ROOT_DIR}" ] && [ -x "${ROOT_DIR}/target/release/webvex" ] && [ -d "${ROOT_DIR}/runtime/build" ]; then
    echo "Installing WebVex from local checkout..."
    cp -f "${ROOT_DIR}/target/release/webvex" "${BIN_DIR}/webvex"
    chmod +x "${BIN_DIR}/webvex"
    bash "${ROOT_DIR}/scripts/install-runtime.sh"
else
    REPO="$(resolve_repo)"
    for cmd in curl tar sha256sum; do
        if ! command -v "${cmd}" >/dev/null 2>&1; then
            echo "Error: required tool '${cmd}' is not installed."
            exit 1
        fi
    done
    if ! command -v zstd >/dev/null 2>&1; then
        echo "Error: 'zstd' is required to extract the WebVex runtime."
        echo "Install it with: sudo apt install zstd  (Debian/Ubuntu), sudo dnf install zstd  (Fedora), or sudo pacman -S zstd  (Arch)"
        exit 1
    fi

    ARCH="$(uname -m)"
    case "${ARCH}" in
        x86_64|amd64) ARCH_TAG="x86_64" ;;
        aarch64|arm64) ARCH_TAG="arm64" ;;
        *) echo "Unsupported architecture: ${ARCH}"; exit 1 ;;
    esac

    if [ "${VERSION}" = "latest" ]; then
        TAG="$(curl -fsSL "https://api.github.com/repos/${REPO}/releases/latest" | sed -n 's/.*"tag_name": *"\([^"]*\)".*/\1/p' | head -n1)"
    else
        case "${VERSION}" in
            v*) TAG="${VERSION}" ;;
            *) TAG="v${VERSION}" ;;
        esac
    fi
    [ -n "${TAG}" ] || { echo "Failed to resolve release tag for ${REPO}"; exit 1; }

    BASE_URL="https://github.com/${REPO}/releases/download/${TAG}"
    TMP_DIR="$(mktemp -d)"
    trap 'rm -rf "${TMP_DIR}"' EXIT

    CLI_ASSET="webvex-cli-${TAG}-linux-${ARCH_TAG}"
    RT_ASSET="webvex-runtime-${TAG}-linux-${ARCH_TAG}.tar.zst"

    echo "Downloading WebVex ${TAG} (${ARCH_TAG}) from ${REPO}..."
    curl -fsSL "${BASE_URL}/SHA256SUMS" -o "${TMP_DIR}/SHA256SUMS"
    curl -fsSL "${BASE_URL}/${CLI_ASSET}" -o "${TMP_DIR}/${CLI_ASSET}"
    curl -fsSL "${BASE_URL}/${RT_ASSET}" -o "${TMP_DIR}/${RT_ASSET}"

    (cd "${TMP_DIR}" && grep -E " (${CLI_ASSET}|${RT_ASSET})$" SHA256SUMS | sha256sum -c -)

    cp -f "${TMP_DIR}/${CLI_ASSET}" "${BIN_DIR}/webvex"
    chmod +x "${BIN_DIR}/webvex"

    tar --zstd -xf "${TMP_DIR}/${RT_ASSET}" -C "${RT_BASE}"
    VER="${TAG#v}"
    WEBVEX_REPO="${REPO}" "${BIN_DIR}/webvex" install --from "${RT_BASE}/${VER}"
fi

env -u WEBVEX_RUNTIME_DIR "${BIN_DIR}/webvex" doctor
env -u WEBVEX_RUNTIME_DIR "${BIN_DIR}/webvex" verify
echo "Installed. Ensure ${BIN_DIR} is on your PATH."
