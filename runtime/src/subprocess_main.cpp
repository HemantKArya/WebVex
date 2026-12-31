#include "include/cef_app.h"
#include "include/cef_render_process_handler.h"
#include "include/cef_scheme.h"
#include "include/cef_v8.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

bool is_origin_trusted(const std::string& url, const std::vector<std::string>& trusted_prefixes) {
    std::string lower = to_lower(url);
    if (lower.empty() || lower == "about:blank") return false;
    for (const auto& p : trusted_prefixes) {
        if (p == "*") return true;
        if (lower.rfind(p, 0) == 0) return true;
    }
    return false;
}

std::vector<std::string> parse_trusted_origins(const std::string& csv) {
    std::vector<std::string> out;
    if (csv.empty()) {
        out = {
            "tauri://localhost",
            "webvex://localhost",
            "app://localhost",
            "wv://localhost",
            "data:text/html",
        };
        return out;
    }
    std::istringstream iss(csv);
    std::string tok;
    while (std::getline(iss, tok, ',')) {
        tok = to_lower(trim(tok));
        if (!tok.empty()) out.push_back(tok);
    }
    return out;
}

const char* kPreloadBridgeJS = R"JS(
(function() {
  if (window.__webvex_bootstrapped__) return;
  window.__webvex_bootstrapped__ = true;

  const listeners = new Set();
  const binaryListeners = new Set();
  const webview2Listeners = new Set();
  const pendingInvokes = new Map();
  const eventListeners = new Map();
  const transformCallbacks = new Map();
  let nextId = 1;
  let nextCbId = 1;

  function rawPost(payload) {
    const str = typeof payload === 'string' ? payload : JSON.stringify(payload);
    if (typeof window.__webvex_native_post === 'function') {
      window.__webvex_native_post(str);
    }
  }

  function rawPostBinary(buf) {
    if (typeof window.__webvex_native_post_binary === 'function') {
      window.__webvex_native_post_binary(buf);
    }
  }

  function dispatchEventMap(map, key, payload) {
    const set = map.get(key);
    if (!set) return;
    for (const fn of Array.from(set)) {
      try { fn({ event: key, payload }); } catch (e) { console.error('[WebVex event]', e); }
    }
  }

  function dispatchHostMessage(rawJson) {
    let data = rawJson;
    if (typeof rawJson === 'string') {
      try { data = JSON.parse(rawJson); } catch (_) {}
    }

    if (data && typeof data === 'object' && data.__wv_type === 'invoke_result' && pendingInvokes.has(data.id)) {
      const p = pendingInvokes.get(data.id);
      pendingInvokes.delete(data.id);
      if (data.ok) p.resolve(data.result);
      else p.reject(new Error(data.error || 'WebVex invoke failed'));
      return;
    }

    if (data && typeof data === 'object' && data.__wv_type === 'event') {
      dispatchEventMap(eventListeners, data.event, data.payload);
    }

    for (const fn of Array.from(listeners)) {
      try { fn(data, rawJson); } catch (e) { console.error('[WebVex listener]', e); }
    }

    const evt = { data, origin: location.origin, source: window };
    for (const fn of Array.from(webview2Listeners)) {
      try { fn(evt); } catch (e) { console.error('[WebView2 listener]', e); }
    }
  }

  function dispatchBinaryMessage(arrayBuffer) {
    for (const fn of Array.from(binaryListeners)) {
      try { fn(arrayBuffer); } catch (e) { console.error('[WebVex binary]', e); }
    }
  }

  function invoke(cmd, args) {
    return new Promise((resolve, reject) => {
      const id = nextId++;
      pendingInvokes.set(id, { resolve, reject });
      rawPost({ __wv_type: 'invoke', id, cmd, args: args || {} });
    });
  }

  function listen(eventName, handler) {
    if (!eventListeners.has(eventName)) eventListeners.set(eventName, new Set());
    eventListeners.get(eventName).add(handler);
    return Promise.resolve(() => {
      const set = eventListeners.get(eventName);
      if (set) set.delete(handler);
    });
  }

  function emit(eventName, payload) {
    rawPost({ __wv_type: 'emit', event: eventName, payload: payload ?? null });
    return Promise.resolve();
  }

  window.webvex = {
    version: '0.0.3',
    engine: 'Chromium/WebVex',
    abiVersion: 2,
    postMessage(msg) { rawPost(msg); },
    postBinary(data) {
      if (data instanceof ArrayBuffer) rawPostBinary(data);
      else if (ArrayBuffer.isView(data)) rawPostBinary(data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength));
    },
    invoke,
    listen,
    emit,
    onMessage(fn) {
      if (typeof fn === 'function') listeners.add(fn);
      return () => listeners.delete(fn);
    },
    onBinary(fn) {
      if (typeof fn === 'function') binaryListeners.add(fn);
      return () => binaryListeners.delete(fn);
    },
    removeListener(fn) { listeners.delete(fn); },
    _dispatchHostMessage: dispatchHostMessage,
    _dispatchBinaryMessage: dispatchBinaryMessage,
  };

  // Microsoft WebView2 parity
  window.chrome = window.chrome || {};
  window.chrome.webview = {
    postMessage(msg) { rawPost(msg); },
    addEventListener(type, listener) {
      if (type === 'message' && typeof listener === 'function') webview2Listeners.add(listener);
    },
    removeEventListener(type, listener) {
      if (type === 'message') webview2Listeners.delete(listener);
    },
    dispatchEvent(evt) {
      if (evt && evt.type === 'message') {
        for (const fn of Array.from(webview2Listeners)) {
          try { fn(evt); } catch (e) { console.error(e); }
        }
      }
      return true;
    },
    hostObjects: { sync: {}, async: {} },
  };

  // Apple WKWebView / WebKitGTK parity
  window.webkit = window.webkit || {};
  window.webkit.messageHandlers = window.webkit.messageHandlers || {};
  window.webkit.messageHandlers.webvex = { postMessage(msg) { rawPost(msg); } };
  window.webkit.messageHandlers.tauri = { postMessage(msg) { rawPost(msg); } };
  window.webkit.messageHandlers.ipc = { postMessage(msg) { rawPost(msg); } };

  // Tauri v2 internals parity
  window.__TAURI_INTERNALS__ = {
    invoke,
    transformCallback(cb, once) {
      const id = nextCbId++;
      transformCallbacks.set(id, (data) => {
        if (once) transformCallbacks.delete(id);
        return cb(data);
      });
      return id;
    },
    convertFileSrc(filePath, protocol) {
      const proto = protocol || 'asset';
      return `${proto}://localhost/${encodeURIComponent(filePath)}`;
    },
    metadata: {
      currentWindow: { label: 'main' },
      currentWebview: { label: 'main', windowLabel: 'main' },
    },
  };

  window.__TAURI__ = {
    core: { invoke },
    event: { listen, emit },
    webview: { engine: 'webvex-chromium' },
  };
})();
)JS";

