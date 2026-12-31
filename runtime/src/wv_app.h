#pragma once

#include "webvex.h"
#include "wv_scheme.h"
#include "include/cef_app.h"

#include <memory>
#include <string>

namespace wv {

struct EnvConfig {
    bool headless_osr = false;
    bool disable_gpu_sandbox = false;  /* Chromium sandbox enabled by default. */
    bool software_gl = false;
    bool ignore_cert_errors = false;
    std::string app_id;
    std::string user_agent;
    std::string extra_switches;
    std::string trusted_origins;
};

class WvApp : public CefApp, public CefBrowserProcessHandler {
public:
    WvApp(EnvConfig cfg, std::shared_ptr<SchemeRegistry> registry)
        : cfg_(std::move(cfg)), registry_(std::move(registry)) {}

    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }

    void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) override;
    void OnBeforeCommandLineProcessing(
        const CefString& process_type,
        CefRefPtr<CefCommandLine> command_line) override;
    void OnContextInitialized() override;

private:
    EnvConfig cfg_;
    std::shared_ptr<SchemeRegistry> registry_;
    IMPLEMENT_REFCOUNTING(WvApp);
};

}  // namespace wv
