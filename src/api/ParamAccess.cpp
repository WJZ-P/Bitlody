#include "api/ParamAccess.h"

#include "core/Automation.h"
#include "engine/Engine.h"

#include <algorithm>
#include <string_view>

namespace bitlody {

namespace {

constexpr std::string_view kSend = "send:";

template <class SendList>
auto findSend(SendList& sends, std::string_view param) -> decltype(sends.data()) {
    const auto target = TrackId::parse(param.substr(kSend.size()));
    const auto it = target ? std::find_if(sends.begin(), sends.end(), [&](const Send& s) { return s.target == *target; }) : sends.end();
    return it == sends.end() ? nullptr : &*it;
}

}  // namespace

std::optional<ParamSpec> findParamSpec(const Engine& engine, const Project& project, const ParamRef& target) {
    if (!target.device) {
        const auto* spec = mixerParam(target.param);
        return spec ? std::optional<ParamSpec>(*spec) : std::nullopt;
    }
    const Device* device = project.findDevice(target.device);
    if (!device) return std::nullopt;
    const auto pick = [&](const std::vector<ParamSpec>& params) -> std::optional<ParamSpec> {
        const auto it = std::find_if(params.begin(), params.end(), [&](const ParamSpec& s) { return s.id == target.param; });
        return it == params.end() ? std::nullopt : std::optional<ParamSpec>(*it);
    };
    if (const auto* spec = findDeviceSpec(device->type)) return pick(spec->params);
    return pick(engine.deviceParams(target.device));
}

std::optional<double> paramInSong(const Engine& engine, const Project& project, TrackId id, const ParamRef& target, const ParamSpec& spec) {
    if (target.device) {
        const Device* device = project.findDevice(target.device);
        if (!device) return std::nullopt;
        if (const auto it = device->params.find(target.param); it != device->params.end()) return it->second;
        return findDeviceSpec(device->type) ? spec.def : engine.paramValue(target.device, target.param);
    }
    const Track* track = project.findTrack(id);
    if (!track) return std::nullopt;
    if (target.param == "volume") return track->volumeDb;
    if (target.param == "pan") return track->pan;
    if (target.param == "mute") return track->mute ? 1.0 : 0.0;
    if (target.param.compare(0, kSend.size(), kSend) == 0)
        if (const Send* send = findSend(track->sends, target.param)) return send->levelDb;
    return std::nullopt;
}

bool setParamInSong(Project& project, TrackId id, const ParamRef& target, const ParamSpec& spec, double value) {
    value = spec.clamp(value);
    if (target.device) {
        Device* device = project.editDevice(target.device);
        if (!device) return false;
        device->params[target.param] = value;
        return true;
    }
    Track* track = project.editTrack(id);
    if (!track) return false;
    if (target.param == "volume") track->volumeDb = value;
    else if (target.param == "pan") track->pan = value;
    else if (target.param == "mute") track->mute = value >= 0.5;
    else if (Send* send = target.param.compare(0, kSend.size(), kSend) == 0 ? findSend(track->sends, target.param) : nullptr) send->levelDb = value;
    else return false;
    return true;
}

std::optional<double> automatedValue(const Project& project, TrackId id, const ParamRef& target, const ParamSpec& spec, double tick) {
    const Track* track = project.findTrack(id);
    if (!track) return std::nullopt;
    for (const auto& lane : track->automation) {
        if (!lane->enabled || lane->points.empty() || !(lane->target == target)) continue;
        // Curves are straight in the normalised domain: only the two points around the position are needed.
        const auto& points = lane->points;
        const auto after = std::upper_bound(points.begin(), points.end(), tick, [](double t, const AutomationPoint& p) { return t < static_cast<double>(p.pos); });
        std::vector<AutomationPoint>::const_iterator from = after == points.begin() ? after : after - 1;
        if (after == points.end() || after == points.begin() || from->hold) return from->value;
        const double a = spec.toNormal(from->value), b = spec.toNormal(after->value);
        const double t = (tick - static_cast<double>(from->pos)) / static_cast<double>(after->pos - from->pos);
        return spec.fromNormal(a + (b - a) * bendCurve(t, from->curve));
    }
    return std::nullopt;
}

}  // namespace bitlody
