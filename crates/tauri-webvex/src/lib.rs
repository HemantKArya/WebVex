use webvex::{portal, Environment, Result, SchemeResponse, WebView, WebViewBuilder};
use serde::Deserialize;
use serde_json::{json, Value};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

/// Modular Tauri v2-style plugin trait
pub trait Plugin: Send + Sync {
    fn name(&self) -> &'static str;
    fn register(&self, builder: Builder) -> Builder;
}

pub type CommandHandler =
    Arc<dyn Fn(&str, Value, &AppHandle) -> std::result::Result<Value, String> + Send + Sync>;
pub type EventHandler = Arc<dyn Fn(Value) + Send + Sync>;

/// Official Tauri v2 `tauri.conf.json` schema subset
#[derive(Debug, Clone, Deserialize, Default)]
#[serde(rename_all = "camelCase")]
pub struct TauriConfig {
    #[serde(default)]
    pub product_name: Option<String>,
    #[serde(default)]
    pub version: Option<String>,
    #[serde(default)]
    pub identifier: Option<String>,
    #[serde(default)]
    pub build: Option<BuildConfig>,
    #[serde(default)]
    pub app: Option<AppConfig>,
}

#[derive(Debug, Clone, Deserialize, Default)]
#[serde(rename_all = "camelCase")]
pub struct BuildConfig {
    #[serde(default)]
    pub frontend_dist: Option<String>,
}

#[derive(Debug, Clone, Deserialize, Default)]
#[serde(rename_all = "camelCase")]
pub struct AppConfig {
    #[serde(default)]
    pub windows: Vec<WindowConfig>,
}

#[derive(Debug, Clone, Deserialize, Default)]
#[serde(rename_all = "camelCase")]
pub struct WindowConfig {
    #[serde(default)]
    pub label: Option<String>,
    #[serde(default)]
    pub title: Option<String>,
    #[serde(default)]
    pub width: Option<i32>,
    #[serde(default)]
    pub height: Option<i32>,
    #[serde(default)]
    pub resizable: Option<bool>,
}

impl TauriConfig {
    pub fn from_file(path: impl AsRef<Path>) -> Option<Self> {
        let content = std::fs::read_to_string(path).ok()?;
        serde_json::from_str(&content).ok()
    }

    pub fn from_json_str(json: &str) -> std::result::Result<Self, serde_json::Error> {
        serde_json::from_str(json)
    }

    pub fn primary_window(&self) -> Option<&WindowConfig> {
        self.app.as_ref().and_then(|a| a.windows.first())
    }
}

pub fn is_origin_allowed(origin: &str, allowed_prefixes: &[String]) -> bool {
    let lower = origin.to_ascii_lowercase();
    if lower.is_empty() {
        return false;
    }
    for prefix in allowed_prefixes {
        let p = prefix.to_ascii_lowercase();
        if p == "*" {
            return true;
        }
        if lower.starts_with(&p) {
            return true;
        }
    }
    false
}

#[derive(Clone)]
pub struct AppHandle {
    inner: Arc<Mutex<AppInner>>,
}

struct AppInner {
    env: Option<Arc<Environment>>,
    windows: HashMap<String, Arc<WebView>>,
    listeners: HashMap<String, Vec<EventHandler>>,
    raw_message_hook: Option<Arc<dyn Fn(&str, &str) + Send + Sync>>,
}

impl AppHandle {
    fn new() -> Self {
        Self {
            inner: Arc::new(Mutex::new(AppInner {
                env: None,
                windows: HashMap::new(),
                listeners: HashMap::new(),
                raw_message_hook: None,
            })),
        }
    }

    fn set_env(&self, env: Arc<Environment>) {
        self.inner.lock().unwrap().env = Some(env);
    }

    pub fn set_webview(&self, wv: Arc<WebView>) {
        self.inner.lock().unwrap().windows.insert("main".into(), wv);
    }

    pub fn register_window(&self, label: impl Into<String>, wv: Arc<WebView>) {
        self.inner.lock().unwrap().windows.insert(label.into(), wv);
    }

    pub fn get_webview_window(&self, label: &str) -> Option<Arc<WebView>> {
        self.inner.lock().unwrap().windows.get(label).cloned()
    }

    pub fn webview(&self) -> Option<Arc<WebView>> {
        self.get_webview_window("main")
    }

    pub fn window_labels(&self) -> Vec<String> {
        self.inner.lock().unwrap().windows.keys().cloned().collect()
    }

