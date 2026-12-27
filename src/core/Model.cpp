#include "core/Model.h"

#include <unordered_set>

namespace bitlody {

namespace {

template <class List, class IdType>
int indexOf(const List& list, IdType id) noexcept {
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i]->id == id) return static_cast<int>(i);
    return -1;
}

}  // namespace

Project Project::createEmpty() {
    Project p;
    Track& m = p.master.edit();
    m.id = p.makeId<TrackId>();
    m.type = TrackType::master;
    m.name = "Master";
    m.color = 15;
    return p;
}

const Track* Project::findTrack(TrackId id) const noexcept {
    if (!id) return nullptr;
    if (master->id == id) return &*master;
    const int i = trackIndex(id);
    return i < 0 ? nullptr : &*tracks[static_cast<std::size_t>(i)];
}

int Project::trackIndex(TrackId id) const noexcept { return id ? indexOf(tracks, id) : -1; }

Track* Project::editTrack(TrackId id) {
    if (!id) return nullptr;
    if (master->id == id) return &master.edit();
    const int i = trackIndex(id);
    return i < 0 ? nullptr : &tracks[static_cast<std::size_t>(i)].edit();
}

const Clip* Project::findClip(ClipId id, const Track** owner) const noexcept {
    if (!id) return nullptr;
    for (const auto& t : tracks) {
        const int i = indexOf(t->clips, id);
        if (i < 0) continue;
        if (owner) *owner = &*t;
        return &*t->clips[static_cast<std::size_t>(i)];
    }
    return nullptr;
}

Clip* Project::editClip(ClipId id, Track** owner) {
    if (!id) return nullptr;
    for (auto& t : tracks) {
        const int i = indexOf(t->clips, id);
        if (i < 0) continue;
        Track& track = t.edit();
        if (owner) *owner = &track;
        return &track.clips[static_cast<std::size_t>(i)].edit();
    }
    return nullptr;
}

const Device* Project::findDevice(DeviceId id, const Track** owner) const noexcept {
    if (!id) return nullptr;
    const auto look = [&](const Cow<Track>& t) -> const Device* {
        const int i = indexOf(t->devices, id);
        if (i < 0) return nullptr;
        if (owner) *owner = &*t;
        return &*t->devices[static_cast<std::size_t>(i)];
    };
    if (const auto* d = look(master)) return d;
    for (const auto& t : tracks)
        if (const auto* d = look(t)) return d;
    return nullptr;
}

Device* Project::editDevice(DeviceId id, Track** owner) {
    if (!id) return nullptr;
    const auto look = [&](Cow<Track>& t) -> Device* {
        const int i = indexOf(t->devices, id);
        if (i < 0) return nullptr;
        Track& track = t.edit();
        if (owner) *owner = &track;
        return &track.devices[static_cast<std::size_t>(i)].edit();
    };
    if (auto* d = look(master)) return d;
    for (auto& t : tracks)
        if (auto* d = look(t)) return d;
    return nullptr;
}

const AutomationLane* Project::findLane(LaneId id, const Track** owner) const noexcept {
    if (!id) return nullptr;
    const auto look = [&](const Cow<Track>& t) -> const AutomationLane* {
        const int i = indexOf(t->automation, id);
        if (i < 0) return nullptr;
        if (owner) *owner = &*t;
        return &*t->automation[static_cast<std::size_t>(i)];
    };
    if (const auto* l = look(master)) return l;
    for (const auto& t : tracks)
        if (const auto* l = look(t)) return l;
    return nullptr;
}

AutomationLane* Project::editLane(LaneId id, Track** owner) {
    if (!id) return nullptr;
    const auto look = [&](Cow<Track>& t) -> AutomationLane* {
        const int i = indexOf(t->automation, id);
        if (i < 0) return nullptr;
        Track& track = t.edit();
        if (owner) *owner = &track;
        return &track.automation[static_cast<std::size_t>(i)].edit();
    };
    if (auto* l = look(master)) return l;
    for (auto& t : tracks)
        if (auto* l = look(t)) return l;
    return nullptr;
}

const Media* Project::findMedia(MediaId id) const noexcept {
    for (const auto& m : media)
        if (m.id == id) return &m;
    return nullptr;
}

