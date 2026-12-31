#include "wv_client.h"

#include "include/cef_parser.h"
#include "include/wrapper/cef_helpers.h"

#include <cstring>

namespace wv {

namespace {

const char* resource_type_name(CefRequest::ResourceType t) {
    switch (t) {
        case RT_MAIN_FRAME: return "main_frame";
        case RT_SUB_FRAME: return "sub_frame";
        case RT_STYLESHEET: return "stylesheet";
        case RT_SCRIPT: return "script";
        case RT_IMAGE: return "image";
        case RT_FONT_RESOURCE: return "font";
        case RT_MEDIA: return "media";
        case RT_XHR: return "xhr";
        default: return "other";
    }
}

int32_t map_termination_status(CefRequestHandler::TerminationStatus s) {
    switch (s) {
        case TS_ABNORMAL_TERMINATION: return WV_PROCESS_ABNORMAL_EXIT;
        case TS_PROCESS_WAS_KILLED: return WV_PROCESS_KILLED;
        case TS_PROCESS_CRASHED: return WV_PROCESS_CRASHED;
        case TS_PROCESS_OOM: return WV_PROCESS_OOM;
        case TS_LAUNCH_FAILED: return WV_PROCESS_LAUNCH_FAILED;
        default: return WV_PROCESS_ABNORMAL_EXIT;
    }
}

}  // namespace

WvClient::WvClient(
    WvWebView* owner_handle,
    const WvCallbacks& callbacks,
    const WvSettings& settings,
    bool headless_osr,
    int width,
    int height,
    std::string initial_url,
    std::string initial_html,
    std::function<void()> on_closed_notify)
    : owner_handle_(owner_handle),
      callbacks_(callbacks),
      settings_(settings),
      headless_osr_(headless_osr),
      osr_width_(width > 0 ? width : 1280),
      osr_height_(height > 0 ? height : 800),
      initial_url_(std::move(initial_url)),
      initial_html_(std::move(initial_html)),
      on_closed_notify_(std::move(on_closed_notify)) {}

bool WvClient::OnProcessMessageReceived(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefProcessId source_process,
    CefRefPtr<CefProcessMessage> message) {
    (void)browser;
    (void)source_process;
    if (closing_.load(std::memory_order_acquire)) return false;

    const std::string name = message->GetName().ToString();
    if (name == "wv_ipc") {
        auto args = message->GetArgumentList();
        if (args && args->GetSize() >= 1) {
            std::string payload = args->GetString(0).ToString();
            std::string origin = frame ? frame->GetURL().ToString() : "";
            if (settings_.web_message_enabled && callbacks_.on_message) {
                callbacks_.on_message(owner_handle_, payload.c_str(), origin.c_str(), callbacks_.user_data);
            }
        }
        return true;
    }
    if (name == "wv_binary") {
        auto args = message->GetArgumentList();
        if (args && args->GetSize() >= 1 && settings_.web_message_enabled && callbacks_.on_binary_message) {
            CefRefPtr<CefBinaryValue> bin = args->GetBinary(0);
            if (bin && bin->GetSize() > 0) {
                std::vector<uint8_t> buf(bin->GetSize());
                bin->GetData(buf.data(), buf.size(), 0);
                std::string origin = frame ? frame->GetURL().ToString() : "";
                callbacks_.on_binary_message(owner_handle_, buf.data(), buf.size(), origin.c_str(), callbacks_.user_data);
            }
        }
        return true;
    }
    return false;
}

void WvClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
    CEF_REQUIRE_UI_THREAD();
    {
        std::lock_guard<std::mutex> lock(mu_);
        browser_ = browser;
        devtools_observer_ = new WvDevToolsObserver();
        devtools_registration_ = browser->GetHost()->AddDevToolsMessageObserver(devtools_observer_);
    }

    ready_.store(true, std::memory_order_release);

    if (!initial_html_.empty()) {
        std::string encoded = CefURIEncode(initial_html_, false).ToString();
        browser->GetMainFrame()->LoadURL("data:text/html;charset=utf-8," + encoded);
    }

    if (callbacks_.on_ready) {
        callbacks_.on_ready(owner_handle_, callbacks_.user_data);
    }
}