struct BrowserRenderState {
    std::vector<std::string> trusted_origins;
    std::vector<std::string> init_scripts;
};

class WvV8Handler : public CefV8Handler {
public:
    explicit WvV8Handler(CefRefPtr<CefFrame> frame) : frame_(frame) {}

    bool Execute(
        const CefString& name,
        CefRefPtr<CefV8Value> object,
        const CefV8ValueList& arguments,
        CefRefPtr<CefV8Value>& retval,
        CefString& exception) override {
        (void)object;
        (void)exception;
        if (name == "__webvex_native_post" && !arguments.empty() && arguments[0]->IsString()) {
            CefRefPtr<CefProcessMessage> msg = CefProcessMessage::Create("wv_ipc");
            msg->GetArgumentList()->SetString(0, arguments[0]->GetStringValue());
            frame_->SendProcessMessage(PID_BROWSER, msg);
            retval = CefV8Value::CreateBool(true);
            return true;
        }
        if (name == "__webvex_native_post_binary" && !arguments.empty() && arguments[0]->IsArrayBuffer()) {
            void* ptr = arguments[0]->GetArrayBufferData();
            size_t len = arguments[0]->GetArrayBufferByteLength();
            if (ptr && len > 0) {
                CefRefPtr<CefProcessMessage> msg = CefProcessMessage::Create("wv_binary");
                msg->GetArgumentList()->SetBinary(0, CefBinaryValue::Create(ptr, len));
                frame_->SendProcessMessage(PID_BROWSER, msg);
            }
            retval = CefV8Value::CreateBool(true);
            return true;
        }
        return false;
    }

private:
    CefRefPtr<CefFrame> frame_;
    IMPLEMENT_REFCOUNTING(WvV8Handler);
};

