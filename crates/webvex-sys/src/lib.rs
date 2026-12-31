#![allow(non_camel_case_types, non_snake_case, dead_code)]

use std::ffi::{c_char, c_double, c_int, c_uint, c_void};

pub const WEBVEX_ABI_VERSION: u32 = 2;

pub const WV_OK: c_int = 0;
pub const WV_ERR_INVALID_ARG: c_int = -1;
pub const WV_ERR_RUNTIME_NOT_FOUND: c_int = -2;
pub const WV_ERR_ABI_MISMATCH: c_int = -3;
pub const WV_ERR_INIT_FAILED: c_int = -4;
pub const WV_ERR_NOT_READY: c_int = -5;
pub const WV_ERR_TIMEOUT: c_int = -6;
pub const WV_ERR_IO: c_int = -7;
pub const WV_ERR_INTERNAL: c_int = -8;
pub const WV_ERR_ALREADY_INITIALIZED: c_int = -9;
pub const WV_ERR_PERMISSION_DENIED: c_int = -10;

pub const WV_LOG_DISABLE: c_int = 0;
pub const WV_LOG_ERROR: c_int = 1;
pub const WV_LOG_WARNING: c_int = 2;
pub const WV_LOG_INFO: c_int = 3;
pub const WV_LOG_VERBOSE: c_int = 4;

pub const WV_INPUT_MOUSE_MOVE: c_int = 0;
pub const WV_INPUT_MOUSE_DOWN: c_int = 1;
pub const WV_INPUT_MOUSE_UP: c_int = 2;
pub const WV_INPUT_MOUSE_WHEEL: c_int = 3;
pub const WV_INPUT_KEY_DOWN: c_int = 4;
pub const WV_INPUT_KEY_UP: c_int = 5;
pub const WV_INPUT_CHAR: c_int = 6;

pub const WV_WIN_MINIMIZE: c_int = 0;
pub const WV_WIN_MAXIMIZE: c_int = 1;
pub const WV_WIN_RESTORE: c_int = 2;
pub const WV_WIN_FULLSCREEN_ON: c_int = 3;
pub const WV_WIN_FULLSCREEN_OFF: c_int = 4;
pub const WV_WIN_ALWAYS_ON_TOP_ON: c_int = 5;
pub const WV_WIN_ALWAYS_ON_TOP_OFF: c_int = 6;

#[repr(C)]
pub struct WvEnvironment {
    _private: [u8; 0],
}

