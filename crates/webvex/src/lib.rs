use webvex_sys as sys;
use std::collections::HashMap;
use std::ffi::{c_char, c_void, CStr, CString};
use std::fmt;
use std::path::Path;
use std::ptr;
use std::sync::{Arc, Mutex};

pub mod portal;

pub use sys::{
    WEBVEX_ABI_VERSION, WV_INPUT_CHAR, WV_INPUT_KEY_DOWN, WV_INPUT_KEY_UP, WV_INPUT_MOUSE_DOWN,
    WV_INPUT_MOUSE_MOVE, WV_INPUT_MOUSE_UP, WV_INPUT_MOUSE_WHEEL, WV_WIN_ALWAYS_ON_TOP_OFF,
    WV_WIN_ALWAYS_ON_TOP_ON, WV_WIN_FULLSCREEN_OFF, WV_WIN_FULLSCREEN_ON, WV_WIN_MAXIMIZE,
    WV_WIN_MINIMIZE, WV_WIN_RESTORE,
};

#[derive(Debug, Clone)]
pub struct Error {
    pub code: i32,
    pub message: String,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "WebVex error ({}): {}", self.code, self.message)
    }
}

impl std::error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

fn status_err(code: i32, ctx: &str) -> Error {
    let last = unsafe {
        let p = sys::wv_get_last_error();
        if p.is_null() {
            String::new()
        } else {
            CStr::from_ptr(p).to_string_lossy().into_owned()
        }
    };
    let msg = if last.is_empty() {
        ctx.to_string()
    } else {
        format!("{ctx}: {last}")
    };
    Error { code, message: msg }
}

fn cstr_to_string(ptr: *const c_char) -> String {
    if ptr.is_null() {
        String::new()
    } else {
        unsafe { CStr::from_ptr(ptr).to_string_lossy().into_owned() }
    }
}

#[derive(Debug, Clone, serde::Serialize)]
pub struct RuntimeInfo {
    pub abi_version: u32,
    pub webvex_version: String,
    pub chromium_version: String,
    pub cef_version: String,
    pub runtime_path: String,
}

#[derive(Debug, Clone)]
pub struct Cookie {
    pub name: String,
    pub value: String,
    pub domain: Option<String>,
    pub path: Option<String>,
    pub secure: bool,
    pub http_only: bool,
    pub has_expires: bool,
    pub expires_unix_sec: i64,
}

pub fn load_runtime(explicit_dir: Option<&Path>) -> Result<()> {
    let cdir = explicit_dir.and_then(|p| CString::new(p.to_string_lossy().as_bytes()).ok());
    let ptr = cdir.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null());
    let rc = unsafe { sys::wv_load_runtime(ptr) };
    if rc == sys::WV_OK {
        Ok(())
    } else {
        Err(status_err(rc, "failed to load WebVex runtime"))
    }
}

pub fn verify_runtime_manifest(runtime_dir: &Path) -> bool {
    let Ok(cdir) = CString::new(runtime_dir.to_string_lossy().as_bytes()) else {
        return false;
    };
    unsafe { sys::wv_verify_runtime_manifest(cdir.as_ptr()) }
}

pub fn runtime_info() -> Result<RuntimeInfo> {
    let ptr = unsafe { sys::wv_runtime_info() };
    if ptr.is_null() {
        return Err(status_err(
            sys::WV_ERR_RUNTIME_NOT_FOUND,
            "WebVex runtime not available",
        ));
    }
    let info = unsafe { &*ptr };
    Ok(RuntimeInfo {
        abi_version: info.abi_version,
        webvex_version: cstr_to_string(info.webvex_version),
        chromium_version: cstr_to_string(info.chromium_version),
        cef_version: cstr_to_string(info.cef_version),
        runtime_path: cstr_to_string(info.runtime_path),
    })
}

#[derive(Debug, Clone)]
pub struct SchemeResponse {
    pub status_code: i32,
    pub content_type: String,
    pub extra_headers: Option<String>,
    pub body: Vec<u8>,
}

impl SchemeResponse {
    pub fn ok(content_type: impl Into<String>, body: impl Into<Vec<u8>>) -> Self {
        Self {
            status_code: 200,
            content_type: content_type.into(),
            extra_headers: None,
            body: body.into(),
        }
    }

    pub fn not_found(msg: impl Into<String>) -> Self {
        Self {
            status_code: 404,
            content_type: "text/plain".into(),
            extra_headers: None,
            body: msg.into().into_bytes(),
        }
    }
}

