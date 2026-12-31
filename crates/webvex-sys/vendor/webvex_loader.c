#define _GNU_SOURCE
#include "webvex.h"

#include <dlfcn.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t g_loader_mutex = PTHREAD_MUTEX_INITIALIZER;
static void* g_runtime_handle = NULL;
static const WvRuntimeVTable* g_vtable = NULL;
static char g_runtime_dir[PATH_MAX] = {0};
static char g_last_error[PATH_MAX + 512] = {0};

static void set_error(const char* msg) {
    if (!msg) {
        g_last_error[0] = '\0';
        return;
    }
    snprintf(g_last_error, sizeof(g_last_error), "%s", msg);
}

static bool is_valid_dir(const char* dir) {
    struct stat st;
    return dir && dir[0] != '\0' && stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

bool wv_verify_runtime_manifest(const char* runtime_dir) {
    if (!is_valid_dir(runtime_dir)) return false;
    char manifest_path[PATH_MAX];
    int n = snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.json", runtime_dir);
    if (n <= 0 || (size_t)n >= sizeof(manifest_path)) return false;
    if (access(manifest_path, R_OK) != 0) return false;

    const char* required[] = {
        "libwebvex_runtime.so",
        "webvex-subprocess",
        "libcef.so",
        "icudtl.dat",
        "resources.pak",
        NULL
    };
    char p[PATH_MAX];
    for (int i = 0; required[i]; ++i) {
        int m = snprintf(p, sizeof(p), "%s/%s", runtime_dir, required[i]);
        if (m <= 0 || (size_t)m >= sizeof(p) || access(p, R_OK) != 0) {
            return false;
        }
    }
    return true;
}

static bool try_load_from_dir(const char* dir) {
    if (!is_valid_dir(dir)) {
        return false;
    }

    char resolved[PATH_MAX];
    if (!realpath(dir, resolved)) {
        snprintf(resolved, sizeof(resolved), "%s", dir);
    }

    char so_path[PATH_MAX];
    int n = snprintf(so_path, sizeof(so_path), "%s/libwebvex_runtime.so", resolved);
    if (n <= 0 || (size_t)n >= sizeof(so_path)) {
        return false;
    }

    if (access(so_path, R_OK) != 0) {
        return false;
    }

    void* handle = dlopen(so_path, RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        const char* err = dlerror();
        snprintf(g_last_error, sizeof(g_last_error), "dlopen failed for %s: %s", so_path, err ? err : "unknown error");
        return false;
    }

    WvGetVTableFn get_vtable = (WvGetVTableFn)dlsym(handle, "webvex_runtime_get_vtable");
    if (!get_vtable) {
        snprintf(g_last_error, sizeof(g_last_error), "Symbol webvex_runtime_get_vtable missing in %s", so_path);
        dlclose(handle);
        return false;
    }

    const WvRuntimeVTable* vtable = get_vtable();
    if (!vtable) {
        snprintf(g_last_error, sizeof(g_last_error), "webvex_runtime_get_vtable returned NULL in %s", so_path);
        dlclose(handle);
        return false;
    }

    if (vtable->abi_version != WEBVEX_ABI_VERSION) {
        snprintf(
            g_last_error,
            sizeof(g_last_error),
            "ABI mismatch in %s: expected v%u, got v%u",
            so_path,
            WEBVEX_ABI_VERSION,
            vtable->abi_version
        );
        dlclose(handle);
        return false;
    }

    if (vtable->struct_size < sizeof(WvRuntimeVTable)) {
        snprintf(
            g_last_error,
            sizeof(g_last_error),
            "VTable size mismatch in %s: expected >=%zu, got %zu",
            so_path,
            sizeof(WvRuntimeVTable),
            vtable->struct_size
        );
        dlclose(handle);
        return false;
    }

    g_runtime_handle = handle;
    g_vtable = vtable;
    snprintf(g_runtime_dir, sizeof(g_runtime_dir), "%s", resolved);
    set_error(NULL);
    return true;
}

static WvStatus ensure_loaded(const char* explicit_dir) {
    pthread_mutex_lock(&g_loader_mutex);
    if (g_vtable) {
        pthread_mutex_unlock(&g_loader_mutex);
        return WV_OK;
    }

    if (explicit_dir && try_load_from_dir(explicit_dir)) {
        pthread_mutex_unlock(&g_loader_mutex);
        return WV_OK;
    }

    const char* env_dir = getenv("WEBVEX_RUNTIME_DIR");
    if (env_dir && env_dir[0] != '\0' && try_load_from_dir(env_dir)) {
        pthread_mutex_unlock(&g_loader_mutex);
        return WV_OK;
    }

    char candidate[PATH_MAX];
    const char* xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] != '\0') {
        snprintf(candidate, sizeof(candidate), "%s/webvex/runtime/current", xdg);
        if (try_load_from_dir(candidate)) {
            pthread_mutex_unlock(&g_loader_mutex);
            return WV_OK;
        }
    }

    const char* home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(candidate, sizeof(candidate), "%s/.local/share/webvex/runtime/current", home);
        if (try_load_from_dir(candidate)) {
            pthread_mutex_unlock(&g_loader_mutex);
            return WV_OK;
        }
    }

    const char* sys_paths[] = {
        "/opt/webvex/runtime/current",
        "/usr/local/lib/webvex/current",
        "/usr/lib/webvex/current",
        NULL
    };
    for (int i = 0; sys_paths[i]; ++i) {
        if (try_load_from_dir(sys_paths[i])) {
            pthread_mutex_unlock(&g_loader_mutex);
            return WV_OK;
        }
    }

    if (g_last_error[0] == '\0') {
        set_error(
            "WebVex Evergreen runtime not found. Install it once via scripts/install-runtime.sh "
            "or set WEBVEX_RUNTIME_DIR."
        );
    }

    pthread_mutex_unlock(&g_loader_mutex);
    return WV_ERR_RUNTIME_NOT_FOUND;
}