bool WvClient::DoClose(CefRefPtr<CefBrowser> browser) {
    (void)browser;
    return false;
}

void WvClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
    CEF_REQUIRE_UI_THREAD();
    (void)browser;
    ready_.store(false, std::memory_order_release);
    closing_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(mu_);
        devtools_registration_ = nullptr;
        devtools_observer_ = nullptr;
        browser_ = nullptr;
    }

    // Invoke on_close, then destroy host user_data after CEF completes teardown.
    WvCallbacks cbs_copy = callbacks_;
    std::memset(&callbacks_, 0, sizeof(callbacks_));

    if (cbs_copy.on_close) {
        cbs_copy.on_close(owner_handle_, cbs_copy.user_data);
    }
    if (cbs_copy.on_destroy_userdata && cbs_copy.user_data) {
        cbs_copy.on_destroy_userdata(cbs_copy.user_data);
    }
    if (on_closed_notify_) {
        auto notify = std::move(on_closed_notify_);
        on_closed_notify_ = nullptr;
        notify();
    }
}

bool WvClient::OnBeforePopup(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    int popup_id,
    const CefString& target_url,
    const CefString& target_frame_name,
    cef_window_open_disposition_t target_disposition,
    bool user_gesture,
    const CefPopupFeatures& popupFeatures,
    CefWindowInfo& windowInfo,
    CefRefPtr<CefClient>& client,
    CefBrowserSettings& settings,
    CefRefPtr<CefDictionaryValue>& extra_info,
    bool* no_javascript_access) {
    (void)browser; (void)frame; (void)popup_id; (void)target_frame_name;
    (void)target_disposition; (void)user_gesture; (void)popupFeatures;
    (void)windowInfo; (void)client; (void)settings; (void)extra_info; (void)no_javascript_access;

    if (callbacks_.on_new_window) {
        std::string url = target_url.ToString();
        return callbacks_.on_new_window(owner_handle_, url.c_str(), callbacks_.user_data);
    }
    return false;
}

void WvClient::OnTitleChange(CefRefPtr<CefBrowser> browser, const CefString& title) {
    (void)browser;
    std::string t = title.ToString();
    {
        std::lock_guard<std::mutex> lock(mu_);
        title_ = t;
    }
    if (callbacks_.on_title_changed) {
        callbacks_.on_title_changed(owner_handle_, t.c_str(), callbacks_.user_data);
    }
}

void WvClient::OnAddressChange(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const CefString& url) {
    (void)browser;
    if (!frame || !frame->IsMain()) return;
    std::string u = url.ToString();
    {
        std::lock_guard<std::mutex> lock(mu_);
        url_ = u;
    }
    if (callbacks_.on_url_changed) {
        callbacks_.on_url_changed(owner_handle_, u.c_str(), callbacks_.user_data);
    }
}

bool WvClient::OnConsoleMessage(
    CefRefPtr<CefBrowser> browser,
    cef_log_severity_t level,
    const CefString& message,
    const CefString& source,
    int line) {
    (void)browser;
    if (callbacks_.on_console) {
        std::string msg = message.ToString();
        std::string src = source.ToString();
        callbacks_.on_console(owner_handle_, static_cast<int32_t>(level), msg.c_str(), src.c_str(), line, callbacks_.user_data);
    }
    return false;
}

void WvClient::OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, TransitionType transition_type) {
    (void)browser;
    (void)transition_type;
    if (!frame) return;
    if (frame->IsMain() && callbacks_.on_load_start) {
        std::string u = frame->GetURL().ToString();
        callbacks_.on_load_start(owner_handle_, u.c_str(), callbacks_.user_data);
    }
}

void WvClient::OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) {
    (void)browser;
    if (!frame || !frame->IsMain()) return;
    if (callbacks_.on_load_end) {
        std::string u = frame->GetURL().ToString();
        callbacks_.on_load_end(owner_handle_, u.c_str(), httpStatusCode, callbacks_.user_data);
    }
}

bool WvClient::OnBeforeBrowse(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool user_gesture,
    bool is_redirect) {
    (void)browser;
    (void)user_gesture;
    if (!frame || !frame->IsMain()) return false;
    if (callbacks_.on_navigation_starting && request) {
        std::string u = request->GetURL().ToString();
        bool allow = callbacks_.on_navigation_starting(owner_handle_, u.c_str(), is_redirect, callbacks_.user_data);
        return !allow;
    }
    return false;
}