#[derive(Debug, Clone)]
pub struct Settings {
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

impl Default for Settings {
    fn default() -> Self {
        Self {
            javascript_enabled: true,
            web_message_enabled: true,
            devtools_enabled: true,
            context_menu_enabled: true,
            zoom_control_enabled: true,
            status_bar_enabled: false,
            swipe_navigation_enabled: true,
            password_autosave_enabled: false,
            webgl_enabled: true,
            clipboard_enabled: true,
        }
    }
}

impl Settings {
    fn to_sys(&self) -> sys::WvSettings {
        sys::WvSettings {
            javascript_enabled: self.javascript_enabled,
            web_message_enabled: self.web_message_enabled,
            devtools_enabled: self.devtools_enabled,
            context_menu_enabled: self.context_menu_enabled,
            zoom_control_enabled: self.zoom_control_enabled,
            status_bar_enabled: self.status_bar_enabled,
            swipe_navigation_enabled: self.swipe_navigation_enabled,
            password_autosave_enabled: self.password_autosave_enabled,
            webgl_enabled: self.webgl_enabled,
            clipboard_enabled: self.clipboard_enabled,
        }
    }
}

pub struct EnvironmentBuilder {
    app_id: Option<String>,
    user_data_folder: Option<String>,
    user_agent: Option<String>,
    locale: String,
    extra_switches: Option<String>,
    trusted_origins: Option<String>,
    remote_debugging_port: i32,
    log_level: i32,
    headless_osr: bool,
    disable_gpu_sandbox: bool,
    software_gl: bool,
    ignore_certificate_errors: bool,
}

impl Default for EnvironmentBuilder {
    fn default() -> Self {
        Self {
            app_id: None,
            user_data_folder: None,
            user_agent: None,
            locale: "en-US".into(),
            extra_switches: None,
            trusted_origins: None,
            remote_debugging_port: 0,
            log_level: sys::WV_LOG_WARNING,
            headless_osr: false,
            // Chromium sandbox is enabled by default on desktop Linux.
            disable_gpu_sandbox: false,
            software_gl: false,
            ignore_certificate_errors: false,
        }
    }
}

impl EnvironmentBuilder {
    pub fn app_id(mut self, id: impl Into<String>) -> Self {
        self.app_id = Some(id.into());
        self
    }

    pub fn user_data_folder(mut self, path: impl Into<String>) -> Self {
        self.user_data_folder = Some(path.into());
        self
    }

    pub fn user_agent(mut self, ua: impl Into<String>) -> Self {
        self.user_agent = Some(ua.into());
        self
    }

    pub fn locale(mut self, locale: impl Into<String>) -> Self {
        self.locale = locale.into();
        self
    }

    pub fn extra_switches(mut self, switches: impl Into<String>) -> Self {
        self.extra_switches = Some(switches.into());
        self
    }

    pub fn trusted_origins(mut self, csv: impl Into<String>) -> Self {
        self.trusted_origins = Some(csv.into());
        self
    }

    pub fn remote_debugging_port(mut self, port: i32) -> Self {
        self.remote_debugging_port = port;
        self
    }

    pub fn log_level(mut self, level: i32) -> Self {
        self.log_level = level;
        self
    }

    pub fn headless_osr(mut self, enabled: bool) -> Self {
        self.headless_osr = enabled;
        self
    }

    pub fn software_gl(mut self, enabled: bool) -> Self {
        self.software_gl = enabled;
        self
    }

    pub fn disable_gpu_sandbox(mut self, enabled: bool) -> Self {
        self.disable_gpu_sandbox = enabled;
        self
    }

    pub fn ignore_certificate_errors(mut self, enabled: bool) -> Self {
        self.ignore_certificate_errors = enabled;
        self
    }

