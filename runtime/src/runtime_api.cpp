#include "webvex.h"
#include "wv_app.h"
#include "wv_cdp.h"
#include "wv_client.h"
#include "wv_scheme.h"

#include "include/base/cef_callback.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_cookie.h"
#include "include/cef_parser.h"
#include "include/cef_version.h"
#include "include/wrapper/cef_closure_task.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>

#define WV_EXPORT __attribute__((visibility("default")))

extern "C" WV_EXPORT const WvRuntimeVTable* webvex_runtime_get_vtable(void);

namespace {

std::atomic<bool> g_cef_initialized{false};
std::string g_runtime_dir;
std::string g_chromium_version =
    std::to_string(CHROME_VERSION_MAJOR) + "." +
    std::to_string(CHROME_VERSION_MINOR) + "." +
    std::to_string(CHROME_VERSION_BUILD) + "." +
    std::to_string(CHROME_VERSION_PATCH);
std::string g_cef_version = CEF_VERSION;
WvRuntimeInfo g_runtime_info{};
std::once_flag g_info_once;

// Cached X11 Display connection avoids reopening on each window operation.
std::mutex g_x11_mu;
Display* g_x11_display = nullptr;

Display* get_x11_display() {
    if (!g_x11_display) {
        const char* dpy_env = std::getenv("DISPLAY");
        if (dpy_env && dpy_env[0] != '\0') {
            g_x11_display = XOpenDisplay(nullptr);
        }
    }
    return g_x11_display;
}

void close_x11_display() {
    std::lock_guard<std::mutex> lock(g_x11_mu);
    if (g_x11_display) {
        XCloseDisplay(g_x11_display);
        g_x11_display = nullptr;
    }
}

void init_runtime_info() {
    std::call_once(g_info_once, []() {
        Dl_info info{};
        if (dladdr(reinterpret_cast<const void*>(&webvex_runtime_get_vtable), &info) && info.dli_fname) {
            std::filesystem::path so_path(info.dli_fname);
            std::error_code ec;
            auto canon = std::filesystem::weakly_canonical(so_path.parent_path(), ec);
            g_runtime_dir = ec ? so_path.parent_path().string() : canon.string();
        }
        g_runtime_info.abi_version = WEBVEX_ABI_VERSION;
        g_runtime_info.webvex_version = WEBVEX_VERSION_STRING;
        g_runtime_info.chromium_version = g_chromium_version.c_str();
        g_runtime_info.cef_version = g_cef_version.c_str();
        g_runtime_info.runtime_path = g_runtime_dir.c_str();
    });
}

std::string sanitize_profile_name(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') out += static_cast<char>(c);
        else out += '_';
    }
    if (out.empty()) out = "app";
    return out;
}

std::string detect_exe_name() {
    char buf[4096] = {0};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        std::filesystem::path p(std::string(buf, static_cast<size_t>(n)));
        return sanitize_profile_name(p.filename().string());
    }
    return "app_" + std::to_string(getpid());
}

// Per-app profile directory avoids Chromium SingletonLock collisions across concurrent apps.
std::string default_user_data_dir(const char* app_id) {
    std::string name = (app_id && app_id[0] != '\0') ? sanitize_profile_name(app_id) : detect_exe_name();
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] != '\0') {
        return std::string(xdg) + "/webvex/profiles/" + name;
    }
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0') {
        return std::string(home) + "/.local/share/webvex/profiles/" + name;
    }
    return "/tmp/webvex-profile-" + name;
}

cef_state_t to_cef_state(bool v) {
    return v ? STATE_ENABLED : STATE_DISABLED;
}

template <typename Fn>
void run_on_ui(Fn&& fn) {
    if (CefCurrentlyOn(TID_UI)) {
        fn();
    } else {
        CefPostTask(TID_UI, base::BindOnce([](std::decay_t<Fn> f) { f(); }, std::forward<Fn>(fn)));
    }
}

std::string json_escape_str(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

void send_ewmh_state(Display* dpy, Window win, const char* atom_name, int action /* 0=remove, 1=add */) {
    Atom wm_state = XInternAtom(dpy, "_NET_WM_STATE", False);
    Atom prop = XInternAtom(dpy, atom_name, False);
    XEvent xev{};
    xev.type = ClientMessage;
    xev.xclient.window = win;
    xev.xclient.message_type = wm_state;
    xev.xclient.format = 32;
    xev.xclient.data.l[0] = action;
    xev.xclient.data.l[1] = static_cast<long>(prop);
    xev.xclient.data.l[2] = 0;
    xev.xclient.data.l[3] = 1;
    XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &xev);
    XFlush(dpy);
}

uint32_t map_modifiers(uint32_t m) {
    uint32_t out = 0;
    if (m & 1) out |= EVENTFLAG_SHIFT_DOWN;
    if (m & 2) out |= EVENTFLAG_CONTROL_DOWN;
    if (m & 4) out |= EVENTFLAG_ALT_DOWN;
    if (m & 8) out |= EVENTFLAG_COMMAND_DOWN;
    return out;
}

}  // namespace

struct WvEnvironment {
    CefRefPtr<wv::WvApp> app;
    std::shared_ptr<wv::SchemeRegistry> registry;
    wv::EnvConfig cfg;
    std::atomic<int> active_webviews{0};
    std::atomic<bool> quit_requested{false};
    std::atomic<bool> in_run_loop{false};
    bool initialized = false;
};

