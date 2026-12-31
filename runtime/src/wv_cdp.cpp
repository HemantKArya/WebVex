#include "wv_cdp.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <png.h>
#include <vector>

namespace wv {

bool write_bytes_to_file(const void* data, size_t size, const std::string& path) {
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return ofs.good();
}

bool write_bgra_as_png(const void* bgra, int width, int height, const std::string& path) {
    if (!bgra || width <= 0 || height <= 0) return false;

    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;

    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) {
        std::fclose(fp);
        return false;
    }

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, nullptr);
        std::fclose(fp);
        return false;
    }

    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_write_struct(&png_ptr, &info_ptr);
        std::fclose(fp);
        return false;
    }

    png_init_io(png_ptr, fp);
    png_set_IHDR(
        png_ptr,
        info_ptr,
        static_cast<png_uint_32>(width),
        static_cast<png_uint_32>(height),
        8,
        PNG_COLOR_TYPE_RGB_ALPHA,
        PNG_INTERLACE_NONE,
        PNG_COMPRESSION_TYPE_DEFAULT,
        PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png_ptr, info_ptr);

    // Convert BGRA -> RGBA row by row
    const uint8_t* src = static_cast<const uint8_t*>(bgra);
    std::vector<uint8_t> row(static_cast<size_t>(width) * 4);
    for (int y = 0; y < height; ++y) {
        const uint8_t* srow = src + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
        for (int x = 0; x < width; ++x) {
            row[static_cast<size_t>(x) * 4 + 0] = srow[static_cast<size_t>(x) * 4 + 2];
            row[static_cast<size_t>(x) * 4 + 1] = srow[static_cast<size_t>(x) * 4 + 1];
            row[static_cast<size_t>(x) * 4 + 2] = srow[static_cast<size_t>(x) * 4 + 0];
            row[static_cast<size_t>(x) * 4 + 3] = srow[static_cast<size_t>(x) * 4 + 3];
        }
        png_write_row(png_ptr, row.data());
    }

    png_write_end(png_ptr, nullptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    std::fclose(fp);
    return true;
}

void WvDevToolsObserver::register_callback(int msg_id, Callback cb) {
    std::lock_guard<std::mutex> lock(mu_);
    callbacks_[msg_id] = std::move(cb);
}

void WvDevToolsObserver::OnDevToolsMethodResult(
    CefRefPtr<CefBrowser> browser,
    int message_id,
    bool success,
    const void* result,
    size_t result_size) {
    (void)browser;
    Callback cb;
    {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = callbacks_.find(message_id);
        if (it == callbacks_.end()) return;
        cb = std::move(it->second);
        callbacks_.erase(it);
    }
    if (cb) {
        std::string payload;
        if (result && result_size > 0) {
            payload.assign(static_cast<const char*>(result), result_size);
        }
        cb(success, payload);
    }
}

}  // namespace wv
