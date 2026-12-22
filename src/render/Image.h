#pragma once
// #755: the engine's CPU image (plan-755 §2.1, §2.7). RGBA8, rows top to bottom, origin at
// the top-left. Engine code; no backend header.
//
// Decoding and encoding use stb_image / stb_image_write, the copies SFML 2.6 vendors (in the
// tree since #731: src/render/stb/, copied from SFML's extlibs/headers/stb_image), called
// exactly as SFML's ImageLoader calls them. So a file decodes to the pixels sf::Image gave, and a saved file has the bytes
// sf::Image::saveToFile wrote (PNG: stbi_write_png, stride 0, the default compression).
//
// An Image is a plain value: no device, no GPU, usable on any thread.

#include "Common.h"   // mcrf::Vector2u, mcrf::Color

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mcrf {

class Image {
public:
    Image() = default;
    // `size` filled with `fill`. A zero dimension gives the empty image.
    Image(Vector2u size, Color fill);
    // A copy of size.x * size.y * 4 bytes at `rgba` (RGBA8, rows top to bottom).
    Image(Vector2u size, const std::uint8_t* rgba);

    // Decode a file or a buffer (PNG, JPEG, BMP, TGA, GIF, PSD, HDR, PIC, PNM: what stb_image
    // reads). On failure the image is unchanged and *error (if given) says why.
    bool loadFromFile(const std::string& path, std::string* error = nullptr);
    bool loadFromMemory(const void* data, std::size_t size, std::string* error = nullptr);

    // Encode by the path's extension, case-insensitive: png, bmp, tga, jpg / jpeg (quality 90),
    // as sf::Image::saveToFile. False with *error set for an empty image, another extension,
    // or a file that could not be written.
    bool saveToFile(const std::string& path, std::string* error = nullptr) const;

    Vector2u size() const { return size_; }
    bool empty() const { return pixels_.empty(); }
    // size().x * size().y * 4 bytes; nullptr for the empty image.
    const std::uint8_t* pixels() const { return pixels_.empty() ? nullptr : pixels_.data(); }
    std::uint8_t* pixels() { return pixels_.empty() ? nullptr : pixels_.data(); }
    std::size_t byteSize() const { return pixels_.size(); }

    // No bounds check beyond a debug assertion: callers iterate within size().
    Color getPixel(unsigned x, unsigned y) const;
    void setPixel(unsigned x, unsigned y, Color c);

    // #732 S2: premultiplied RGBA (what a transparent window's frame holds) to straight alpha,
    // in place: c = round(255 * p / a), 0 where a is 0; alpha unchanged. A colour above its
    // alpha (not premultiplied: a shader that wrote straight alpha into a premultiplied
    // composite) saturates at 255. Pixels with alpha 255 are unchanged.
    void unpremultiply();

    bool operator==(const Image& o) const { return size_ == o.size_ && pixels_ == o.pixels_; }
    bool operator!=(const Image& o) const { return !(*this == o); }

private:
    Vector2u size_{0, 0};
    std::vector<std::uint8_t> pixels_;
};

} // namespace mcrf
