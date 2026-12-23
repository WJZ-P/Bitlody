// Lookups with helpful errors, shared by all editing operations and useful to commands.
#include "core/Edit.h"

#include <algorithm>
#include <cmath>

namespace bitlody::edit {

namespace {

constexpr std::size_t kMaxListed = 12;

// Collects `t2 "Bass", t5 "Lead"` for the hint of a not_found error, but never a whole big song.
class Listing {
public:
    template <class AnyId>
    void add(AnyId id, const std::string& name) {
        if (++count_ > kMaxListed) return;
        if (!text_.empty()) text_ += ", ";
        text_ += id.str() + " \"" + name + "\"";
    }
    std::string hint(const std::string& intro, const std::string& whenEmpty) const {
        if (count_ == 0) return whenEmpty;
        return intro + text_ + (count_ > kMaxListed ? " and " + std::to_string(count_ - kMaxListed) + " more." : ".");
    }

private:
    std::string text_;
    std::size_t count_ = 0;
};

template <class AnyId>
std::string missing(const char* kind, AnyId id) {
    return id ? std::string("There is no ") + kind + " " + id.str() + " in this song." : std::string("No ") + kind + " was given.";
}

template <class Fn>
void forEachTrack(const Project& p, Fn&& fn) {
    for (const auto& t : p.tracks) fn(*t);
    fn(*p.master);
}

}  // namespace

Result<const Track*> requireTrack(const Project& p, TrackId id) {
    if (const Track* t = p.findTrack(id)) return t;
    Listing known;
    forEachTrack(p, [&](const Track& t) { known.add(t.id, t.name); });
    return makeError("not_found", missing("track", id), known.hint("Tracks: ", "The song has no tracks."));
}

Result<const Clip*> requireClip(const Project& p, ClipId id, const Track** owner) {
    if (const Clip* c = p.findClip(id, owner)) return c;
    Listing known;
    forEachTrack(p, [&](const Track& t) { for (const auto& c : t.clips) known.add(c->id, c->name.empty() ? t.name : c->name); });
    return makeError("not_found", missing("clip", id), known.hint("Clips: ", "The song has no clips."));
}

Result<const Device*> requireDevice(const Project& p, DeviceId id, const Track** owner) {
    if (const Device* d = p.findDevice(id, owner)) return d;
    Listing known;
    forEachTrack(p, [&](const Track& t) { for (const auto& d : t.devices) known.add(d->id, d->name + "\" on \"" + t.name); });
    return makeError("not_found", missing("device", id), known.hint("Devices: ", "The song has no devices."));
}

Result<const AutomationLane*> requireLane(const Project& p, LaneId id, const Track** owner) {
    if (const AutomationLane* l = p.findLane(id, owner)) return l;
    Listing known;
    forEachTrack(p, [&](const Track& t) { for (const auto& l : t.automation) known.add(l->id, l->target.param + "\" on \"" + t.name); });
    return makeError("not_found", missing("automation lane", id), known.hint("Lanes: ", "The song has no automation."));
}

Result<const Media*> requireMedia(const Project& p, MediaId id) {
    if (const Media* m = id ? p.findMedia(id) : nullptr) return m;
    Listing known;
    for (const auto& m : p.media) known.add(m.id, m.name);
    return makeError("not_found", missing("audio file", id), known.hint("Audio files: ", "The song has no audio files; import one first."));
}

// Not printf: hosted plug-ins may change the C locale, and then it writes decimal commas.
std::string numberText(double value, int decimals) {
    if (!(value == value)) return "nan";
    std::int64_t scale = 1;
    for (int i = 0; i < decimals; ++i) scale *= 10;
    const std::int64_t digits = std::llround(std::min(std::abs(value), 1.0e12) * static_cast<double>(scale));
    std::string s = std::to_string(digits / scale);
    if (decimals > 0) {
        const std::string fraction = std::to_string(digits % scale);
        s += "." + std::string(static_cast<std::size_t>(decimals) - fraction.size(), '0') + fraction;
    }
    return value < 0.0 && digits != 0 ? "-" + s : s;
}

std::string beatsText(Tick ticks) {
    std::string s = numberText(ticksToBeats(ticks), 3);
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s;
}

}  // namespace bitlody::edit