CefRefPtr<CefResourceRequestHandler> WvClient::GetResourceRequestHandler(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool is_navigation,
    bool is_download,
    const CefString& request_initiator,
    bool& disable_default_handling) {
    (void)browser; (void)frame; (void)request; (void)is_navigation;
    (void)is_download; (void)request_initiator; (void)disable_default_handling;
    return callbacks_.on_web_resource_requested ? this : nullptr;
}

CefResourceRequestHandler::ReturnValue WvClient::OnBeforeResourceLoad(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    CefRefPtr<CefCallback> callback) {
    (void)browser; (void)frame; (void)callback;
    if (callbacks_.on_web_resource_requested && request) {
        std::string url = request->GetURL().ToString();
        std::string method = request->GetMethod().ToString();
        const char* rtype = resource_type_name(request->GetResourceType());
        bool allow = callbacks_.on_web_resource_requested(
            owner_handle_, url.c_str(), method.c_str(), rtype, callbacks_.user_data);
        if (!allow) return RV_CANCEL;
    }
    return RV_CONTINUE;
}

void WvClient::OnRenderProcessTerminated(
    CefRefPtr<CefBrowser> browser,
    TerminationStatus status,
    int error_code,
    const CefString& error_string) {
    (void)browser;
    if (callbacks_.on_process_failed) {
        std::string reason = error_string.ToString();
        callbacks_.on_process_failed(
            owner_handle_,
            map_termination_status(status),
            error_code,
            reason.c_str(),
            callbacks_.user_data);
    }
}

bool WvClient::OnBeforeDownload(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefDownloadItem> download_item,
    const CefString& suggested_name,
    CefRefPtr<CefBeforeDownloadCallback> callback) {
    (void)browser;
    if (callbacks_.on_download && download_item) {
        char save_path[4096] = {0};
        std::string url = download_item->GetURL().ToString();
        std::string name = suggested_name.ToString();
        std::string mime = download_item->GetMimeType().ToString();
        bool allow = callbacks_.on_download(
            owner_handle_,
            url.c_str(),
            name.c_str(),
            mime.c_str(),
            download_item->GetTotalBytes(),
            save_path,
            sizeof(save_path),
            callbacks_.user_data);
        if (allow && save_path[0] != '\0') {
            callback->Continue(save_path, false);
        }
        return true;
    }
    return false;
}

void WvClient::OnDownloadUpdated(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefDownloadItem> download_item,
    CefRefPtr<CefDownloadItemCallback> callback) {
    (void)browser; (void)callback;
    if (callbacks_.on_download_progress && download_item) {
        std::string url = download_item->GetURL().ToString();
        callbacks_.on_download_progress(
            owner_handle_,
            url.c_str(),
            download_item->GetReceivedBytes(),
            download_item->GetTotalBytes(),
            download_item->IsComplete(),
            download_item->IsCanceled(),
            callbacks_.user_data);
    }
}

bool WvClient::OnRequestMediaAccessPermission(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    const CefString& requesting_origin,
    uint32_t requested_permissions,
    CefRefPtr<CefMediaAccessCallback> callback) {
    (void)browser; (void)frame;
    if (callbacks_.on_permission_requested) {
        std::string origin = requesting_origin.ToString();
        bool allow = callbacks_.on_permission_requested(
            owner_handle_, origin.c_str(), requested_permissions, callbacks_.user_data);
        if (allow) callback->Continue(requested_permissions);
        else callback->Cancel();
        return true;
    }
    return false;
}

bool WvClient::OnShowPermissionPrompt(
    CefRefPtr<CefBrowser> browser,
    uint64_t prompt_id,
    const CefString& requesting_origin,
    uint32_t requested_permissions,
    CefRefPtr<CefPermissionPromptCallback> callback) {
    (void)browser; (void)prompt_id;
    if (callbacks_.on_permission_requested) {
        std::string origin = requesting_origin.ToString();
        bool allow = callbacks_.on_permission_requested(
            owner_handle_, origin.c_str(), requested_permissions, callbacks_.user_data);
        callback->Continue(allow ? CEF_PERMISSION_RESULT_ACCEPT : CEF_PERMISSION_RESULT_DENY);
        return true;
    }
    return false;
}