    pub fn build(self) -> Result<Environment> {
        let c_app = self.app_id.and_then(|s| CString::new(s).ok());
        let c_udf = self.user_data_folder.and_then(|s| CString::new(s).ok());
        let c_ua = self.user_agent.and_then(|s| CString::new(s).ok());
        let c_locale = CString::new(self.locale).unwrap_or_else(|_| CString::new("en-US").unwrap());
        let c_extra = self.extra_switches.and_then(|s| CString::new(s).ok());
        let c_trusted = self.trusted_origins.and_then(|s| CString::new(s).ok());

        let opts = sys::WvEnvOptions {
            app_id: c_app.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            user_data_folder: c_udf.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            user_agent: c_ua.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            locale: c_locale.as_ptr(),
            extra_switches: c_extra.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            trusted_origins: c_trusted.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            remote_debugging_port: self.remote_debugging_port,
            log_level: self.log_level,
            headless_osr: self.headless_osr,
            disable_gpu_sandbox: self.disable_gpu_sandbox,
            software_gl: self.software_gl,
            ignore_certificate_errors: self.ignore_certificate_errors,
        };

        let mut raw: *mut sys::WvEnvironment = ptr::null_mut();
        let rc = unsafe { sys::wv_env_create(&opts, &mut raw) };
        if rc != sys::WV_OK || raw.is_null() {
            return Err(status_err(rc, "failed to create WebVex environment"));
        }
        Ok(Environment {
            raw,
            schemes: Arc::new(Mutex::new(HashMap::new())),
        })
    }
}

type SchemeClosure = Box<dyn Fn(&str, &str) -> Option<SchemeResponse> + Send + Sync>;

struct SchemeBox {
    cb: SchemeClosure,
}

unsafe extern "C" fn scheme_trampoline(
    url: *const c_char,
    method: *const c_char,
    user_data: *mut c_void,
    out_response: *mut sys::WvSchemeResponse,
) -> bool {
    if user_data.is_null() || out_response.is_null() {
        return false;
    }
    let sb = &*(user_data as *const SchemeBox);
    let url_s = cstr_to_string(url);
    let method_s = cstr_to_string(method);
    if let Some(resp) = (sb.cb)(&url_s, &method_s) {
        let owned = Box::new(OwnedSchemeData {
            ctype: CString::new(resp.content_type)
                .unwrap_or_else(|_| CString::new("application/octet-stream").unwrap()),
            headers: resp.extra_headers.and_then(|h| CString::new(h).ok()),
            body: resp.body,
        });
        (*out_response).status_code = resp.status_code;
        (*out_response).content_type = owned.ctype.as_ptr();
        (*out_response).extra_headers = owned.headers.as_ref().map(|h| h.as_ptr()).unwrap_or(ptr::null());
        (*out_response).data = owned.body.as_ptr();
        (*out_response).data_len = owned.body.len();
        (*out_response).free_fn = Some(free_scheme_data);
        (*out_response).free_ctx = Box::into_raw(owned) as *mut c_void;
        return true;
    }
    false
}

struct OwnedSchemeData {
    ctype: CString,
    headers: Option<CString>,
    body: Vec<u8>,
}

unsafe extern "C" fn free_scheme_data(ctx: *mut c_void) {
    if !ctx.is_null() {
        drop(Box::from_raw(ctx as *mut OwnedSchemeData));
    }
}

pub struct Environment {
    raw: *mut sys::WvEnvironment,
    schemes: Arc<Mutex<HashMap<String, Box<SchemeBox>>>>,
}

unsafe impl Send for Environment {}
unsafe impl Sync for Environment {}

impl Environment {
    pub fn builder() -> EnvironmentBuilder {
        EnvironmentBuilder::default()
    }

    pub fn register_scheme<F>(&self, scheme: &str, handler: F) -> Result<()>
    where
        F: Fn(&str, &str) -> Option<SchemeResponse> + Send + Sync + 'static,
    {
        let c_scheme = CString::new(scheme).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid scheme"))?;
        let mut boxed = Box::new(SchemeBox { cb: Box::new(handler) });
        let ptr = (&mut *boxed) as *mut SchemeBox as *mut c_void;
        let rc = unsafe { sys::wv_env_register_scheme(self.raw, c_scheme.as_ptr(), Some(scheme_trampoline), ptr) };
        if rc != sys::WV_OK {
            return Err(status_err(rc, "register_scheme failed"));
        }
        self.schemes.lock().unwrap().insert(scheme.to_lowercase(), boxed);
        Ok(())
    }

    pub fn set_virtual_host_mapping(&self, host: &str, folder: impl AsRef<Path>) -> Result<()> {
        let c_host = CString::new(host).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid host"))?;
        let c_dir = CString::new(folder.as_ref().to_string_lossy().as_bytes())
            .map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid folder path"))?;
        let rc = unsafe { sys::wv_env_set_virtual_host_mapping(self.raw, c_host.as_ptr(), c_dir.as_ptr()) };
        if rc != sys::WV_OK {
            return Err(status_err(rc, "set_virtual_host_mapping failed"));
        }
        Ok(())
    }

    pub fn run(&self) {
        unsafe { sys::wv_env_run(self.raw) };
    }

    pub fn poll(&self) {
        unsafe { sys::wv_env_poll(self.raw) };
    }

