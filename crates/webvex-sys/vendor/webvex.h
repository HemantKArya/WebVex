#ifndef WEBVEX_H
#define WEBVEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEBVEX_ABI_VERSION 2u
#define WEBVEX_VERSION_STRING "0.0.2"

/* Opaque handles */
typedef struct WvEnvironment WvEnvironment;
typedef struct WvWebView WvWebView;

/* Status codes */
typedef enum WvStatus {
    WV_OK = 0,
    WV_ERR_INVALID_ARG = -1,
    WV_ERR_RUNTIME_NOT_FOUND = -2,
    WV_ERR_ABI_MISMATCH = -3,
    WV_ERR_INIT_FAILED = -4,
    WV_ERR_NOT_READY = -5,
    WV_ERR_TIMEOUT = -6,
    WV_ERR_IO = -7,
    WV_ERR_INTERNAL = -8,
    WV_ERR_ALREADY_INITIALIZED = -9,
    WV_ERR_PERMISSION_DENIED = -10
} WvStatus;

/* Log verbosity */
typedef enum WvLogLevel {
    WV_LOG_DISABLE = 0,
    WV_LOG_ERROR = 1,
    WV_LOG_WARNING = 2,
    WV_LOG_INFO = 3,
    WV_LOG_VERBOSE = 4
} WvLogLevel;

/* OSR input event types */
typedef enum WvInputEventType {
    WV_INPUT_MOUSE_MOVE = 0,
    WV_INPUT_MOUSE_DOWN = 1,
    WV_INPUT_MOUSE_UP = 2,
    WV_INPUT_MOUSE_WHEEL = 3,
    WV_INPUT_KEY_DOWN = 4,
    WV_INPUT_KEY_UP = 5,
    WV_INPUT_CHAR = 6
} WvInputEventType;

/* Window state commands */
typedef enum WvWindowStateAction {
    WV_WIN_MINIMIZE = 0,
    WV_WIN_MAXIMIZE = 1,
    WV_WIN_RESTORE = 2,
    WV_WIN_FULLSCREEN_ON = 3,
    WV_WIN_FULLSCREEN_OFF = 4,
    WV_WIN_ALWAYS_ON_TOP_ON = 5,
    WV_WIN_ALWAYS_ON_TOP_OFF = 6
} WvWindowStateAction;

/* Renderer process failure kinds (WebView2 ProcessFailed parity) */
typedef enum WvProcessFailedKind {
    WV_PROCESS_ABNORMAL_EXIT = 0,
    WV_PROCESS_CRASHED = 1,
    WV_PROCESS_KILLED = 2,
    WV_PROCESS_OOM = 3,
    WV_PROCESS_LAUNCH_FAILED = 4
} WvProcessFailedKind;

/* Runtime metadata */
typedef struct WvRuntimeInfo {
    uint32_t abi_version;
    const char* webvex_version;
    const char* chromium_version;
    const char* cef_version;
    const char* runtime_path;
} WvRuntimeInfo;

/* Environment creation options */
typedef struct WvEnvOptions {
    const char* app_id;                /* Nullable; used for isolated per-app profile dir (prevents SingletonLock collisions) */
    const char* user_data_folder;      /* Nullable; defaults to ~/.local/share/webvex/profiles/<app_id_or_exe> */
    const char* user_agent;            /* Nullable */
    const char* locale;                /* Nullable; defaults to "en-US" */
    const char* extra_switches;        /* Nullable; space-separated Chromium flags */
    const char* trusted_origins;       /* Nullable; comma-separated origins allowed to receive privileged IPC bridge */
    int32_t remote_debugging_port;     /* 0 = disabled */
    int32_t log_level;                 /* WvLogLevel */
    bool headless_osr;                 /* True = offscreen rendering (no X11/Wayland window required) */
    bool disable_gpu_sandbox;          /* Default false (sandbox ON); set true only for CI/containers or WEBVEX_NO_SANDBOX=1 */
    bool software_gl;                  /* Force SwiftShader ANGLE/WebGL fallback */
    bool ignore_certificate_errors;    /* Dev/testing convenience */
} WvEnvOptions;