struct WvWebView {
    WvEnvironment* env = nullptr;
    CefRefPtr<wv::WvClient> client;
    bool headless_osr = false;
};

namespace {

class PdfCallbackAdapter : public CefPdfPrintCallback {
public:
    PdfCallbackAdapter(WvCompletionFn cb, void* user_data) : cb_(cb), user_data_(user_data) {}
    void OnPdfPrintFinished(const CefString& path, bool ok) override {
        if (cb_) {
            std::string p = path.ToString();
            cb_(ok, p.c_str(), ok ? nullptr : "PDF export failed", user_data_);
        }
    }
private:
    WvCompletionFn cb_;
    void* user_data_;
    IMPLEMENT_REFCOUNTING(PdfCallbackAdapter);
};

class SetCookieCallbackAdapter : public CefSetCookieCallback {
public:
    SetCookieCallbackAdapter(std::string url, WvCompletionFn cb, void* ud)
        : url_(std::move(url)), cb_(cb), ud_(ud) {}
    void OnComplete(bool success) override {
        if (cb_) cb_(success, url_.c_str(), success ? nullptr : "Failed to set cookie", ud_);
    }
private:
    std::string url_;
    WvCompletionFn cb_;
    void* ud_;
    IMPLEMENT_REFCOUNTING(SetCookieCallbackAdapter);
};

class DeleteCookiesCallbackAdapter : public CefDeleteCookiesCallback {
public:
    DeleteCookiesCallbackAdapter(std::string url, WvCompletionFn cb, void* ud)
        : url_(std::move(url)), cb_(cb), ud_(ud) {}
    void OnComplete(int num_deleted) override {
        (void)num_deleted;
        if (cb_) cb_(true, url_.c_str(), nullptr, ud_);
    }
private:
    std::string url_;
    WvCompletionFn cb_;
    void* ud_;
    IMPLEMENT_REFCOUNTING(DeleteCookiesCallbackAdapter);
};

class JsonCookieVisitor : public CefCookieVisitor {
public:
    JsonCookieVisitor(WvCookieCallbackFn cb, void* ud) : cb_(cb), ud_(ud) {}
    ~JsonCookieVisitor() override {
        if (!emitted_ && cb_) {
            std::string empty = "[]";
            cb_(true, empty.c_str(), empty.size(), ud_);
        }
    }
    bool Visit(const CefCookie& c, int count, int total, bool& deleteCookie) override {
        (void)deleteCookie;
        if (count > 0) json_ += ",";
        std::string name = CefString(&c.name).ToString();
        std::string val = CefString(&c.value).ToString();
        std::string domain = CefString(&c.domain).ToString();
        std::string path = CefString(&c.path).ToString();
        json_ += "{\"name\":\"" + json_escape_str(name) +
                 "\",\"value\":\"" + json_escape_str(val) +
                 "\",\"domain\":\"" + json_escape_str(domain) +
                 "\",\"path\":\"" + json_escape_str(path) +
                 "\",\"secure\":" + (c.secure ? "true" : "false") +
                 ",\"httpOnly\":" + (c.httponly ? "true" : "false") + "}";
        if (count + 1 >= total) {
            emitted_ = true;
            std::string out = "[" + json_ + "]";
            if (cb_) cb_(true, out.c_str(), out.size(), ud_);
        }
        return true;
    }
private:
    std::string json_;
    bool emitted_ = false;
    WvCookieCallbackFn cb_;
    void* ud_;
    IMPLEMENT_REFCOUNTING(JsonCookieVisitor);
};

const WvRuntimeInfo* rt_get_runtime_info(void) {
    init_runtime_info();
    return &g_runtime_info;
}

WvStatus rt_env_create(const WvEnvOptions* opts, WvEnvironment** out_env) {
    if (!out_env) return WV_ERR_INVALID_ARG;
    if (g_cef_initialized.load(std::memory_order_acquire)) {
        return WV_ERR_ALREADY_INITIALIZED;
    }
    init_runtime_info();

    auto* env = new WvEnvironment();
    env->registry = std::make_shared<wv::SchemeRegistry>();

    WvEnvOptions o{};
    if (opts) {
        o = *opts;
    } else {
        o.locale = "en-US";
        o.log_level = WV_LOG_WARNING;
        o.disable_gpu_sandbox = false;
    }

    env->cfg.headless_osr = o.headless_osr;
    env->cfg.disable_gpu_sandbox = o.disable_gpu_sandbox;
    env->cfg.software_gl = o.software_gl;
    env->cfg.ignore_cert_errors = o.ignore_certificate_errors;
    if (o.app_id) env->cfg.app_id = o.app_id;
    if (o.user_agent) env->cfg.user_agent = o.user_agent;
    if (o.extra_switches) env->cfg.extra_switches = o.extra_switches;
    if (o.trusted_origins) env->cfg.trusted_origins = o.trusted_origins;

    env->app = new wv::WvApp(env->cfg, env->registry);

    std::string udf = (o.user_data_folder && o.user_data_folder[0] != '\0')
                          ? std::string(o.user_data_folder)
                          : default_user_data_dir(o.app_id);
    std::error_code ec;
    std::filesystem::create_directories(udf, ec);

    const char* env_no_sandbox = std::getenv("WEBVEX_NO_SANDBOX");
    bool no_sandbox = o.disable_gpu_sandbox || (env_no_sandbox && std::string(env_no_sandbox) == "1");

    CefSettings settings;
    settings.size = sizeof(cef_settings_t);
    settings.no_sandbox = no_sandbox ? 1 : 0;
    settings.windowless_rendering_enabled = o.headless_osr ? 1 : 0;
    settings.multi_threaded_message_loop = 0;
    settings.remote_debugging_port = o.remote_debugging_port;
    settings.command_line_args_disabled = 0;

    switch (o.log_level) {
        case WV_LOG_DISABLE: settings.log_severity = LOGSEVERITY_DISABLE; break;
        case WV_LOG_ERROR: settings.log_severity = LOGSEVERITY_ERROR; break;
        case WV_LOG_INFO: settings.log_severity = LOGSEVERITY_INFO; break;
        case WV_LOG_VERBOSE: settings.log_severity = LOGSEVERITY_VERBOSE; break;
        default: settings.log_severity = LOGSEVERITY_WARNING; break;
    }

    std::string subprocess_path = g_runtime_dir + "/webvex-subprocess";
    CefString(&settings.browser_subprocess_path).FromString(subprocess_path);
    CefString(&settings.resources_dir_path).FromString(g_runtime_dir);
    CefString(&settings.locales_dir_path).FromString(g_runtime_dir + "/locales");
    CefString(&settings.root_cache_path).FromString(udf);
    CefString(&settings.cache_path).FromString(udf);
    CefString(&settings.locale).FromString(o.locale ? o.locale : "en-US");
    if (o.user_agent && o.user_agent[0] != '\0') {
        CefString(&settings.user_agent).FromString(o.user_agent);
    }

    static char arg0[] = "webvex";
    char* argv[] = {arg0, nullptr};
    CefMainArgs main_args(1, argv);

    if (!CefInitialize(main_args, settings, env->app.get(), nullptr)) {
        delete env;
        return WV_ERR_INIT_FAILED;
    }

    g_cef_initialized.store(true, std::memory_order_release);
    env->initialized = true;
    *out_env = env;
    return WV_OK;
}

void rt_env_run(WvEnvironment* env) {
    if (!env || !env->initialized) return;
    env->in_run_loop.store(true, std::memory_order_release);
    CefRunMessageLoop();
    env->in_run_loop.store(false, std::memory_order_release);
}

void rt_env_poll(WvEnvironment* env) {
    if (!env || !env->initialized) return;
    CefDoMessageLoopWork();
}

void rt_env_quit(WvEnvironment* env) {
    if (!env || !env->initialized) return;
    if (!env->quit_requested.exchange(true)) {
        // CefQuitMessageLoop() is only valid while CefRunMessageLoop() is active; it must not be
        // called when the host drives the loop with CefDoMessageLoopWork().
        if (env->in_run_loop.load(std::memory_order_acquire)) {
            run_on_ui([]() { CefQuitMessageLoop(); });
        }
    }
}

void rt_env_destroy(WvEnvironment* env) {
    if (!env) return;
    if (env->initialized) {
        if (env->registry) env->registry->clear();
        // Drain pending browser close and helper-process teardown before shutting CEF down.
        for (int i = 0; i < 200 && env->active_webviews.load(std::memory_order_acquire) > 0; ++i) {
            CefDoMessageLoopWork();
            usleep(10 * 1000);
        }
        for (int i = 0; i < 15; ++i) {
            CefDoMessageLoopWork();
            usleep(10 * 1000);
        }
        CefShutdown();
        close_x11_display();
        g_cef_initialized.store(false, std::memory_order_release);
        env->initialized = false;
    }
    delete env;
}

WvStatus rt_env_register_scheme(WvEnvironment* env, const char* scheme, WvSchemeHandlerFn handler, void* user_data) {
    if (!env || !env->registry || !scheme) return WV_ERR_INVALID_ARG;
    env->registry->register_scheme(scheme, handler, user_data);
    return WV_OK;
}

WvStatus rt_env_register_scheme_ex(WvEnvironment* env, const char* scheme, WvSchemeHandlerExFn handler, void* user_data) {
    if (!env || !env->registry || !scheme) return WV_ERR_INVALID_ARG;
    env->registry->register_scheme_ex(scheme, handler, user_data);
    return WV_OK;
}

WvStatus rt_env_set_virtual_host_mapping(WvEnvironment* env, const char* host, const char* folder_path) {
    if (!env || !env->registry || !host || !folder_path) return WV_ERR_INVALID_ARG;
    env->registry->set_virtual_host(host, folder_path);
    return WV_OK;
}

WvStatus rt_webview_create(
    WvEnvironment* env,
    const WvWebViewOptions* opts,
    const WvCallbacks* callbacks,
    WvWebView** out_wv) {
    if (!env || !out_wv) return WV_ERR_INVALID_ARG;

    WvWebViewOptions o{};
    if (opts) {
        o = *opts;
    } else {
        o.width = 1280;
        o.height = 800;
        o.background_color = 0xFF0A0D14u;
        o.resizable = true;
        o.visible = true;
        o.settings.javascript_enabled = true;
        o.settings.web_message_enabled = true;
        o.settings.devtools_enabled = true;
        o.settings.context_menu_enabled = true;
        o.settings.webgl_enabled = true;
        o.settings.clipboard_enabled = true;
    }

    int width = o.width > 0 ? o.width : 1280;
    int height = o.height > 0 ? o.height : 800;
    bool use_osr = o.headless_osr || env->cfg.headless_osr;

    auto* wv = new WvWebView();
    wv->env = env;
    wv->headless_osr = use_osr;

    WvCallbacks cbs{};
    if (callbacks) cbs = *callbacks;

    std::string init_url = o.initial_url ? o.initial_url : "about:blank";
    std::string init_html = o.initial_html ? o.initial_html : "";
    std::string trusted = (o.trusted_origins && o.trusted_origins[0] != '\0')
                              ? std::string(o.trusted_origins)
                              : env->cfg.trusted_origins;

    env->active_webviews.fetch_add(1, std::memory_order_relaxed);
    wv->client = new wv::WvClient(
        wv,
        cbs,
        o.settings,
        use_osr,
        width,
        height,
        init_url,
        init_html,
        [env]() {
            if (env->active_webviews.fetch_sub(1, std::memory_order_relaxed) <= 1) {
                rt_env_quit(env);
            }
        });

    CefWindowInfo window_info;
    window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
    if (use_osr) {
        window_info.SetAsWindowless(0);
    } else if (o.parent_window != 0) {
        CefRect rect{o.x, o.y, width, height};
        window_info.SetAsChild(static_cast<CefWindowHandle>(o.parent_window), rect);
    } else {
        window_info.bounds = CefRect{o.x, o.y, width, height};
        if (o.title) CefString(&window_info.window_name).FromString(o.title);
    }

    CefBrowserSettings bsettings;
    bsettings.background_color = o.background_color;
    bsettings.javascript = to_cef_state(o.settings.javascript_enabled);
    bsettings.javascript_access_clipboard = to_cef_state(o.settings.clipboard_enabled);
    bsettings.javascript_dom_paste = to_cef_state(o.settings.clipboard_enabled);
    bsettings.webgl = to_cef_state(o.settings.webgl_enabled);
    if (use_osr) bsettings.windowless_frame_rate = 60;

    CefRefPtr<CefDictionaryValue> extra_info = CefDictionaryValue::Create();
    if (!trusted.empty()) {
        extra_info->SetString("trusted_origins", trusted);
    }
    if (o.init_scripts && o.init_script_count > 0) {
        CefRefPtr<CefListValue> script_list = CefListValue::Create();
        for (size_t i = 0; i < o.init_script_count; ++i) {
            if (o.init_scripts[i]) {
                script_list->SetString(script_list->GetSize(), o.init_scripts[i]);
                wv->client->add_init_script(o.init_scripts[i]);
            }
        }
        extra_info->SetList("init_scripts", script_list);
    }

    if (!CefBrowserHost::CreateBrowser(window_info, wv->client.get(), init_url, bsettings, extra_info, nullptr)) {
        env->active_webviews.fetch_sub(1, std::memory_order_relaxed);
        delete wv;
        return WV_ERR_INIT_FAILED;
    }

    *out_wv = wv;
    return WV_OK;
}

void rt_webview_destroy(WvWebView* wv) {
    if (!wv) return;
    CefRefPtr<wv::WvClient> client = wv->client;
    if (client) {
        client->mark_closing();
        run_on_ui([client]() {
            auto b = client->browser();
            if (b) b->GetHost()->CloseBrowser(true);
        });
    }
    delete wv;
}

WvStatus rt_webview_navigate(WvWebView* wv, const char* url) {
    if (!wv || !wv->client || !url) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string u(url);
    run_on_ui([client, u]() {
        auto b = client->browser();
        if (b) b->GetMainFrame()->LoadURL(u);
    });
    return WV_OK;
}

WvStatus rt_webview_set_html(WvWebView* wv, const char* html, const char* base_url) {
    if (!wv || !wv->client || !html) return WV_ERR_INVALID_ARG;
    (void)base_url;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string h(html);
    run_on_ui([client, h]() {
        auto b = client->browser();
        if (b) {
            std::string encoded = CefURIEncode(h, false).ToString();
            b->GetMainFrame()->LoadURL("data:text/html;charset=utf-8," + encoded);
        }
    });
    return WV_OK;
}

WvStatus rt_webview_reload(WvWebView* wv, bool ignore_cache) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client, ignore_cache]() {
        auto b = client->browser();
        if (!b) return;
        if (ignore_cache) b->ReloadIgnoreCache();
        else b->Reload();
    });
    return WV_OK;
}

