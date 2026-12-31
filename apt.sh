#!/bin/sh
set -eu

PAGES_URL="https://hemantkarya.github.io/WebVex"
REPO_SLUG="HemantKArya/WebVex"
WITH_RUNTIME=0
REPO_ONLY=0

for arg in "$@"; do
    case "$arg" in
        --with-runtime) WITH_RUNTIME=1 ;;
        --repo-only) REPO_ONLY=1 ;;
        -h|--help)
            echo "Usage: curl -fsSL ${PAGES_URL}/apt.sh | sudo sh [-s -- [--with-runtime|--repo-only]]"
            exit 0
            ;;
    esac
done

if [ "$(id -u)" -ne 0 ]; then
    echo "Error: run apt.sh with sudo (e.g. curl -fsSL ${PAGES_URL}/apt.sh | sudo sh)" >&2
    exit 1
fi

if ! command -v curl >/dev/null 2>&1; then
    apt-get update
    apt-get install -y curl ca-certificates
fi

mkdir -p /etc/apt/keyrings
curl -fsSL "https://hemantkarya.github.io/WebVex/webvex.asc" -o /etc/apt/keyrings/webvex.asc
chmod 0644 /etc/apt/keyrings/webvex.asc
printf '%s\n' 'deb [arch=amd64 signed-by=/etc/apt/keyrings/webvex.asc] https://hemantkarya.github.io/WebVex stable main' > /etc/apt/sources.list.d/webvex.list

if [ -n "${REPO_SLUG}" ]; then
    mkdir -p /etc/webvex
    printf '%s\n' "${REPO_SLUG}" > /etc/webvex/repo
fi

if [ "${REPO_ONLY}" -eq 1 ]; then
    echo "Configured WebVex APT repository at ${PAGES_URL}."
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

if [ "${WITH_RUNTIME}" -eq 1 ]; then
    if [ -n "${SUDO_USER:-}" ] && [ "${SUDO_USER}" != "root" ]; then
        su - "${SUDO_USER}" -c "webvex install"
    else
        webvex install
    fi
else
    echo "Installed webvex. Run 'webvex install' as your user to download the shared runtime."
fi