WvStatus wv_load_runtime(const char* explicit_runtime_dir) {
    return ensure_loaded(explicit_runtime_dir);
}

bool wv_is_runtime_loaded(void) {
    pthread_mutex_lock(&g_loader_mutex);
    bool loaded = (g_vtable != NULL);
    pthread_mutex_unlock(&g_loader_mutex);
    return loaded;
}

const char* wv_get_last_error(void) {
    return g_last_error;
}

uint32_t wv_get_abi_version(void) {
    return WEBVEX_ABI_VERSION;
}

const char* wv_get_runtime_path(void) {
    if (ensure_loaded(NULL) != WV_OK) return NULL;
    return g_runtime_dir;
}

const char* wv_get_browser_version(void) {
    const WvRuntimeInfo* info = wv_runtime_info();
    return info ? info->chromium_version : NULL;
}

const WvRuntimeInfo* wv_runtime_info(void) {
    if (ensure_loaded(NULL) != WV_OK || !g_vtable->get_runtime_info) return NULL;
    return g_vtable->get_runtime_info();
}

WvEnvOptions wv_env_options_default(void) {
    WvEnvOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.locale = "en-US";
    opts.log_level = WV_LOG_WARNING;
    /* Sandbox enabled by default on desktop Linux for production safety.
     * Opt out explicitly via opts.disable_gpu_sandbox = true or WEBVEX_NO_SANDBOX=1. */
    opts.disable_gpu_sandbox = false;
    return opts;
}

WvSettings wv_settings_default(void) {
    WvSettings s;
    s.javascript_enabled = true;
    s.web_message_enabled = true;
    s.devtools_enabled = true;
    s.context_menu_enabled = true;
    s.zoom_control_enabled = true;
    s.status_bar_enabled = false;
    s.swipe_navigation_enabled = true;
    s.password_autosave_enabled = false;
    s.webgl_enabled = true;
    s.clipboard_enabled = true;
    return s;
}

WvWebViewOptions wv_webview_options_default(void) {
    WvWebViewOptions o;
    memset(&o, 0, sizeof(o));
    o.width = 1280;
    o.height = 800;
    o.background_color = 0xFF0A0D14u;
    o.resizable = true;
    o.visible = true;
    o.settings = wv_settings_default();
    return o;
}

#define CHECK_VT(fn) if (!g_vtable || !g_vtable->fn) return WV_ERR_RUNTIME_NOT_FOUND

WvStatus wv_env_create(const WvEnvOptions* opts, WvEnvironment** out_env) {
    WvStatus st = ensure_loaded(NULL);
    if (st != WV_OK) return st;
    return g_vtable->env_create(opts, out_env);
}

void wv_env_run(WvEnvironment* env) {
    if (g_vtable && g_vtable->env_run) g_vtable->env_run(env);
}

void wv_env_poll(WvEnvironment* env) {
    if (g_vtable && g_vtable->env_poll) g_vtable->env_poll(env);
}

void wv_env_quit(WvEnvironment* env) {
    if (g_vtable && g_vtable->env_quit) g_vtable->env_quit(env);
}

void wv_env_destroy(WvEnvironment* env) {
    if (g_vtable && g_vtable->env_destroy) g_vtable->env_destroy(env);
}