WvStatus rt_webview_stop(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (b) b->StopLoad();
    });
    return WV_OK;
}

WvStatus rt_webview_go_back(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (b) b->GoBack();
    });
    return WV_OK;
}

WvStatus rt_webview_go_forward(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (b) b->GoForward();
    });
    return WV_OK;
}

bool rt_webview_can_go_back(WvWebView* wv) {
    if (!wv || !wv->client) return false;
    auto b = wv->client->browser();
    return b ? b->CanGoBack() : false;
}

bool rt_webview_can_go_forward(WvWebView* wv) {
    if (!wv || !wv->client) return false;
    auto b = wv->client->browser();
    return b ? b->CanGoForward() : false;
}

WvStatus rt_webview_eval_js(WvWebView* wv, const char* script) {
    if (!wv || !wv->client || !script) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string s(script);
    run_on_ui([client, s]() {
        auto b = client->browser();
        if (b && b->GetMainFrame()) {
            b->GetMainFrame()->ExecuteJavaScript(s, b->GetMainFrame()->GetURL(), 0);
        }
    });
    return WV_OK;
}

WvStatus rt_webview_eval_js_async(WvWebView* wv, const char* script, WvEvalCallbackFn cb, void* user_data) {
    if (!wv || !wv->client || !script) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string expr(script);
    run_on_ui([client, expr, cb, user_data]() {
        std::string params = "{\"expression\":\"" + json_escape_str(expr) +
                             "\",\"returnByValue\":true,\"awaitPromise\":true}";
        client->cdp_call("Runtime.evaluate", params, [cb, user_data](bool ok, const std::string& json) {
            if (!cb) return;
            if (!ok) {
                cb(false, json.c_str(), json.size(), user_data);
                return;
            }
            CefRefPtr<CefValue> v = CefParseJSON(json, JSON_PARSER_RFC);
            if (v && v->GetType() == VTYPE_DICTIONARY) {
                auto dict = v->GetDictionary();
                if (dict->HasKey("exceptionDetails")) {
                    cb(false, json.c_str(), json.size(), user_data);
                    return;
                }
                auto res = dict->GetDictionary("result");
                if (res && res->HasKey("value")) {
                    std::string out = CefWriteJSON(res->GetValue("value"), JSON_WRITER_DEFAULT).ToString();
                    cb(true, out.c_str(), out.size(), user_data);
                    return;
                }
            }
            cb(true, "null", 4, user_data);
        });
    });
    return WV_OK;
}

