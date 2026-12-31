#pragma once

#include "webvex.h"
#include "include/cef_devtools_message_observer.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

namespace wv {

bool write_bgra_as_png(const void* bgra, int width, int height, const std::string& path);
bool write_bytes_to_file(const void* data, size_t size, const std::string& path);

class WvDevToolsObserver : public CefDevToolsMessageObserver {
public:
    using Callback = std::function<void(bool success, const std::string& json)>;

    int next_id() { return next_id_.fetch_add(1, std::memory_order_relaxed); }

    void register_callback(int msg_id, Callback cb);

    void OnDevToolsMethodResult(
        CefRefPtr<CefBrowser> browser,
        int message_id,
        bool success,
        const void* result,
        size_t result_size) override;

private:
    std::atomic<int> next_id_{1};
    std::mutex mu_;
    std::unordered_map<int, Callback> callbacks_;

    IMPLEMENT_REFCOUNTING(WvDevToolsObserver);
};

}  // namespace wv