bool Project::editMidi(ClipId id, const std::function<void(MidiContent&)>& fn) {
    const Clip* existing = findClip(id);
    if (!existing || existing->type != ClipType::midi) return false;

    Clip* clip = editClip(id);
    MidiContent& content = clip->midi.edit();
    fn(content);
    for (auto& n : content.notes) {
        if (!n.id) n.id = makeId<NoteId>();
        n.pitch = std::min<std::uint8_t>(n.pitch, 127);
        n.velocity = std::clamp<std::uint8_t>(n.velocity, 1, 127);
        n.chance = std::min<std::uint8_t>(n.chance, 100);
        n.start = std::max<Tick>(n.start, 0);
        n.length = std::max<Tick>(n.length, 1);
    }
    std::sort(content.notes.begin(), content.notes.end(), noteOrder);
    std::stable_sort(content.controls.begin(), content.controls.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; });

    if (const auto group = clip->linkGroup; group != 0) {
        const auto shared = clip->midi;
        for (auto& t : tracks)
            for (std::size_t i = 0; i < t->clips.size(); ++i)
                if (const auto& c = t->clips[i]; c->linkGroup == group && c->id != id && !c->midi.same(shared))
                    t.edit().clips[i].edit().midi = shared;
    }
    return true;
}

bool Project::anySolo() const noexcept {
    return std::any_of(tracks.begin(), tracks.end(), [](const auto& t) { return t->solo; });
}

Tick Project::contentEnd() const noexcept {
    Tick end = 0;
    for (const auto& t : tracks)
        for (const auto& c : t->clips) end = std::max(end, c->end());
    return end;
}

void Project::normalise() {
    const auto byPos = [](const auto& a, const auto& b) { return a.pos < b.pos; };
    // Later entries win when two sit on the same position.
    const auto dropDuplicates = [](auto& list) {
        for (std::size_t i = 1; i < list.size();)
            if (list[i].pos == list[i - 1].pos) list.erase(list.begin() + static_cast<std::ptrdiff_t>(i - 1));
            else ++i;
    };

    if (!std::is_sorted(tempo.begin(), tempo.end(), byPos)) std::stable_sort(tempo.begin(), tempo.end(), byPos);
    dropDuplicates(tempo);
    if (tempo.empty()) tempo.push_back({});
    if (tempo.front().pos != 0) tempo.front().pos = 0;
    for (auto& t : tempo) t.bpm = std::clamp(t.bpm, 10.0, 999.0);

    if (!std::is_sorted(meters.begin(), meters.end(), byPos)) std::stable_sort(meters.begin(), meters.end(), byPos);
    dropDuplicates(meters);
    if (meters.empty()) meters.push_back({});
    if (meters.front().pos != 0) meters.front().pos = 0;
    for (auto& m : meters) {
        m.num = std::clamp(m.num, 1, 32);
        if (m.den != 1 && m.den != 2 && m.den != 4 && m.den != 8 && m.den != 16 && m.den != 32) m.den = 4;
    }
    // A meter change must sit on a bar line of the meter before it.
    for (std::size_t i = 1; i < meters.size(); ++i) {
        const Tick bar = kTicksPerBeat * 4 * meters[i - 1].num / meters[i - 1].den;
        meters[i].pos = meters[i - 1].pos + std::max<Tick>(1, (meters[i].pos - meters[i - 1].pos + bar / 2) / bar) * bar;
    }

    if (!std::is_sorted(markers.begin(), markers.end(), byPos)) std::stable_sort(markers.begin(), markers.end(), byPos);
    key.root = static_cast<int>(floorMod(key.root, 12));
    swing = std::clamp(swing, 0.0, 1.0);
    loop.start = std::max<Tick>(loop.start, 0);
    if (loop.end <= loop.start) loop.end = loop.start + kTicksPerBeat;

    std::unordered_set<TrackId> groups, returns;
    for (const auto& t : tracks) {
        if (t->type == TrackType::group) groups.insert(t->id);
        if (t->type == TrackType::fxReturn) returns.insert(t->id);
    }

    // True when following parents from `id` comes back to `id`.
    const auto parentCycle = [&](TrackId id) {
        TrackId p = findTrack(id)->parent;
        for (std::size_t guard = 0; p && guard <= tracks.size(); ++guard) {
            if (p == id) return true;
            const Track* t = findTrack(p);
            p = t ? t->parent : TrackId{};
        }
        return static_cast<bool>(p);
    };

    const auto fixTrack = [&](Cow<Track>& ref, bool isMaster) {
        if (ref->frozenMedia && (ref->type != TrackType::instrument || !findMedia(ref->frozenMedia))) ref.edit().frozenMedia = {};
        const Track& t = *ref;
        const bool badParent = t.parent && (isMaster || !groups.count(t.parent) || parentCycle(t.id));
        const bool badSends = std::any_of(t.sends.begin(), t.sends.end(), [&](const Send& s) { return isMaster || s.target == t.id || !returns.count(s.target); });
        const bool badMix = t.volumeDb < kSilenceDb || t.volumeDb > 12.0 || t.pan < -1.0 || t.pan > 1.0;
        const auto clipOrder = [](const Cow<Clip>& a, const Cow<Clip>& b) { return a->start < b->start || (a->start == b->start && a->id < b->id); };
        const bool unsortedClips = !std::is_sorted(t.clips.begin(), t.clips.end(), clipOrder);
        if (badParent || badSends || badMix || unsortedClips) {
            Track& e = ref.edit();
            if (badParent) e.parent = {};
            if (badSends) e.sends.erase(std::remove_if(e.sends.begin(), e.sends.end(), [&](const Send& s) { return isMaster || s.target == e.id || !returns.count(s.target); }), e.sends.end());
            e.volumeDb = std::clamp(e.volumeDb, kSilenceDb, 12.0);
            e.pan = std::clamp(e.pan, -1.0, 1.0);
            if (unsortedClips) std::sort(e.clips.begin(), e.clips.end(), clipOrder);
        }
        for (std::size_t i = 0; i < ref->clips.size(); ++i) {
            const Clip& c = *ref->clips[i];
            const bool badLoop = c.loop && c.loopLength <= 0;
            if (c.start < 0 || c.length < 1 || c.offset < 0 || badLoop) {
                Clip& e = ref.edit().clips[i].edit();
                e.start = std::max<Tick>(e.start, 0);
                e.length = std::max<Tick>(e.length, 1);
                e.offset = std::max<Tick>(e.offset, 0);
                if (badLoop) e.loop = false;
            }
        }
        for (std::size_t i = 0; i < ref->automation.size(); ++i)
            if (const auto& pts = ref->automation[i]->points; !std::is_sorted(pts.begin(), pts.end(), byPos)) {
                auto& e = ref.edit().automation[i].edit().points;
                std::stable_sort(e.begin(), e.end(), byPos);
            }
    };
    for (auto& t : tracks) fixTrack(t, false);
    fixTrack(master, true);

    midiMap.erase(std::remove_if(midiMap.begin(), midiMap.end(), [&](const MidiMapping& k) {
        const Track* t = findTrack(k.track);
        return !t || (k.target.device && std::none_of(t->devices.begin(), t->devices.end(), [&](const auto& d) { return d->id == k.target.device; }));
    }), midiMap.end());
}

