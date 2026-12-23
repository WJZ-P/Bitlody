#include "api/commands/support/Targets.h"

#include "api/commands/support/Describe.h"
#include "api/commands/support/Find.h"
#include "api/commands/support/Reading.h"
#include "api/commands/support/Sounds.h"
#include "core/Edit.h"

#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

namespace {

Result<ParamRef> mixerTarget(EditScope& s, const Track& t, const std::string& param) {
    const std::string plain = lowerCase(trimmed(param));
    if (plain.substr(0, 5) == "send:") {
        const auto to = findTrack(s.song, std::string(trimmed(param)).substr(5));
        if (!to) return to.error();
        for (const auto& send : t.sends)
            if (send.target == *to) return ParamRef{{}, "send:" + to->str()};
        return makeError("not_found", trackName(t) + " sends nothing to " + trackName(s.song, *to) + ".", "Create the send first, with track_edit.");
    }
    return ParamRef{{}, plain == "level" || plain == "fader" ? "volume" : plain == "balance" ? "pan" : plain};
}

double fixedValue(Session& session, const Project& p, const Track& t, const ParamRef& ref, const ParamSpec& spec) {
    if (ref.device) {
        const Device* d = p.findDevice(ref.device);
        return DeviceParams(session, *d).value(spec);
    }
    if (ref.param == "volume") return t.volumeDb;
    if (ref.param == "pan") return t.pan;
    if (ref.param == "mute") return t.mute ? 1.0 : 0.0;
    for (const auto& send : t.sends)
        if (ref.param == "send:" + send.target.str()) return send.levelDb;
    return spec.def;
}

}  // namespace

Result<Target> readTarget(EditScope& s, const Args& a) {
    Session& session = s.session();
    std::string param = a.text("param");
    if (const auto lane = LaneId::parse(std::string(trimmed(param)))) {
        const Track* owner = nullptr;
        const auto found = edit::requireLane(s.song, *lane, &owner);
        if (!found) return found.error();
        const auto spec = targetSpec(session, s.song, (*found)->target);
        if (!spec) return makeError("not_ready", "What " + lane->str() + " controls is not available right now.");
        return Target{owner->id, (*found)->target, *spec, fixedValue(session, s.song, *owner, (*found)->target, *spec)};
    }

    DeviceId device;
    TrackId track;
    if (a.has("device")) {
        const auto id = s.device(a);
        if (!id) return id.error();
        device = *id;
        const Track* owner = nullptr;
        s.song.findDevice(device, &owner);
        track = owner->id;
    } else {
        const auto id = s.track(a);
        if (!id) return id.error();
        track = *id;
    }
    const Track& t = *s.song.findTrack(track);
    ParamRef ref{device, {}};
    if (!device) {
        const auto mixer = mixerTarget(s, t, param);
        if (!mixer) return mixer.error();
        if (mixerParam(mixer->param)) {
            ref = *mixer;
        } else {
            // "cutoff" is clear enough when only one device of the track has it.
            std::vector<std::pair<DeviceId, std::string>> hits;
            for (const auto& d : t.devices) {
                const DeviceParams params(session, *d);
                if (const auto spec = params.find(param)) hits.emplace_back(d->id, (*spec)->id);
            }
            if (hits.size() > 1) {
                std::vector<std::string> names;
                for (const auto& h : hits) names.push_back("{\"device\":\"" + h.first.str() + "\",\"param\":\"" + h.second + "\"}");
                return makeError("ambiguous", "Several devices of " + trackName(t) + " have a parameter \"" + param + "\".", "Say which one: " + joined(names) + ".");
            }
            if (hits.empty()) return makeError("not_found", trackName(t) + " has no parameter \"" + param + "\".", "Give \"volume\", \"pan\", \"mute\", \"send:<return track>\", or \"device\" and one of its parameters (see device_info).");
            ref = {hits.front().first, hits.front().second};
        }
    } else {
        const DeviceParams params(session, *s.song.findDevice(device));
        const auto spec = params.find(param);
        if (!spec) return spec.error();
        ref.param = (*spec)->id;
    }
    const auto spec = targetSpec(session, s.song, ref);
    if (!spec) return makeError("not_found", "There is no parameter \"" + param + "\".");
    return Target{track, ref, *spec, fixedValue(session, s.song, t, ref, *spec)};
}

Result<double> readTargetValue(EditScope& s, const Target& t, const Json& value, const std::string& name) {
    if (t.ref.device) {
        const DeviceParams params(s.session(), *s.song.findDevice(t.ref.device));
        auto v = params.read(t.spec, value, s.warnings);
        if (!v) return makeError(v.error().code, name + ": " + v.error().message, v.error().hint);
        return v;
    }
    if (t.ref.param == "pan") return readPan(value, name, s.warnings);
    return readValue(value, t.spec, name, s.warnings);
}

}  // namespace bitlody::cmd
