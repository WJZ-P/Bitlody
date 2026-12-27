#include "api/commands/support/Describe.h"

#include "api/commands/support/Sounds.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bitlody::cmd {

namespace {

std::string quotedName(const std::string& name) { return "\"" + name + "\""; }

// `chip "Square Bass"`; the plain type when the device still has the name it came with.
std::string deviceSound(const Device& d) {
    if (d.isPlugin()) return deviceKindText(d) + (d.name.empty() || d.name == d.plugin.name ? "" : " " + quotedName(d.name));
    const auto* spec = findDeviceSpec(d.type);
    return d.type + (d.name.empty() || (spec && d.name == spec->name) ? "" : " " + quotedName(d.name));
}

}  // namespace

std::string trackName(const Track& t) { return t.type == TrackType::master ? "master" : t.id.str() + " " + t.name; }

std::string trackName(const Project& p, TrackId id) {
    const Track* t = p.findTrack(id);
    return t ? trackName(*t) : id.str();
}

std::string clipName(const Clip& c) { return c.name.empty() ? c.id.str() : c.id.str() + " " + quotedName(c.name); }

std::string deviceName(const Device& d) { return d.id.str() + " " + (d.name.empty() ? d.type : d.name); }

std::string soundText(Session& session, const Track& t) {
    switch (t.type) {
        case TrackType::audio: return "audio";
        case TrackType::group: return "group";
        case TrackType::fxReturn: return "return";
        case TrackType::master: return "master";
        case TrackType::instrument: break;
    }
    const Device* d = instrumentOf(session, t);
    return d ? deviceSound(*d) : "no instrument";
}

std::string trackText(Session& session, const Project& p, TrackId id) {
    const Track* t = p.findTrack(id);
    if (!t) return id.str() + " was removed";
    std::string s = trackName(*t);
    if (t->type != TrackType::master) s += " | " + soundText(session, *t);
    s += " | " + levelText(t->volumeDb) + " | " + panText(t->pan);
    if (t->mute) s += " | muted";
    if (t->solo) s += " | solo";
    if (t->locked) s += " | locked";
    if (t->frozenMedia) s += " | frozen " + t->frozenMedia.str();
    if (t->parent) s += " | in " + trackName(p, t->parent);
    for (const auto& send : t->sends) s += " | to " + trackName(p, send.target) + " " + (send.enabled ? levelText(send.levelDb) : "off") + (send.preFader ? " pre-fader" : "");
    return s;
}

int heardNotes(const Clip& clip) {
    int count = 0;
    visitClipNotes(clip, [&](const Note&, Tick, Tick) { ++count; });
    return count;
}

std::vector<ClipId> linkedClips(const Project& p, const Clip& clip) {
    std::vector<ClipId> out;
    if (clip.linkGroup == 0) return out;
    for (const auto& t : p.tracks)
        for (const auto& c : t->clips)
            if (c->linkGroup == clip.linkGroup && c->id != clip.id) out.push_back(c->id);
    return out;
}

std::string clipText(const Project& p, ClipId id) {
    const Track* owner = nullptr;
    const Clip* c = p.findClip(id, &owner);
    if (!c) return id.str() + " was removed";
    const BarTime time(p);
    std::string s = clipName(*c) + " on " + trackName(*owner) + ", " + time.text(Span{c->start, c->end()});
    if (c->type == ClipType::midi) {
        s += ", " + plural(heardNotes(*c), "note");
        if (c->loop) s += ", loops " + time.lengthText(c->loopLength, c->start);
        std::vector<std::string> linked;
        for (const ClipId other : linkedClips(p, *c)) linked.push_back(other.str());
        if (!linked.empty()) s += ", linked with " + (linked.size() > 6 ? std::to_string(linked.size()) + " clips" : joined(linked));
    } else {
        const auto& a = c->audio;
        const Media* m = p.findMedia(a.media);
        s += ", audio" + (m ? " " + quotedName(m->name) : std::string(" (file missing)"));
        if (a.gainDb != 0.0) s += ", gain " + levelText(a.gainDb);
        if (a.semitones != 0.0) s += ", " + numberText(a.semitones, 2) + " st";
        if (a.stretch != StretchMode::off) s += ", " + std::string(toString(a.stretch)) + (a.bpm > 0.0 ? " from " + numberText(a.bpm, 2) + " BPM" : "");
        if (a.reversed) s += ", reversed";
        if (c->loop) s += ", loops " + time.lengthText(c->loopLength, c->start);
        if (!a.warp.empty()) {
            s += ", time anchors (source -> playback, beats)";
            for (std::size_t i = 0; i + 1 < a.warp.size(); ++i)
                s += " " + numberText(ticksToBeats(a.warp[i].source), 6) + " -> " + numberText(ticksToBeats(a.warp[i].at), 6);
        }
    }
    if (c->muted) s += ", muted";
    return s;
}

std::string clipText(const Project& p, const std::vector<ClipId>& ids) {
    static constexpr std::size_t kMost = 8;
    std::vector<std::string> lines;
    for (const ClipId id : ids) {
        if (lines.size() == kMost && ids.size() > kMost + 1) {
            lines.push_back("and " + std::to_string(ids.size() - kMost) + " more clips");
            break;
        }
        lines.push_back(clipText(p, id));
    }
    return joined(lines, "\n");
}

std::string deviceText(Session& session, const Project& p, DeviceId id, const std::vector<std::string>& params) {
    const Track* owner = nullptr;
    const Device* d = p.findDevice(id, &owner);
    if (!d) return id.str() + " was removed";
    std::string s = d->id.str() + " " + deviceSound(*d) + " on " + trackName(*owner) + (d->enabled ? "" : " (off)");
    const DeviceParams known(session, *d);
    std::vector<std::string> values;
    for (const auto& name : params)
        for (const auto& spec : known.specs())
            if (spec.id == name) values.push_back(spec.id + " " + known.text(spec, known.value(spec)));
    if (!values.empty()) s += ": " + joined(values);
    return s;
}