const char* toString(TrackType t) noexcept {
    switch (t) {
        case TrackType::instrument: return "instrument";
        case TrackType::audio: return "audio";
        case TrackType::group: return "group";
        case TrackType::fxReturn: return "return";
        case TrackType::master: return "master";
    }
    return "instrument";
}

const char* toString(ClipType t) noexcept { return t == ClipType::audio ? "audio" : "midi"; }

const char* toString(StretchMode m) noexcept {
    switch (m) {
        case StretchMode::off: return "off";
        case StretchMode::repitch: return "repitch";
        case StretchMode::stretch: return "stretch";
    }
    return "off";
}

const char* toString(MonitorMode m) noexcept {
    switch (m) {
        case MonitorMode::automatic: return "auto";
        case MonitorMode::on: return "on";
        case MonitorMode::off: return "off";
    }
    return "auto";
}

std::optional<TrackType> parseTrackType(std::string_view s) noexcept {
    for (const auto t : {TrackType::instrument, TrackType::audio, TrackType::group, TrackType::fxReturn, TrackType::master})
        if (s == toString(t)) return t;
    return std::nullopt;
}

std::optional<StretchMode> parseStretchMode(std::string_view s) noexcept {
    for (const auto m : {StretchMode::off, StretchMode::repitch, StretchMode::stretch})
        if (s == toString(m)) return m;
    return std::nullopt;
}

std::optional<MonitorMode> parseMonitorMode(std::string_view s) noexcept {
    for (const auto m : {MonitorMode::automatic, MonitorMode::on, MonitorMode::off})
        if (s == toString(m)) return m;
    return std::nullopt;
}

}  // namespace bitlody