WvStatus rt_webview_add_init_script(WvWebView* wv, const char* script) {
    if (!wv || !wv->client || !script) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string s(script);
    run_on_ui([client, s]() { client->add_init_script(s); });
    return WV_OK;
}

WvStatus rt_webview_post_message(WvWebView* wv, const char* message_json) {
    if (!wv || !wv->client || !message_json) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string m(message_json);
    run_on_ui([client, m]() {
        auto b = client->browser();
        if (b && b->GetMainFrame()) {
            CefRefPtr<CefProcessMessage> msg = CefProcessMessage::Create("wv_ipc_reply");
            msg->GetArgumentList()->SetString(0, m);
            b->GetMainFrame()->SendProcessMessage(PID_RENDERER, msg);
        }
    });
    return WV_OK;
}

WvStatus rt_webview_post_binary(WvWebView* wv, const uint8_t* data, size_t len) {
    if (!wv || !wv->client || (!data && len > 0)) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::vector<uint8_t> copy(data, data + len);
    run_on_ui([client, copy = std::move(copy)]() {
        auto b = client->browser();
        if (b && b->GetMainFrame()) {
            CefRefPtr<CefProcessMessage> msg = CefProcessMessage::Create("wv_binary_reply");
            msg->GetArgumentList()->SetBinary(0, CefBinaryValue::Create(copy.data(), copy.size()));
            b->GetMainFrame()->SendProcessMessage(PID_RENDERER, msg);
        }
    });
    return WV_OK;
}