#[repr(C)]
pub struct WvWebView {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvRuntimeInfo {
    pub abi_version: c_uint,
    pub webvex_version: *const c_char,
    pub chromium_version: *const c_char,
    pub cef_version: *const c_char,
    pub runtime_path: *const c_char,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvEnvOptions {
    pub app_id: *const c_char,
    pub user_data_folder: *const c_char,
    pub user_agent: *const c_char,
    pub locale: *const c_char,
    pub extra_switches: *const c_char,
    pub trusted_origins: *const c_char,
    pub remote_debugging_port: i32,
    pub log_level: i32,
    pub headless_osr: bool,
    pub disable_gpu_sandbox: bool,
    pub software_gl: bool,
    pub ignore_certificate_errors: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvSettings {
    pub javascript_enabled: bool,
    pub web_message_enabled: bool,
    pub devtools_enabled: bool,
    pub context_menu_enabled: bool,
    pub zoom_control_enabled: bool,
    pub status_bar_enabled: bool,
    pub swipe_navigation_enabled: bool,
    pub password_autosave_enabled: bool,
    pub webgl_enabled: bool,
    pub clipboard_enabled: bool,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvCookie {
    pub name: *const c_char,
    pub value: *const c_char,
    pub domain: *const c_char,
    pub path: *const c_char,
    pub secure: bool,
    pub http_only: bool,
    pub has_expires: bool,
    pub expires_unix_sec: i64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvSchemeRequest {
    pub url: *const c_char,
    pub method: *const c_char,
    pub headers_json: *const c_char,
    pub body: *const u8,
    pub body_len: usize,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvSchemeResponse {
    pub status_code: i32,
    pub content_type: *const c_char,
    pub extra_headers: *const c_char,
    pub data: *const u8,
    pub data_len: usize,
    pub free_fn: Option<unsafe extern "C" fn(ctx: *mut c_void)>,
    pub free_ctx: *mut c_void,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default)]
pub struct WvInputEvent {
    pub kind: i32,
    pub x: i32,
    pub y: i32,
    pub delta_x: i32,
    pub delta_y: i32,
    pub button: i32,
    pub key_code: i32,
    pub character: u32,
    pub modifiers: u32,
}

pub type WvSchemeHandlerFn = Option<
    unsafe extern "C" fn(
        url: *const c_char,
        method: *const c_char,
        user_data: *mut c_void,
        out_response: *mut WvSchemeResponse,
    ) -> bool,
>;

pub type WvSchemeHandlerExFn = Option<
    unsafe extern "C" fn(
        request: *const WvSchemeRequest,
        user_data: *mut c_void,
        out_response: *mut WvSchemeResponse,
    ) -> bool,
>;

pub type WvEvalCallbackFn = Option<
    unsafe extern "C" fn(
        success: bool,
        json_result: *const c_char,
        json_len: usize,
        user_data: *mut c_void,
    ),
>;

pub type WvCookieCallbackFn = Option<
    unsafe extern "C" fn(
        success: bool,
        json_cookies: *const c_char,
        json_len: usize,
        user_data: *mut c_void,
    ),
>;

pub type WvCdpCallbackFn = Option<
    unsafe extern "C" fn(
        success: bool,
        json_result: *const c_char,
        json_len: usize,
        user_data: *mut c_void,
    ),
>;

pub type WvCompletionFn = Option<
    unsafe extern "C" fn(
        success: bool,
        path: *const c_char,
        error_msg: *const c_char,
        user_data: *mut c_void,
    ),
>;

#[repr(C)]
#[derive(Debug, Copy, Clone, Default)]
pub struct WvCallbacks {
    pub user_data: *mut c_void,
    pub on_destroy_userdata: Option<unsafe extern "C" fn(user_data: *mut c_void)>,
    pub on_ready: Option<unsafe extern "C" fn(wv: *mut WvWebView, user_data: *mut c_void)>,
    pub on_message: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            message_json: *const c_char,
            origin: *const c_char,
            user_data: *mut c_void,
        ),
    >,
    pub on_binary_message: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            data: *const u8,
            len: usize,
            origin: *const c_char,
            user_data: *mut c_void,
        ),
    >,
    pub on_title_changed: Option<
        unsafe extern "C" fn(wv: *mut WvWebView, title: *const c_char, user_data: *mut c_void),
    >,
    pub on_url_changed: Option<
        unsafe extern "C" fn(wv: *mut WvWebView, url: *const c_char, user_data: *mut c_void),
    >,
    pub on_load_start: Option<
        unsafe extern "C" fn(wv: *mut WvWebView, url: *const c_char, user_data: *mut c_void),
    >,
    pub on_load_end: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            url: *const c_char,
            http_status: i32,
            user_data: *mut c_void,
        ),
    >,
    pub on_navigation_starting: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            url: *const c_char,
            is_redirect: bool,
            user_data: *mut c_void,
        ) -> bool,
    >,
    pub on_web_resource_requested: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            url: *const c_char,
            method: *const c_char,
            resource_type: *const c_char,
            user_data: *mut c_void,
        ) -> bool,
    >,
    pub on_console: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            level: i32,
            message: *const c_char,
            source: *const c_char,
            line: i32,
            user_data: *mut c_void,
        ),
    >,
    pub on_close: Option<unsafe extern "C" fn(wv: *mut WvWebView, user_data: *mut c_void)>,
    pub on_process_failed: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            kind: i32,
            exit_code: i32,
            reason: *const c_char,
            user_data: *mut c_void,
        ),
    >,
    pub on_download: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            url: *const c_char,
            suggested_name: *const c_char,
            mime_type: *const c_char,
            total_bytes: i64,
            out_save_path: *mut c_char,
            out_save_path_len: usize,
            user_data: *mut c_void,
        ) -> bool,
    >,
    pub on_download_progress: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            url: *const c_char,
            received_bytes: i64,
            total_bytes: i64,
            is_complete: bool,
            is_canceled: bool,
            user_data: *mut c_void,
        ),
    >,
    pub on_permission_requested: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            origin: *const c_char,
            permission_mask: u32,
            user_data: *mut c_void,
        ) -> bool,
    >,
    pub on_frame_paint: Option<
        unsafe extern "C" fn(
            wv: *mut WvWebView,
            buffer: *const c_void,
            width: i32,
            height: i32,
            user_data: *mut c_void,
        ),
    >,
    pub on_new_window: Option<
        unsafe extern "C" fn(wv: *mut WvWebView, url: *const c_char, user_data: *mut c_void) -> bool,
    >,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct WvWebViewOptions {
    pub parent_window: usize,
    pub title: *const c_char,
    pub initial_url: *const c_char,
    pub initial_html: *const c_char,
    pub trusted_origins: *const c_char,
    pub init_scripts: *const *const c_char,
    pub init_script_count: usize,
    pub x: i32,
    pub y: i32,
    pub width: i32,
    pub height: i32,
    pub min_width: i32,
    pub min_height: i32,
    pub max_width: i32,
    pub max_height: i32,
    pub background_color: u32,
    pub resizable: bool,
    pub frameless: bool,
    pub transparent: bool,
    pub visible: bool,
    pub devtools_on_open: bool,
    pub headless_osr: bool,
    pub incognito: bool,
    pub settings: WvSettings,
}

