#pragma once
// Colours and rectangles in virtual pixels.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace bitlody::gfx {

struct Color {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Color() = default;
    constexpr Color(int red, int green, int blue, int alpha = 255) noexcept
        : r(static_cast<std::uint8_t>(red)), g(static_cast<std::uint8_t>(green)), b(static_cast<std::uint8_t>(blue)), a(static_cast<std::uint8_t>(alpha)) {}

    // 0xRRGGBB
    static constexpr Color hex(std::uint32_t rgb, int alpha = 255) noexcept {
        return {static_cast<int>((rgb >> 16) & 255), static_cast<int>((rgb >> 8) & 255), static_cast<int>(rgb & 255), alpha};
    }
    // "#rrggbb" or "#rrggbbaa"; anything else gives magenta so that mistakes are visible.
    static Color parse(std::string_view text) noexcept;

    constexpr bool visible() const noexcept { return a != 0; }
    Color withAlpha(float alpha) const noexcept { return {r, g, b, static_cast<int>(std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f))}; }
    Color fade(float factor) const noexcept { return withAlpha(static_cast<float>(a) / 255.0f * factor); }
    Color mix(Color o, float t) const noexcept {
        const auto m = [t](int x, int y) { return static_cast<int>(std::lround(static_cast<float>(x) + static_cast<float>(y - x) * t)); };
        return {m(r, o.r), m(g, o.g), m(b, o.b), m(a, o.a)};
    }
    Color lighter(float amount) const noexcept { return mix(Color(255, 255, 255, a), amount); }
    Color darker(float amount) const noexcept { return mix(Color(0, 0, 0, a), amount); }

    // Byte order R,G,B,A in memory, as the renderers expect.
    std::uint32_t packed() const noexcept {
        return static_cast<std::uint32_t>(r) | (static_cast<std::uint32_t>(g) << 8) | (static_cast<std::uint32_t>(b) << 16) | (static_cast<std::uint32_t>(a) << 24);
    }
    static Color unpack(std::uint32_t v) noexcept { return {static_cast<int>(v & 255), static_cast<int>((v >> 8) & 255), static_cast<int>((v >> 16) & 255), static_cast<int>(v >> 24)}; }
    friend constexpr bool operator==(Color x, Color y) noexcept { return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a; }
};

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;

    constexpr float right() const noexcept { return x + w; }
    constexpr float bottom() const noexcept { return y + h; }
    constexpr float cx() const noexcept { return x + w * 0.5f; }
    constexpr float cy() const noexcept { return y + h * 0.5f; }
    constexpr bool empty() const noexcept { return w <= 0 || h <= 0; }
    constexpr bool contains(float px, float py) const noexcept { return px >= x && py >= y && px < right() && py < bottom(); }
    constexpr RectF moved(float dx, float dy) const noexcept { return {x + dx, y + dy, w, h}; }
    constexpr RectF inset(float d) const noexcept { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    constexpr RectF inset(float dx, float dy) const noexcept { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    RectF intersect(RectF o) const noexcept {
        const float x0 = std::max(x, o.x), y0 = std::max(y, o.y);
        return {x0, y0, std::max(0.0f, std::min(right(), o.right()) - x0), std::max(0.0f, std::min(bottom(), o.bottom()) - y0)};
    }
    // Cut a strip off one side and return it.
    RectF cutLeft(float d) noexcept { const RectF r{x, y, std::min(d, w), h}; x += r.w; w -= r.w; return r; }
    RectF cutRight(float d) noexcept { const float t = std::min(d, w); w -= t; return {x + w, y, t, h}; }
    RectF cutTop(float d) noexcept { const RectF r{x, y, w, std::min(d, h)}; y += r.h; h -= r.h; return r; }
    RectF cutBottom(float d) noexcept { const float t = std::min(d, h); h -= t; return {x, y + h, w, t}; }
};

}  // namespace bitlody::gfx
