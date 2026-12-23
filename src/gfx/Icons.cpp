#include "gfx/Icons.h"

#include "gfx/Raster.h"

#include <algorithm>

namespace bitlody::gfx {

void IconSet::addText(std::string_view text) {
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto tab = line.find('\t');
        if (line.empty() || line[0] == ';' || tab == std::string_view::npos) continue;
        const auto data = line.substr(tab + 1);
        paths_[std::string(line.substr(0, tab))] = juce::Drawable::parseSVGPath(juce::String::fromUTF8(data.data(), static_cast<int>(data.size())));
    }
}

AtlasRegion IconSet::get(std::string_view name, int size) {
    const std::string key = std::string(name) + "@" + std::to_string(size);
    if (const auto it = cache_.find(key); it != cache_.end()) return it->second;
    juce::Path path;
    if (const auto it = paths_.find(std::string(name)); it != paths_.end()) {
        path = it->second;
    } else {
        missing_.emplace_back(name);
        path.addRectangle(40, 40, 176, 176);
        path.addLineSegment({40, 40, 216, 216}, 16);
        path.setUsingNonZeroWinding(false);
    }
    // The mask covers the whole canvas, so icons keep their optical position inside it.
    const float k = static_cast<float>(size) / 256.0f;
    const Mask m = rasterise(path, juce::AffineTransform::scale(k));
    AtlasRegion region;
    if (const auto r = atlas_.allocate(size, size)) {
        std::vector<std::uint32_t> px(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0x00FFFFFFu);
        for (int y = 0; y < m.height; ++y)
            for (int x = 0; x < m.width; ++x) {
                const int tx = m.x + x, ty = m.y + y;
                if (tx >= 0 && ty >= 0 && tx < size && ty < size) px[static_cast<std::size_t>(ty * size + tx)] = m.pixels[static_cast<std::size_t>(y * m.width + x)];
            }
        atlas_.write(*r, px.data());
        region = *r;
    }
    cache_.emplace(key, region);
    return region;
}

std::vector<std::string> IconSet::names() const {
    std::vector<std::string> out;
    for (const auto& [n, p] : paths_) out.push_back(n);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace bitlody::gfx