WvStatus wv_env_register_scheme(WvEnvironment* env, const char* scheme, WvSchemeHandlerFn handler, void* user_data) {
    CHECK_VT(env_register_scheme);
    return g_vtable->env_register_scheme(env, scheme, handler, user_data);
}

WvStatus wv_env_register_scheme_ex(WvEnvironment* env, const char* scheme, WvSchemeHandlerExFn handler, void* user_data) {
    CHECK_VT(env_register_scheme_ex);
    return g_vtable->env_register_scheme_ex(env, scheme, handler, user_data);
}

WvStatus wv_env_set_virtual_host_mapping(WvEnvironment* env, const char* host, const char* folder_path) {
    CHECK_VT(env_set_virtual_host_mapping);
    return g_vtable->env_set_virtual_host_mapping(env, host, folder_path);
}

WvStatus wv_webview_create(WvEnvironment* env, const WvWebViewOptions* opts, const WvCallbacks* callbacks, WvWebView** out_wv) {
    WvStatus st = ensure_loaded(NULL);
    if (st != WV_OK) return st;
    return g_vtable->webview_create(env, opts, callbacks, out_wv);
}

void wv_webview_destroy(WvWebView* wv) {
    if (g_vtable && g_vtable->webview_destroy) g_vtable->webview_destroy(wv);
}

WvStatus wv_webview_navigate(WvWebView* wv, const char* url) {
    CHECK_VT(webview_navigate);
    return g_vtable->webview_navigate(wv, url);
}

WvStatus wv_webview_set_html(WvWebView* wv, const char* html, const char* base_url) {
    CHECK_VT(webview_set_html);
    return g_vtable->webview_set_html(wv, html, base_url);
}

WvStatus wv_webview_reload(WvWebView* wv, bool ignore_cache) {
    CHECK_VT(webview_reload);
    return g_vtable->webview_reload(wv, ignore_cache);
}

WvStatus wv_webview_stop(WvWebView* wv) {
    CHECK_VT(webview_stop);
    return g_vtable->webview_stop(wv);
}

WvStatus wv_webview_go_back(WvWebView* wv) {
    CHECK_VT(webview_go_back);
    return g_vtable->webview_go_back(wv);
}

WvStatus wv_webview_go_forward(WvWebView* wv) {
    CHECK_VT(webview_go_forward);
    return g_vtable->webview_go_forward(wv);
}

bool wv_webview_can_go_back(WvWebView* wv) {
    return (g_vtable && g_vtable->webview_can_go_back) ? g_vtable->webview_can_go_back(wv) : false;
}

bool wv_webview_can_go_forward(WvWebView* wv) {
    return (g_vtable && g_vtable->webview_can_go_forward) ? g_vtable->webview_can_go_forward(wv) : false;
}

WvStatus wv_webview_eval_js(WvWebView* wv, const char* script) {
    CHECK_VT(webview_eval_js);
    return g_vtable->webview_eval_js(wv, script);
}

WvStatus wv_webview_eval_js_async(WvWebView* wv, const char* script, WvEvalCallbackFn cb, void* user_data) {
    CHECK_VT(webview_eval_js_async);
    return g_vtable->webview_eval_js_async(wv, script, cb, user_data);
}

WvStatus wv_webview_add_init_script(WvWebView* wv, const char* script) {
    CHECK_VT(webview_add_init_script);
    return g_vtable->webview_add_init_script(wv, script);
}

WvStatus wv_webview_post_message(WvWebView* wv, const char* message_json) {
    CHECK_VT(webview_post_message);
    return g_vtable->webview_post_message(wv, message_json);
}

WvStatus wv_webview_post_binary(WvWebView* wv, const uint8_t* data, size_t len) {
    CHECK_VT(webview_post_binary);
    return g_vtable->webview_post_binary(wv, data, len);
}

WvStatus wv_webview_set_bounds(WvWebView* wv, int32_t x, int32_t y, int32_t width, int32_t height) {
    CHECK_VT(webview_set_bounds);
    return g_vtable->webview_set_bounds(wv, x, y, width, height);
}

WvStatus wv_webview_set_title(WvWebView* wv, const char* title) {
    CHECK_VT(webview_set_title);
    return g_vtable->webview_set_title(wv, title);
}

WvStatus wv_webview_set_zoom(WvWebView* wv, double zoom_factor) {
    CHECK_VT(webview_set_zoom);
    return g_vtable->webview_set_zoom(wv, zoom_factor);
}

double wv_webview_get_zoom(WvWebView* wv) {
    return (g_vtable && g_vtable->webview_get_zoom) ? g_vtable->webview_get_zoom(wv) : 1.0;
}