/* Settings (ICoreWebView2Settings + WKWebpagePreferences + WebKitSettings parity) */
typedef struct WvSettings {
    bool javascript_enabled;
    bool web_message_enabled;
    bool devtools_enabled;
    bool context_menu_enabled;
    bool zoom_control_enabled;
    bool status_bar_enabled;
    bool swipe_navigation_enabled;
    bool password_autosave_enabled;
    bool webgl_enabled;
    bool clipboard_enabled;
} WvSettings;

/* Cookie structure (WebView2 CoreWebView2Cookie / WKHTTPCookieStore parity) */
typedef struct WvCookie {
    const char* name;
    const char* value;
    const char* domain;                /* Nullable */
    const char* path;                  /* Nullable; defaults to "/" */
    bool secure;
    bool http_only;
    bool has_expires;
    int64_t expires_unix_sec;
} WvCookie;

/* Request context passed to custom scheme handlers */
typedef struct WvSchemeRequest {
    const char* url;
    const char* method;
    const char* headers_json;          /* Nullable JSON object of request headers */
    const uint8_t* body;               /* Nullable POST/PUT body */
    size_t body_len;
} WvSchemeRequest;

/* Custom scheme response */
typedef struct WvSchemeResponse {
    int32_t status_code;
    const char* content_type;          /* e.g. "text/html" */
    const char* extra_headers;         /* Nullable; CRLF-separated "Header: Value" pairs */
    const uint8_t* data;
    size_t data_len;
    void (*free_fn)(void* ctx);        /* Optional cleanup callback invoked after bytes are copied */
    void* free_ctx;
} WvSchemeResponse;

typedef bool (*WvSchemeHandlerFn)(
    const char* url,
    const char* method,
    void* user_data,
    WvSchemeResponse* out_response
);

typedef bool (*WvSchemeHandlerExFn)(
    const WvSchemeRequest* request,
    void* user_data,
    WvSchemeResponse* out_response
);

/* Async JS evaluation callback (JSON value result) */
typedef void (*WvEvalCallbackFn)(
    bool success,
    const char* json_result,
    size_t json_len,
    void* user_data
);

/* Cookie query/mutation callback */
typedef void (*WvCookieCallbackFn)(
    bool success,
    const char* json_cookies,
    size_t json_len,
    void* user_data
);

/* CDP response callback */
typedef void (*WvCdpCallbackFn)(
    bool success,
    const char* json_result,
    size_t json_len,
    void* user_data
);

/* Capture / PDF completion callback */
typedef void (*WvCompletionFn)(
    bool success,
    const char* path,
    const char* error_msg,
    void* user_data
);

/* Input event descriptor for interactive OSR */
typedef struct WvInputEvent {
    int32_t type;                      /* WvInputEventType */
    int32_t x;
    int32_t y;
    int32_t delta_x;
    int32_t delta_y;
    int32_t button;                    /* 0=left, 1=middle, 2=right */
    int32_t key_code;                  /* Native/windows virtual key code */
    uint32_t character;                /* UTF-32 code point for WV_INPUT_CHAR */
    uint32_t modifiers;                /* Bitmask: 1=shift, 2=ctrl, 4=alt, 8=meta */
} WvInputEvent;