    pub fn emit(&self, event: &str, payload: Value) -> Result<()> {
        let msg = json!({
            "__wv_type": "event",
            "event": event,
            "payload": payload,
        })
        .to_string();
        let windows: Vec<Arc<WebView>> = self.inner.lock().unwrap().windows.values().cloned().collect();
        for wv in windows {
            let _ = wv.post_message(&msg);
        }
        Ok(())
    }

    pub fn emit_to(&self, label: &str, event: &str, payload: Value) -> Result<()> {
        let msg = json!({
            "__wv_type": "event",
            "event": event,
            "payload": payload,
        })
        .to_string();
        if let Some(wv) = self.get_webview_window(label) {
            wv.post_message(&msg)?;
        }
        Ok(())
    }

    pub fn listen<F>(&self, event: &str, f: F)
    where
        F: Fn(Value) + Send + Sync + 'static,
    {
        self.inner
            .lock()
            .unwrap()
            .listeners
            .entry(event.to_string())
            .or_default()
            .push(Arc::new(f));
    }

    pub fn eval(&self, js: &str) -> Result<()> {
        if let Some(wv) = self.webview() {
            wv.eval_js(js)?;
        }
        Ok(())
    }

    /// Closes all windows and exits the Chromium message loop so CefShutdown() runs.
    pub fn quit(&self) {
        let env = self.inner.lock().unwrap().env.clone();
        if let Some(e) = env {
            e.quit();
        }
    }

    fn dispatch_event(&self, event: &str, payload: Value) {
        let handlers = {
            let inner = self.inner.lock().unwrap();
            inner.listeners.get(event).cloned().unwrap_or_default()
        };
        for h in handlers {
            h(payload.clone());
        }
    }

    fn notify_raw_message(&self, msg: &str, origin: &str) {
        let hook = self.inner.lock().unwrap().raw_message_hook.clone();
        if let Some(h) = hook {
            h(msg, origin);
        }
    }

    pub fn on_raw_message<F>(&self, f: F)
    where
        F: Fn(&str, &str) + Send + Sync + 'static,
    {
        self.inner.lock().unwrap().raw_message_hook = Some(Arc::new(f));
    }
}

pub struct Builder {
    app_id: Option<String>,
    title: String,
    width: i32,
    height: i32,
    headless_osr: bool,
    software_gl: bool,
    disable_gpu_sandbox: bool,
    remote_debugging_port: i32,
    user_data_folder: Option<String>,
    ui_dir: Option<PathBuf>,
    allowed_origins: Vec<String>,
    denied_commands: HashSet<String>,
    embedded_assets: HashMap<String, (&'static str, &'static [u8])>,
    commands: HashMap<String, CommandHandler>,
    fallback_handler: Option<CommandHandler>,
    init_scripts: Vec<String>,
    setup_hook: Option<Box<dyn FnOnce(&AppHandle) + Send>>,
    on_load_end_hook: Option<Arc<dyn Fn(&AppHandle, &str, i32) + Send + Sync>>,
}

impl Default for Builder {
    fn default() -> Self {
        Self {
            app_id: None,
            title: "Tauri + WebVex App".into(),
            width: 1280,
            height: 800,
            headless_osr: false,
            software_gl: false,
            disable_gpu_sandbox: false,
            remote_debugging_port: 0,
            user_data_folder: None,
            ui_dir: None,
            allowed_origins: vec![
                "tauri://localhost".into(),
                "webvex://localhost".into(),
                "app://localhost".into(),
            ],
            denied_commands: HashSet::new(),
            embedded_assets: HashMap::new(),
            commands: HashMap::new(),
            fallback_handler: None,
            init_scripts: Vec::new(),
            setup_hook: None,
            on_load_end_hook: None,
        }
    }
}

impl Builder {
    pub fn plugin<P: Plugin>(self, plugin: P) -> Self {
        plugin.register(self)
    }

    pub fn with_desktop_plugins(self) -> Self {
        self.command("plugin:app|theme", |_args, _app| {
            Ok(json!({ "theme": portal::detect_color_scheme() }))
        })
        .command("plugin:dialog|open", |args, _app| {
            let opts = portal::FileDialogOptions {
                title: args.get("title").and_then(|v| v.as_str()).map(String::from),
                multiple: args.get("multiple").and_then(|v| v.as_bool()).unwrap_or(false),
                directory: args.get("directory").and_then(|v| v.as_bool()).unwrap_or(false),
                ..Default::default()
            };
            let res = portal::open_file_dialog(&opts)
                .map(|v| v.into_iter().map(|p| p.display().to_string()).collect::<Vec<_>>());
            Ok(json!(res))
        })
        .command("plugin:dialog|save", |args, _app| {
            let opts = portal::FileDialogOptions {
                title: args.get("title").and_then(|v| v.as_str()).map(String::from),
                default_path: args.get("defaultPath").and_then(|v| v.as_str()).map(PathBuf::from),
                ..Default::default()
            };
            let res = portal::save_file_dialog(&opts).map(|p| p.display().to_string());
            Ok(json!(res))
        })
    }