class WvSubprocessApp : public CefApp, public CefRenderProcessHandler {
public:
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }

    void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) override {
        const int options =
            CEF_SCHEME_OPTION_STANDARD |
            CEF_SCHEME_OPTION_SECURE |
            CEF_SCHEME_OPTION_CORS_ENABLED |
            CEF_SCHEME_OPTION_FETCH_ENABLED;

        registrar->AddCustomScheme("webvex", options);
        registrar->AddCustomScheme("tauri", options);
        registrar->AddCustomScheme("app", options);
        registrar->AddCustomScheme("wv", options);
    }

    void OnBrowserCreated(CefRefPtr<CefBrowser> browser, CefRefPtr<CefDictionaryValue> extra_info) override {
        BrowserRenderState state;
        std::string trusted_csv;
        if (extra_info) {
            if (extra_info->HasKey("trusted_origins")) {
                trusted_csv = extra_info->GetString("trusted_origins").ToString();
            }
            if (extra_info->HasKey("init_scripts")) {
                auto list = extra_info->GetList("init_scripts");
                if (list) {
                    for (size_t i = 0; i < list->GetSize(); ++i) {
                        state.init_scripts.push_back(list->GetString(i).ToString());
                    }
                }
            }
        }
        state.trusted_origins = parse_trusted_origins(trusted_csv);
        std::lock_guard<std::mutex> lock(mu_);
        states_[browser->GetIdentifier()] = std::move(state);
    }

    void OnBrowserDestroyed(CefRefPtr<CefBrowser> browser) override {
        std::lock_guard<std::mutex> lock(mu_);
        states_.erase(browser->GetIdentifier());
    }

    void OnContextCreated(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefV8Context> context) override {
        if (!frame || !context) return;

        // Restrict privileged IPC bridge to the main frame of trusted origins.
        if (!frame->IsMain()) return;

        std::vector<std::string> trusted;
        std::vector<std::string> init_scripts;
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto it = states_.find(browser->GetIdentifier());
            if (it != states_.end()) {
                trusted = it->second.trusted_origins;
                init_scripts = it->second.init_scripts;
            } else {
                trusted = parse_trusted_origins("");
            }
        }

        std::string url = frame->GetURL().ToString();
        if (!is_origin_trusted(url, trusted)) {
            return;
        }

        CefRefPtr<CefV8Value> global = context->GetGlobal();
        CefRefPtr<WvV8Handler> handler = new WvV8Handler(frame);
        global->SetValue(
            "__webvex_native_post",
            CefV8Value::CreateFunction("__webvex_native_post", handler),
            V8_PROPERTY_ATTRIBUTE_READONLY);
        global->SetValue(
            "__webvex_native_post_binary",
            CefV8Value::CreateFunction("__webvex_native_post_binary", handler),
            V8_PROPERTY_ATTRIBUTE_READONLY);

        CefRefPtr<CefV8Value> ret;
        CefRefPtr<CefV8Exception> exc;
        context->Eval(kPreloadBridgeJS, "webvex://internal/bridge.js", 1, ret, exc);

        // Run init scripts synchronously before document scripts execute.
        for (size_t i = 0; i < init_scripts.size(); ++i) {
            context->Eval(
                init_scripts[i],
                "webvex://internal/init_" + std::to_string(i) + ".js",
                1,
                ret,
                exc);
        }
    }

    bool OnProcessMessageReceived(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefProcessId source_process,
        CefRefPtr<CefProcessMessage> message) override {
        (void)source_process;
        const std::string name = message->GetName().ToString();

        if (name == "wv_add_init_script") {
            auto args = message->GetArgumentList();
            if (args && args->GetSize() >= 1) {
                std::lock_guard<std::mutex> lock(mu_);
                states_[browser->GetIdentifier()].init_scripts.push_back(args->GetString(0).ToString());
            }
            return true;
        }

        if (name == "wv_ipc_reply" && frame) {
            auto args = message->GetArgumentList();
            if (args && args->GetSize() >= 1) {
                CefRefPtr<CefV8Context> ctx = frame->GetV8Context();
                if (ctx && ctx->Enter()) {
                    CefRefPtr<CefV8Value> global = ctx->GetGlobal();
                    CefRefPtr<CefV8Value> ov = global->GetValue("webvex");
                    if (ov && ov->IsObject()) {
                        CefRefPtr<CefV8Value> fn = ov->GetValue("_dispatchHostMessage");
                        if (fn && fn->IsFunction()) {
                            CefV8ValueList call_args;
                            call_args.push_back(CefV8Value::CreateString(args->GetString(0)));
                            fn->ExecuteFunction(ov, call_args);
                        }
                    }
                    ctx->Exit();
                }
            }
            return true;
        }

        if (name == "wv_binary_reply" && frame) {
            auto args = message->GetArgumentList();
            if (args && args->GetSize() >= 1) {
                CefRefPtr<CefBinaryValue> bin = args->GetBinary(0);
                if (bin && bin->GetSize() > 0) {
                    CefRefPtr<CefV8Context> ctx = frame->GetV8Context();
                    if (ctx && ctx->Enter()) {
                        CefRefPtr<CefV8Value> global = ctx->GetGlobal();
                        CefRefPtr<CefV8Value> ov = global->GetValue("webvex");
                        if (ov && ov->IsObject()) {
                            CefRefPtr<CefV8Value> fn = ov->GetValue("_dispatchBinaryMessage");
                            if (fn && fn->IsFunction()) {
                                std::vector<uint8_t> tmp(bin->GetSize());
                                bin->GetData(tmp.data(), tmp.size(), 0);
                                CefRefPtr<CefV8Value> ab = CefV8Value::CreateArrayBufferWithCopy(tmp.data(), tmp.size());
                                CefV8ValueList call_args;
                                call_args.push_back(ab);
                                fn->ExecuteFunction(ov, call_args);
                            }
                        }
                        ctx->Exit();
                    }
                }
            }
            return true;
        }

        return false;
    }

private:
    std::mutex mu_;
    std::unordered_map<int, BrowserRenderState> states_;
    IMPLEMENT_REFCOUNTING(WvSubprocessApp);
};

}  // namespace

int main(int argc, char* argv[]) {
    CefMainArgs main_args(argc, argv);
    CefRefPtr<WvSubprocessApp> app(new WvSubprocessApp());
    return CefExecuteProcess(main_args, app.get(), nullptr);
}
