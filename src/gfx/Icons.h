#pragma once
// Vector icons. assets/icons/*.icons are text files with one icon per line: a name, a tab, and SVG path
// data on a 256 x 256 canvas. They are rasterised at the exact size they are drawn and take any colour.
#include "gfx/Atlas.h"

#include <juce_graphics/juce_graphics.h>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bitlody::gfx {

class IconSet {
public:
    explicit IconSet(Atlas& atlas) : atlas_(atlas) {}
    void addText(std::string_view text);

    // Mask of an icon that fills a square of `size` physical pixels. Unknown names give a crossed box and are listed in missing().
    AtlasRegion get(std::string_view name, int size);
    bool has(std::string_view name) const { return paths_.count(std::string(name)) != 0; }
    std::vector<std::string> names() const;
    const std::vector<std::string>& missing() const noexcept { return missing_; }

private:
    Atlas& atlas_;
    std::unordered_map<std::string, juce::Path> paths_;
    std::unordered_map<std::string, AtlasRegion> cache_;     // key: name@size
    std::vector<std::string> missing_;
};

}  // namespace bitlody::gfx
