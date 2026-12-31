#!/usr/bin/env bash
set -euo pipefail

# Synchronizes a single semver string across the entire WebVex repository.
# Usage: ./scripts/bump-version.sh <major.minor.patch>

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NEW_VER="${1:-}"

if ! [[ "${NEW_VER}" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "Usage: $0 <major.minor.patch>"
    exit 1
fi

MINOR_BRANCH="$(echo "${NEW_VER}" | awk -F. '{print $1"."$2}')"

printf '%s\n' "${NEW_VER}" > "${ROOT_DIR}/VERSION"

python3 - "${ROOT_DIR}" "${NEW_VER}" "${MINOR_BRANCH}" <<'PY'
import re, sys
from pathlib import Path

root = Path(sys.argv[1])
ver = sys.argv[2]
branch = sys.argv[3]

edits = [
    ("Cargo.toml", r'(?m)^(version\s*=\s*")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("crates/webvex/Cargo.toml", r'(webvex-sys\s*=\s*\{\s*version\s*=\s*")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("crates/tauri-webvex/Cargo.toml", r'(webvex\s*=\s*\{\s*version\s*=\s*")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("crates/webvex-cli/Cargo.toml", r'(webvex\s*=\s*\{\s*version\s*=\s*")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("include/webvex.h", r'(#define WEBVEX_VERSION_STRING\s+")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("crates/webvex-sys/vendor/webvex.h", r'(#define WEBVEX_VERSION_STRING\s+")[^"]+(")', rf'\g<1>{ver}\g<2>'),
    ("crates/webvex-cli/src/main.rs", r'(webvex\s+)\d+\.\d+\.\d+(\s+\(runtime not installed\))', rf'\g<1>{ver}\g<2>'),
    ("runtime/src/subprocess_main.cpp", r"(version:\s*')\d+\.\d+\.\d+(')", rf"\g<1>{ver}\g<2>"),
    ("packaging/webvex.pc", r'(?m)^(Version:\s*)\d+\.\d+\.\d+', rf'\g<1>{ver}'),
    ("packaging/build-deb.sh", r'(VERSION="\$\{WEBVEX_VERSION:-)[^}]+(\}")', rf'\g<1>{ver}\g<2>'),
    ("packaging/webvex-runtime.spec", r'(?m)^(Version:\s*)\d+\.\d+\.\d+', rf'\g<1>{ver}'),
    ("packaging/arch/PKGBUILD", r'(?m)^(pkgver=)\d+\.\d+\.\d+', rf'\g<1>{ver}'),
    ("packaging/flatpak/dev.webvex.Runtime.yaml", r'(?m)^(\s*branch:\s*")[^"]+(")', rf'\g<1>{branch}\g<2>'),
    ("packaging/flatpak/dev.webvex.Runtime.yaml", r'/app/runtime/\d+\.\d+\.\d+', f'/app/runtime/{ver}'),
    ("scripts/install-runtime.sh", r'(VERSION="\$\{WEBVEX_VERSION:-)[^}]+(\}")', rf'\g<1>{ver}\g<2>'),
    ("README.md", r'(/\.local/share/webvex/runtime/)\d+\.\d+\.\d+(/)', rf'\g<1>{ver}\g<2>'),
    ("README.md", r'(webvex(?:-runtime)?_)\d+\.\d+\.\d+(_amd64\.deb)', rf'\g<1>{ver}\g<2>'),
    ("README.md", r'(img\.shields\.io/badge/release-v)\d+\.\d+\.\d+(-0ea5e9)', rf'\g<1>{ver}\g<2>'),
]

for rel, pattern, repl in edits:
    p = root / rel
    if not p.exists():
        continue
    text = p.read_text(encoding="utf-8")
    updated, n = re.subn(pattern, repl, text)
    if n > 0 and updated != text:
        p.write_text(updated, encoding="utf-8")
PY

cp -f "${ROOT_DIR}/include/webvex.h" "${ROOT_DIR}/crates/webvex-sys/vendor/webvex.h"
cp -f "${ROOT_DIR}/loader/src/webvex_loader.c" "${ROOT_DIR}/crates/webvex-sys/vendor/webvex_loader.c"

echo "Updated repository version to ${NEW_VER}"