    pub fn quit(&self) {
        unsafe { sys::wv_env_quit(self.raw) };
    }

    pub fn raw(&self) -> *mut sys::WvEnvironment {
        self.raw
    }
}

impl Drop for Environment {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { sys::wv_env_destroy(self.raw) };
            self.raw = ptr::null_mut();
        }
    }
}

#[derive(Default)]
struct CallbackState {
    on_ready: Option<Box<dyn Fn() + Send>>,
    on_message: Option<Box<dyn Fn(&str, &str) + Send>>,
    on_binary_message: Option<Box<dyn Fn(&[u8], &str) + Send>>,
    on_title_changed: Option<Box<dyn Fn(&str) + Send>>,
    on_url_changed: Option<Box<dyn Fn(&str) + Send>>,
    on_load_start: Option<Box<dyn Fn(&str) + Send>>,
    on_load_end: Option<Box<dyn Fn(&str, i32) + Send>>,
    on_navigation_starting: Option<Box<dyn Fn(&str, bool) -> bool + Send>>,
    on_web_resource_requested: Option<Box<dyn Fn(&str, &str, &str) -> bool + Send>>,
    on_console: Option<Box<dyn Fn(i32, &str, &str, i32) + Send>>,
    on_close: Option<Box<dyn Fn() + Send>>,
    on_process_failed: Option<Box<dyn Fn(i32, i32, &str) + Send>>,
    on_permission_requested: Option<Box<dyn Fn(&str, u32) -> bool + Send>>,
}

// Destroys CallbackState inside WvClient::OnBeforeClose after CEF finishes teardown.
unsafe extern "C" fn cb_destroy_userdata(ud: *mut c_void) {
    if !ud.is_null() {
        drop(Box::from_raw(ud as *mut CallbackState));
    }
}

unsafe extern "C" fn cb_ready(_wv: *mut sys::WvWebView, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_ready { f(); }
}

unsafe extern "C" fn cb_message(_wv: *mut sys::WvWebView, msg: *const c_char, origin: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_message { f(&cstr_to_string(msg), &cstr_to_string(origin)); }
}

unsafe extern "C" fn cb_binary_message(_wv: *mut sys::WvWebView, data: *const u8, len: usize, origin: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_binary_message {
        let slice = if data.is_null() || len == 0 { &[] } else { std::slice::from_raw_parts(data, len) };
        f(slice, &cstr_to_string(origin));
    }
}

unsafe extern "C" fn cb_title(_wv: *mut sys::WvWebView, title: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_title_changed { f(&cstr_to_string(title)); }
}

unsafe extern "C" fn cb_url(_wv: *mut sys::WvWebView, url: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_url_changed { f(&cstr_to_string(url)); }
}

unsafe extern "C" fn cb_load_start(_wv: *mut sys::WvWebView, url: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_load_start { f(&cstr_to_string(url)); }
}

unsafe extern "C" fn cb_load_end(_wv: *mut sys::WvWebView, url: *const c_char, status: i32, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_load_end { f(&cstr_to_string(url), status); }
}

unsafe extern "C" fn cb_nav(_wv: *mut sys::WvWebView, url: *const c_char, is_redir: bool, ud: *mut c_void) -> bool {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_navigation_starting { f(&cstr_to_string(url), is_redir) } else { true }
}

unsafe extern "C" fn cb_web_resource(_wv: *mut sys::WvWebView, url: *const c_char, method: *const c_char, rtype: *const c_char, ud: *mut c_void) -> bool {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_web_resource_requested {
        f(&cstr_to_string(url), &cstr_to_string(method), &cstr_to_string(rtype))
    } else {
        true
    }
}

unsafe extern "C" fn cb_console(_wv: *mut sys::WvWebView, level: i32, msg: *const c_char, src: *const c_char, line: i32, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_console { f(level, &cstr_to_string(msg), &cstr_to_string(src), line); }
}

unsafe extern "C" fn cb_close(_wv: *mut sys::WvWebView, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_close { f(); }
}

unsafe extern "C" fn cb_process_failed(_wv: *mut sys::WvWebView, kind: i32, exit_code: i32, reason: *const c_char, ud: *mut c_void) {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_process_failed { f(kind, exit_code, &cstr_to_string(reason)); }
}

unsafe extern "C" fn cb_permission(_wv: *mut sys::WvWebView, origin: *const c_char, mask: u32, ud: *mut c_void) -> bool {
    let st = &*(ud as *const CallbackState);
    if let Some(f) = &st.on_permission_requested { f(&cstr_to_string(origin), mask) } else { false }
}