WvStatus rt_webview_set_bounds(WvWebView* wv, int32_t x, int32_t y, int32_t width, int32_t height) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    if (wv->headless_osr) {
        wv->client->resize_osr(width, height);
        return WV_OK;
    }
    auto b = wv->client->browser();
    if (!b) return WV_ERR_NOT_READY;
    CefWindowHandle handle = b->GetHost()->GetWindowHandle();
    if (handle) {
        std::lock_guard<std::mutex> lock(g_x11_mu);
        Display* dpy = get_x11_display();
        if (dpy) {
            XMoveResizeWindow(dpy, static_cast<Window>(handle), x, y,
                              static_cast<unsigned>(std::max(1, width)),
                              static_cast<unsigned>(std::max(1, height)));
            XFlush(dpy);
        }
    }
    return WV_OK;
}

WvStatus rt_webview_set_title(WvWebView* wv, const char* title) {
    if (!wv || !wv->client || !title) return WV_ERR_INVALID_ARG;
    auto b = wv->client->browser();
    if (!b) return WV_ERR_NOT_READY;
    if (!wv->headless_osr) {
        CefWindowHandle handle = b->GetHost()->GetWindowHandle();
        if (handle) {
            std::lock_guard<std::mutex> lock(g_x11_mu);
            Display* dpy = get_x11_display();
            if (dpy) {
                XStoreName(dpy, static_cast<Window>(handle), title);
                XFlush(dpy);
            }
        }
    }
    return WV_OK;
}

WvStatus rt_webview_set_zoom(WvWebView* wv, double zoom_factor) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client, zoom_factor]() {
        auto b = client->browser();
        if (!b) return;
        double level = zoom_factor > 0.0 ? std::log(zoom_factor) / std::log(1.2) : 0.0;
        b->GetHost()->SetZoomLevel(level);
    });
    return WV_OK;
}

double rt_webview_get_zoom(WvWebView* wv) {
    if (!wv || !wv->client) return 1.0;
    auto b = wv->client->browser();
    if (!b) return 1.0;
    return std::pow(1.2, b->GetHost()->GetZoomLevel());
}

