# Contributing to WebVex

## Prerequisites

- Linux (`x86_64`) with glibc 2.35 or newer
- Rust toolchain (edition 2021)
- C11 / C++20 compiler (`gcc` or `clang`), CMake 3.19+, Ninja
- Development libraries: `libx11-dev`, `libpng-dev`, `zlib1g-dev`, `libgtk-3-dev` (optional GTK widget)
- Prebuilt CEF minimal Linux64 archive extracted into `runtime/third_party/cef/` (for building `libwebvex_runtime.so`; not required for building Rust apps against an already-installed runtime)

## Common Workflows

```bash
# Build C loader (static + shared + GTK3 helper) and run unit tests
cmake -S loader -B loader/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build loader/build
cc -std=c11 -O2 -Wall -Wextra -Iinclude loader/tests/test_loader.c loader/src/webvex_loader.c -ldl -lpthread -o /tmp/test_loader
/tmp/test_loader

# Build shared Chromium runtime
cmake -S runtime -B runtime/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build runtime/build -j "$(nproc)"

# Install runtime atomically
./scripts/install-runtime.sh

# Build and test Rust workspace
cargo build --release
cargo test

# End-to-end integration test (requires installed runtime + xvfb-run)
./scripts/run-integration-tests.sh
```

## Conventions

- Keep ABI changes explicit: increment `WEBVEX_ABI_VERSION` in `include/webvex.h` whenever `WvRuntimeVTable` layout changes.
- Zero CEF or WebKitGTK linkage is permitted in `webvex-loader`, `webvex`, `webvex-cli`, or `tauri-webvex`.
- Prefer concise, factual comments explaining invariants or non-obvious behavior.
