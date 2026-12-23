#include "gfx/Atlas.h"

#include <cstring>

namespace bitlody::gfx {

Color Color::parse(std::string_view t) noexcept {
    const Color bad{255, 0, 255};
    if (t.empty() || t[0] != '#' || (t.size() != 7 && t.size() != 9)) return bad;
    int v[8] = {};
    for (std::size_t i = 1; i < t.size(); ++i) {
        const char c = t[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return bad;
        v[i - 1] = d;
    }
    return {v[0] * 16 + v[1], v[2] * 16 + v[3], v[4] * 16 + v[5], t.size() == 9 ? v[6] * 16 + v[7] : 255};
}

Atlas::Atlas() : pixels_(static_cast<std::size_t>(kSize) * kSize, 0) {}

std::optional<AtlasRegion> Atlas::allocate(int w, int h) {
    if (w <= 0 || h <= 0 || w >= kSize || h >= kSize) return std::nullopt;
    Shelf* best = nullptr;
    for (auto& s : shelves_)
        if (h <= s.h && s.x + w <= kSize && (!best || s.h < best->h)) best = &s;
    // Do not waste a tall shelf on small glyphs while there is room for a new shelf.
    if (!best || (best->h > h + h / 2 + 2 && nextShelfY_ + h + 1 <= kSize)) {
        if (nextShelfY_ + h + 1 <= kSize) {
            shelves_.push_back({nextShelfY_, h, 0});
            nextShelfY_ += h + 1;
            best = &shelves_.back();
        } else if (!best) {
            return std::nullopt;
        }
    }
    const AtlasRegion r{static_cast<std::uint16_t>(best->x), static_cast<std::uint16_t>(best->y), static_cast<std::uint16_t>(w), static_cast<std::uint16_t>(h)};
    best->x += w + 1;
    return r;
}

void Atlas::write(AtlasRegion r, const std::uint32_t* src) {
    const std::lock_guard<std::mutex> lock(mutex_);
    for (int y = 0; y < r.h; ++y)
        std::memcpy(pixels_.data() + (r.y + y) * kSize + r.x, src + y * r.w, static_cast<std::size_t>(r.w) * 4);
    dirty_.push_back(r);
}

}  // namespace bitlody::gfx
