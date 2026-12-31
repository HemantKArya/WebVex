#include "wv_scheme.h"

#include "include/cef_parser.h"
#include "include/cef_resource_handler.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace wv {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string json_escape(const std::string& s) {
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

std::string headers_to_json(const CefRequest::HeaderMap& map) {
    std::string json = "{";
    bool first = true;
    for (const auto& kv : map) {
        if (!first) json += ",";
        first = false;
        json += "\"" + json_escape(kv.first.ToString()) + "\":\"" + json_escape(kv.second.ToString()) + "\"";
    }
    json += "}";
    return json;
}

bool parse_range_header(const std::string& range_hdr, size_t total, size_t& out_start, size_t& out_end) {
    if (total == 0) return false;
    std::string lower = to_lower(range_hdr);
    if (lower.rfind("bytes=", 0) != 0) return false;
    std::string spec = lower.substr(6);
    auto comma = spec.find(',');
    if (comma != std::string::npos) spec = spec.substr(0, comma);
    auto dash = spec.find('-');
    if (dash == std::string::npos) return false;
    std::string s_start = spec.substr(0, dash);
    std::string s_end = spec.substr(dash + 1);
    try {
        if (s_start.empty() && !s_end.empty()) {
            size_t suffix = std::stoull(s_end);
            if (suffix == 0) return false;
            out_start = suffix >= total ? 0 : (total - suffix);
            out_end = total - 1;
            return true;
        }
        size_t start = std::stoull(s_start);
        if (start >= total) return false;
        size_t end = s_end.empty() ? (total - 1) : std::min<size_t>(static_cast<size_t>(std::stoull(s_end)), total - 1);
        if (end < start) return false;
        out_start = start;
        out_end = end;
        return true;
    } catch (...) {
        return false;
    }
}

class MemoryResourceHandler : public CefResourceHandler {
public:
    MemoryResourceHandler(
        int status_code,
        std::string content_type,
        std::vector<uint8_t> data,
        std::string extra_headers = {},
        std::string request_origin = {})
        : status_code_(status_code),
          content_type_(std::move(content_type)),
          data_(std::move(data)),
          extra_headers_(std::move(extra_headers)),
          request_origin_(std::move(request_origin)) {}

    bool Open(CefRefPtr<CefRequest> request, bool& handle_request, CefRefPtr<CefCallback> callback) override {
        (void)callback;
        if (request && status_code_ == 200 && !data_.empty()) {
            CefString range = request->GetHeaderByName("Range");
            if (!range.empty()) {
                size_t rstart = 0, rend = 0;
                if (parse_range_header(range.ToString(), data_.size(), rstart, rend)) {
                    total_size_ = data_.size();
                    range_start_ = rstart;
                    range_end_ = rend;
                    offset_ = rstart;
                    is_partial_ = true;
                    status_code_ = 206;
                }
            }
        }
        handle_request = true;
        return true;
    }

    void GetResponseHeaders(
        CefRefPtr<CefResponse> response,
        int64_t& response_length,
        CefString& redirectUrl) override {
        (void)redirectUrl;
        response->SetStatus(status_code_);
        response->SetMimeType(content_type_);
        CefResponse::HeaderMap headers;
        headers.insert({"Accept-Ranges", "bytes"});
        headers.insert({"X-Content-Type-Options", "nosniff"});

        // Only echo same-origin / custom-scheme CORS headers (no blind wildcard '*')
        if (!request_origin_.empty() &&
            (request_origin_.rfind("tauri://", 0) == 0 ||
             request_origin_.rfind("webvex://", 0) == 0 ||
             request_origin_.rfind("app://", 0) == 0 ||
             request_origin_.rfind("wv://", 0) == 0)) {
            headers.insert({"Access-Control-Allow-Origin", request_origin_});
            headers.insert({"Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS"});
            headers.insert({"Access-Control-Allow-Headers", "Content-Type, Authorization, X-Requested-With"});
            headers.insert({"Vary", "Origin"});
        }

        if (is_partial_) {
            std::string cr = "bytes " + std::to_string(range_start_) + "-" +
                             std::to_string(range_end_) + "/" + std::to_string(total_size_);
            headers.insert({"Content-Range", cr});
            response_length = static_cast<int64_t>(range_end_ - range_start_ + 1);
        } else {
            response_length = static_cast<int64_t>(data_.size());
        }

        if (!extra_headers_.empty()) {
            size_t pos = 0;
            while (pos < extra_headers_.size()) {
                size_t end = extra_headers_.find('\n', pos);
                if (end == std::string::npos) end = extra_headers_.size();
                std::string line = extra_headers_.substr(pos, end - pos);
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    std::string k = line.substr(0, colon);
                    std::string v = line.substr(colon + 1);
                    while (!v.empty() && v.front() == ' ') v.erase(v.begin());
                    headers.insert({k, v});
                }
                pos = end + 1;
            }
        }
        response->SetHeaderMap(headers);
    }

    bool Skip(int64_t bytes_to_skip, int64_t& bytes_skipped, CefRefPtr<CefResourceSkipCallback> callback) override {
        (void)callback;
        if (bytes_to_skip <= 0) {
            bytes_skipped = 0;
            return true;
        }
        size_t limit = is_partial_ ? (range_end_ + 1) : data_.size();
        size_t avail = offset_ < limit ? (limit - offset_) : 0;
        size_t to_skip = std::min(static_cast<size_t>(bytes_to_skip), avail);
        offset_ += to_skip;
        bytes_skipped = static_cast<int64_t>(to_skip);
        return to_skip > 0;
    }

    bool Read(
        void* data_out,
        int bytes_to_read,
        int& bytes_read,
        CefRefPtr<CefResourceReadCallback> callback) override {
        (void)callback;
        size_t limit = is_partial_ ? (range_end_ + 1) : data_.size();
        if (offset_ >= limit) {
            bytes_read = 0;
            return false;
        }
        size_t remaining = limit - offset_;
        size_t to_copy = std::min(static_cast<size_t>(bytes_to_read), remaining);
        std::memcpy(data_out, data_.data() + offset_, to_copy);
        offset_ += to_copy;
        bytes_read = static_cast<int>(to_copy);
        return true;
    }

    void Cancel() override {}

