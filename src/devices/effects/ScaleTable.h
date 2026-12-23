#pragma once
// The scales of core/Music.h in a form for the audio thread: no names to look up, no memory to allocate.
// Also builds the two parameters that choose a key.
#include "core/Music.h"
#include "core/Types.h"
#include "devices/Param.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::fx {

class ScaleTable {
public:
    ScaleTable() {      // not on the audio thread
        for (const auto& scale : allScales()) {
            Scale s;
            for (const int step : scale.steps) s.step[static_cast<std::size_t>(s.count++)] = step;
            scales_.push_back(s);
        }
    }

    // `scale` is an index into allScales(), `root` a pitch class.
    bool contains(int scale, int root, int pitch) const noexcept {
        const Scale& s = scales_[static_cast<std::size_t>(scale)];
        return std::find(s.step.begin(), s.step.begin() + s.count, static_cast<int>(floorMod(pitch - root, 12))) != s.step.begin() + s.count;
    }
    // The closest notes of the scale at or below and at or above a pitch.
    int below(int scale, int root, int pitch) const noexcept {
        while (!contains(scale, root, pitch)) --pitch;
        return pitch;
    }
    int above(int scale, int root, int pitch) const noexcept {
        while (!contains(scale, root, pitch)) ++pitch;
        return pitch;
    }
    int nearest(int scale, int root, int pitch) const noexcept {     // ties go down, as in snapToScale()
        const int low = below(scale, root, pitch), high = above(scale, root, pitch);
        return high - pitch < pitch - low ? high : low;
    }
    // Moves a note of the scale by steps of the scale.
    int shift(int scale, int root, int pitch, int steps) const noexcept {
        const Scale& s = scales_[static_cast<std::size_t>(scale)];
        const int degree = static_cast<int>(floorMod(pitch - root, 12));
        const int place = static_cast<int>(std::find(s.step.begin(), s.step.begin() + s.count, degree) - s.step.begin());
        const Tick index = floorDiv(pitch - root, 12) * s.count + place + steps;
        return root + static_cast<int>(floorDiv(index, s.count)) * 12 + s.step[static_cast<std::size_t>(floorMod(index, s.count))];
    }

private:
    struct Scale {
        std::array<int, 12> step{};
        int count = 0;
    };
    std::vector<Scale> scales_;
};

inline ParamSpec rootParam(std::string id) {
    std::vector<std::string> names;
    for (int c = 0; c < 12; ++c) names.push_back(pitchClassName(c));
    return ParamSpec::choice(std::move(id), "Root", "主音", std::move(names), 0);
}
inline ParamSpec scaleParam(std::string id) {
    std::vector<std::string> names, namesZh;
    for (const auto& s : allScales()) {
        names.emplace_back(s.name);
        namesZh.emplace_back(s.nameZh);
    }
    return ParamSpec::choice(std::move(id), "Scale", "音阶", std::move(names), 0, std::move(namesZh));
}
// Value of the scale parameter for presets, by the id of a scale.
inline double scaleValue(std::string_view id) {
    const auto& all = allScales();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (id == all[i].id) return static_cast<double>(i);
    return 0.0;
}

}  // namespace bitlody::fx