/* WebView lifecycle, IPC, security & production callbacks */
typedef struct WvCallbacks {
    void* user_data;
    void (*on_destroy_userdata)(void* user_data); /* Called safely inside OnBeforeClose after CEF is done */
    void (*on_ready)(WvWebView* wv, void* user_data);
    void (*on_message)(WvWebView* wv, const char* message_json, const char* origin, void* user_data);
    void (*on_binary_message)(WvWebView* wv, const uint8_t* data, size_t len, const char* origin, void* user_data);
    void (*on_title_changed)(WvWebView* wv, const char* title, void* user_data);
    void (*on_url_changed)(WvWebView* wv, const char* url, void* user_data);
    void (*on_load_start)(WvWebView* wv, const char* url, void* user_data);
    void (*on_load_end)(WvWebView* wv, const char* url, int32_t http_status, void* user_data);
    bool (*on_navigation_starting)(WvWebView* wv, const char* url, bool is_redirect, void* user_data);
    bool (*on_web_resource_requested)(WvWebView* wv, const char* url, const char* method, const char* resource_type, void* user_data);
    void (*on_console)(WvWebView* wv, int32_t level, const char* message, const char* source, int32_t line, void* user_data);
    void (*on_close)(WvWebView* wv, void* user_data);
    void (*on_process_failed)(WvWebView* wv, int32_t kind, int32_t exit_code, const char* reason, void* user_data);
    bool (*on_download)(WvWebView* wv, const char* url, const char* suggested_name, const char* mime_type, int64_t total_bytes, char* out_save_path, size_t out_save_path_len, void* user_data);
    void (*on_download_progress)(WvWebView* wv, const char* url, int64_t received_bytes, int64_t total_bytes, bool is_complete, bool is_canceled, void* user_data);
    bool (*on_permission_requested)(WvWebView* wv, const char* origin, uint32_t permission_mask, void* user_data);
    void (*on_frame_paint)(WvWebView* wv, const void* buffer, int32_t width, int32_t height, void* user_data);
    bool (*on_new_window)(WvWebView* wv, const char* url, void* user_data);
} WvCallbacks;

/* WebView creation options */
typedef struct WvWebViewOptions {
    uintptr_t parent_window;           /* X11 Window ID to embed into, or 0 for standalone top-level window */
    const char* title;                 /* Initial window title (nullable) */
    const char* initial_url;           /* Initial URL (nullable; defaults to "about:blank") */
    const char* initial_html;          /* Optional inline HTML to load on ready */
    const char* trusted_origins;       /* Optional per-webview override (comma-separated) */
    const char* const* init_scripts;   /* Optional scripts run synchronously in OnContextCreated before page JS */
    size_t init_script_count;
    int32_t x;
    int32_t y;
    int32_t width;                     /* Default 1280 if <= 0 */
    int32_t height;                    /* Default 800 if <= 0 */
    int32_t min_width;
    int32_t min_height;
    int32_t max_width;
    int32_t max_height;
    uint32_t background_color;         /* ARGB8888 e.g. 0xFF0A0D14 */
    bool resizable;
    bool frameless;
    bool transparent;
    bool visible;
    bool devtools_on_open;
    bool headless_osr;
    bool incognito;                    /* Reserved for isolated request context */
    WvSettings settings;
} WvWebViewOptions;