WvStatus rt_webview_set_visible(WvWebView* wv, bool visible) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    auto b = wv->client->browser();
    if (!b) return WV_ERR_NOT_READY;
    if (!wv->headless_osr) {
        CefWindowHandle handle = b->GetHost()->GetWindowHandle();
        if (handle) {
            std::lock_guard<std::mutex> lock(g_x11_mu);
            Display* dpy = get_x11_display();
            if (dpy) {
                if (visible) XMapWindow(dpy, static_cast<Window>(handle));
                else XUnmapWindow(dpy, static_cast<Window>(handle));
                XFlush(dpy);
            }
        }
    }
    return WV_OK;
}

WvStatus rt_webview_set_window_state(WvWebView* wv, int32_t action) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    if (wv->headless_osr) return WV_OK;
    auto b = wv->client->browser();
    if (!b) return WV_ERR_NOT_READY;
    CefWindowHandle handle = b->GetHost()->GetWindowHandle();
    if (!handle) return WV_ERR_NOT_READY;

    std::lock_guard<std::mutex> lock(g_x11_mu);
    Display* dpy = get_x11_display();
    if (!dpy) return WV_ERR_INTERNAL;
    Window win = static_cast<Window>(handle);
    switch (action) {
        case WV_WIN_MINIMIZE: XIconifyWindow(dpy, win, DefaultScreen(dpy)); XFlush(dpy); break;
        case WV_WIN_MAXIMIZE:
            send_ewmh_state(dpy, win, "_NET_WM_STATE_MAXIMIZED_VERT", 1);
            send_ewmh_state(dpy, win, "_NET_WM_STATE_MAXIMIZED_HORZ", 1);
            break;
        case WV_WIN_RESTORE:
            send_ewmh_state(dpy, win, "_NET_WM_STATE_MAXIMIZED_VERT", 0);
            send_ewmh_state(dpy, win, "_NET_WM_STATE_MAXIMIZED_HORZ", 0);
            send_ewmh_state(dpy, win, "_NET_WM_STATE_FULLSCREEN", 0);
            break;
        case WV_WIN_FULLSCREEN_ON: send_ewmh_state(dpy, win, "_NET_WM_STATE_FULLSCREEN", 1); break;
        case WV_WIN_FULLSCREEN_OFF: send_ewmh_state(dpy, win, "_NET_WM_STATE_FULLSCREEN", 0); break;
        case WV_WIN_ALWAYS_ON_TOP_ON: send_ewmh_state(dpy, win, "_NET_WM_STATE_ABOVE", 1); break;
        case WV_WIN_ALWAYS_ON_TOP_OFF: send_ewmh_state(dpy, win, "_NET_WM_STATE_ABOVE", 0); break;
        default: return WV_ERR_INVALID_ARG;
    }
    return WV_OK;
}

WvStatus rt_webview_focus(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (b) b->GetHost()->SetFocus(true);
    });
    return WV_OK;
}

WvStatus rt_webview_update_settings(WvWebView* wv, const WvSettings* settings) {
    if (!wv || !wv->client || !settings) return WV_ERR_INVALID_ARG;
    wv->client->update_settings(*settings);
    return WV_OK;
}

WvStatus rt_webview_open_devtools(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (!b) return;
        CefWindowInfo wi;
        wi.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
        wi.bounds = CefRect{80, 80, 960, 680};
        CefBrowserSettings bs;
        b->GetHost()->ShowDevTools(wi, nullptr, bs, CefPoint());
    });
    return WV_OK;
}

WvStatus rt_webview_close_devtools(WvWebView* wv) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    run_on_ui([client]() {
        auto b = client->browser();
        if (b) b->GetHost()->CloseDevTools();
    });
    return WV_OK;
}

WvStatus rt_webview_cdp_call(
    WvWebView* wv,
    const char* method,
    const char* params_json,
    WvCdpCallbackFn cb,
    void* user_data) {
    if (!wv || !wv->client || !method) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string m(method);
    std::string p(params_json ? params_json : "");
    run_on_ui([client, m, p, cb, user_data]() {
        client->cdp_call(m, p, [cb, user_data](bool ok, const std::string& json) {
            if (cb) cb(ok, json.c_str(), json.size(), user_data);
        });
    });
    return WV_OK;
}

WvStatus rt_webview_capture_png(
    WvWebView* wv,
    const char* output_path,
    WvCompletionFn cb,
    void* user_data) {
    if (!wv || !wv->client || !output_path) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string path(output_path);
    bool is_osr = wv->headless_osr;

    run_on_ui([client, path, is_osr, cb, user_data]() {
        if (is_osr && client->save_last_frame_png(path)) {
            if (cb) cb(true, path.c_str(), nullptr, user_data);
            return;
        }
        client->cdp_call("Page.captureScreenshot", R"({"format":"png"})", [path, cb, user_data](bool ok, const std::string& json) {
            if (!ok) {
                if (cb) cb(false, path.c_str(), "CDP captureScreenshot failed", user_data);
                return;
            }
            CefRefPtr<CefValue> val = CefParseJSON(json, JSON_PARSER_RFC);
            if (!val || val->GetType() != VTYPE_DICTIONARY) {
                if (cb) cb(false, path.c_str(), "Invalid CDP JSON response", user_data);
                return;
            }
            std::string b64 = val->GetDictionary()->GetString("data").ToString();
            if (b64.empty()) {
                if (cb) cb(false, path.c_str(), "Missing base64 PNG data", user_data);
                return;
            }
            CefRefPtr<CefBinaryValue> bin = CefBase64Decode(b64);
            if (!bin || bin->GetSize() == 0) {
                if (cb) cb(false, path.c_str(), "Base64 decode failed", user_data);
                return;
            }
            std::vector<uint8_t> bytes(bin->GetSize());
            bin->GetData(bytes.data(), bytes.size(), 0);
            bool saved = wv::write_bytes_to_file(bytes.data(), bytes.size(), path);
            if (cb) cb(saved, path.c_str(), saved ? nullptr : "Failed to write PNG file", user_data);
        });
    });
    return WV_OK;
}