unsafe extern "C" fn completion_trampoline(ok: bool, path: *const c_char, err: *const c_char, ud: *mut c_void) {
    if ud.is_null() { return; }
    let cb: Box<Box<dyn FnOnce(std::result::Result<String, String>) + Send>> = Box::from_raw(ud as *mut _);
    if ok { cb(Ok(cstr_to_string(path))); } else { cb(Err(cstr_to_string(err))); }
}

unsafe extern "C" fn json_cb_trampoline(ok: bool, json: *const c_char, _len: usize, ud: *mut c_void) {
    if ud.is_null() { return; }
    let cb: Box<Box<dyn FnOnce(bool, String) + Send>> = Box::from_raw(ud as *mut _);
    cb(ok, cstr_to_string(json));
}

pub struct WebViewBuilder {
    parent_window: usize,
    title: String,
    initial_url: Option<String>,
    initial_html: Option<String>,
    trusted_origins: Option<String>,
    init_scripts: Vec<String>,
    x: i32,
    y: i32,
    width: i32,
    height: i32,
    min_width: i32,
    min_height: i32,
    max_width: i32,
    max_height: i32,
    background_color: u32,
    resizable: bool,
    frameless: bool,
    transparent: bool,
    visible: bool,
    devtools_on_open: bool,
    headless_osr: bool,
    incognito: bool,
    settings: Settings,
    callbacks: CallbackState,
}

impl Default for WebViewBuilder {
    fn default() -> Self {
        Self {
            parent_window: 0,
            title: "WebVex App".into(),
            initial_url: None,
            initial_html: None,
            trusted_origins: None,
            init_scripts: Vec::new(),
            x: 0,
            y: 0,
            width: 1280,
            height: 800,
            min_width: 0,
            min_height: 0,
            max_width: 0,
            max_height: 0,
            background_color: 0xFF0A0D14,
            resizable: true,
            frameless: false,
            transparent: false,
            visible: true,
            devtools_on_open: false,
            headless_osr: false,
            incognito: false,
            settings: Settings::default(),
            callbacks: CallbackState::default(),
        }
    }
}

impl WebViewBuilder {
    pub fn title(mut self, title: impl Into<String>) -> Self { self.title = title.into(); self }
    pub fn url(mut self, url: impl Into<String>) -> Self { self.initial_url = Some(url.into()); self }
    pub fn html(mut self, html: impl Into<String>) -> Self { self.initial_html = Some(html.into()); self }
    pub fn trusted_origins(mut self, csv: impl Into<String>) -> Self { self.trusted_origins = Some(csv.into()); self }
    pub fn init_script(mut self, script: impl Into<String>) -> Self { self.init_scripts.push(script.into()); self }
    pub fn size(mut self, width: i32, height: i32) -> Self { self.width = width; self.height = height; self }
    pub fn background_color(mut self, argb: u32) -> Self { self.background_color = argb; self }
    pub fn parent_window(mut self, xid: usize) -> Self { self.parent_window = xid; self }
    pub fn headless_osr(mut self, enabled: bool) -> Self { self.headless_osr = enabled; self }
    pub fn settings(mut self, settings: Settings) -> Self { self.settings = settings; self }

