#pragma once
// One RGBA texture that holds every glyph, sprite and dynamic image, so a whole frame is a single
// draw call. The message thread adds content; the render thread uploads what changed.
#include "gfx/Geometry.h"

#include <mutex>
#include <optional>
#include <vector>

namespace bitlody::gfx {

struct AtlasRegion {
    std::uint16_t x = 0, y = 0, w = 0, h = 0;
    bool valid() const noexcept { return w > 0; }
};

class Atlas {
public:
    static constexpr int kSize = 2048;

    Atlas();

    // Reserves space (plus a one texel gap). Returns nullopt when the atlas is full.
    std::optional<AtlasRegion> allocate(int w, int h);
    // Copies w*h packed RGBA pixels into a region.
    void write(AtlasRegion region, const std::uint32_t* pixels);

    // For the software renderer and tests: read access without locking, message thread only.
    const std::uint32_t* pixels() const noexcept { return pixels_.data(); }

    // Render thread: calls upload(x, y, w, h, firstPixel, strideInPixels) for everything written
    // since the last call, or for the whole texture when `all` is set (new GL context).
    template <class Fn>
    void flush(bool all, Fn&& upload) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (all) {
            dirty_.clear();
            upload(0, 0, kSize, kSize, pixels_.data(), kSize);
            return;
        }
        for (const auto& r : dirty_) upload(r.x, r.y, r.w, r.h, pixels_.data() + r.y * kSize + r.x, kSize);
        dirty_.clear();
    }

private:
    struct Shelf { int y, h, x; };
    std::mutex mutex_;
    std::vector<std::uint32_t> pixels_;
    std::vector<AtlasRegion> dirty_;
    std::vector<Shelf> shelves_;
    int nextShelfY_ = 0;
};

}  // namespace bitlody::gfx
