#include "gfx/Raster.h"

#include <array>
#include <cmath>

namespace bitlody::gfx {

Mask rasterise(const juce::Path& path, const juce::AffineTransform& transform, float gamma) {
    Mask m;
    const auto exact = path.getBoundsTransformed(transform);
    if (exact.isEmpty() || !exact.isFinite()) return m;
    const auto box = exact.getSmallestIntegerContainer().expanded(1);
    if (box.getWidth() > 1024 || box.getHeight() > 1024) return m;

    m.x = box.getX();
    m.y = box.getY();
    m.width = box.getWidth();
    m.height = box.getHeight();
    m.pixels.assign(static_cast<std::size_t>(m.width) * static_cast<std::size_t>(m.height), 0x00FFFFFFu);

    std::array<std::uint32_t, 256> shade{};
    for (int i = 0; i < 256; ++i)
        shade[static_cast<std::size_t>(i)] = 0x00FFFFFFu | (static_cast<std::uint32_t>(std::lround(255.0f * std::pow(static_cast<float>(i) / 255.0f, gamma))) << 24);

    struct Writer {
        Mask& mask;
        const std::array<std::uint32_t, 256>& shade;
        std::uint32_t* row = nullptr;
        void setEdgeTableYPos(int y) noexcept { row = mask.pixels.data() + static_cast<std::size_t>(y - mask.y) * static_cast<std::size_t>(mask.width); }
        void handleEdgeTablePixel(int x, int alpha) noexcept { row[x - mask.x] = shade[static_cast<std::size_t>(alpha & 255)]; }
        void handleEdgeTablePixelFull(int x) noexcept { row[x - mask.x] = 0xFFFFFFFFu; }
        void handleEdgeTableLine(int x, int width, int alpha) noexcept { for (int i = 0; i < width; ++i) handleEdgeTablePixel(x + i, alpha); }
        void handleEdgeTableLineFull(int x, int width) noexcept { for (int i = 0; i < width; ++i) handleEdgeTablePixelFull(x + i); }
    } writer{m, shade};
    juce::EdgeTable(box, path, transform).iterate(writer);
    return m;
}

}  // namespace bitlody::gfx