std::string chainText(Session& session, const Project& p, const Track& t, bool withInstrument) {
    const Device* instrument = instrumentOf(session, t);
    std::vector<std::string> parts;
    for (const auto& d : t.devices) {
        if (&*d == instrument && !withInstrument) continue;
        std::string s = d->id.str() + " " + deviceSound(*d);
        if (!d->enabled) s += " (off)";
        if (d->state->is_object())
            if (const auto it = d->state->find("sidechain"); it != d->state->end() && it->is_string())
                if (const auto source = TrackId::parse(it->get<std::string>()); source && p.findTrack(*source)) s += " (sc " + source->str() + ")";
        parts.push_back(std::move(s));
    }
    return joined(parts, " > ");
}

std::string tempoText(const Project& p) {
    const BarTime time(p);
    std::vector<std::string> parts;
    for (std::size_t i = 0; i < p.tempo.size() && i < 12; ++i) {
        const auto& t = p.tempo[i];
        parts.push_back((i > 0 ? "from " + time.text(t.pos) + " " : "") + numberText(t.bpm, 2) + " BPM" + (t.ramp && i + 1 < p.tempo.size() ? " gliding" : ""));
    }
    if (p.tempo.size() > 12) parts.push_back("and " + std::to_string(p.tempo.size() - 12) + " more changes");
    return joined(parts);
}

std::string metersText(const Project& p) {
    const BarTime time(p);
    std::vector<std::string> parts;
    for (std::size_t i = 0; i < p.meters.size() && i < 12; ++i) parts.push_back((i > 0 ? "from " + time.text(p.meters[i].pos) + " " : "") + meterText(p.meters[i]));
    if (p.meters.size() > 12) parts.push_back("and " + std::to_string(p.meters.size() - 12) + " more changes");
    return joined(parts);
}

std::string sectionsText(const Project& p) {
    const BarTime time(p);
    std::vector<std::string> parts;
    for (const auto& m : p.markers) parts.push_back(m.id.str() + (m.name.empty() ? "" : " " + m.name) + (m.length > 0 ? " " + time.shortText({m.pos, m.pos + m.length}) : " at " + time.text(m.pos)));
    return joined(parts);
}

std::string songLengthText(const Project& p) {
    const BarTime time(p);
    if (time.songEnd() <= 0) return "empty";
    return plural(time.map().barIndexAt(time.songEnd() - 1) + 1, "bar") + " (" + clockText(std::round(time.map().ticksToSeconds(static_cast<double>(time.songEnd())))) + ")";
}

std::string laneText(Session& session, const Project& p, LaneId id, const Span& range, std::size_t most) {
    const Track* owner = nullptr;
    const AutomationLane* lane = p.findLane(id, &owner);
    if (!lane) return id.str() + " was removed";
    const BarTime time(p);
    std::string s = lane->id.str() + " " + targetName(p, *owner, lane->target) + (lane->enabled ? "" : " (off)");
    std::vector<std::string> points;
    std::size_t outside = 0;
    for (const auto& point : lane->points) {
        if (!range.empty() && (point.pos < range.start || point.pos > range.end)) {
            ++outside;
            continue;
        }
        points.push_back(time.text(point.pos) + " " + targetValueText(session, p, lane->target, point.value) + (point.hold ? " hold" : point.curve != 0.0 ? " curve " + numberText(point.curve, 2) : ""));
    }
    if (points.size() > most) {
        const std::size_t hidden = points.size() - most;
        points.erase(points.begin() + static_cast<std::ptrdiff_t>(most / 2), points.begin() + static_cast<std::ptrdiff_t>(most / 2 + hidden));
        points.insert(points.begin() + static_cast<std::ptrdiff_t>(most / 2), "(" + std::to_string(hidden) + " more)");
    }
    s += ": " + (points.empty() ? std::string("no points") : joined(points));
    if (!range.empty()) s += points.empty() ? " in " + time.text(range) : "";
    if (outside > 0) s += "; " + plural(static_cast<std::int64_t>(outside), "point") + " elsewhere";
    return s;
}

std::string whySilent(Session& session, const Project& p, const Track& track) {
    if (p.anySolo() && track.type != TrackType::master) {
        // A track is heard when it, its group or something inside it is soloed.
        bool heard = false;
        for (const Track* t = &track; t && !heard; t = p.findTrack(t->parent)) heard = t->solo;
        for (const auto& t : p.tracks)
            for (const Track* up = &*t; up && !heard && t->solo; up = p.findTrack(up->parent)) heard = up->id == track.id;
        if (!heard) return "is not soloed while others are";
    }
    for (const Track* t = &track; t; t = p.findTrack(t->parent)) {
        const std::string who = t == &track ? "" : "is in " + trackName(*t) + ", which ";
        if (t->mute) return who + "is muted";
        const bool automated = std::any_of(t->automation.begin(), t->automation.end(), [](const auto& l) { return l->enabled && !l->target.device && l->target.param == "volume" && !l->points.empty(); });
        if (t->volumeDb <= kSilenceDb && !automated) return who + "has its volume at -inf dB";
    }
    if (track.type == TrackType::instrument) {
        const Device* d = instrumentOf(session, track);
        if (!d) return "has no instrument";
        if (!d->enabled) return "has its instrument " + deviceName(*d) + " switched off";
    }
    return {};
}

}  // namespace bitlody::cmd