    pub fn on_ready<F: Fn() + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_ready = Some(Box::new(f)); self }
    pub fn on_message<F: Fn(&str, &str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_message = Some(Box::new(f)); self }
    pub fn on_binary_message<F: Fn(&[u8], &str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_binary_message = Some(Box::new(f)); self }
    pub fn on_title_changed<F: Fn(&str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_title_changed = Some(Box::new(f)); self }
    pub fn on_url_changed<F: Fn(&str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_url_changed = Some(Box::new(f)); self }
    pub fn on_load_start<F: Fn(&str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_load_start = Some(Box::new(f)); self }
    pub fn on_load_end<F: Fn(&str, i32) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_load_end = Some(Box::new(f)); self }
    pub fn on_navigation_starting<F: Fn(&str, bool) -> bool + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_navigation_starting = Some(Box::new(f)); self }
    pub fn on_web_resource_requested<F: Fn(&str, &str, &str) -> bool + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_web_resource_requested = Some(Box::new(f)); self }
    pub fn on_console<F: Fn(i32, &str, &str, i32) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_console = Some(Box::new(f)); self }
    pub fn on_close<F: Fn() + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_close = Some(Box::new(f)); self }
    pub fn on_process_failed<F: Fn(i32, i32, &str) + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_process_failed = Some(Box::new(f)); self }
    pub fn on_permission_requested<F: Fn(&str, u32) -> bool + Send + 'static>(mut self, f: F) -> Self { self.callbacks.on_permission_requested = Some(Box::new(f)); self }

    pub fn build(self, env: &Environment) -> Result<WebView> {
        let c_title = CString::new(self.title).unwrap_or_else(|_| CString::new("WebVex App").unwrap());
        let c_url = self.initial_url.and_then(|s| CString::new(s).ok());
        let c_html = self.initial_html.and_then(|s| CString::new(s).ok());
        let c_trusted = self.trusted_origins.and_then(|s| CString::new(s).ok());
        let c_init_scripts: Vec<CString> = self
            .init_scripts
            .into_iter()
            .filter_map(|s| CString::new(s).ok())
            .collect();
        let c_init_ptrs: Vec<*const c_char> = c_init_scripts.iter().map(|s| s.as_ptr()).collect();

        let cb_ptr = Box::into_raw(Box::new(self.callbacks));
        let sys_cbs = sys::WvCallbacks {
            user_data: cb_ptr as *mut c_void,
            on_destroy_userdata: Some(cb_destroy_userdata),
            on_ready: Some(cb_ready),
            on_message: Some(cb_message),
            on_binary_message: Some(cb_binary_message),
            on_title_changed: Some(cb_title),
            on_url_changed: Some(cb_url),
            on_load_start: Some(cb_load_start),
            on_load_end: Some(cb_load_end),
            on_navigation_starting: Some(cb_nav),
            on_web_resource_requested: Some(cb_web_resource),
            on_console: Some(cb_console),
            on_close: Some(cb_close),
            on_process_failed: Some(cb_process_failed),
            on_download: None,
            on_download_progress: None,
            on_permission_requested: Some(cb_permission),
            on_frame_paint: None,
            on_new_window: None,
        };

        let opts = sys::WvWebViewOptions {
            parent_window: self.parent_window,
            title: c_title.as_ptr(),
            initial_url: c_url.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            initial_html: c_html.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            trusted_origins: c_trusted.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            init_scripts: if c_init_ptrs.is_empty() { ptr::null() } else { c_init_ptrs.as_ptr() },
            init_script_count: c_init_ptrs.len(),
            x: self.x,
            y: self.y,
            width: self.width,
            height: self.height,
            min_width: self.min_width,
            min_height: self.min_height,
            max_width: self.max_width,
            max_height: self.max_height,
            background_color: self.background_color,
            resizable: self.resizable,
            frameless: self.frameless,
            transparent: self.transparent,
            visible: self.visible,
            devtools_on_open: self.devtools_on_open,
            headless_osr: self.headless_osr,
            incognito: self.incognito,
            settings: self.settings.to_sys(),
        };

        let mut raw: *mut sys::WvWebView = ptr::null_mut();
        let rc = unsafe { sys::wv_webview_create(env.raw, &opts, &sys_cbs, &mut raw) };
        if rc != sys::WV_OK || raw.is_null() {
            unsafe { drop(Box::from_raw(cb_ptr)) };
            return Err(status_err(rc, "failed to create WebVex webview"));
        }
        // Ownership of cb_ptr transfers to WvClient and is freed in OnBeforeClose.
        Ok(WebView { raw })
    }
}

pub struct WebView {
    raw: *mut sys::WvWebView,
}

unsafe impl Send for WebView {}
unsafe impl Sync for WebView {}

impl WebView {
    pub fn builder() -> WebViewBuilder {
        WebViewBuilder::default()
    }

