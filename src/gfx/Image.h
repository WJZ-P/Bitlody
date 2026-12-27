#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::gfx {

// Plain RGBA picture (Color::packed() layout, top row first).
struct Image {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;

    Image() = default;
    Image(int w, int h, std::uint32_t fill = 0xFF000000u) : width(w), height(h), pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), fill) {}
    std::uint32_t& at(int x, int y) noexcept { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    std::uint32_t at(int x, int y) const noexcept { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }

    Image cropped(int x, int y, int w, int h) const;
    Image scaledDown(int factor) const;                      // averages factor x factor blocks
    Image scaledUp(int factor) const;                        // nearest neighbour
};

std::vector<std::uint8_t> encodePng(const Image& image);
bool savePng(const Image& image, const std::string& utf8Path);
Image loadPng(const std::string& utf8Path);                  // empty image on failure
Image decodePng(std::string_view bytes);                     // embedded data, including zero bytes

}  // namespace bitlody::gfx
