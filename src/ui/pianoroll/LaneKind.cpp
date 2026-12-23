#include "ui/pianoroll/LaneKind.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace bitlody::ui::roll {

namespace {

struct Info { int id; const char *name, *nameZh; int usual; };
constexpr Info kInfos[] = {
    {LaneKind::velocity, "Velocity", "力度", 100}, {LaneKind::chance, "Chance", "概率", 100}, {ControlPoint::pitchBend, "Pitch bend", "弯音", 8192}, {ControlPoint::pressure, "Pressure", "触后", 0},
    {1, "Modulation", "调制", 0}, {2, "Breath", "呼吸", 0}, {5, "Glide time", "滑音时间", 0}, {7, "Volume", "音量", 100}, {8, "Balance", "平衡", 64}, {10, "Pan", "声像", 64}, {11, "Expression", "表情", 127},
    {64, "Sustain", "延音踏板", 0}, {65, "Glide", "滑音开关", 0}, {66, "Sostenuto", "持音踏板", 0}, {67, "Soft pedal", "弱音踏板", 0}, {71, "Resonance", "共振", 64}, {72, "Release", "释音", 64}, {73, "Attack", "起音", 64}, {74, "Cutoff", "截止频率", 64}, {91, "Reverb", "混响", 40}, {93, "Chorus", "合唱", 0},
};

const Info* infoOf(int id) noexcept {
    const auto it = std::find_if(std::begin(kInfos), std::end(kInfos), [&](const Info& i) { return i.id == id; });
    return it != std::end(kInfos) ? &*it : nullptr;
}

}  // namespace

int LaneKind::usual() const noexcept {
    const Info* info = infoOf(id);
    return info != nullptr ? info->usual : 0;
}

std::string LaneKind::name(bool chinese) const {
    const Info* info = infoOf(id);
    return info != nullptr ? (chinese ? info->nameZh : info->name) : "CC " + std::to_string(id);
}

std::string LaneKind::title(bool chinese) const {
    struct Short { int id; const char* name; };
    static constexpr Short kShort[] = {{ControlPoint::pitchBend, "Bend"}, {1, "Mod"}, {5, "Glide"}, {11, "Express"}, {66, "Sosten."}, {67, "Soft"}, {71, "Reso"}};
    if (!chinese)
        for (const auto& s : kShort)
            if (s.id == id) return s.name;
    return name(chinese);
}

std::string LaneKind::longName(bool chinese) const {
    const std::string text = name(chinese);
    return id >= 0 && id < 128 && infoOf(id) != nullptr ? text + " (CC " + std::to_string(id) + ")" : text;
}

std::string LaneKind::valueText(int value) const {
    if (id == chance) return std::to_string(value) + "%";
    if (id == ControlPoint::pitchBend) {
        const int percent = static_cast<int>(std::lround(100.0 * (value - 8192) / (value < 8192 ? 8192.0 : 8191.0)));
        return (percent > 0 ? "+" : "") + std::to_string(percent) + "%";
    }
    if (id == 8 || id == 10) return value == 64 ? "C" : value < 64 ? "L" + std::to_string(64 - value) : "R" + std::to_string(value - 64);
    if (id >= 64 && id <= 67) return value >= 64 ? "ON" : "OFF";
    return std::to_string(value);
}

const std::vector<LaneKind>& commonLanes() {
    static const std::vector<LaneKind> list = {{LaneKind::velocity}, {LaneKind::chance}, {ControlPoint::pitchBend}, {1}, {11}, {64}, {74}, {71}, {7}, {10}, {ControlPoint::pressure}};
    return list;
}

std::vector<LaneKind> usedLanes(const MidiContent& content) {
    std::vector<LaneKind> out;
    for (const auto& c : content.controls)
        if (std::none_of(out.begin(), out.end(), [&](LaneKind k) { return k.id == c.kind; })) out.push_back({c.kind});
    std::sort(out.begin(), out.end(), [](LaneKind a, LaneKind b) { return a.id < b.id; });
    return out;
}

}  // namespace bitlody::ui::roll