WvStatus rt_webview_print_pdf(
    WvWebView* wv,
    const char* output_path,
    bool landscape,
    bool print_background,
    WvCompletionFn cb,
    void* user_data) {
    if (!wv || !wv->client || !output_path) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    std::string path(output_path);
    run_on_ui([client, path, landscape, print_background, cb, user_data]() {
        auto b = client->browser();
        if (!b) {
            if (cb) cb(false, path.c_str(), "browser not ready", user_data);
            return;
        }
        std::filesystem::path out_p(path);
        if (out_p.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(out_p.parent_path(), ec);
        }
        CefPdfPrintSettings settings{};
        settings.landscape = landscape ? 1 : 0;
        settings.print_background = print_background ? 1 : 0;
        b->GetHost()->PrintToPDF(path, settings, new PdfCallbackAdapter(cb, user_data));
    });
    return WV_OK;
}

WvStatus rt_webview_get_cookies(WvWebView* wv, const char* url, WvCookieCallbackFn cb, void* user_data) {
    if (!wv || !cb) return WV_ERR_INVALID_ARG;
    std::string u = url ? url : "";
    run_on_ui([u, cb, user_data]() {
        auto mgr = CefCookieManager::GetGlobalManager(nullptr);
        if (!mgr) {
            cb(false, "[]", 2, user_data);
            return;
        }
        CefRefPtr<JsonCookieVisitor> visitor = new JsonCookieVisitor(cb, user_data);
        if (u.empty()) mgr->VisitAllCookies(visitor);
        else mgr->VisitUrlCookies(u, true, visitor);
    });
    return WV_OK;
}

WvStatus rt_webview_set_cookie(WvWebView* wv, const char* url, const WvCookie* cookie, WvCompletionFn cb, void* user_data) {
    if (!wv || !url || !cookie || !cookie->name || !cookie->value) return WV_ERR_INVALID_ARG;
    std::string u(url);
    CefCookie c;
    CefString(&c.name).FromString(cookie->name);
    CefString(&c.value).FromString(cookie->value);
    if (cookie->domain) CefString(&c.domain).FromString(cookie->domain);
    CefString(&c.path).FromString(cookie->path ? cookie->path : "/");
    c.secure = cookie->secure ? 1 : 0;
    c.httponly = cookie->http_only ? 1 : 0;
    c.has_expires = cookie->has_expires ? 1 : 0;
    if (cookie->has_expires) {
        cef_basetime_t bt{};
        // Unix seconds to Chromium Windows epoch microseconds
        bt.val = (cookie->expires_unix_sec + 11644473600LL) * 1000000LL;
        c.expires = bt;
    }
    run_on_ui([u, c, cb, user_data]() {
        auto mgr = CefCookieManager::GetGlobalManager(nullptr);
        if (!mgr) {
            if (cb) cb(false, u.c_str(), "cookie manager unavailable", user_data);
            return;
        }
        mgr->SetCookie(u, c, new SetCookieCallbackAdapter(u, cb, user_data));
    });
    return WV_OK;
}

WvStatus rt_webview_delete_cookies(WvWebView* wv, const char* url, const char* cookie_name, WvCompletionFn cb, void* user_data) {
    if (!wv) return WV_ERR_INVALID_ARG;
    std::string u = url ? url : "";
    std::string n = cookie_name ? cookie_name : "";
    run_on_ui([u, n, cb, user_data]() {
        auto mgr = CefCookieManager::GetGlobalManager(nullptr);
        if (!mgr) {
            if (cb) cb(false, u.c_str(), "cookie manager unavailable", user_data);
            return;
        }
        mgr->DeleteCookies(u, n, new DeleteCookiesCallbackAdapter(u, cb, user_data));
    });
    return WV_OK;
}

WvStatus rt_webview_get_url(WvWebView* wv, char* buf, size_t buf_len) {
    if (!wv || !wv->client || !buf || buf_len == 0) return WV_ERR_INVALID_ARG;
    std::string u = wv->client->current_url();
    std::strncpy(buf, u.c_str(), buf_len - 1);
    buf[buf_len - 1] = '\0';
    return WV_OK;
}

WvStatus rt_webview_get_title(WvWebView* wv, char* buf, size_t buf_len) {
    if (!wv || !wv->client || !buf || buf_len == 0) return WV_ERR_INVALID_ARG;
    std::string t = wv->client->current_title();
    std::strncpy(buf, t.c_str(), buf_len - 1);
    buf[buf_len - 1] = '\0';
    return WV_OK;
}