WvStatus wv_webview_set_visible(WvWebView* wv, bool visible) {
    CHECK_VT(webview_set_visible);
    return g_vtable->webview_set_visible(wv, visible);
}

WvStatus wv_webview_set_window_state(WvWebView* wv, int32_t action) {
    CHECK_VT(webview_set_window_state);
    return g_vtable->webview_set_window_state(wv, action);
}

WvStatus wv_webview_focus(WvWebView* wv) {
    CHECK_VT(webview_focus);
    return g_vtable->webview_focus(wv);
}

WvStatus wv_webview_update_settings(WvWebView* wv, const WvSettings* settings) {
    CHECK_VT(webview_update_settings);
    return g_vtable->webview_update_settings(wv, settings);
}

WvStatus wv_webview_open_devtools(WvWebView* wv) {
    CHECK_VT(webview_open_devtools);
    return g_vtable->webview_open_devtools(wv);
}

WvStatus wv_webview_close_devtools(WvWebView* wv) {
    CHECK_VT(webview_close_devtools);
    return g_vtable->webview_close_devtools(wv);
}

WvStatus wv_webview_cdp_call(WvWebView* wv, const char* method, const char* params_json, WvCdpCallbackFn cb, void* user_data) {
    CHECK_VT(webview_cdp_call);
    return g_vtable->webview_cdp_call(wv, method, params_json, cb, user_data);
}

WvStatus wv_webview_capture_png(WvWebView* wv, const char* output_path, WvCompletionFn cb, void* user_data) {
    CHECK_VT(webview_capture_png);
    return g_vtable->webview_capture_png(wv, output_path, cb, user_data);
}

WvStatus wv_webview_print_pdf(WvWebView* wv, const char* output_path, bool landscape, bool print_background, WvCompletionFn cb, void* user_data) {
    CHECK_VT(webview_print_pdf);
    return g_vtable->webview_print_pdf(wv, output_path, landscape, print_background, cb, user_data);
}

WvStatus wv_webview_get_cookies(WvWebView* wv, const char* url, WvCookieCallbackFn cb, void* user_data) {
    CHECK_VT(webview_get_cookies);
    return g_vtable->webview_get_cookies(wv, url, cb, user_data);
}

WvStatus wv_webview_set_cookie(WvWebView* wv, const char* url, const WvCookie* cookie, WvCompletionFn cb, void* user_data) {
    CHECK_VT(webview_set_cookie);
    return g_vtable->webview_set_cookie(wv, url, cookie, cb, user_data);
}

WvStatus wv_webview_delete_cookies(WvWebView* wv, const char* url, const char* cookie_name, WvCompletionFn cb, void* user_data) {
    CHECK_VT(webview_delete_cookies);
    return g_vtable->webview_delete_cookies(wv, url, cookie_name, cb, user_data);
}

WvStatus wv_webview_get_url(WvWebView* wv, char* buf, size_t buf_len) {
    CHECK_VT(webview_get_url);
    return g_vtable->webview_get_url(wv, buf, buf_len);
}

WvStatus wv_webview_get_title(WvWebView* wv, char* buf, size_t buf_len) {
    CHECK_VT(webview_get_title);
    return g_vtable->webview_get_title(wv, buf, buf_len);
}

uintptr_t wv_webview_get_window_handle(WvWebView* wv) {
    return (g_vtable && g_vtable->webview_get_window_handle) ? g_vtable->webview_get_window_handle(wv) : 0;
}

WvStatus wv_webview_set_virtual_host_mapping(WvWebView* wv, const char* host, const char* folder_path) {
    CHECK_VT(webview_set_virtual_host_mapping);
    return g_vtable->webview_set_virtual_host_mapping(wv, host, folder_path);
}

WvStatus wv_webview_register_scheme(WvWebView* wv, const char* scheme, WvSchemeHandlerFn handler, void* user_data) {
    CHECK_VT(webview_register_scheme);
    return g_vtable->webview_register_scheme(wv, scheme, handler, user_data);
}

WvStatus wv_webview_send_input(WvWebView* wv, const WvInputEvent* event) {
    CHECK_VT(webview_send_input);
    return g_vtable->webview_send_input(wv, event);
}

WvStatus wv_webview_resize_osr(WvWebView* wv, int32_t width, int32_t height) {
    CHECK_VT(webview_resize_osr);
    return g_vtable->webview_resize_osr(wv, width, height);
}

bool wv_webview_is_ready(WvWebView* wv) {
    return (g_vtable && g_vtable->webview_is_ready) ? g_vtable->webview_is_ready(wv) : false;
}
