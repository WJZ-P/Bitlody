#pragma once
// Small pixel pictures written as text in assets/sprites/*.sprites, so they can be drawn in any editor,
// reviewed in a diff and edited by an AI. File format:
//
//   ; comment
//   @palette                     colours for the letters below, valid until the next @palette
//   k #1a1c2c
//   p #ff77a8
//   @sprite cat_idle 24x20 frames=2 fps=2
//   (20 rows of 24 characters for frame 1)
//   (20 rows for frame 2; blank lines between frames are ignored)
//
// '.' and ' ' are transparent. These characters always exist and are meant for icons that get their
// colour from the tint: '#' white, '+' 78% grey, '-' 55% grey, '=' 35% grey.
#include "gfx/Atlas.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bitlody::gfx {

struct Sprite {
    std::string name;
    int w = 0, h = 0;
    float fps = 0.0f;
    std::vector<AtlasRegion> frames;

    int frameAt(double seconds) const noexcept {
        return frames.size() < 2 || fps <= 0.0f ? 0 : static_cast<int>(static_cast<std::int64_t>(seconds * fps) % static_cast<std::int64_t>(frames.size()));
    }
};

class SpriteSheet {
public:
    explicit SpriteSheet(Atlas& atlas) : atlas_(atlas) {}

    // Parses one text file. Returns an error description ("file:line: ..."), empty when everything was fine.
    std::string addText(std::string_view fileName, std::string_view text);

    // Unknown names return a visible placeholder and are listed in missing().
    const Sprite& get(std::string_view name) const;
    bool has(std::string_view name) const { return sprites_.find(std::string(name)) != sprites_.end(); }
    std::vector<std::string> names() const;
    const std::vector<std::string>& missing() const noexcept { return missing_; }

private:
    Atlas& atlas_;
    std::unordered_map<std::string, Sprite> sprites_;
    mutable std::vector<std::string> missing_;
    mutable Sprite placeholder_;
};

}  // namespace bitlody::gfx