private:
    int status_code_;
    std::string content_type_;
    std::vector<uint8_t> data_;
    std::string extra_headers_;
    std::string request_origin_;
    size_t offset_ = 0;
    bool is_partial_ = false;
    size_t range_start_ = 0;
    size_t range_end_ = 0;
    size_t total_size_ = 0;

    IMPLEMENT_REFCOUNTING(MemoryResourceHandler);
};

}  // namespace

void SchemeRegistry::register_scheme(const std::string& scheme, WvSchemeHandlerFn handler, void* user_data) {
    std::lock_guard<std::mutex> lock(mu_);
    schemes_[to_lower(scheme)] = SchemeEntry{handler, nullptr, user_data};
}

void SchemeRegistry::register_scheme_ex(const std::string& scheme, WvSchemeHandlerExFn handler, void* user_data) {
    std::lock_guard<std::mutex> lock(mu_);
    schemes_[to_lower(scheme)] = SchemeEntry{nullptr, handler, user_data};
}

void SchemeRegistry::set_virtual_host(const std::string& host, const std::string& folder_path) {
    std::lock_guard<std::mutex> lock(mu_);
    std::filesystem::path p(folder_path);
    std::error_code ec;
    auto canon = std::filesystem::weakly_canonical(p, ec);
    virtual_hosts_[to_lower(host)] = ec ? folder_path : canon.string();
}

bool SchemeRegistry::lookup_scheme(const std::string& scheme, SchemeEntry& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = schemes_.find(to_lower(scheme));
    if (it == schemes_.end()) return false;
    out = it->second;
    return true;
}

bool SchemeRegistry::lookup_virtual_host(const std::string& host, std::string& out_folder) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = virtual_hosts_.find(to_lower(host));
    if (it == virtual_hosts_.end()) return false;
    out_folder = it->second;
    return true;
}

void SchemeRegistry::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    schemes_.clear();
    virtual_hosts_.clear();
}

bool is_path_within_base(const std::string& target_canonical, const std::string& base_canonical) {
    if (base_canonical.empty()) return false;
    std::string base = base_canonical;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    if (target_canonical == base) return true;
    if (base == "/") return !target_canonical.empty() && target_canonical.front() == '/';
    return target_canonical.size() > base.size() &&
           target_canonical.compare(0, base.size(), base) == 0 &&
           target_canonical[base.size()] == '/';
}

std::string guess_mime_type(const std::string& path) {
    std::string lower = to_lower(path);
    auto ends_with = [&](const char* suffix) {
        size_t slen = std::strlen(suffix);
        return lower.size() >= slen && lower.compare(lower.size() - slen, slen, suffix) == 0;
    };
    if (ends_with(".html") || ends_with(".htm")) return "text/html";
    if (ends_with(".css")) return "text/css";
    if (ends_with(".js") || ends_with(".mjs")) return "application/javascript";
    if (ends_with(".json") || ends_with(".map")) return "application/json";
    if (ends_with(".svg")) return "image/svg+xml";
    if (ends_with(".png")) return "image/png";
    if (ends_with(".jpg") || ends_with(".jpeg")) return "image/jpeg";
    if (ends_with(".webp")) return "image/webp";
    if (ends_with(".gif")) return "image/gif";
    if (ends_with(".ico")) return "image/x-icon";
    if (ends_with(".wasm")) return "application/wasm";
    if (ends_with(".woff2")) return "font/woff2";
    if (ends_with(".woff")) return "font/woff";
    if (ends_with(".ttf")) return "font/ttf";
    if (ends_with(".mp4")) return "video/mp4";
    if (ends_with(".webm")) return "video/webm";
    if (ends_with(".mp3")) return "audio/mpeg";
    if (ends_with(".ogg")) return "audio/ogg";
    if (ends_with(".wav")) return "audio/wav";
    if (ends_with(".pdf")) return "application/pdf";
    if (ends_with(".txt") || ends_with(".md")) return "text/plain";
    return "application/octet-stream";
}

