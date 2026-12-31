#pragma once

#include "webvex.h"
#include "include/cef_scheme.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace wv {

struct SchemeEntry {
    WvSchemeHandlerFn handler = nullptr;
    WvSchemeHandlerExFn handler_ex = nullptr;
    void* user_data = nullptr;
};

class SchemeRegistry {
public:
    void register_scheme(const std::string& scheme, WvSchemeHandlerFn handler, void* user_data);
    void register_scheme_ex(const std::string& scheme, WvSchemeHandlerExFn handler, void* user_data);
    void set_virtual_host(const std::string& host, const std::string& folder_path);
    bool lookup_scheme(const std::string& scheme, SchemeEntry& out) const;
    bool lookup_virtual_host(const std::string& host, std::string& out_folder) const;
    void clear();

private:
    mutable std::mutex mu_;
    std::unordered_map<std::string, SchemeEntry> schemes_;
    std::unordered_map<std::string, std::string> virtual_hosts_;
};

std::string guess_mime_type(const std::string& path);
bool is_path_within_base(const std::string& target_canonical, const std::string& base_canonical);

class WvSchemeHandlerFactory : public CefSchemeHandlerFactory {
public:
    explicit WvSchemeHandlerFactory(std::shared_ptr<SchemeRegistry> registry)
        : registry_(std::move(registry)) {}

    CefRefPtr<CefResourceHandler> Create(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        const CefString& scheme_name,
        CefRefPtr<CefRequest> request) override;

private:
    std::shared_ptr<SchemeRegistry> registry_;
    IMPLEMENT_REFCOUNTING(WvSchemeHandlerFactory);
};

}  // namespace wv
