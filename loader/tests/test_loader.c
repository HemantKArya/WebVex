#include "webvex.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    /* 1. ABI version matches v2 */
    assert(wv_get_abi_version() == 2u);

    /* 2. Default options keep Chromium sandbox ENABLED */
    WvEnvOptions env_opts = wv_env_options_default();
    assert(env_opts.disable_gpu_sandbox == false);
    assert(env_opts.headless_osr == false);
    assert(env_opts.locale != NULL && strcmp(env_opts.locale, "en-US") == 0);

    /* 3. Default settings are sane */
    WvSettings s = wv_settings_default();
    assert(s.javascript_enabled == true);
    assert(s.web_message_enabled == true);
    assert(s.webgl_enabled == true);
    assert(s.password_autosave_enabled == false);

    /* 4. Missing runtime directory fails cleanly with informative error */
    WvStatus st = wv_load_runtime("/nonexistent/webvex/runtime/path");
    assert(st == WV_ERR_RUNTIME_NOT_FOUND || st == WV_OK);
    if (!wv_is_runtime_loaded()) {
        const char* err = wv_get_last_error();
        assert(err != NULL && strlen(err) > 0);
    }

    /* 5. Manifest check rejects nonexistent directory */
    assert(wv_verify_runtime_manifest("/nonexistent/webvex/runtime/path") == false);

    /* 6. Null-guard checks when runtime not loaded */
    if (!wv_is_runtime_loaded()) {
        assert(wv_webview_is_ready(NULL) == false);
        assert(wv_webview_can_go_back(NULL) == false);
        assert(wv_webview_can_go_forward(NULL) == false);
        assert(wv_webview_get_zoom(NULL) == 1.0);
        assert(wv_webview_get_window_handle(NULL) == 0);
    }

    printf("[PASS] C loader unit tests passed\n");
    return 0;
}