extern "C" {
    pub fn wv_load_runtime(explicit_runtime_dir: *const c_char) -> c_int;
    pub fn wv_is_runtime_loaded() -> bool;
    pub fn wv_get_last_error() -> *const c_char;
    pub fn wv_get_abi_version() -> c_uint;
    pub fn wv_get_runtime_path() -> *const c_char;
    pub fn wv_get_browser_version() -> *const c_char;
    pub fn wv_runtime_info() -> *const WvRuntimeInfo;
    pub fn wv_verify_runtime_manifest(runtime_dir: *const c_char) -> bool;

    pub fn wv_env_options_default() -> WvEnvOptions;
    pub fn wv_settings_default() -> WvSettings;
    pub fn wv_webview_options_default() -> WvWebViewOptions;

    pub fn wv_env_create(opts: *const WvEnvOptions, out_env: *mut *mut WvEnvironment) -> c_int;
    pub fn wv_env_run(env: *mut WvEnvironment);
    pub fn wv_env_poll(env: *mut WvEnvironment);
    pub fn wv_env_quit(env: *mut WvEnvironment);
    pub fn wv_env_destroy(env: *mut WvEnvironment);
    pub fn wv_env_register_scheme(env: *mut WvEnvironment, scheme: *const c_char, handler: WvSchemeHandlerFn, user_data: *mut c_void) -> c_int;
    pub fn wv_env_register_scheme_ex(env: *mut WvEnvironment, scheme: *const c_char, handler: WvSchemeHandlerExFn, user_data: *mut c_void) -> c_int;
    pub fn wv_env_set_virtual_host_mapping(env: *mut WvEnvironment, host: *const c_char, folder_path: *const c_char) -> c_int;

    pub fn wv_webview_create(env: *mut WvEnvironment, opts: *const WvWebViewOptions, callbacks: *const WvCallbacks, out_wv: *mut *mut WvWebView) -> c_int;
    pub fn wv_webview_destroy(wv: *mut WvWebView);
    pub fn wv_webview_navigate(wv: *mut WvWebView, url: *const c_char) -> c_int;
    pub fn wv_webview_set_html(wv: *mut WvWebView, html: *const c_char, base_url: *const c_char) -> c_int;
    pub fn wv_webview_reload(wv: *mut WvWebView, ignore_cache: bool) -> c_int;
    pub fn wv_webview_stop(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_go_back(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_go_forward(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_can_go_back(wv: *mut WvWebView) -> bool;
    pub fn wv_webview_can_go_forward(wv: *mut WvWebView) -> bool;
    pub fn wv_webview_eval_js(wv: *mut WvWebView, script: *const c_char) -> c_int;
    pub fn wv_webview_eval_js_async(wv: *mut WvWebView, script: *const c_char, cb: WvEvalCallbackFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_add_init_script(wv: *mut WvWebView, script: *const c_char) -> c_int;
    pub fn wv_webview_post_message(wv: *mut WvWebView, message_json: *const c_char) -> c_int;
    pub fn wv_webview_post_binary(wv: *mut WvWebView, data: *const u8, len: usize) -> c_int;
    pub fn wv_webview_set_bounds(wv: *mut WvWebView, x: i32, y: i32, width: i32, height: i32) -> c_int;
    pub fn wv_webview_set_title(wv: *mut WvWebView, title: *const c_char) -> c_int;
    pub fn wv_webview_set_zoom(wv: *mut WvWebView, zoom_factor: c_double) -> c_int;
    pub fn wv_webview_get_zoom(wv: *mut WvWebView) -> c_double;
    pub fn wv_webview_set_visible(wv: *mut WvWebView, visible: bool) -> c_int;
    pub fn wv_webview_set_window_state(wv: *mut WvWebView, action: i32) -> c_int;
    pub fn wv_webview_focus(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_update_settings(wv: *mut WvWebView, settings: *const WvSettings) -> c_int;
    pub fn wv_webview_open_devtools(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_close_devtools(wv: *mut WvWebView) -> c_int;
    pub fn wv_webview_cdp_call(wv: *mut WvWebView, method: *const c_char, params_json: *const c_char, cb: WvCdpCallbackFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_capture_png(wv: *mut WvWebView, output_path: *const c_char, cb: WvCompletionFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_print_pdf(wv: *mut WvWebView, output_path: *const c_char, landscape: bool, print_background: bool, cb: WvCompletionFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_get_cookies(wv: *mut WvWebView, url: *const c_char, cb: WvCookieCallbackFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_set_cookie(wv: *mut WvWebView, url: *const c_char, cookie: *const WvCookie, cb: WvCompletionFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_delete_cookies(wv: *mut WvWebView, url: *const c_char, cookie_name: *const c_char, cb: WvCompletionFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_get_url(wv: *mut WvWebView, buf: *mut c_char, buf_len: usize) -> c_int;
    pub fn wv_webview_get_title(wv: *mut WvWebView, buf: *mut c_char, buf_len: usize) -> c_int;
    pub fn wv_webview_get_window_handle(wv: *mut WvWebView) -> usize;
    pub fn wv_webview_set_virtual_host_mapping(wv: *mut WvWebView, host: *const c_char, folder_path: *const c_char) -> c_int;
    pub fn wv_webview_register_scheme(wv: *mut WvWebView, scheme: *const c_char, handler: WvSchemeHandlerFn, user_data: *mut c_void) -> c_int;
    pub fn wv_webview_send_input(wv: *mut WvWebView, event: *const WvInputEvent) -> c_int;
    pub fn wv_webview_resize_osr(wv: *mut WvWebView, width: i32, height: i32) -> c_int;
    pub fn wv_webview_is_ready(wv: *mut WvWebView) -> bool;
}
