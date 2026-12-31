#include "wv_app.h"
#include "wv_scheme.h"

#include "include/cef_browser.h"
#include "include/cef_scheme.h"

#include <cstdlib>
#include <sstream>

namespace wv {

void WvApp::OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) {
    // Removed CEF_SCHEME_OPTION_CSP_BYPASSING for production security parity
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

void WvApp::OnBeforeCommandLineProcessing(
    const CefString& process_type,
    CefRefPtr<CefCommandLine> command_line) {
    (void)process_type;

    command_line->AppendSwitch("disable-dev-shm-usage");
    command_line->AppendSwitch("disable-background-timer-throttling");
    command_line->AppendSwitch("disable-renderer-backgrounding");
    command_line->AppendSwitch("enable-webgl");
    command_line->AppendSwitch("ignore-gpu-blocklist");
    command_line->AppendSwitchWithValue("autoplay-policy", "no-user-gesture-required");
    command_line->AppendSwitchWithValue("password-store", "basic");
    command_line->AppendSwitch("use-mock-keychain");

    // Sandbox enabled by default on desktop Linux; opt out explicitly for CI/containers.
    const char* env_no_sandbox = std::getenv("WEBVEX_NO_SANDBOX");
    bool no_sandbox = cfg_.disable_gpu_sandbox || (env_no_sandbox && std::string(env_no_sandbox) == "1");
    if (no_sandbox) {
        command_line->AppendSwitch("no-sandbox");
        command_line->AppendSwitch("disable-gpu-sandbox");
        // Without the sandbox the zygote adds nothing, and zygote-forked children abort with
        // "stack smashing detected" during teardown (stack-guard change on fork). Exec helpers instead.
        command_line->AppendSwitch("no-zygote");
    }

    // Universal Linux Ozone platform selection: x11 | wayland | headless | auto
    const char* ozone_env = std::getenv("WEBVEX_OZONE");
    std::string ozone = ozone_env ? ozone_env : "auto";
    const char* wayland_dpy = std::getenv("WAYLAND_DISPLAY");
    const char* x11_dpy = std::getenv("DISPLAY");
    bool has_wayland = wayland_dpy && wayland_dpy[0] != '\0';
    bool has_x11 = x11_dpy && x11_dpy[0] != '\0';

    if (ozone == "headless" || (ozone == "auto" && cfg_.headless_osr && !has_x11 && !has_wayland)) {
        // Pure headless Chromium without Xvfb or a display compositor.
        command_line->AppendSwitchWithValue("ozone-platform", "headless");
    } else if (ozone == "wayland" || (ozone == "auto" && has_wayland && !has_x11)) {
        command_line->AppendSwitchWithValue("ozone-platform", "wayland");
        command_line->AppendSwitchWithValue("enable-features", "UseOzonePlatform");
    } else if (ozone == "x11") {
        command_line->AppendSwitchWithValue("ozone-platform", "x11");
    }

    const char* env_swgl = std::getenv("WEBVEX_SOFTWARE_GL");
    bool use_swgl = cfg_.software_gl || cfg_.headless_osr || (env_swgl && std::string(env_swgl) == "1");
    if (use_swgl) {
        command_line->AppendSwitchWithValue("use-gl", "angle");
        command_line->AppendSwitchWithValue("use-angle", "swiftshader-webgl");
        command_line->AppendSwitch("enable-unsafe-swiftshader");
    }

    if (cfg_.ignore_cert_errors) {
        command_line->AppendSwitch("ignore-certificate-errors");
    }

    if (!cfg_.extra_switches.empty()) {
        std::istringstream iss(cfg_.extra_switches);
        std::string tok;
        while (iss >> tok) {
            if (tok.rfind("--", 0) == 0) tok = tok.substr(2);
            auto eq = tok.find('=');
            if (eq != std::string::npos) {
                command_line->AppendSwitchWithValue(tok.substr(0, eq), tok.substr(eq + 1));
            } else {
                command_line->AppendSwitch(tok);
            }
        }
    }
}

void WvApp::OnContextInitialized() {
    CefRefPtr<CefSchemeHandlerFactory> factory = new WvSchemeHandlerFactory(registry_);
    CefRegisterSchemeHandlerFactory("webvex", "", factory);
    CefRegisterSchemeHandlerFactory("tauri", "", factory);
    CefRegisterSchemeHandlerFactory("app", "", factory);
    CefRegisterSchemeHandlerFactory("wv", "", factory);
}

}  // namespace wv