    pub fn navigate(&self, url: &str) -> Result<()> {
        let c = CString::new(url).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid url"))?;
        let rc = unsafe { sys::wv_webview_navigate(self.raw, c.as_ptr()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "navigate failed")) }
    }

    pub fn set_html(&self, html: &str) -> Result<()> {
        let c = CString::new(html).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid html"))?;
        let rc = unsafe { sys::wv_webview_set_html(self.raw, c.as_ptr(), ptr::null()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "set_html failed")) }
    }

    pub fn reload(&self, ignore_cache: bool) -> Result<()> {
        let rc = unsafe { sys::wv_webview_reload(self.raw, ignore_cache) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "reload failed")) }
    }

    pub fn eval_js(&self, script: &str) -> Result<()> {
        let c = CString::new(script).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid script"))?;
        let rc = unsafe { sys::wv_webview_eval_js(self.raw, c.as_ptr()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "eval_js failed")) }
    }

    pub fn eval_js_async<F>(&self, script: &str, cb: F) -> Result<()>
    where
        F: FnOnce(bool, String) + Send + 'static,
    {
        let c = CString::new(script).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid script"))?;
        let boxed: Box<Box<dyn FnOnce(bool, String) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe { sys::wv_webview_eval_js_async(self.raw, c.as_ptr(), Some(json_cb_trampoline), ud) };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(bool, String) + Send>)) };
            return Err(status_err(rc, "eval_js_async failed"));
        }
        Ok(())
    }

    pub fn add_init_script(&self, script: &str) -> Result<()> {
        let c = CString::new(script).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid script"))?;
        let rc = unsafe { sys::wv_webview_add_init_script(self.raw, c.as_ptr()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "add_init_script failed")) }
    }

    pub fn post_message(&self, json: &str) -> Result<()> {
        let c = CString::new(json).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid json"))?;
        let rc = unsafe { sys::wv_webview_post_message(self.raw, c.as_ptr()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "post_message failed")) }
    }

    pub fn post_binary(&self, data: &[u8]) -> Result<()> {
        let rc = unsafe { sys::wv_webview_post_binary(self.raw, data.as_ptr(), data.len()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "post_binary failed")) }
    }

    pub fn set_title(&self, title: &str) -> Result<()> {
        let c = CString::new(title).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid title"))?;
        let rc = unsafe { sys::wv_webview_set_title(self.raw, c.as_ptr()) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "set_title failed")) }
    }

    pub fn set_zoom(&self, factor: f64) -> Result<()> {
        let rc = unsafe { sys::wv_webview_set_zoom(self.raw, factor) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "set_zoom failed")) }
    }

    pub fn get_zoom(&self) -> f64 {
        unsafe { sys::wv_webview_get_zoom(self.raw) }
    }

    pub fn set_window_state(&self, action: i32) -> Result<()> {
        let rc = unsafe { sys::wv_webview_set_window_state(self.raw, action) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "set_window_state failed")) }
    }

    pub fn open_devtools(&self) -> Result<()> {
        let rc = unsafe { sys::wv_webview_open_devtools(self.raw) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "open_devtools failed")) }
    }

    pub fn cdp_call<F>(&self, method: &str, params_json: &str, cb: F) -> Result<()>
    where
        F: FnOnce(bool, String) + Send + 'static,
    {
        let c_m = CString::new(method).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid method"))?;
        let c_p = CString::new(params_json).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid params"))?;
        let boxed: Box<Box<dyn FnOnce(bool, String) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe { sys::wv_webview_cdp_call(self.raw, c_m.as_ptr(), c_p.as_ptr(), Some(json_cb_trampoline), ud) };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(bool, String) + Send>)) };
            return Err(status_err(rc, "cdp_call failed"));
        }
        Ok(())
    }

    pub fn get_cookies<F>(&self, url: Option<&str>, cb: F) -> Result<()>
    where
        F: FnOnce(bool, String) + Send + 'static,
    {
        let c_url = url.and_then(|u| CString::new(u).ok());
        let ptr = c_url.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null());
        let boxed: Box<Box<dyn FnOnce(bool, String) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe { sys::wv_webview_get_cookies(self.raw, ptr, Some(json_cb_trampoline), ud) };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(bool, String) + Send>)) };
            return Err(status_err(rc, "get_cookies failed"));
        }
        Ok(())
    }

    pub fn set_cookie<F>(&self, url: &str, cookie: &Cookie, cb: F) -> Result<()>
    where
        F: FnOnce(std::result::Result<String, String>) + Send + 'static,
    {
        let c_url = CString::new(url).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid url"))?;
        let c_name = CString::new(cookie.name.as_str()).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid cookie name"))?;
        let c_val = CString::new(cookie.value.as_str()).map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid cookie value"))?;
        let c_domain = cookie.domain.as_deref().and_then(|s| CString::new(s).ok());
        let c_path = cookie.path.as_deref().and_then(|s| CString::new(s).ok());

        let sc = sys::WvCookie {
            name: c_name.as_ptr(),
            value: c_val.as_ptr(),
            domain: c_domain.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            path: c_path.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
            secure: cookie.secure,
            http_only: cookie.http_only,
            has_expires: cookie.has_expires,
            expires_unix_sec: cookie.expires_unix_sec,
        };
        let boxed: Box<Box<dyn FnOnce(std::result::Result<String, String>) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe { sys::wv_webview_set_cookie(self.raw, c_url.as_ptr(), &sc, Some(completion_trampoline), ud) };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(std::result::Result<String, String>) + Send>)) };
            return Err(status_err(rc, "set_cookie failed"));
        }
        Ok(())
    }

    pub fn delete_cookies<F>(&self, url: Option<&str>, name: Option<&str>, cb: F) -> Result<()>
    where
        F: FnOnce(std::result::Result<String, String>) + Send + 'static,
    {
        let c_url = url.and_then(|u| CString::new(u).ok());
        let c_name = name.and_then(|n| CString::new(n).ok());
        let boxed: Box<Box<dyn FnOnce(std::result::Result<String, String>) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe {
            sys::wv_webview_delete_cookies(
                self.raw,
                c_url.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
                c_name.as_ref().map(|s| s.as_ptr()).unwrap_or(ptr::null()),
                Some(completion_trampoline),
                ud,
            )
        };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(std::result::Result<String, String>) + Send>)) };
            return Err(status_err(rc, "delete_cookies failed"));
        }
        Ok(())
    }

    pub fn send_input(&self, event: &sys::WvInputEvent) -> Result<()> {
        let rc = unsafe { sys::wv_webview_send_input(self.raw, event) };
        if rc == sys::WV_OK { Ok(()) } else { Err(status_err(rc, "send_input failed")) }
    }

    pub fn capture_png<F>(&self, path: impl AsRef<Path>, cb: F) -> Result<()>
    where
        F: FnOnce(std::result::Result<String, String>) + Send + 'static,
    {
        let c_path = CString::new(path.as_ref().to_string_lossy().as_bytes())
            .map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid path"))?;
        let boxed: Box<Box<dyn FnOnce(std::result::Result<String, String>) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe { sys::wv_webview_capture_png(self.raw, c_path.as_ptr(), Some(completion_trampoline), ud) };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(std::result::Result<String, String>) + Send>)) };
            return Err(status_err(rc, "capture_png failed"));
        }
        Ok(())
    }

    pub fn print_pdf<F>(&self, path: impl AsRef<Path>, landscape: bool, print_background: bool, cb: F) -> Result<()>
    where
        F: FnOnce(std::result::Result<String, String>) + Send + 'static,
    {
        let c_path = CString::new(path.as_ref().to_string_lossy().as_bytes())
            .map_err(|_| status_err(sys::WV_ERR_INVALID_ARG, "invalid path"))?;
        let boxed: Box<Box<dyn FnOnce(std::result::Result<String, String>) + Send>> = Box::new(Box::new(cb));
        let ud = Box::into_raw(boxed) as *mut c_void;
        let rc = unsafe {
            sys::wv_webview_print_pdf(self.raw, c_path.as_ptr(), landscape, print_background, Some(completion_trampoline), ud)
        };
        if rc != sys::WV_OK {
            unsafe { drop(Box::from_raw(ud as *mut Box<dyn FnOnce(std::result::Result<String, String>) + Send>)) };
            return Err(status_err(rc, "print_pdf failed"));
        }
        Ok(())
    }

    pub fn url(&self) -> String {
        let mut buf = vec![0u8; 4096];
        let rc = unsafe { sys::wv_webview_get_url(self.raw, buf.as_mut_ptr() as *mut c_char, buf.len()) };
        if rc == sys::WV_OK {
            unsafe { CStr::from_ptr(buf.as_ptr() as *const c_char).to_string_lossy().into_owned() }
        } else {
            String::new()
        }
    }

    pub fn is_ready(&self) -> bool {
        unsafe { sys::wv_webview_is_ready(self.raw) }
    }

    pub fn raw(&self) -> *mut sys::WvWebView {
        self.raw
    }
}

impl Drop for WebView {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { sys::wv_webview_destroy(self.raw) };
            self.raw = ptr::null_mut();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn abi_version_is_v2() {
        assert_eq!(WEBVEX_ABI_VERSION, 2);
        assert_eq!(unsafe { sys::wv_get_abi_version() }, 2);
    }

    #[test]
    fn env_defaults_enable_sandbox() {
        let d = unsafe { sys::wv_env_options_default() };
        assert!(!d.disable_gpu_sandbox, "Chromium sandbox must be ON by default");
        assert!(!d.headless_osr);
    }

    #[test]
    fn scheme_response_helpers() {
        let ok = SchemeResponse::ok("text/html", b"<h1>Hi</h1>".to_vec());
        assert_eq!(ok.status_code, 200);
        let nf = SchemeResponse::not_found("missing");
        assert_eq!(nf.status_code, 404);
    }
}