/* Versioned runtime vtable resolved by the tiny loader via a single dlsym */
typedef struct WvRuntimeVTable {
    uint32_t abi_version;
    size_t struct_size;

    const WvRuntimeInfo* (*get_runtime_info)(void);

    WvStatus (*env_create)(const WvEnvOptions* opts, WvEnvironment** out_env);
    void (*env_run)(WvEnvironment* env);
    void (*env_poll)(WvEnvironment* env);
    void (*env_quit)(WvEnvironment* env);
    void (*env_destroy)(WvEnvironment* env);
    WvStatus (*env_register_scheme)(WvEnvironment* env, const char* scheme, WvSchemeHandlerFn handler, void* user_data);
    WvStatus (*env_register_scheme_ex)(WvEnvironment* env, const char* scheme, WvSchemeHandlerExFn handler, void* user_data);
    WvStatus (*env_set_virtual_host_mapping)(WvEnvironment* env, const char* host, const char* folder_path);

    WvStatus (*webview_create)(WvEnvironment* env, const WvWebViewOptions* opts, const WvCallbacks* callbacks, WvWebView** out_wv);
    void (*webview_destroy)(WvWebView* wv);
    WvStatus (*webview_navigate)(WvWebView* wv, const char* url);
    WvStatus (*webview_set_html)(WvWebView* wv, const char* html, const char* base_url);
    WvStatus (*webview_reload)(WvWebView* wv, bool ignore_cache);
    WvStatus (*webview_stop)(WvWebView* wv);
    WvStatus (*webview_go_back)(WvWebView* wv);
    WvStatus (*webview_go_forward)(WvWebView* wv);
    bool (*webview_can_go_back)(WvWebView* wv);
    bool (*webview_can_go_forward)(WvWebView* wv);

    WvStatus (*webview_eval_js)(WvWebView* wv, const char* script);
    WvStatus (*webview_eval_js_async)(WvWebView* wv, const char* script, WvEvalCallbackFn cb, void* user_data);
    WvStatus (*webview_add_init_script)(WvWebView* wv, const char* script);
    WvStatus (*webview_post_message)(WvWebView* wv, const char* message_json);
    WvStatus (*webview_post_binary)(WvWebView* wv, const uint8_t* data, size_t len);

    WvStatus (*webview_set_bounds)(WvWebView* wv, int32_t x, int32_t y, int32_t width, int32_t height);
    WvStatus (*webview_set_title)(WvWebView* wv, const char* title);
    WvStatus (*webview_set_zoom)(WvWebView* wv, double zoom_factor);
    double (*webview_get_zoom)(WvWebView* wv);
    WvStatus (*webview_set_visible)(WvWebView* wv, bool visible);
    WvStatus (*webview_set_window_state)(WvWebView* wv, int32_t action);
    WvStatus (*webview_focus)(WvWebView* wv);
    WvStatus (*webview_update_settings)(WvWebView* wv, const WvSettings* settings);

    WvStatus (*webview_open_devtools)(WvWebView* wv);
    WvStatus (*webview_close_devtools)(WvWebView* wv);
    WvStatus (*webview_cdp_call)(WvWebView* wv, const char* method, const char* params_json, WvCdpCallbackFn cb, void* user_data);
    WvStatus (*webview_capture_png)(WvWebView* wv, const char* output_path, WvCompletionFn cb, void* user_data);
    WvStatus (*webview_print_pdf)(WvWebView* wv, const char* output_path, bool landscape, bool print_background, WvCompletionFn cb, void* user_data);

    WvStatus (*webview_get_cookies)(WvWebView* wv, const char* url, WvCookieCallbackFn cb, void* user_data);
    WvStatus (*webview_set_cookie)(WvWebView* wv, const char* url, const WvCookie* cookie, WvCompletionFn cb, void* user_data);
    WvStatus (*webview_delete_cookies)(WvWebView* wv, const char* url, const char* cookie_name, WvCompletionFn cb, void* user_data);

    WvStatus (*webview_get_url)(WvWebView* wv, char* buf, size_t buf_len);
    WvStatus (*webview_get_title)(WvWebView* wv, char* buf, size_t buf_len);
    uintptr_t (*webview_get_window_handle)(WvWebView* wv);
    WvStatus (*webview_set_virtual_host_mapping)(WvWebView* wv, const char* host, const char* folder_path);
    WvStatus (*webview_register_scheme)(WvWebView* wv, const char* scheme, WvSchemeHandlerFn handler, void* user_data);
    WvStatus (*webview_send_input)(WvWebView* wv, const WvInputEvent* event);
    WvStatus (*webview_resize_osr)(WvWebView* wv, int32_t width, int32_t height);
    bool (*webview_is_ready)(WvWebView* wv);
} WvRuntimeVTable;

typedef const WvRuntimeVTable* (*WvGetVTableFn)(void);

/* =========================================================================
 * Public loader API (libwebvex_loader.a / .so — no Chromium compile-time dependency).
 * ========================================================================= */

WvStatus wv_load_runtime(const char* explicit_runtime_dir);
bool wv_is_runtime_loaded(void);
const char* wv_get_last_error(void);
uint32_t wv_get_abi_version(void);
const char* wv_get_runtime_path(void);
const char* wv_get_browser_version(void);
const WvRuntimeInfo* wv_runtime_info(void);
bool wv_verify_runtime_manifest(const char* runtime_dir);

WvEnvOptions wv_env_options_default(void);
WvSettings wv_settings_default(void);
WvWebViewOptions wv_webview_options_default(void);

