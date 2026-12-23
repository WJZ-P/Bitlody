#pragma once
// Automation lanes: what they control, how values become heights, and the picture of a curve with its points. The
// curve is evaluated with core/Automation.h, so it looks the way it sounds.
#include "core/Edit.h"
#include "core/Model.h"
#include "devices/Param.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"
#include "ui/arrange/TimeAxis.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace bitlody::ui::arrange {

class SongIndex;

// The parameter behind a lane.
struct LaneInfo {
    ParamRef target;
    ParamSpec spec;                                 // for an unknown one: 0..1
    std::string name, detail;                       // "Cutoff", "Chip Synth"
    bool known = false;                             // false: its plug-in is not loaded (yet)

    bool isStepped() const noexcept { return spec.integer || spec.isChoice(); }     // jumps from value to value
    edit::ValueScale scale() const;
    double normal(double value) const noexcept { return known ? spec.toNormal(value) : value; }
    double value(double normal) const noexcept { return known ? spec.fromNormal(normal) : normal; }
    std::string text(double value, bool chinese) const { return spec.format(value, chinese); }
};

// Remembers what was found out about every lane, because asking plug-ins is slow.
class LaneInfos {
public:
    explicit LaneInfos(UiContext& ui) : ui_(ui) {}
    const LaneInfo& of(const SongIndex& song, const Track& track, const AutomationLane& lane);

private:
    struct Entry { LaneInfo info; std::uint64_t version = 0; bool chinese = true; double askedAt = 0.0; };
    UiContext& ui_;
    std::unordered_map<LaneId, Entry> entries_;
};
// The name of a parameter and of what it belongs to.
std::pair<std::string, std::string> nameOfParam(const UiContext& ui, const Project& song, const ParamRef& target, const ParamSpec& spec);

// The space that a curve has.
struct LaneFrame {
    float top = 0.0f, height = 0.0f;
    static constexpr float kMargin = 7.0f;          // points at the very top and bottom are still whole
    float yOf(double normal) const noexcept { return top + kMargin + (1.0f - static_cast<float>(normal)) * room(); }
    double normalAt(float y) const noexcept { return 1.0 - static_cast<double>((y - top - kMargin) / room()); }
    float room() const noexcept { return std::max(1.0f, height - 2.0f * kMargin); }
};

// What is below the pointer.
struct LaneHit {
    enum class Part { nothing, point, bend, line } part = Part::nothing;
    int point = -1;                                 // the point, or the one that the segment begins with (-1: before the first)
};

class LanePainter {
public:
    explicit LanePainter(UiContext& ui) : ui_(ui) {}

    struct Look {
        Color color;
        const std::vector<int>* selected = nullptr;         // points
        LaneHit hover;
        double current = 0.0;                               // value of the parameter without automation, normalised
        bool ghost = false;                                 // from a proposal
    };
    void draw(Canvas& c, const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, const Look& look);

    static LaneHit hit(const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, float x, float y, const std::vector<int>* selected);
    // Where a segment can be taken to bend it; nothing when it is too short, flat or a step.
    static std::optional<gfx::Point> bendHandle(const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, int from);

private:
    UiContext& ui_;
    std::vector<gfx::Point> curve_;                         // kept to avoid allocating in every frame
};

}  // namespace bitlody::ui::arrange
