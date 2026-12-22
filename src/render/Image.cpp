#include "render/Image.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cstring>

// The stb copies SFML 2.6 vendors (copied byte for byte into src/render/stb/ from SFML
// 2.6.x extlibs/headers/stb_image, #731), with SFML's configuration (none). Static: these
// symbols stay in this translation unit. This is the engine's only image decoder and encoder,
// desktop and web.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "render/stb/stb_image.h"
#include "render/stb/stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace mcrf {

Image::Image(Vector2u size, Color fill) {
    if (size.x == 0 || size.y == 0) return;
    pixels_.resize(std::size_t(size.x) * size.y * 4);
    for (std::size_t i = 0; i < pixels_.size(); i += 4) {
        pixels_[i] = fill.r;
        pixels_[i + 1] = fill.g;
        pixels_[i + 2] = fill.b;
        pixels_[i + 3] = fill.a;
    }
    size_ = size;
}

Image::Image(Vector2u size, const std::uint8_t* rgba) {
    if (!rgba || size.x == 0 || size.y == 0) return;
    pixels_.assign(rgba, rgba + std::size_t(size.x) * size.y * 4);
    size_ = size;
}

namespace {
// stbi_load* as SFML's ImageLoader calls it: forced to 4 channels.
bool adopt(unsigned char* ptr, int w, int h, Vector2u& size, std::vector<std::uint8_t>& pixels,
           std::string* error) {
    if (!ptr) {
        if (error) *error = stbi_failure_reason() ? stbi_failure_reason() : "unknown reason";
        return false;
    }
    std::vector<std::uint8_t> px(ptr, ptr + std::size_t(w) * h * 4);
    stbi_image_free(ptr);
    pixels.swap(px);
    size = Vector2u(unsigned(w), unsigned(h));
    return true;
}
} // namespace

bool Image::loadFromFile(const std::string& path, std::string* error) {
    int w = 0, h = 0, channels = 0;
    unsigned char* ptr = stbi_load(path.c_str(), &w, &h, &channels, STBI_rgb_alpha);
    return adopt(ptr, w, h, size_, pixels_, error);
}

bool Image::loadFromMemory(const void* data, std::size_t size, std::string* error) {
    if (!data || size == 0) {
        if (error) *error = "no data";
        return false;
    }
    int w = 0, h = 0, channels = 0;
    unsigned char* ptr = stbi_load_from_memory(static_cast<const unsigned char*>(data),
                                               static_cast<int>(size), &w, &h, &channels,
                                               STBI_rgb_alpha);
    return adopt(ptr, w, h, size_, pixels_, error);
}

bool Image::saveToFile(const std::string& path, std::string* error) const {
    if (empty()) {
        if (error) *error = "the image is empty";
        return false;
    }
    const std::size_t dot = path.find_last_of('.');
    std::string ext = dot != std::string::npos ? path.substr(dot + 1) : "";
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const int w = int(size_.x), h = int(size_.y);
    const std::uint8_t* px = pixels_.data();
    errno = 0;
    int ok = 0;
    if (ext == "png") ok = stbi_write_png(path.c_str(), w, h, 4, px, 0);
    else if (ext == "bmp") ok = stbi_write_bmp(path.c_str(), w, h, 4, px);
    else if (ext == "tga") ok = stbi_write_tga(path.c_str(), w, h, 4, px);
    else if (ext == "jpg" || ext == "jpeg") ok = stbi_write_jpg(path.c_str(), w, h, 4, px, 90);
    else {
        if (error) *error = "unsupported image format '" + ext + "' (png, bmp, tga, jpg)";
        return false;
    }
    if (!ok && error) *error = errno ? std::strerror(errno) : "the file could not be written";
    return ok != 0;
}

Color Image::getPixel(unsigned x, unsigned y) const {
    assert(x < size_.x && y < size_.y);
    const std::uint8_t* p = &pixels_[(std::size_t(y) * size_.x + x) * 4];
    return Color(p[0], p[1], p[2], p[3]);
}

void Image::setPixel(unsigned x, unsigned y, Color c) {
    assert(x < size_.x && y < size_.y);
    std::uint8_t* p = &pixels_[(std::size_t(y) * size_.x + x) * 4];
    p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
}

void Image::unpremultiply() {
    for (std::size_t i = 0; i + 3 < pixels_.size(); i += 4) {
        std::uint8_t* p = &pixels_[i];
        const unsigned a = p[3];
        if (a == 255) continue;
        for (int k = 0; k < 3; ++k) {
            const unsigned c = a == 0 ? 0u : (unsigned(p[k]) * 255u + a / 2u) / a;
            p[k] = static_cast<std::uint8_t>(c > 255u ? 255u : c);
        }
    }
}

} // namespace mcrf