WvStatus wv_env_create(const WvEnvOptions* opts, WvEnvironment** out_env);
void wv_env_run(WvEnvironment* env);
void wv_env_poll(WvEnvironment* env);
void wv_env_quit(WvEnvironment* env);
void wv_env_destroy(WvEnvironment* env);
WvStatus wv_env_register_scheme(WvEnvironment* env, const char* scheme, WvSchemeHandlerFn handler, void* user_data);
WvStatus wv_env_register_scheme_ex(WvEnvironment* env, const char* scheme, WvSchemeHandlerExFn handler, void* user_data);
WvStatus wv_env_set_virtual_host_mapping(WvEnvironment* env, const char* host, const char* folder_path);

WvStatus wv_webview_create(WvEnvironment* env, const WvWebViewOptions* opts, const WvCallbacks* callbacks, WvWebView** out_wv);
void wv_webview_destroy(WvWebView* wv);
WvStatus wv_webview_navigate(WvWebView* wv, const char* url);
WvStatus wv_webview_set_html(WvWebView* wv, const char* html, const char* base_url);
WvStatus wv_webview_reload(WvWebView* wv, bool ignore_cache);
WvStatus wv_webview_stop(WvWebView* wv);
WvStatus wv_webview_go_back(WvWebView* wv);
WvStatus wv_webview_go_forward(WvWebView* wv);
bool wv_webview_can_go_back(WvWebView* wv);
bool wv_webview_can_go_forward(WvWebView* wv);
WvStatus wv_webview_eval_js(WvWebView* wv, const char* script);
WvStatus wv_webview_eval_js_async(WvWebView* wv, const char* script, WvEvalCallbackFn cb, void* user_data);
WvStatus wv_webview_add_init_script(WvWebView* wv, const char* script);
WvStatus wv_webview_post_message(WvWebView* wv, const char* message_json);
WvStatus wv_webview_post_binary(WvWebView* wv, const uint8_t* data, size_t len);
WvStatus wv_webview_set_bounds(WvWebView* wv, int32_t x, int32_t y, int32_t width, int32_t height);
WvStatus wv_webview_set_title(WvWebView* wv, const char* title);
WvStatus wv_webview_set_zoom(WvWebView* wv, double zoom_factor);
double wv_webview_get_zoom(WvWebView* wv);
WvStatus wv_webview_set_visible(WvWebView* wv, bool visible);
WvStatus wv_webview_set_window_state(WvWebView* wv, int32_t action);
WvStatus wv_webview_focus(WvWebView* wv);
WvStatus wv_webview_update_settings(WvWebView* wv, const WvSettings* settings);
WvStatus wv_webview_open_devtools(WvWebView* wv);
WvStatus wv_webview_close_devtools(WvWebView* wv);
WvStatus wv_webview_cdp_call(WvWebView* wv, const char* method, const char* params_json, WvCdpCallbackFn cb, void* user_data);
WvStatus wv_webview_capture_png(WvWebView* wv, const char* output_path, WvCompletionFn cb, void* user_data);
WvStatus wv_webview_print_pdf(WvWebView* wv, const char* output_path, bool landscape, bool print_background, WvCompletionFn cb, void* user_data);
WvStatus wv_webview_get_cookies(WvWebView* wv, const char* url, WvCookieCallbackFn cb, void* user_data);
WvStatus wv_webview_set_cookie(WvWebView* wv, const char* url, const WvCookie* cookie, WvCompletionFn cb, void* user_data);
WvStatus wv_webview_delete_cookies(WvWebView* wv, const char* url, const char* cookie_name, WvCompletionFn cb, void* user_data);
WvStatus wv_webview_get_url(WvWebView* wv, char* buf, size_t buf_len);
WvStatus wv_webview_get_title(WvWebView* wv, char* buf, size_t buf_len);
uintptr_t wv_webview_get_window_handle(WvWebView* wv);
WvStatus wv_webview_set_virtual_host_mapping(WvWebView* wv, const char* host, const char* folder_path);
WvStatus wv_webview_register_scheme(WvWebView* wv, const char* scheme, WvSchemeHandlerFn handler, void* user_data);
WvStatus wv_webview_send_input(WvWebView* wv, const WvInputEvent* event);
WvStatus wv_webview_resize_osr(WvWebView* wv, int32_t width, int32_t height);
bool wv_webview_is_ready(WvWebView* wv);

#ifdef __cplusplus
}
#endif

#endif /* WEBVEX_H */