CefRefPtr<CefResourceHandler> WvSchemeHandlerFactory::Create(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    const CefString& scheme_name,
    CefRefPtr<CefRequest> request) {
    (void)browser;
    (void)frame;

    std::string url = request->GetURL().ToString();
    std::string method = request->GetMethod().ToString();
    std::string scheme = to_lower(scheme_name.ToString());
    std::string req_origin = request->GetHeaderByName("Origin").ToString();

    CefURLParts parts;
    CefParseURL(url, parts);
    std::string host = to_lower(CefString(&parts.host).ToString());
    std::string path = CefString(&parts.path).ToString();

    if (method == "OPTIONS") {
        return new MemoryResourceHandler(204, "text/plain", {}, {}, req_origin);
    }

    // 1. Virtual host mapping (strict component-boundary path check!)
    std::string mapped_folder;
    if (registry_ && registry_->lookup_virtual_host(host, mapped_folder)) {
        std::string rel = path;
        if (rel.empty() || rel == "/") rel = "/index.html";
        while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());

        std::filesystem::path base(mapped_folder);
        std::error_code ec;
        std::filesystem::path target = std::filesystem::weakly_canonical(base / rel, ec);
        if (!ec && is_path_within_base(target.string(), base.string())) {
            if (std::filesystem::is_directory(target, ec)) {
                target /= "index.html";
            }
            if (std::filesystem::is_regular_file(target, ec) &&
                is_path_within_base(target.string(), base.string())) {
                std::ifstream ifs(target, std::ios::binary | std::ios::ate);
                if (ifs) {
                    std::streamsize sz = ifs.tellg();
                    ifs.seekg(0, std::ios::beg);
                    std::vector<uint8_t> buf(static_cast<size_t>(std::max<std::streamsize>(0, sz)));
                    if (sz > 0) ifs.read(reinterpret_cast<char*>(buf.data()), sz);
                    return new MemoryResourceHandler(
                        200,
                        guess_mime_type(target.string()),
                        std::move(buf),
                        {},
                        req_origin);
                }
            }
        }
    }

    // 2. Custom scheme callback handler (legacy or extended with headers + body)
    SchemeEntry custom_entry;
    if (registry_ && registry_->lookup_scheme(scheme, custom_entry)) {
        WvSchemeResponse resp{};
        bool handled = false;
        if (custom_entry.handler_ex) {
            CefRequest::HeaderMap hmap;
            request->GetHeaderMap(hmap);
            std::string hjson = headers_to_json(hmap);
            std::vector<uint8_t> body;
            if (auto post_data = request->GetPostData()) {
                CefPostData::ElementVector elems;
                post_data->GetElements(elems);
                for (auto& el : elems) {
                    if (el->GetType() == PDE_TYPE_BYTES) {
                        size_t n = el->GetBytesCount();
                        size_t off = body.size();
                        body.resize(off + n);
                        el->GetBytes(n, body.data() + off);
                    }
                }
            }
            WvSchemeRequest sreq{};
            sreq.url = url.c_str();
            sreq.method = method.c_str();
            sreq.headers_json = hjson.c_str();
            sreq.body = body.empty() ? nullptr : body.data();
            sreq.body_len = body.size();
            handled = custom_entry.handler_ex(&sreq, custom_entry.user_data, &resp);
        } else if (custom_entry.handler) {
            handled = custom_entry.handler(url.c_str(), method.c_str(), custom_entry.user_data, &resp);
        }

        if (handled) {
            std::vector<uint8_t> bytes;
            if (resp.data && resp.data_len > 0) {
                bytes.assign(resp.data, resp.data + resp.data_len);
            }
            std::string ctype = resp.content_type ? resp.content_type : "application/octet-stream";
            auto semi = ctype.find(';');
            if (semi != std::string::npos) ctype = ctype.substr(0, semi);
            std::string headers = resp.extra_headers ? resp.extra_headers : "";
            int status = resp.status_code > 0 ? resp.status_code : 200;
            if (resp.free_fn) resp.free_fn(resp.free_ctx);
            return new MemoryResourceHandler(status, std::move(ctype), std::move(bytes), std::move(headers), req_origin);
        }
    }

    const std::string not_found = "WebVex: Resource not found: " + url;
    return new MemoryResourceHandler(
        404,
        "text/plain",
        std::vector<uint8_t>(not_found.begin(), not_found.end()),
        {},
        req_origin);
}

}  // namespace wv
