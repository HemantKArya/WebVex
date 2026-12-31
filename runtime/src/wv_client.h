#pragma once

#include "webvex.h"
#include "wv_cdp.h"

#include "include/cef_client.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_display_handler.h"
#include "include/cef_download_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_permission_handler.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace wv {

class WvClient : public CefClient,
                 public CefLifeSpanHandler,
                 public CefDisplayHandler,
                 public CefLoadHandler,
                 public CefRequestHandler,
                 public CefResourceRequestHandler,
                 public CefDownloadHandler,
                 public CefPermissionHandler,
                 public CefRenderHandler,
                 public CefContextMenuHandler {
public:
    WvClient(
        WvWebView* owner_handle,
        const WvCallbacks& callbacks,
        const WvSettings& settings,
        bool headless_osr,
        int width,
        int height,
        std::string initial_url,
        std::string initial_html,
        std::function<void()> on_closed_notify);

    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    CefRefPtr<CefDownloadHandler> GetDownloadHandler() override { return this; }
    CefRefPtr<CefPermissionHandler> GetPermissionHandler() override { return this; }
    CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return headless_osr_ ? this : nullptr; }

    bool OnProcessMessageReceived(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefProcessId source_process,
        CefRefPtr<CefProcessMessage> message) override;

    // CefLifeSpanHandler
    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
    bool DoClose(CefRefPtr<CefBrowser> browser) override;
    void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;
    bool OnBeforePopup(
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
        bool* no_javascript_access) override;

    // CefDisplayHandler
    void OnTitleChange(CefRefPtr<CefBrowser> browser, const CefString& title) override;
    void OnAddressChange(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const CefString& url) override;
    bool OnConsoleMessage(
        CefRefPtr<CefBrowser> browser,
        cef_log_severity_t level,
        const CefString& message,
        const CefString& source,
        int line) override;

    // CefLoadHandler
    void OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, TransitionType transition_type) override;
    void OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) override;

    // CefRequestHandler
    bool OnBeforeBrowse(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        bool user_gesture,
        bool is_redirect) override;
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        bool is_navigation,
        bool is_download,
        const CefString& request_initiator,
        bool& disable_default_handling) override;
    void OnRenderProcessTerminated(
        CefRefPtr<CefBrowser> browser,
        TerminationStatus status,
        int error_code,
        const CefString& error_string) override;

    // CefResourceRequestHandler (WebResourceRequested parity)
    ReturnValue OnBeforeResourceLoad(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        CefRefPtr<CefCallback> callback) override;

    // CefDownloadHandler
    bool OnBeforeDownload(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefDownloadItem> download_item,
        const CefString& suggested_name,
        CefRefPtr<CefBeforeDownloadCallback> callback) override;
    void OnDownloadUpdated(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefDownloadItem> download_item,
        CefRefPtr<CefDownloadItemCallback> callback) override;

    // CefPermissionHandler
    bool OnRequestMediaAccessPermission(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        const CefString& requesting_origin,
        uint32_t requested_permissions,
        CefRefPtr<CefMediaAccessCallback> callback) override;
    bool OnShowPermissionPrompt(
        CefRefPtr<CefBrowser> browser,
        uint64_t prompt_id,
        const CefString& requesting_origin,
        uint32_t requested_permissions,
        CefRefPtr<CefPermissionPromptCallback> callback) override;

    // CefContextMenuHandler
    void OnBeforeContextMenu(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefContextMenuParams> params,
        CefRefPtr<CefMenuModel> model) override;

    // CefRenderHandler (OSR)
    void GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) override;
    void OnPaint(
        CefRefPtr<CefBrowser> browser,
        PaintElementType type,
        const RectList& dirtyRects,
        const void* buffer,
        int width,
        int height) override;

    // Host actions
    CefRefPtr<CefBrowser> browser() const {
        std::lock_guard<std::mutex> lock(mu_);
        return browser_;
    }
    bool is_ready() const { return ready_.load(std::memory_order_acquire); }
    void mark_closing() {
        closing_.store(true, std::memory_order_release);
        // The owning WvWebView is freed right after rt_webview_destroy(); never hand it to callbacks again.
        owner_handle_.store(nullptr, std::memory_order_release);
    }
    void add_init_script(const std::string& script);
    std::vector<std::string> init_scripts() const;
    void update_settings(const WvSettings& settings);
    void resize_osr(int width, int height);
    bool save_last_frame_png(const std::string& path) const;
    void cdp_call(const std::string& method, const std::string& params_json, WvDevToolsObserver::Callback cb);
    std::string current_url() const;
    std::string current_title() const;
    bool is_osr() const { return headless_osr_; }

private:
    std::atomic<WvWebView*> owner_handle_;
    WvCallbacks callbacks_;
    WvSettings settings_;
    bool headless_osr_;
    std::atomic<int> osr_width_;
    std::atomic<int> osr_height_;
    std::string initial_url_;
    std::string initial_html_;
    std::function<void()> on_closed_notify_;

    mutable std::mutex mu_;
    CefRefPtr<CefBrowser> browser_;
    CefRefPtr<WvDevToolsObserver> devtools_observer_;
    CefRefPtr<CefRegistration> devtools_registration_;
    std::vector<std::string> init_scripts_;
    std::string url_;
    std::string title_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> closing_{false};

    mutable std::mutex frame_mu_;
    std::vector<uint8_t> last_frame_;
    int frame_width_ = 0;
    int frame_height_ = 0;

    IMPLEMENT_REFCOUNTING(WvClient);
};

}  // namespace wv
