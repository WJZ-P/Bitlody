#pragma once
// Turns vector outlines (glyphs, icons) into anti-aliased masks for the atlas.
#include <juce_graphics/juce_graphics.h>

#include <cstdint>
#include <vector>

namespace bitlody::gfx {

struct Mask {
    int x = 0, y = 0;                       // position of the top-left texel in the coordinates of the transformed path
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;      // white with coverage as alpha
};

// `gamma` below 1 makes partially covered pixels stronger.
Mask rasterise(const juce::Path& path, const juce::AffineTransform& transform, float gamma = 1.0f);

}  // namespace bitlody::gfx
