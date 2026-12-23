#include "devices/effects/ArpPattern.h"

#include <algorithm>
#include <cmath>

namespace bitlody {

namespace {

// A number from an object, or `other` when it is missing. Returns false when it is something else.
bool readNumber(const Json& object, const char* key, double low, double high, double& value) {
    const auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_number()) return false;
    value = std::clamp(it->get<double>(), low, high);
    return true;
}

}  // namespace

ArpPattern parseArpPattern(const Json& state, const std::function<void(const std::string&)>& report) {
    ArpPattern pattern;
    const auto complain = [&](const std::string& text) { if (report) report("Arpeggiator pattern: " + text); };
    if (!state.is_object()) return pattern;
    const auto steps = state.find("steps");
    if (steps == state.end() || steps->is_null()) return pattern;
    if (!steps->is_array()) {
        complain("\"steps\" must be a list such as [1, 0, 0.5].");
        return pattern;
    }
    int count = 0;
    for (const auto& item : *steps) {
        if (count == ArpPattern::kMaxSteps) {
            complain("only the first 64 steps are used.");
            break;
        }
        ArpStep step;
        double velocity = 1.0, pitch = 0.0, length = 1.0;
        if (item.is_number()) {
            velocity = std::clamp(item.get<double>(), 0.0, 1.0);
        } else if (!item.is_object() || !readNumber(item, "vel", 0.0, 1.0, velocity) || !readNumber(item, "pitch", -48.0, 48.0, pitch) || !readNumber(item, "length", 0.05, 16.0, length)) {
            complain("step " + std::to_string(count + 1) + " must be a number from 0 to 1 or an object with the numbers vel, pitch and length; it plays normally.");
            velocity = 1.0;
            pitch = 0.0;
            length = 1.0;
        }
        step.velocity = static_cast<float>(velocity);
        step.pitch = static_cast<int>(std::lround(pitch));
        step.length = static_cast<float>(length);
        pattern.steps[static_cast<std::size_t>(count++)] = step;
    }
    pattern.count = std::max(1, count);
    return pattern;
}

Json arpPatternToJson(const ArpPattern& pattern) {
    Json list = Json::array();
    for (int i = 0; i < pattern.count; ++i) {
        const ArpStep& s = pattern.steps[static_cast<std::size_t>(i)];
        const double velocity = roundTo(static_cast<double>(s.velocity), 3);
        if (s.pitch == 0 && s.length == 1.0f) {
            list.push_back(velocity);
            continue;
        }
        Json step = Json::object();
        step["vel"] = velocity;
        if (s.pitch != 0) step["pitch"] = s.pitch;
        if (s.length != 1.0f) step["length"] = roundTo(static_cast<double>(s.length), 3);
        list.push_back(std::move(step));
    }
    return list;
}

}  // namespace bitlody