void WvClient::OnBeforeContextMenu(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefContextMenuParams> params,
    CefRefPtr<CefMenuModel> model) {
    (void)browser; (void)frame; (void)params;
    if (!settings_.context_menu_enabled && model) {
        model->Clear();
    }
}

void WvClient::GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) {
    (void)browser;
    rect.x = 0;
    rect.y = 0;
    rect.width = osr_width_.load(std::memory_order_relaxed);
    rect.height = osr_height_.load(std::memory_order_relaxed);
}

void WvClient::OnPaint(
    CefRefPtr<CefBrowser> browser,
    PaintElementType type,
    const RectList& dirtyRects,
    const void* buffer,
    int width,
    int height) {
    (void)browser; (void)dirtyRects;
    if (type != PET_VIEW || !buffer || width <= 0 || height <= 0) return;

    size_t byte_count = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    {
        std::lock_guard<std::mutex> lock(frame_mu_);
        last_frame_.resize(byte_count);
        std::memcpy(last_frame_.data(), buffer, byte_count);
        frame_width_ = width;
        frame_height_ = height;
    }

    if (callbacks_.on_frame_paint) {
        callbacks_.on_frame_paint(owner_handle_, buffer, width, height, callbacks_.user_data);
    }
}

void WvClient::add_init_script(const std::string& script) {
    CefRefPtr<CefBrowser> b;
    {
        std::lock_guard<std::mutex> lock(mu_);
        init_scripts_.push_back(script);
        b = browser_;
    }
    if (b && b->GetMainFrame()) {
        CefRefPtr<CefProcessMessage> msg = CefProcessMessage::Create("wv_add_init_script");
        msg->GetArgumentList()->SetString(0, script);
        b->GetMainFrame()->SendProcessMessage(PID_RENDERER, msg);
    }
}

std::vector<std::string> WvClient::init_scripts() const {
    std::lock_guard<std::mutex> lock(mu_);
    return init_scripts_;
}

void WvClient::update_settings(const WvSettings& settings) {
    std::lock_guard<std::mutex> lock(mu_);
    settings_ = settings;
}

void WvClient::resize_osr(int width, int height) {
    if (width <= 0 || height <= 0) return;
    osr_width_.store(width, std::memory_order_relaxed);
    osr_height_.store(height, std::memory_order_relaxed);
    auto b = browser();
    if (b) {
        b->GetHost()->WasResized();
    }
}

bool WvClient::save_last_frame_png(const std::string& path) const {
    std::lock_guard<std::mutex> lock(frame_mu_);
    if (last_frame_.empty() || frame_width_ <= 0 || frame_height_ <= 0) return false;
    return write_bgra_as_png(last_frame_.data(), frame_width_, frame_height_, path);
}

void WvClient::cdp_call(
    const std::string& method,
    const std::string& params_json,
    WvDevToolsObserver::Callback cb) {
    CefRefPtr<CefBrowser> b;
    CefRefPtr<WvDevToolsObserver> obs;
    {
        std::lock_guard<std::mutex> lock(mu_);
        b = browser_;
        obs = devtools_observer_;
    }
    if (!b || !obs) {
        if (cb) cb(false, R"({"error":"browser not ready"})");
        return;
    }
    int msg_id = obs->next_id();
    if (cb) obs->register_callback(msg_id, std::move(cb));

    CefRefPtr<CefDictionaryValue> params;
    if (!params_json.empty()) {
        CefRefPtr<CefValue> val = CefParseJSON(params_json, JSON_PARSER_RFC);
        if (val && val->GetType() == VTYPE_DICTIONARY) {
            params = val->GetDictionary();
        }
    }
    b->GetHost()->ExecuteDevToolsMethod(msg_id, method, params);
}

std::string WvClient::current_url() const {
    std::lock_guard<std::mutex> lock(mu_);
    return url_;
}

std::string WvClient::current_title() const {
    std::lock_guard<std::mutex> lock(mu_);
    return title_;
}

}  // namespace wv