    pub fn with_config(mut self, cfg: &TauriConfig) -> Self {
        if let Some(id) = &cfg.identifier {
            self.app_id = Some(id.clone());
        }
        if let Some(win) = cfg.primary_window() {
            if let Some(t) = &win.title {
                self.title = t.clone();
            }
            if let Some(w) = win.width {
                self.width = w;
            }
            if let Some(h) = win.height {
                self.height = h;
            }
        }
        self
    }

    pub fn app_id(mut self, id: impl Into<String>) -> Self {
        self.app_id = Some(id.into());
        self
    }

    pub fn title(mut self, title: impl Into<String>) -> Self {
        self.title = title.into();
        self
    }

    pub fn size(mut self, width: i32, height: i32) -> Self {
        self.width = width;
        self.height = height;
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

    pub fn remote_debugging_port(mut self, port: i32) -> Self {
        self.remote_debugging_port = port;
        self
    }

    pub fn user_data_folder(mut self, path: impl Into<String>) -> Self {
        self.user_data_folder = Some(path.into());
        self
    }

    pub fn allowed_origins(mut self, origins: Vec<String>) -> Self {
        self.allowed_origins = origins;
        self
    }

    pub fn deny_command(mut self, cmd: impl Into<String>) -> Self {
        self.denied_commands.insert(cmd.into());
        self
    }

    pub fn ui_dir(mut self, path: impl AsRef<Path>) -> Self {
        self.ui_dir = Some(path.as_ref().to_path_buf());
        self
    }

    pub fn embed_asset(mut self, path: &str, content_type: &'static str, bytes: &'static [u8]) -> Self {
        let key = if path.starts_with('/') {
            path.to_string()
        } else {
            format!("/{path}")
        };
        self.embedded_assets.insert(key, (content_type, bytes));
        self
    }

    pub fn command<F>(mut self, name: impl Into<String>, handler: F) -> Self
    where
        F: Fn(Value, &AppHandle) -> std::result::Result<Value, String> + Send + Sync + 'static,
    {
        let name = name.into();
        self.commands
            .insert(name, Arc::new(move |_cmd, args, app| handler(args, app)));
        self
    }

    pub fn invoke_handler<F>(mut self, handler: F) -> Self
    where
        F: Fn(&str, Value, &AppHandle) -> std::result::Result<Value, String> + Send + Sync + 'static,
    {
        self.fallback_handler = Some(Arc::new(handler));
        self
    }

    pub fn init_script(mut self, script: impl Into<String>) -> Self {
        self.init_scripts.push(script.into());
        self
    }

    pub fn setup<F>(mut self, f: F) -> Self
    where
        F: FnOnce(&AppHandle) + Send + 'static,
    {
        self.setup_hook = Some(Box::new(f));
        self
    }

    pub fn on_page_load<F>(mut self, f: F) -> Self
    where
        F: Fn(&AppHandle, &str, i32) + Send + Sync + 'static,
    {
        self.on_load_end_hook = Some(Arc::new(f));
        self
    }

    pub fn run(self) -> Result<()> {
        let trusted_csv = self.allowed_origins.join(",");
        let mut eb = Environment::builder()
            .headless_osr(self.headless_osr)
            .software_gl(self.software_gl)
            .disable_gpu_sandbox(self.disable_gpu_sandbox)
            .remote_debugging_port(self.remote_debugging_port)
            .trusted_origins(&trusted_csv);

        if let Some(id) = self.app_id {
            eb = eb.app_id(id);
        }
        if let Some(udf) = self.user_data_folder {
            eb = eb.user_data_folder(udf);
        }

        let env = Arc::new(eb.build()?);

        if !self.embedded_assets.is_empty() {
            let assets = Arc::new(self.embedded_assets);
            env.register_scheme("tauri", move |url, _method| {
                let path = url
                    .split("://localhost")
                    .nth(1)
                    .unwrap_or("/")
                    .split('?')
                    .next()
                    .unwrap_or("/");
                let lookup = if path.is_empty() || path == "/" {
                    "/index.html"
                } else {
                    path
                };
                assets
                    .get(lookup)
                    .map(|(ctype, bytes)| SchemeResponse::ok(*ctype, bytes.to_vec()))
            })?;
        }

        if let Some(dir) = &self.ui_dir {
            env.set_virtual_host_mapping("localhost", dir)?;
        }

        let handle = AppHandle::new();
        handle.set_env(env.clone());

        let commands = Arc::new(self.commands);
        let fallback = self.fallback_handler;
        let allowed_origins = Arc::new(self.allowed_origins);
        let denied = Arc::new(self.denied_commands);

        let msg_handle = handle.clone();
        let load_handle = handle.clone();
        let on_load_end_hook = self.on_load_end_hook;

        let mut wvb = WebViewBuilder::default()
            .title(&self.title)
            .size(self.width, self.height)
            .headless_osr(self.headless_osr)
            .trusted_origins(&trusted_csv)
            .url("tauri://localhost/");
        for s in &self.init_scripts {
            wvb = wvb.init_script(s.clone());
        }
        let wv = wvb
            .on_message(move |raw, origin| {
                // Enforce the trusted-origin allowlist on incoming IPC messages.
                if !is_origin_allowed(origin, &allowed_origins) {
                    return;
                }

                msg_handle.notify_raw_message(raw, origin);

                let Ok(val) = serde_json::from_str::<Value>(raw) else {
                    return;
                };
                let msg_type = val.get("__wv_type").and_then(|v| v.as_str()).unwrap_or("");
                if msg_type == "invoke" {
                    let id = val.get("id").cloned().unwrap_or(Value::Null);
                    let cmd = val.get("cmd").and_then(|v| v.as_str()).unwrap_or("");
                    let args = val.get("args").cloned().unwrap_or(json!({}));

                    let res = if denied.contains(cmd) {
                        Err(format!("Command denied by capability ACL: {cmd}"))
                    } else if let Some(handler) = commands.get(cmd) {
                        handler(cmd, args, &msg_handle)
                    } else if let Some(fb) = &fallback {
                        fb(cmd, args, &msg_handle)
                    } else {
                        Err(format!("Unknown Tauri command: {cmd}"))
                    };

                    let reply = match res {
                        Ok(result) => json!({ "__wv_type": "invoke_result", "id": id, "ok": true, "result": result }),
                        Err(error) => json!({ "__wv_type": "invoke_result", "id": id, "ok": false, "error": error }),
                    };
                    if let Some(wv) = msg_handle.webview() {
                        let _ = wv.post_message(&reply.to_string());
                    }
                } else if msg_type == "emit" {
                    if let Some(event) = val.get("event").and_then(|v| v.as_str()) {
                        let payload = val.get("payload").cloned().unwrap_or(Value::Null);
                        msg_handle.dispatch_event(event, payload);
                    }
                }
            })
            .on_load_end(move |url, status| {
                if let Some(hook) = &on_load_end_hook {
                    hook(&load_handle, url, status);
                }
            })
            .build(&env)?;

        let wv_arc = Arc::new(wv);
        handle.register_window("main", wv_arc.clone());

        if let Some(setup) = self.setup_hook {
            setup(&handle);
        }

        env.run();
        drop(wv_arc);
        drop(handle);
        drop(env);
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_tauri_v2_config_schema() {
        let json = r#"{
            "productName": "WebVex Studio",
            "version": "0.2.0",
            "identifier": "dev.webvex.studio",
            "build": { "frontendDist": "./ui" },
            "app": {
                "windows": [{ "label": "main", "title": "Studio", "width": 1280, "height": 800, "resizable": true }]
            }
        }"#;
        let cfg = TauriConfig::from_json_str(json).expect("valid tauri.conf.json");
        assert_eq!(cfg.identifier.as_deref(), Some("dev.webvex.studio"));
        let w = cfg.primary_window().expect("primary window");
        assert_eq!(w.width, Some(1280));
        assert_eq!(w.title.as_deref(), Some("Studio"));
    }

    #[test]
    fn enforces_origin_allowlist() {
        let allowed = vec!["tauri://localhost".to_string(), "webvex://localhost".to_string()];
        assert!(is_origin_allowed("tauri://localhost/", &allowed));
        assert!(is_origin_allowed("TAURI://LOCALHOST/app.js", &allowed));
        assert!(!is_origin_allowed("https://evil.example.com", &allowed));
        assert!(!is_origin_allowed("", &allowed));
    }

    #[test]
    fn multi_window_handle_registry() {
        let h = AppHandle::new();
        assert!(h.window_labels().is_empty());
        assert!(h.get_webview_window("main").is_none());
    }
}
