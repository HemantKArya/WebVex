<p align="center">
  <img src="assets/cover.png" alt="WebVex — The Modern WebView Engine for Linux" width="100%">
</p>

<h1 align="center">WebVex</h1>

<p align="center">
  <a href="https://github.com/HemantKArya/WebVex/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/HemantKArya/WebVex/ci.yml?label=CI" alt="CI"></a>
  <a href="https://github.com/HemantKArya/WebVex/releases/latest"><img src="https://img.shields.io/github/v/release/HemantKArya/WebVex?label=release&color=0ea5e9" alt="Latest Release"></a>
  <img src="https://img.shields.io/badge/platform-linux--x86__64%20(X11%20%7C%20Wayland)-334155" alt="Platform: Linux x86_64 (X11 | Wayland)">
  <a href="#license"><img src="https://img.shields.io/badge/license-MIT%20%2F%20Apache--2.0-334155" alt="License: MIT / Apache-2.0"></a>
</p>

**WebVex** is a shared, Chromium-based webview runtime for Linux modeled after Microsoft Edge WebView2's Evergreen distribution model. Applications link against a small C loader (~22 KB static / ~27 KB shared) and share a single installed Chromium runtime, avoiding per-app browser bundling and replacing legacy WebKitGTK stacks.

- **Small application footprint:** No Chromium, CEF, WebKitGTK, or GTK linkage required in consumer binaries.
- **API parity:** Built-in JS/host compatibility for **WebView2** (`chrome.webview`), **WKWebView** (`webkit.messageHandlers`), **Tauri v2** (`__TAURI_INTERNALS__`), and native WebVex IPC/CDP.
- **Universal Linux support:** Works across **X11**, **Wayland** (native Ozone + GTK3 Cairo OSR fallback), and **headless servers** (`--ozone-platform=headless`).
- **Multi-language FFI:** Stable versioned C ABI (`include/webvex.h`, ABI v2) usable from Rust, C, C++, Python (`ctypes`), Go, Zig, Node, and C#.

## Repository Layout

| Path | Description |
| --- | --- |
| `include/` | Public C ABI headers (`webvex.h`, `webvex_gtk.h`) |
| `loader/` | Zero-Chromium C loader (`libwebvex_loader.a` / `.so`), GTK3 widget (`libwebvex_gtk.a`), unit tests |
| `runtime/` | C++20 shared Chromium runtime (`libwebvex_runtime.so`, `webvex-subprocess`) built on CEF 156 |
| `crates/webvex-sys/` | Raw Rust FFI bindings (compiles `webvex_loader.c` via `cc`/`ar`) |
| `crates/webvex/` | Safe Rust SDK and `xdg-desktop-portal` helpers (`webvex::portal`) |
| `crates/webvex-cli/` | `webvex` CLI (`status`, `doctor`, `verify`, `install`, `update`, `rollback`, `run`) |
| `crates/tauri-webvex/` | Tauri v2-compatible adapter (multi-window handle, `tauri.conf.json` loader, plugin trait) |
| `packaging/` | Packaging recipes for Debian/Ubuntu (`.deb`), Fedora/RHEL (`.spec`), Arch (`PKGBUILD`), and Flatpak |
| `scripts/` | Runtime installer, universal installer, and integration test suite |

See [ARCHITECTURE.md](ARCHITECTURE.md) for process, threading, security, and update-lifecycle details.

## Build Outputs

| Target | Produced Artifacts |
| --- | --- |
| `loader/` (`cmake --build loader/build`) | `libwebvex_loader.a`, `libwebvex_loader.so`, `libwebvex_gtk.a` |
| `runtime/` (`cmake --build runtime/build`) | `libwebvex_runtime.so`, `webvex-subprocess` |
| Rust workspace (`cargo build --release`) | `target/release/webvex`, `libwebvex_sys.rlib`, `libwebvex.rlib`, `libtauri_webvex.rlib` |
| Runtime install (`scripts/install-runtime.sh`) | `~/.local/share/webvex/runtime/0.0.3/` (`libwebvex_runtime.so`, `webvex-subprocess`, stripped `libcef.so`, Vulkan/SwiftShader libs, `icudtl.dat`, `*.pak`, `locales/`, `manifest.json`) + `current` symlink |
| Debian package (`packaging/build-deb.sh`) | `dist/webvex_0.0.3_amd64.deb` (and optional `dist/webvex-runtime_0.0.3_amd64.deb` with `--with-runtime`) |

## Quick Install

**Debian / Ubuntu / Mint / Pop!_OS (`apt`):**
```bash
# Single command: configures signed APT repo, installs `webvex`, and downloads the shared runtime
curl -fsSL https://hemantkarya.github.io/WebVex/apt.sh | sudo sh -s -- --with-runtime

# Or install the CLI/loader via APT first and pull the runtime as your user
curl -fsSL https://hemantkarya.github.io/WebVex/apt.sh | sudo sh
webvex install
```

**Fedora / Arch / openSUSE / Rootless Linux:**
```bash
curl -fsSL https://hemantkarya.github.io/WebVex/install.sh | bash
```

Once installed, Debian/Ubuntu users update the CLI with `sudo apt update && sudo apt upgrade`, and all distros update or roll back the shared runtime atomically with `webvex update` / `webvex rollback`.

## Build & Install

```bash
# 1. Build C loader (static, shared, and optional GTK3 widget)
cmake -S loader -B loader/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build loader/build

# 2. Build shared Chromium runtime (requires CEF minimal in runtime/third_party/cef/)
cmake -S runtime -B runtime/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build runtime/build -j "$(nproc)"

# 3. Build Rust workspace
cargo build --release

# 4. Install CLI and shared runtime atomically (writes SHA-256 manifest)
./scripts/install-webvex.sh
```

## Verify & Test

```bash
# Integrity and environment checks
webvex doctor
webvex verify
webvex status --json

# C loader unit tests
cc -std=c11 -O2 -Wall -Wextra -Werror -Iinclude loader/tests/test_loader.c loader/src/webvex_loader.c -ldl -lpthread -o /tmp/test_loader
/tmp/test_loader

# Rust unit tests
cargo test

# End-to-end integration tests
./scripts/run-integration-tests.sh

# Build Debian/Ubuntu package (append --with-runtime to also build webvex-runtime.deb)
./packaging/build-deb.sh
```

## License

Dual-licensed under [MIT](LICENSE-MIT) or [Apache-2.0](LICENSE-APACHE), at your option.