uintptr_t rt_webview_get_window_handle(WvWebView* wv) {
    if (!wv || !wv->client) return 0;
    auto b = wv->client->browser();
    return b ? static_cast<uintptr_t>(b->GetHost()->GetWindowHandle()) : 0;
}

WvStatus rt_webview_set_virtual_host_mapping(WvWebView* wv, const char* host, const char* folder_path) {
    if (!wv || !wv->env || !wv->env->registry || !host || !folder_path) return WV_ERR_INVALID_ARG;
    wv->env->registry->set_virtual_host(host, folder_path);
    return WV_OK;
}

WvStatus rt_webview_register_scheme(WvWebView* wv, const char* scheme, WvSchemeHandlerFn handler, void* user_data) {
    if (!wv || !wv->env || !wv->env->registry || !scheme) return WV_ERR_INVALID_ARG;
    wv->env->registry->register_scheme(scheme, handler, user_data);
    return WV_OK;
}

WvStatus rt_webview_send_input(WvWebView* wv, const WvInputEvent* event) {
    if (!wv || !wv->client || !event) return WV_ERR_INVALID_ARG;
    CefRefPtr<wv::WvClient> client = wv->client;
    WvInputEvent ev = *event;
    run_on_ui([client, ev]() {
        auto b = client->browser();
        if (!b) return;
        auto host = b->GetHost();
        CefMouseEvent me;
        me.x = ev.x;
        me.y = ev.y;
        me.modifiers = map_modifiers(ev.modifiers);

        switch (ev.type) {
            case WV_INPUT_MOUSE_MOVE:
                host->SendMouseMoveEvent(me, false);
                break;
            case WV_INPUT_MOUSE_DOWN:
            case WV_INPUT_MOUSE_UP: {
                CefBrowserHost::MouseButtonType bt = MBT_LEFT;
                if (ev.button == 1) bt = MBT_MIDDLE;
                else if (ev.button == 2) bt = MBT_RIGHT;
                host->SendMouseClickEvent(me, bt, ev.type == WV_INPUT_MOUSE_UP, 1);
                break;
            }
            case WV_INPUT_MOUSE_WHEEL:
                host->SendMouseWheelEvent(me, ev.delta_x, ev.delta_y);
                break;
            case WV_INPUT_KEY_DOWN:
            case WV_INPUT_KEY_UP:
            case WV_INPUT_CHAR: {
                CefKeyEvent ke;
                ke.type = (ev.type == WV_INPUT_KEY_DOWN) ? KEYEVENT_RAWKEYDOWN
                        : (ev.type == WV_INPUT_KEY_UP) ? KEYEVENT_KEYUP
                        : KEYEVENT_CHAR;
                ke.windows_key_code = ev.key_code;
                ke.native_key_code = ev.key_code;
                ke.character = static_cast<char16_t>(ev.character);
                ke.unmodified_character = static_cast<char16_t>(ev.character);
                ke.modifiers = map_modifiers(ev.modifiers);
                host->SendKeyEvent(ke);
                break;
            }
            default: break;
        }
    });
    return WV_OK;
}

WvStatus rt_webview_resize_osr(WvWebView* wv, int32_t width, int32_t height) {
    if (!wv || !wv->client) return WV_ERR_INVALID_ARG;
    wv->client->resize_osr(width, height);
    return WV_OK;
}

bool rt_webview_is_ready(WvWebView* wv) {
    return wv && wv->client && wv->client->is_ready();
}

const WvRuntimeVTable g_vtable = {
    WEBVEX_ABI_VERSION,
    sizeof(WvRuntimeVTable),
    rt_get_runtime_info,
    rt_env_create,
    rt_env_run,
    rt_env_poll,
    rt_env_quit,
    rt_env_destroy,
    rt_env_register_scheme,
    rt_env_register_scheme_ex,
    rt_env_set_virtual_host_mapping,
    rt_webview_create,
    rt_webview_destroy,
    rt_webview_navigate,
    rt_webview_set_html,
    rt_webview_reload,
    rt_webview_stop,
    rt_webview_go_back,
    rt_webview_go_forward,
    rt_webview_can_go_back,
    rt_webview_can_go_forward,
    rt_webview_eval_js,
    rt_webview_eval_js_async,
    rt_webview_add_init_script,
    rt_webview_post_message,
    rt_webview_post_binary,
    rt_webview_set_bounds,
    rt_webview_set_title,
    rt_webview_set_zoom,
    rt_webview_get_zoom,
    rt_webview_set_visible,
    rt_webview_set_window_state,
    rt_webview_focus,
    rt_webview_update_settings,
    rt_webview_open_devtools,
    rt_webview_close_devtools,
    rt_webview_cdp_call,
    rt_webview_capture_png,
    rt_webview_print_pdf,
    rt_webview_get_cookies,
    rt_webview_set_cookie,
    rt_webview_delete_cookies,
    rt_webview_get_url,
    rt_webview_get_title,
    rt_webview_get_window_handle,
    rt_webview_set_virtual_host_mapping,
    rt_webview_register_scheme,
    rt_webview_send_input,
    rt_webview_resize_osr,
    rt_webview_is_ready,
};

}  // namespace

extern "C" WV_EXPORT const WvRuntimeVTable* webvex_runtime_get_vtable(void) {
    init_runtime_info();
    return &g_vtable;
}
