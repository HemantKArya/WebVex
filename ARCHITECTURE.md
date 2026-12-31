# Architecture

WebVex separates application binaries from the Chromium engine using a small, ABI-versioned loader modeled on the shared Evergreen runtime pattern used by Microsoft Edge WebView2.

## Component Boundaries

```
Application (Rust / C / C++ / Python / Go / Tauri v2)
  │ links libwebvex_loader.a (22 KB) or loads libwebvex_loader.so (27 KB)
  ▼
Discovery Loader (loader/src/webvex_loader.c)
  │ resolves runtime path, dlopen()s libwebvex_runtime.so
  │ single dlsym("webvex_runtime_get_vtable") + ABI version and struct-size check
  ▼
Shared Evergreen Runtime (installed once at ~/.local/share/webvex/runtime/current)
  ├── libwebvex_runtime.so   Browser-process host, C ABI implementation, scheme registry, CDP, PNG/PDF export
  ├── webvex-subprocess      Renderer-process helper, V8 IPC bindings, preload compatibility shims
  └── libcef.so + resources  Official CEF minimal distribution (Chromium 156, stripped)
```

## Runtime Discovery Precedence

1. Explicit path passed to `wv_load_runtime(dir)`
2. `WEBVEX_RUNTIME_DIR` environment variable
3. `$XDG_DATA_HOME/webvex/runtime/current`
4. `$HOME/.local/share/webvex/runtime/current`
5. `/opt/webvex/runtime/current`, `/usr/local/lib/webvex/current`, `/usr/lib/webvex/current`

## Process & Threading Model

- **Browser process:** Runs inside the host application process once `libwebvex_runtime.so` is loaded. All CEF UI-thread operations (`navigate`, `eval_js`, `eval_js_async`, `post_message`, `post_binary`, `cdp_call`, `capture_png`, `print_pdf`, cookies, zoom, focus, input, close) marshal onto `TID_UI` via `CefPostTask`.
- **Renderer / GPU / Utility subprocesses:** Spawned from `webvex-subprocess` located next to `libwebvex_runtime.so` (resolved via `dladdr` and `$ORIGIN` RPATH).
- **Single-init guard:** CEF permits one `CefInitialize` per process; a second `wv_env_create` returns `WV_ERR_ALREADY_INITIALIZED`.
- **Profile isolation:** If `user_data_folder` is not supplied, WebVex derives `~/.local/share/webvex/profiles/<app_id_or_exe_name>` so concurrent applications do not collide on Chromium's `SingletonLock`.
- **Callback lifetime:** Host `user_data` ownership transfers to `WvClient` and is released via `on_destroy_userdata` strictly inside `OnBeforeClose`, preventing use-after-free during asynchronous close.

## Security Model

- **Sandbox enabled by default:** `disable_gpu_sandbox` defaults to `false`. Container/CI environments can opt out explicitly via `disable_gpu_sandbox = true` or `WEBVEX_NO_SANDBOX=1`.
- **Origin-gated IPC injection:** `webvex-subprocess` binds native IPC functions (`__webvex_native_post`, `__webvex_native_post_binary`) and injects the JS bridge only when `frame->IsMain()` and the URL prefix matches `trusted_origins` (default: `tauri://localhost`, `webvex://localhost`, `app://localhost`, `wv://localhost`, `data:text/html`).
- **Host-side enforcement:** `tauri-webvex` re-checks the message origin against its allowlist and applies per-command denials (`deny_command`) before invoking handlers.
- **Custom scheme hardening:** Schemes are registered without `CEF_SCHEME_OPTION_CSP_BYPASSING`. Virtual host file serving verifies canonical component boundaries (`is_path_within_base`) to reject sibling-prefix traversal. CORS headers echo matching custom-scheme origins instead of `*`.
- **Artifact integrity:** `scripts/install-runtime.sh` records SHA-256 digests in `manifest.json`. `webvex verify`, `webvex install`, and `webvex update` check digests (and optional detached OpenSSL signatures) prior to atomic symlink swaps.

## Display Backends

Selection is controlled by `WEBVEX_OZONE=x11|wayland|headless|auto` (default `auto`):

- **X11:** Standalone Alloy top-level windows or child X11 window embedding (`webvex_gtk_widget_new` on `GDK_IS_X11_WINDOW`), backed by a cached X11 `Display*` and EWMH `_NET_WM_STATE` helpers.
- **Wayland:** `--ozone-platform=wayland --enable-features=UseOzonePlatform` when `WAYLAND_DISPLAY` is active without `DISPLAY`. Inside GTK3 on Wayland, `webvex_gtk.c` transparently uses OSR with Cairo `ARGB32` blitting and forwarded pointer, scroll, and keyboard events.
- **Headless:** `--ozone-platform=headless` when `headless_osr` is enabled and no display server is set.

## Evergreen Update & Rollback

1. New runtime versions install side-by-side under `~/.local/share/webvex/runtime/<version>/`.
2. `manifest.json` SHA-256 digests are verified.
3. The prior `current` target is recorded at `previous`.
4. `current` is updated via atomic symlink rename (`rename(tmp, current)`).
5. `webvex rollback` atomically restores `previous`.
