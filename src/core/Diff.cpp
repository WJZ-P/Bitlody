// Comparing, describing and merging songs. Parts that still share memory (Cow::same()) are skipped, so the
// cost depends on the size of the change and not on the size of the song.
#include "core/Diff.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bitlody {

namespace {

// -------------------------------------------------------------------------------------- equal values
auto fields(const Note& n) { return std::tie(n.id, n.pitch, n.velocity, n.chance, n.muted, n.start, n.length); }
auto fields(const ControlPoint& p) { return std::tie(p.pos, p.kind, p.value); }
auto fields(const TempoPoint& p) { return std::tie(p.pos, p.bpm, p.ramp); }
auto fields(const Meter& m) { return std::tie(m.pos, m.num, m.den); }
auto fields(const Marker& m) { return std::tie(m.id, m.pos, m.length, m.name, m.color); }
auto fields(const Key& k) { return std::tie(k.root, k.scale); }
auto fields(const LoopRange& l) { return std::tie(l.enabled, l.start, l.end); }
auto fields(const Send& s) { return std::tie(s.target, s.levelDb, s.preFader, s.enabled); }
auto fields(const AutomationPoint& p) { return std::tie(p.pos, p.value, p.curve, p.hold); }
auto fields(const Media& m) { return std::tie(m.id, m.name, m.file, m.sampleRate, m.channels, m.frames, m.bpm); }
auto fields(const MidiMapping& m) { return std::tie(m.device, m.channel, m.controller, m.track, m.target.device, m.target.param, m.from, m.to); }
auto fields(const PluginRef& r) { return std::tie(r.format, r.identifier, r.name, r.vendor, r.version, r.path); }

template <class T>
bool equal(const T& a, const T& b) {
    if constexpr (requires { fields(a); }) return fields(a) == fields(b);
    else return a == b;
}
template <class T>
bool equal(const std::vector<T>& a, const std::vector<T>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const T& x, const T& y) { return equal(x, y); });
}
bool equal(const MidiContent& a, const MidiContent& b) { return equal(a.notes, b.notes) && equal(a.controls, b.controls); }
template <class T>
bool equal(const Cow<T>& a, const Cow<T>& b) { return a.same(b) || equal(*a, *b); }

// Everything about a clip apart from its notes and controllers.
bool equalFrame(const Clip& a, const Clip& b) {
    const auto all = [](const Clip& c) { return std::tie(c.type, c.name, c.color, c.muted, c.start, c.length, c.offset, c.loop, c.loopLength, c.linkGroup); };
    return all(a) == all(b) && equal(a.audio, b.audio);
}
// The mixer strip and the properties of a track, without contents and session state.
bool equalStrip(const Track& a, const Track& b) {
    const auto all = [](const Track& t) { return std::tie(t.type, t.name, t.color, t.parent, t.mute, t.solo, t.volumeDb, t.pan, t.midiInput, t.midiChannel, t.audioInput, t.audioStereo, t.locked, t.frozenMedia); };
    return all(a) == all(b) && equal(a.sends, b.sends);
}
bool equalSession(const Track& a, const Track& b) { return a.armed == b.armed && a.monitor == b.monitor && a.height == b.height && a.folded == b.folded; }
bool equalInfo(const Project& a, const Project& b) {
    return a.name == b.name && a.author == b.author && a.notes == b.notes && a.swing == b.swing && equal(a.media, b.media) && equal(a.midiMap, b.midiMap);
}

// Whole objects, with everything inside.
bool identical(const Track& a, const Track& b);
bool identical(const Clip& a, const Clip& b) { return equalFrame(a, b) && equal(a.midi, b.midi); }
bool identical(const Device& a, const Device& b) {
    return a.type == b.type && a.name == b.name && a.enabled == b.enabled && a.params == b.params && equal(a.state, b.state) && equal(a.plugin, b.plugin) && equal(a.pluginState, b.pluginState);
}
bool identical(const AutomationLane& a, const AutomationLane& b) {
    return a.target == b.target && a.enabled == b.enabled && a.visible == b.visible && equal(a.points, b.points);
}
template <class T>
bool identical(const Cow<T>& a, const Cow<T>& b) { return a.same(b) || (a->id == b->id && identical(*a, *b)); }
template <class T>
bool identical(const std::vector<Cow<T>>& a, const std::vector<Cow<T>>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Cow<T>& x, const Cow<T>& y) { return identical(x, y); });
}
bool identical(const Track& a, const Track& b) {
    return equalStrip(a, b) && identical(a.clips, b.clips) && identical(a.devices, b.devices) && identical(a.automation, b.automation);
}

// ------------------------------------------------------------------------------------------- order
template <class List>
auto idsOf(const List& list) {
    std::vector<decltype(list.front()->id)> ids;
    for (const auto& e : list) ids.push_back(e->id);
    return ids;
}

// Ids of the first list that have to be moved to get the order of the second one; as few as possible. Ids
// that are only in one of the lists do not count.
template <class AnyId>
std::vector<AnyId> movedIds(const std::vector<AnyId>& before, const std::vector<AnyId>& after) {
    std::unordered_map<AnyId, std::size_t> place;
    for (std::size_t i = 0; i < after.size(); ++i) place[after[i]] = i;
    std::vector<AnyId> common;
    for (const AnyId id : before)
        if (place.count(id) != 0) common.push_back(id);
    if (std::is_sorted(common.begin(), common.end(), [&](AnyId a, AnyId b) { return place[a] < place[b]; })) return {};

    // The longest subsequence that is in the right order already stays where it is.
    static constexpr std::size_t none = static_cast<std::size_t>(-1);
    std::vector<std::size_t> ends, previous(common.size(), none);
    for (std::size_t i = 0; i < common.size(); ++i) {
        const auto at = std::lower_bound(ends.begin(), ends.end(), i, [&](std::size_t a, std::size_t b) { return place[common[a]] < place[common[b]]; });
        if (at != ends.begin()) previous[i] = *(at - 1);
        if (at == ends.end()) ends.push_back(i);
        else *at = i;
    }
    std::unordered_set<AnyId> stay;
    for (std::size_t i = ends.back(); i != none; i = previous[i]) stay.insert(common[i]);
    std::vector<AnyId> moved;
    for (const AnyId id : common)
        if (stay.count(id) == 0) moved.push_back(id);
    return moved;
}

// ------------------------------------------------------------------------------------------- notes
// Notes are recognised by their id. A note that only got another id, because its clip was made unique for
// example, is still the same music: it counts as unchanged and is listed in `renumbered` (before, after).
NoteChanges diffNotes(ClipId clip, const std::vector<Note>& before, const std::vector<Note>& after, std::vector<std::pair<NoteId, NoteId>>* renumbered = nullptr) {
    NoteChanges c;
    c.clip = clip;
    std::unordered_map<NoteId, const Note*> old;
    old.reserve(before.size());
    for (const auto& n : before) old.emplace(n.id, &n);
    for (const auto& n : after) {
        const auto it = old.find(n.id);
        if (it == old.end()) {
            c.added.push_back(n);
            continue;
        }
        if (!equal(*it->second, n)) c.changed.emplace_back(*it->second, n);
        old.erase(it);
    }
    for (const auto& n : before)
        if (old.count(n.id) != 0) c.removed.push_back(n);
    if (c.added.empty() || c.removed.empty()) return c;

    const auto sound = [](const Note& n) { return std::make_tuple(n.start, n.pitch, n.length, n.velocity, n.chance, n.muted); };
    std::multimap<decltype(sound(Note{})), NoteId> gone;
    for (const auto& n : c.removed) gone.emplace(sound(n), n.id);
    std::unordered_set<NoteId> found;
    c.added.erase(std::remove_if(c.added.begin(), c.added.end(), [&](const Note& n) {
        const auto it = gone.find(sound(n));
        if (it == gone.end()) return false;
        if (renumbered) renumbered->emplace_back(it->second, n.id);
        found.insert(it->second);
        gone.erase(it);
        return true;
    }), c.added.end());
    c.removed.erase(std::remove_if(c.removed.begin(), c.removed.end(), [&](const Note& n) { return found.count(n.id) != 0; }), c.removed.end());
    return c;
}

// ---------------------------------------------------------------------------------- objects in tracks
// A clip, device or automation lane, and the track it is on.
template <class T>
struct Placed {
    const Cow<T>* item = nullptr;
    const Track* track = nullptr;
};
template <class T>
using IdType = decltype(T{}.id);
template <class T>
using Index = std::unordered_map<IdType<T>, Placed<T>>;

template <class T>
Index<T> indexOf(const std::vector<const Track*>& tracks, std::vector<Cow<T>> Track::* list) {
    Index<T> index;
    for (const Track* t : tracks)
        for (const auto& item : t->*list) index[item->id] = {&item, t};
    return index;
}

// Sorts the objects of one kind into added ones, removed ones and, through onBoth(before, after), the rest.
template <class T, class Fn>
void compare(const std::vector<const Track*>& before, const std::vector<const Track*>& after, std::vector<Cow<T>> Track::* list,
             std::vector<IdType<T>>& added, std::vector<IdType<T>>& removed, Fn&& onBoth) {
    const Index<T> old = indexOf(before, list), now = indexOf(after, list);
    for (const Track* t : after)
        for (const auto& item : t->*list) {
            if (const auto it = old.find(item->id); it != old.end()) onBoth(it->second, Placed<T>{&item, t});
            else added.push_back(item->id);
        }
    for (const Track* t : before)
        for (const auto& item : t->*list)
            if (now.count(item->id) == 0) removed.push_back(item->id);
}

}  // namespace

// ------------------------------------------------------------------------------------------ compare
ProjectDiff diffProjects(const Project& before, const Project& after) {
    ProjectDiff d;
    d.tempoChanged = !equal(before.tempo, after.tempo);
    d.metersChanged = !equal(before.meters, after.meters);
    d.keyChanged = !equal(before.key, after.key);
    d.markersChanged = !equal(before.markers, after.markers);
    d.songInfoChanged = !equalInfo(before, after);

    // Tracks that are not the same any more. It is enough to look inside these, because moving something
    // from one track to another changes both.
    std::vector<const Track*> old, now;
    const auto pair = [&](const Cow<Track>& b, const Cow<Track>& a) {
        if (b.same(a)) return;
        if (!equalStrip(*b, *a)) d.tracksChanged.push_back(a->id);
        for (const DeviceId id : movedIds(idsOf(b->devices), idsOf(a->devices))) d.devicesChanged.push_back(id);
        old.push_back(&*b);
        now.push_back(&*a);
    };
    if (std::equal(before.tracks.begin(), before.tracks.end(), after.tracks.begin(), after.tracks.end(), [](const auto& b, const auto& a) { return b.same(a) || b->id == a->id; })) {
        for (std::size_t i = 0; i < after.tracks.size(); ++i) pair(before.tracks[i], after.tracks[i]);
    } else {
        std::unordered_map<TrackId, const Cow<Track>*> known;
        for (const auto& t : before.tracks) known[t->id] = &t;
        for (const auto& t : after.tracks) {
            if (const auto it = known.find(t->id); it != known.end()) {
                pair(*it->second, t);
                known.erase(it);
            } else {
                d.tracksAdded.push_back(t->id);
                now.push_back(&*t);
            }
        }
        for (const auto& t : before.tracks)
            if (known.count(t->id) != 0) {
                d.tracksRemoved.push_back(t->id);
                old.push_back(&*t);
            }
        d.orderChanged = !movedIds(idsOf(before.tracks), idsOf(after.tracks)).empty();
    }
    pair(before.master, after.master);

    std::map<std::pair<const void*, const void*>, NoteChanges> compared;        // linked clips change together
    compare<Clip>(old, now, &Track::clips, d.clipsAdded, d.clipsRemoved, [&](const Placed<Clip>& b, const Placed<Clip>& a) {
        const Clip &x = **b.item, &y = **a.item;
        const bool sameContent = x.midi.same(y.midi);
        if (b.track->id != a.track->id || !equalFrame(x, y) || (!sameContent && !equal(x.midi->controls, y.midi->controls))) d.clipsChanged.push_back(y.id);
        if (sameContent) return;
        const auto [it, isNew] = compared.try_emplace({x.midi.id(), y.midi.id()});
        if (isNew) it->second = diffNotes(y.id, x.midi->notes, y.midi->notes);
        if (it->second.added.empty() && it->second.removed.empty() && it->second.changed.empty()) return;
        d.notes.push_back(it->second);
        d.notes.back().clip = y.id;
    });
    const std::unordered_set<DeviceId> reordered(d.devicesChanged.begin(), d.devicesChanged.end());
    compare<Device>(old, now, &Track::devices, d.devicesAdded, d.devicesRemoved, [&](const Placed<Device>& b, const Placed<Device>& a) {
        const DeviceId id = (*a.item)->id;
        if (reordered.count(id) == 0 && (b.track->id != a.track->id || !identical(*b.item, *a.item))) d.devicesChanged.push_back(id);
    });
    compare<AutomationLane>(old, now, &Track::automation, d.lanesAdded, d.lanesRemoved, [&](const Placed<AutomationLane>& b, const Placed<AutomationLane>& a) {
        if (b.track->id != a.track->id || !identical(*b.item, *a.item)) d.lanesChanged.push_back((*a.item)->id);
    });
    return d;
}

bool ProjectDiff::empty() const noexcept {
    return tracksAdded.empty() && tracksRemoved.empty() && tracksChanged.empty() && clipsAdded.empty() && clipsRemoved.empty() && clipsChanged.empty() && notes.empty()
        && devicesAdded.empty() && devicesRemoved.empty() && devicesChanged.empty() && lanesAdded.empty() && lanesRemoved.empty() && lanesChanged.empty()
        && !tempoChanged && !metersChanged && !keyChanged && !markersChanged && !songInfoChanged && !orderChanged;
}

// ------------------------------------------------------------------------------------------- words
namespace {

using edit::beatsText;
using edit::numberText;

std::string inQuotes(const std::string& name) { return "\"" + name + "\""; }
std::string counted(std::size_t n, const std::string& noun) { return std::to_string(n) + " " + noun + (n == 1 ? "" : "s"); }

std::string shortNumber(double v) {
    std::string s = numberText(v, 3);
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s;
}

std::string trackText(const Track& t) { return inQuotes(t.name) + " (" + t.id.str() + ")"; }
// Clips without a name go by the name of their track.
std::string clipText(const Clip& c, const Track& t) { return inQuotes(c.name.empty() ? t.name : c.name) + " (" + c.id.str() + ")"; }
std::string keyText(const Key& k) { return pitchClassName(k.root) + " " + k.scale; }

// `cutoff of "Filter" on "Bass"`, `volume on "Bass"`
std::string targetText(const Project& p, const Track& t, const ParamRef& target) {
    static constexpr std::string_view send = "send:";
    std::string param = target.param;
    if (!target.device && param.compare(0, send.size(), send) == 0)
        if (const auto id = TrackId::parse(std::string_view(param).substr(send.size())))
            if (const Track* to = p.findTrack(*id)) param = "the send to " + inQuotes(to->name);
    for (const auto& d : t.devices)
        if (target.device && d->id == target.device) param += " of " + inQuotes(d->name);
    return param + " on " + inQuotes(t.name);
}

// ---------------------------------------------------------------------------------------- describe
// "0.0 -> -3.0 dB", with more decimals when the difference would not show otherwise.
std::string change(double before, double after, int decimals, const std::string& unit = {}) {
    while (decimals < 6 && before != after && numberText(before, decimals) == numberText(after, decimals)) ++decimals;
    return numberText(before, decimals) + " -> " + numberText(after, decimals) + (unit.empty() ? "" : " " + unit);
}
std::string change(const std::string& before, const std::string& after) { return before + " -> " + after; }
std::string beatsChange(Tick before, Tick after) { return change(beatsText(before), beatsText(after)) + " beats"; }
// For parameters, whose units are unknown here: as many decimals as the size of the number deserves.
std::string plainChange(double before, double after) {
    const double size = std::max(std::abs(before), std::abs(after));
    return change(before, after, size >= 1000.0 ? 0 : size >= 100.0 ? 1 : 2);
}
std::string signedBeats(Tick t) { return (t > 0 ? "+" : "") + beatsText(t) + " beats"; }

std::string namesText(const std::vector<std::string>& names) {
    static constexpr std::size_t most = 4;
    std::string s;
    for (std::size_t i = 0; i < std::min(names.size(), most); ++i) s += (i == 0 ? "" : ", ") + inQuotes(names[i]);
    return names.size() > most ? s + " and " + std::to_string(names.size() - most) + " more" : s;
}

// Finds the objects of a song by their ids.
struct Directory {
    explicit Directory(const Project& p) : project(p), time(p) {
        std::vector<const Track*> all;
        for (const auto& t : p.tracks) all.push_back(&*t);
        all.push_back(&*p.master);
        for (const Track* t : all) tracks[t->id] = t;
        clips = indexOf(all, &Track::clips);
        devices = indexOf(all, &Track::devices);
        lanes = indexOf(all, &Track::automation);
    }
    const Project& project;
    TempoMap time;
    std::unordered_map<TrackId, const Track*> tracks;
    Index<Clip> clips;
    Index<Device> devices;
    Index<AutomationLane> lanes;

    std::string name(TrackId id) const {
        const auto it = tracks.find(id);
        return inQuotes(it == tracks.end() ? id.str() : it->second->name);
    }
    // "bar 5" on a bar line, otherwise "5.2.3".
    std::string at(Tick pos) const {
        const int bar = time.barIndexAt(pos);
        return time.barStart(bar) == pos ? "bar " + std::to_string(bar + 1) : time.format(pos);
    }
};

// Collects one short part for each thing that changed. The order is from the big to the small, because
// only the first parts are shown.
class Description {
public:
    Description(const Project& before, const Project& after, const ProjectDiff& diff) : before_(before), after_(after), d_(diff), old_(before), now_(after) {
        tracks();
        clips();
        notes();
        devices();
        lanes();
        for (const TrackId id : d_.tracksChanged) strip(*old_.tracks.at(id), *now_.tracks.at(id));
        song();
    }

    std::string text(int most) const {
        const std::size_t shown = std::min(parts_.size(), static_cast<std::size_t>(std::max(0, most))), rest = parts_.size() - shown;
        std::string s;
        for (std::size_t i = 0; i < shown; ++i) s += (i == 0 ? "" : ", ") + parts_[i];
        if (rest == 0) return s;
        return shown == 0 ? counted(rest, "change") : s + " and " + counted(rest, "more change");
    }

private:
    void add(std::string part) { parts_.push_back(std::move(part)); }

    // Objects on the same track together. Those on tracks that were added or removed as a whole are left out,
    // the track stands for them.
    template <class T, class Fn>
    static void byTrack(const std::vector<IdType<T>>& ids, const Index<T>& where, const std::vector<TrackId>& covered, Fn&& fn) {
        std::vector<std::vector<Placed<T>>> groups;
        std::unordered_map<TrackId, std::size_t> group;
        const std::unordered_set<TrackId> skip(covered.begin(), covered.end());
        for (const auto id : ids) {
            const Placed<T>& item = where.at(id);
            if (skip.count(item.track->id) != 0) continue;
            const auto [it, isNew] = group.try_emplace(item.track->id, groups.size());
            if (isNew) groups.emplace_back();
            groups[it->second].push_back(item);
        }
        for (const auto& g : groups) fn(g);
    }

    void tracks() {
        const auto list = [&](const std::vector<TrackId>& ids, const Directory& where, const std::string& verb) {
            if (ids.size() == 1) {
                const Track& t = *where.tracks.at(ids.front());
                std::size_t notes = 0;
                for (const auto& c : t.clips) notes += c->midi->notes.size();
                add(verb + " " + toString(t.type) + " track " + trackText(t) + (t.clips.empty() ? "" : " with " + counted(t.clips.size(), "clip")) + (notes == 0 ? "" : " and " + counted(notes, "note")));
            } else if (!ids.empty()) {
                std::vector<std::string> names;
                for (const TrackId id : ids) names.push_back(where.tracks.at(id)->name);
                add(verb + " " + counted(ids.size(), "track") + ": " + namesText(names));
            }
        };
        list(d_.tracksAdded, now_, "added");
        list(d_.tracksRemoved, old_, "removed");
        if (!d_.orderChanged) return;
        const auto moved = movedIds(idsOf(before_.tracks), idsOf(after_.tracks));
        add(moved.size() == 1 ? "moved track " + trackText(*now_.tracks.at(moved.front())) : "changed the order of the tracks");
    }

    void clips() {
        const auto name = [](const Clip& c) { return c.name.empty() ? c.id.str() : inQuotes(c.name) + " (" + c.id.str() + ")"; };
        byTrack<Clip>(d_.clipsAdded, now_.clips, d_.tracksAdded, [&](const std::vector<Placed<Clip>>& g) {
            const Clip& c = **g.front().item;
            const std::string where = " on " + inQuotes(g.front().track->name);
            std::size_t notes = 0;
            for (const auto& added : g) notes += (*added.item)->midi->notes.size();
            add("added " + (g.size() == 1 ? "clip " + name(c) + where + " at " + now_.at(c.start) : counted(g.size(), "clip") + where) + (notes == 0 ? "" : " with " + counted(notes, "note")));
        });
        byTrack<Clip>(d_.clipsRemoved, old_.clips, d_.tracksRemoved, [&](const std::vector<Placed<Clip>>& g) {
            add("removed " + (g.size() == 1 ? "clip " + name(**g.front().item) : counted(g.size(), "clip")) + " from " + inQuotes(g.front().track->name));
        });

        // Several clips that moved by the same distance, and did nothing else, are one thing.
        const auto distance = [&](ClipId id) -> Tick {
            const auto &b = old_.clips.at(id), &a = now_.clips.at(id);
            Clip moved = **b.item;
            moved.start = (*a.item)->start;
            return b.track->id == a.track->id && equalFrame(moved, **a.item) && equal((*b.item)->midi->controls, (*a.item)->midi->controls) ? (*a.item)->start - (*b.item)->start : 0;
        };
        if (d_.clipsChanged.size() > 1) {
            const Tick first = distance(d_.clipsChanged.front());
            if (first != 0 && std::all_of(d_.clipsChanged.begin(), d_.clipsChanged.end(), [&](ClipId id) { return distance(id) == first; }))
                return add("moved " + counted(d_.clipsChanged.size(), "clip") + " by " + signedBeats(first));
        }
        std::unordered_set<std::uint32_t> newLinks;     // a linked copy marks its original too, but the copy is mentioned already
        for (const ClipId id : d_.clipsAdded) newLinks.insert((*now_.clips.at(id).item)->linkGroup);
        for (const ClipId id : d_.clipsChanged) clip(old_.clips.at(id), now_.clips.at(id), newLinks);
    }

    void clip(const Placed<Clip>& before, const Placed<Clip>& after, const std::unordered_set<std::uint32_t>& newLinks) {
        const Clip &b = **before.item, &a = **after.item;
        const std::string name = clipText(a, *after.track);
        const bool otherTrack = before.track->id != after.track->id, resized = a.length != b.length;
        if (otherTrack) add("moved " + name + " to " + inQuotes(after.track->name) + (a.start != b.start ? " at " + now_.at(a.start) : ""));
        else if (a.start != b.start) add(resized ? "resized " + name + " to " + now_.at(a.start) + " .. " + now_.at(a.end()) : "moved " + name + " " + change(old_.at(b.start), now_.at(a.start)));
        if (resized && (otherTrack || a.start == b.start)) add("length of " + name + " " + beatsChange(b.length, a.length));
        if (a.name != b.name) add("renamed clip " + change(inQuotes(b.name), inQuotes(a.name)) + " (" + a.id.str() + ")");
        if (a.muted != b.muted) add((a.muted ? "muted " : "unmuted ") + name);
        if (a.color != b.color) add("colour of " + name);
        if (a.loop != b.loop || (a.loop && a.loopLength != b.loopLength)) add(a.loop ? "looped " + name + " every " + beatsText(a.loopLength) + " beats" : "switched off the loop of " + name);
        if (a.linkGroup != b.linkGroup && newLinks.count(a.linkGroup) == 0) add((a.linkGroup != 0 ? "linked " : "unlinked ") + name);
        if (a.offset != b.offset && a.start == b.start) add("shifted the content of " + name + " by " + signedBeats(b.offset - a.offset));
        if (!equal(b.midi->controls, a.midi->controls)) add("controllers in " + name + " (" + counted(a.midi->controls.size(), "value") + ")");

        const AudioContent &x = b.audio, &y = a.audio;
        if (x.media != y.media) add("audio file of " + name);
        if (x.warp != y.warp) add("time anchors of " + name);
        if (x.gainDb != y.gainDb) add("gain of " + name + " " + change(x.gainDb, y.gainDb, 1, "dB"));
        if (x.semitones != y.semitones) add("pitch of " + name + " " + change(x.semitones, y.semitones, 1, "semitones"));
        if (x.fadeIn != y.fadeIn) add("fade-in of " + name + " " + beatsChange(x.fadeIn, y.fadeIn));
        if (x.fadeOut != y.fadeOut) add("fade-out of " + name + " " + beatsChange(x.fadeOut, y.fadeOut));
        if (x.stretch != y.stretch) add("stretching of " + name + " " + change(toString(x.stretch), toString(y.stretch)));
        if (x.bpm != y.bpm) add("file tempo of " + name + " " + change(x.bpm, y.bpm, 1, "BPM"));
        if (x.reversed != y.reversed) add((y.reversed ? "reversed " : "un-reversed ") + name);
        else if (x.offsetSeconds != y.offsetSeconds && a.start == b.start) add("file position of " + name + " " + change(x.offsetSeconds, y.offsetSeconds, 2, "s"));
    }

    void notes() {
        std::unordered_map<const void*, std::size_t> clips;     // content -> clips that share it and are not mentioned yet
        for (const auto& c : d_.notes) ++clips[(*now_.clips.at(c.clip).item)->midi.id()];
        for (const auto& c : d_.notes) {
            const Placed<Clip>& place = now_.clips.at(c.clip);
            const std::size_t shared = std::exchange(clips[(*place.item)->midi.id()], 0);
            if (shared == 0) continue;
            const std::string where = " in " + clipText(**place.item, *place.track) + (shared > 1 ? " and " + counted(shared - 1, "linked clip") : "");
            if (c.added.empty() && c.removed.empty()) {
                add(changedNotes(c, where));
                continue;
            }
            std::string s;
            if (!c.added.empty()) s += "+" + counted(c.added.size(), "note");
            if (!c.removed.empty()) s += (s.empty() ? "-" : ", -") + counted(c.removed.size(), "note");
            if (!c.changed.empty()) s += ", " + counted(c.changed.size(), "note") + " changed";
            add(s + where);
        }
    }

    // Says what was done to the notes when it was the same for all of them, such as a transposition.
    static std::string changedNotes(const NoteChanges& c, const std::string& where) {
        const std::string which = counted(c.changed.size(), "note") + where;
        const auto kind = [](const std::pair<Note, Note>& n) {
            const auto& [b, a] = n;
            return std::string{b.start != a.start ? 's' : '-', b.pitch != a.pitch ? 'p' : '-', b.length != a.length ? 'l' : '-', b.velocity != a.velocity ? 'v' : '-', b.chance != a.chance ? 'c' : '-', b.muted != a.muted ? 'm' : '-'};
        };
        const auto& first = c.changed.front();
        const std::string what = kind(first);
        const auto all = [&](auto&& test) { return std::all_of(c.changed.begin(), c.changed.end(), [&](const auto& n) { return test(n.first, n.second); }); };
        if (!std::all_of(c.changed.begin(), c.changed.end(), [&](const auto& n) { return kind(n) == what; })) return "changed " + which;

        const Note &b0 = first.first, &a0 = first.second;
        if (what == "s-----") {
            const Tick ticks = a0.start - b0.start;
            return all([&](const Note& b, const Note& a) { return a.start - b.start == ticks; }) ? "moved " + which + " by " + signedBeats(ticks) : "timing of " + which;
        }
        if (what == "-p----") {
            const int semitones = a0.pitch - b0.pitch;
            if (!all([&](const Note& b, const Note& a) { return a.pitch - b.pitch == semitones; })) return "pitch of " + which;
            return "transposed " + which + " by " + (semitones > 0 ? "+" : "") + std::to_string(semitones) + (std::abs(semitones) == 1 ? " semitone" : " semitones");
        }
        if (what == "--l---") return "length of " + which;
        if (what == "---v--") return "velocity of " + which + (all([&](const Note& b, const Note& a) { return a.velocity == a0.velocity && b.velocity == b0.velocity; }) ? " " + change(b0.velocity, a0.velocity, 0) : "");
        if (what == "----c-") return "chance of " + which;
        if (what == "-----m" && all([&](const Note&, const Note& a) { return a.muted == a0.muted; })) return (a0.muted ? "muted " : "unmuted ") + which;
        return "changed " + which;
    }

    void devices() {
        std::map<TrackId, std::vector<Placed<Device>>> gone;
        byTrack<Device>(d_.devicesRemoved, old_.devices, d_.tracksRemoved, [&](const std::vector<Placed<Device>>& g) { gone[g.front().track->id] = g; });
        const auto list = [&](const std::vector<Placed<Device>>& g, const std::string& verb, const std::string& preposition) {
            std::vector<std::string> names;
            for (const auto& d : g) names.push_back((*d.item)->name);
            add(verb + " " + (g.size() == 1 ? inQuotes(names[0]) + " (" + (*g[0].item)->id.str() + ")" : counted(g.size(), "device") + " " + namesText(names)) + " " + preposition + " " + inQuotes(g.front().track->name));
        };
        byTrack<Device>(d_.devicesAdded, now_.devices, d_.tracksAdded, [&](const std::vector<Placed<Device>>& g) {
            const auto it = gone.find(g.front().track->id);
            if (g.size() != 1 || it == gone.end() || it->second.size() != 1) return list(g, "added", "to");
            const Device &out = **it->second[0].item, &in = **g[0].item;
            add("replaced " + inQuotes(out.name) + " by " + inQuotes(in.name) + " (" + in.id.str() + ") on " + inQuotes(g[0].track->name));
            gone.erase(it);
        });
        for (const auto& [track, g] : gone) list(g, "removed", "from");
        for (const DeviceId id : d_.devicesChanged) device(old_.devices.at(id), now_.devices.at(id));
    }

    void device(const Placed<Device>& before, const Placed<Device>& after) {
        const Device &b = **before.item, &a = **after.item;
        const std::string name = inQuotes(a.name) + " on " + inQuotes(after.track->name);
        const bool otherTrack = before.track->id != after.track->id;
        if (otherTrack) add("moved " + inQuotes(a.name) + " from " + inQuotes(before.track->name) + " to " + inQuotes(after.track->name));
        else if (identical(b, a)) return add("moved " + name + " within its chain");
        if (a.name != b.name) add("renamed device " + change(inQuotes(b.name), inQuotes(a.name)) + " on " + inQuotes(after.track->name));
        if (a.enabled != b.enabled) add((a.enabled ? "switched on " : "bypassed ") + name);

        std::vector<std::string> params;
        for (const auto& [id, value] : a.params) {
            const auto it = b.params.find(id);
            if (it == b.params.end()) params.push_back(id + " of " + name + " set to " + shortNumber(value));
            else if (it->second != value) params.push_back(id + " of " + name + " " + plainChange(it->second, value));
        }
        for (const auto& [id, value] : b.params)
            if (a.params.count(id) == 0) params.push_back("reset " + id + " of " + name);
        if (params.size() > 3) add("changed " + counted(params.size(), "parameter") + " of " + name);
        else for (auto& p : params) add(std::move(p));
        if (!equal(b.state, a.state)) add("settings of " + name);
        if (!equal(b.pluginState, a.pluginState)) add("plug-in state of " + name);
        if (!equal(b.plugin, a.plugin) || a.type != b.type) add("type of " + name);
    }

    void lanes() {
        const auto name = [](const Placed<AutomationLane>& l, const Directory& where) { return "automation of " + targetText(where.project, *l.track, (*l.item)->target); };
        byTrack<AutomationLane>(d_.lanesAdded, now_.lanes, d_.tracksAdded, [&](const std::vector<Placed<AutomationLane>>& g) {
            for (const auto& l : g) add("added " + name(l, now_) + " (" + counted((*l.item)->points.size(), "point") + ")");
        });
        byTrack<AutomationLane>(d_.lanesRemoved, old_.lanes, d_.tracksRemoved, [&](const std::vector<Placed<AutomationLane>>& g) {
            for (const auto& l : g) add("removed " + name(l, old_));
        });
        for (const LaneId id : d_.lanesChanged) {
            const auto& place = now_.lanes.at(id);
            const AutomationLane &b = **old_.lanes.at(id).item, &a = **place.item;
            if (identical(b, a)) continue;                      // went along with its device
            if (a.enabled != b.enabled) add((a.enabled ? "switched on " : "switched off ") + name(place, now_));
            if (a.visible != b.visible) add((a.visible ? "showed " : "hid ") + name(place, now_));
            if (a.points.size() != b.points.size()) add(name(place, now_) + " " + change(std::to_string(b.points.size()), std::to_string(a.points.size())) + " points");
            else if (!equal(b.points, a.points) || !(a.target == b.target)) add("changed " + name(place, now_));
        }
    }

    void strip(const Track& b, const Track& a) {
        const std::string name = inQuotes(a.name);
        if (a.name != b.name) add("renamed track " + change(inQuotes(b.name), name));
        if (a.volumeDb != b.volumeDb) add("volume of " + name + " " + change(b.volumeDb, a.volumeDb, 1, "dB"));
        if (a.pan != b.pan) add("pan of " + name + " " + change(b.pan, a.pan, 2));
        if (a.mute != b.mute) add((a.mute ? "muted " : "unmuted ") + name);
        if (a.solo != b.solo) add((a.solo ? "soloed " : "unsoloed ") + name);
        const auto sendTo = [](const Track& t, TrackId target) {
            const auto it = std::find_if(t.sends.begin(), t.sends.end(), [&](const Send& s) { return s.target == target; });
            return it == t.sends.end() ? nullptr : &*it;
        };
        for (const auto& s : a.sends) {
            const std::string send = "send of " + name + " to " + now_.name(s.target);
            const Send* old = sendTo(b, s.target);
            if (!old) {
                add("added " + send + " at " + numberText(s.levelDb, 1) + " dB");
                continue;
            }
            if (s.levelDb != old->levelDb) add(send + " " + change(old->levelDb, s.levelDb, 1, "dB"));
            if (s.enabled != old->enabled) add((s.enabled ? "switched on " : "switched off ") + send);
            if (s.preFader != old->preFader) add(send + (s.preFader ? " is pre-fader now" : " is post-fader now"));
        }
        for (const auto& s : b.sends)
            if (!sendTo(a, s.target)) add("removed send of " + name + " to " + old_.name(s.target));
        if (a.parent != b.parent) add("moved " + name + (a.parent ? " into group " + now_.name(a.parent) : " out of group " + old_.name(b.parent)));
        if (a.frozenMedia != b.frozenMedia) add((a.frozenMedia ? "froze " : "unfroze ") + name);
        if (a.locked != b.locked) add((a.locked ? "locked " : "unlocked ") + name);
        if (a.color != b.color) add("colour of " + name);
        if (std::tie(a.midiInput, a.midiChannel, a.audioInput, a.audioStereo) != std::tie(b.midiInput, b.midiChannel, b.audioInput, b.audioStereo)) add("input of " + name);
        if (a.type != b.type) add("type of " + name + " " + change(toString(b.type), toString(a.type)));
    }

    // Entries that are valid until the next one: tempo and meters.
    template <class T, class Text>
    void timeline(const std::vector<T>& b, const std::vector<T>& a, const std::string& what, Text&& text) {
        const auto without = [](const std::vector<T>& list, const std::vector<T>& other) {
            std::vector<T> rest;
            for (const T& e : list)
                if (std::none_of(other.begin(), other.end(), [&](const T& o) { return equal(o, e); })) rest.push_back(e);
            return rest;
        };
        const auto gone = without(b, a), come = without(a, b);
        if (gone.size() == 1 && come.size() == 1) {
            const bool stays = gone[0].pos == come[0].pos;
            if (stays) add(what + (a.size() > 1 ? " at " + now_.at(come[0].pos) : "") + " " + change(text(gone[0]), text(come[0])));
            else add(what + " " + change(text(gone[0]) + " at " + old_.at(gone[0].pos), text(come[0]) + " at " + now_.at(come[0].pos)));
        } else if (gone.empty() && come.size() == 1) {
            add("added " + what + " " + text(come[0]) + " at " + now_.at(come[0].pos));
        } else if (come.empty() && gone.size() == 1) {
            add("removed " + what + " " + text(gone[0]) + " at " + old_.at(gone[0].pos));
        } else {
            add("changed " + counted(std::max(gone.size(), come.size()), what + " change"));
        }
    }

    // Things with a name that belong to the song itself: markers and audio files.
    template <class T>
    void named(const std::vector<T>& b, const std::vector<T>& a, const std::string& noun) {
        const auto find = [](const std::vector<T>& list, const T& e) {
            const auto it = std::find_if(list.begin(), list.end(), [&](const T& o) { return o.id == e.id; });
            return it == list.end() ? nullptr : &*it;
        };
        std::vector<std::string> added, changed, removed;
        for (const T& e : a) {
            const T* old = find(b, e);
            if (!old) added.push_back(e.name);
            else if (!equal(*old, e)) changed.push_back(e.name);
        }
        for (const T& e : b)
            if (!find(a, e)) removed.push_back(e.name);
        const auto list = [&](const std::string& verb, const std::vector<std::string>& names) {
            if (!names.empty()) add(verb + " " + (names.size() == 1 ? noun : counted(names.size(), noun) + ":") + " " + namesText(names));
        };
        list("added", added);
        list("removed", removed);
        list("changed", changed);
    }

    void mappings() {
        const auto text = [](const Project& p, const MidiMapping& m) {
            const Track* t = p.findTrack(m.track);
            return "controller " + std::to_string(m.controller) + " to " + (t ? targetText(p, *t, m.target) : m.target.param);
        };
        for (const auto& m : after_.midiMap)
            if (std::none_of(before_.midiMap.begin(), before_.midiMap.end(), [&](const MidiMapping& o) { return equal(o, m); })) add("mapped " + text(after_, m));
        for (const auto& m : before_.midiMap)
            if (std::none_of(after_.midiMap.begin(), after_.midiMap.end(), [&](const MidiMapping& o) { return o.controller == m.controller && o.target == m.target; })) add("unmapped " + text(before_, m));
    }

    void song() {
        if (d_.tempoChanged) timeline(before_.tempo, after_.tempo, "tempo", [](const TempoPoint& t) { return shortNumber(t.bpm) + " BPM" + (t.ramp ? " with a glide" : ""); });
        if (d_.metersChanged) timeline(before_.meters, after_.meters, "meter", [](const Meter& m) { return std::to_string(m.num) + "/" + std::to_string(m.den); });
        if (d_.keyChanged) add("key " + change(keyText(before_.key), keyText(after_.key)));
        if (d_.markersChanged) named(before_.markers, after_.markers, "marker");
        if (!d_.songInfoChanged) return;
        if (before_.name != after_.name) add("renamed song " + change(inQuotes(before_.name), inQuotes(after_.name)));
        if (before_.author != after_.author) add("author " + change(inQuotes(before_.author), inQuotes(after_.author)));
        if (before_.notes != after_.notes) add("song notes");
        if (before_.swing != after_.swing) add("swing " + change(before_.swing * 100.0, after_.swing * 100.0, 0, "%"));
        named(before_.media, after_.media, "audio file");
        mappings();
    }

    const Project& before_;
    const Project& after_;
    const ProjectDiff& d_;
    const Directory old_, now_;
    std::vector<std::string> parts_;
};

}  // namespace

std::string ProjectDiff::summary(const Project& before, const Project& after, int maxParts) const {
    return empty() ? std::string() : Description(before, after, *this).text(maxParts);
}

// ------------------------------------------------------------------------------------------- merge
namespace {

// Values for conflict lines. Types without a short text give an empty one.
template <class T>
std::string valueText(const T&) { return {}; }
std::string valueText(bool v) { return v ? "on" : "off"; }
std::string valueText(int v) { return std::to_string(v); }
std::string valueText(double v) { return shortNumber(v); }
std::string valueText(Tick v) { return beatsText(v) + " beats"; }
std::string valueText(const std::string& v) { return inQuotes(v); }
std::string valueText(const Key& v) { return keyText(v); }
std::string valueText(StretchMode v) { return toString(v); }
std::string valueText(TrackId v) { return v ? v.str() : "none"; }
std::string valueText(MediaId v) { return v.str(); }

// What one song has put in the place of a device that is gone from its chain: the new devices between the
// nearest neighbours of the old one that are still there.
std::vector<DeviceId> replacementsOf(DeviceId gone, const std::vector<DeviceId>& base, const std::vector<DeviceId>& chain) {
    const auto at = std::find(base.begin(), base.end(), gone);
    auto first = chain.begin(), last = chain.end();
    for (auto it = at; it != base.begin();)
        if (const auto neighbour = std::find(chain.begin(), chain.end(), *--it); neighbour != chain.end()) {
            first = neighbour + 1;
            break;
        }
    for (auto it = at + 1; it != base.end(); ++it)
        if (const auto neighbour = std::find(first, chain.end(), *it); neighbour != chain.end()) {
            last = neighbour;
            break;
        }
    std::vector<DeviceId> added;
    std::copy_if(first, last, std::back_inserter(added), [&](DeviceId id) { return std::find(base.begin(), base.end(), id) == base.end(); });
    return added;
}

bool mentions(const Json& j, const std::string& text) {
    if (j.is_string()) return j.get_ref<const std::string&>() == text;
    return j.is_structured() && std::any_of(j.begin(), j.end(), [&](const Json& e) { return mentions(e, text); });
}

// See mergeProjects(). `out` always starts as mine, and gets what theirs changed.
class Merger {
public:
    Merger(const Project& base, const Project& mine, const Project& theirs) : base_(base), mine_(mine), theirs_(theirs) {}

    Result<Project> run() {
        shareTempo();
        out_ = mine_;
        out_.nextId = std::max({base_.nextId, mine_.nextId, theirs_.nextId});
        collect();
        if (const auto r = checkIds(); !r) return r.error();

        decideTracks();
        auto devices = kept(devices_, [&](Device& out, const Device& b, const Device& t, const std::string& name) { device(out, b, t, name); },
                            [](const Placed<Device>& d) { return "device " + inQuotes((*d.item)->name) + " on " + inQuotes(d.track->name); });
        dropSecondReplacements(devices);
        auto clips = kept(clips_, [&](Clip& out, const Clip& b, const Clip& t, const std::string& name) { clip(out, b, t, name); },
                          [](const Placed<Clip>& c) { return "clip " + clipText(**c.item, *c.track); });
        joinLinks(clips);
        separateNoteIds(clips);
        auto lanes = kept(lanes_, [&](AutomationLane& out, const AutomationLane& b, const AutomationLane& t, const std::string& name) { lane(out, b, t, name); },
                          [&](const Placed<AutomationLane>& l) { return "automation of " + targetText(mine_, *l.track, (*l.item)->target); });
        followDevices(lanes, devices);

        assemble(clips, devices, lanes);
        if (const auto r = makeRoomForTheirs(); !r) return r.error();
        song();
        breakLoops();
        edit::dropDanglingReferences(out_);
        keepUsedMedia();
        out_.normalise();
        edit::restoreTrackOrder(out_);
        return std::move(out_);
    }

    std::vector<std::string> conflicts;

private:
    template <class T>
    struct Versions { Placed<T> base, mine, theirs; };          // item = null where the object does not exist
    template <class T>
    using Objects = std::map<IdType<T>, Versions<T>>;
    template <class T>
    struct Kept {
        Cow<T> item;
        TrackId track;
    };
    template <class T>
    using KeptObjects = std::map<IdType<T>, Kept<T>>;

    void conflict(std::string line) { conflicts.push_back(std::move(line)); }

    // ------------------------------------------------------------------------------------- values
    // Without a name for the field nobody is told about a conflict (session state).
    template <class T, class V>
    void field(T& out, const T& base, const T& theirs, V T::* member, const char* what, const std::string& name, const char* unit = "") {
        const V &b = base.*member, &t = theirs.*member;
        V& m = out.*member;
        if (equal(b, t)) return;
        if (what && !equal(m, b) && !equal(m, t)) {
            const std::string now = valueText(t), instead = valueText(m);
            conflict(std::string(what) + " of " + name + (now.empty() ? " was changed on both sides" : ": " + now + unit + " instead of " + instead + unit));
        }
        m = t;
    }

    void params(std::map<std::string, double>& out, const std::map<std::string, double>& base, const std::map<std::string, double>& theirs, const std::string& name) {
        const auto find = [](const std::map<std::string, double>& map, const std::string& id) -> std::optional<double> {
            const auto it = map.find(id);
            return it == map.end() ? std::nullopt : std::optional<double>(it->second);
        };
        const auto text = [](const std::optional<double>& v) { return v ? shortNumber(*v) : std::string("its default"); };
        std::map<std::string, double> all = base;
        all.insert(theirs.begin(), theirs.end());
        for (const auto& entry : all) {
            const std::string& id = entry.first;
            const auto b = find(base, id), m = find(out, id), t = find(theirs, id);
            if (b == t) continue;
            if (m != b && m != t) conflict(id + " of " + name + ": " + text(t) + " instead of " + text(m));
            if (t) out[id] = *t;
            else out.erase(id);
        }
    }

    // Objects are merged entry by entry, and so are lists of objects such as the steps of a sequence. A list of
    // numbers, such as a drawn wave, is one thing.
    void json(Json& out, const Json& base, const Json& theirs, const std::string& path, const std::string& name) {
        if (theirs == base || theirs == out) return;
        if (out == base) {
            out = theirs;
            return;
        }
        const auto conflictAt = [&](const std::string& place) { conflict((place.empty() ? "settings" : place) + " of " + name + " was changed on both sides"); };
        const auto objects = [](const Json& list) { return list.is_array() && std::all_of(list.begin(), list.end(), [](const Json& e) { return e.is_object(); }); };
        if (base.is_object() && out.is_object() && theirs.is_object()) {
            std::set<std::string> keys;                         // entries that only mine has stay as they are
            for (const Json* side : {&base, &theirs})
                for (const auto& entry : side->items()) keys.insert(entry.key());
            for (const auto& key : keys) {
                const auto find = [&](const Json& in) { const auto it = in.find(key); return it == in.end() ? nullptr : &*it; };
                const auto isSame = [](const Json* x, const Json* y) { return x && y ? *x == *y : x == y; };
                const Json *b = find(base), *m = find(out), *t = find(theirs);
                const std::string place = path.empty() ? key : path + "." + key;
                if (b && m && t) {
                    json(out[key], *b, *t, place, name);
                    continue;
                }
                if (isSame(b, t) || isSame(m, t)) continue;
                if (!isSame(m, b)) conflictAt(place);
                if (t) out[key] = *t;
                else out.erase(key);
            }
        } else if (objects(base) && objects(out) && objects(theirs) && base.size() == out.size() && base.size() == theirs.size()) {
            for (std::size_t i = 0; i < out.size(); ++i) json(out[i], base[i], theirs[i], path + "[" + std::to_string(i) + "]", name);
        } else {
            conflictAt(path);
            out = theirs;
        }
    }

    // Lists whose elements are recognised by a key. merge(out, base, theirs, name) is for an element that is
    // in all three. When a key is there more than once, equal elements belong together first.
    template <class T, class KeyOf, class Merge, class Name>
    std::vector<T> list(const std::vector<T>& base, const std::vector<T>& mine, const std::vector<T>& theirs, KeyOf&& key, Merge&& merge, Name&& name) {
        if (equal(base, theirs)) return mine;
        if (equal(base, mine)) return theirs;
        const auto find = [&](const std::vector<T>& in, const T& e) {
            auto it = std::find_if(in.begin(), in.end(), [&](const T& o) { return equal(o, e); });
            if (it == in.end()) it = std::find_if(in.begin(), in.end(), [&](const T& o) { return key(o) == key(e); });
            return it == in.end() ? nullptr : &*it;
        };
        std::vector<T> out;
        for (const T& m : mine) {
            const T *b = find(base, m), *t = find(theirs, m);
            if (b && !t) {
                if (!equal(*b, m)) conflict(name(m) + kGone);
                continue;
            }
            out.push_back(m);
            if (b) merge(out.back(), *b, *t, name(m));
            else if (t) {
                if (!equal(m, *t)) conflict(name(m) + kTwice);
                out.back() = *t;
            }
        }
        for (const T& t : theirs) {
            const T* b = find(base, t);
            if (find(mine, t) || (b && equal(*b, t))) continue;
            if (b) conflict(name(t) + kStays);
            out.push_back(t);
        }
        return out;
    }

    // Values along time, in the order of their positions. What is at one position is one thing. In a curve,
    // what theirs changed from one position to the next is a new stretch of the curve that replaces everything
    // mine did there; otherwise single points of mine would stick out of it.
    template <class T>
    std::vector<T> timeline(const std::vector<T>& base, const std::vector<T>& mine, const std::vector<T>& theirs, bool curve, const std::string& name) {
        if (equal(base, theirs)) return mine;
        if (equal(base, mine)) return theirs;
        std::vector<Tick> positions;
        for (const auto* side : {&base, &mine, &theirs})
            for (const T& e : *side) positions.push_back(e.pos);
        std::sort(positions.begin(), positions.end());
        positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
        const auto at = [](const std::vector<T>& side, Tick pos) {
            const auto first = std::lower_bound(side.begin(), side.end(), pos, [](const T& e, Tick p) { return e.pos < p; });
            return std::vector<T>(first, std::find_if(first, side.end(), [&](const T& e) { return e.pos != pos; }));
        };

        static constexpr std::size_t none = static_cast<std::size_t>(-1);
        std::vector<bool> byTheirs(positions.size(), false);
        std::size_t last = none;
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const auto b = at(base, positions[i]), t = at(theirs, positions[i]);
            if (equal(b, t)) {
                if (!t.empty()) last = none;
                continue;
            }
            for (std::size_t k = curve && last != none ? last : i; k <= i; ++k) byTheirs[k] = true;
            last = i;
        }
        std::vector<T> out;
        std::size_t lost = 0;
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const auto m = at(mine, positions[i]);
            if (!byTheirs[i]) {
                out.insert(out.end(), m.begin(), m.end());
                continue;
            }
            const auto t = at(theirs, positions[i]);
            if (!equal(m, t) && !equal(m, at(base, positions[i]))) ++lost;
            out.insert(out.end(), t.begin(), t.end());
        }
        if (lost > 0) conflict(name + " was changed on both sides (" + counted(lost, "position") + ")");
        return out;
    }

    // -------------------------------------------------------------------------------------- notes
    std::vector<Note> notes(const std::vector<Note>& base, const std::vector<Note>& mine, const std::vector<Note>& theirs, const std::string& name) {
        if (equal(base, theirs)) return mine;
        if (equal(base, mine)) return theirs;
        std::vector<std::pair<NoteId, NoteId>> renumberedByMine, renumberedByTheirs;
        const NoteChanges m = diffNotes({}, base, mine, &renumberedByMine), t = diffNotes({}, base, theirs, &renumberedByTheirs);

        std::vector<Note> out = mine;
        std::unordered_map<NoteId, std::size_t> place;          // in `out`, also under the id that the note had in base
        for (std::size_t i = 0; i < out.size(); ++i) place[out[i].id] = i;
        for (const auto& [before, after] : renumberedByMine) place[before] = place.at(after);
        std::multimap<std::pair<Tick, int>, std::size_t> added;
        for (const auto& n : m.added) added.emplace(std::make_pair(n.start, int{n.pitch}), place.at(n.id));

        std::size_t lost = 0;
        std::vector<bool> gone(out.size(), false);
        for (const auto& [b, a] : t.changed) {
            const auto it = place.find(b.id);
            if (it == place.end()) {
                out.push_back(a);
                ++lost;
                continue;
            }
            Note& n = out[it->second];
            bool twice = false;
            const auto take = [&](auto Note::* member) {
                if (a.*member == b.*member) return;
                twice = twice || (n.*member != b.*member && n.*member != a.*member);
                n.*member = a.*member;
            };
            take(&Note::start);
            take(&Note::length);
            take(&Note::pitch);
            take(&Note::velocity);
            take(&Note::chance);
            take(&Note::muted);
            lost += twice ? 1 : 0;
        }
        for (const auto& b : t.removed) {
            const auto it = place.find(b.id);
            if (it == place.end()) continue;
            Note n = out[it->second];
            n.id = b.id;
            lost += equal(n, b) ? 0 : 1;
            gone[it->second] = true;
        }
        for (Note a : t.added) {
            const auto [first, last] = added.equal_range({a.start, a.pitch});
            if (first != last) {                                // both have written this note
                auto same = std::find_if(first, last, [&](const auto& e) { return out[e.second].id == a.id; });
                if (same == last) same = first;
                Note& n = out[same->second];
                a.id = n.id;
                lost += equal(n, a) ? 0 : 1;
                n = a;
                added.erase(same);
                continue;
            }
            if (place.count(a.id) != 0) a.id = {};              // another note got this number in mine
            out.push_back(a);
        }
        for (const auto& [before, after] : renumberedByTheirs)
            if (const auto it = place.find(before); it != place.end() && place.count(after) == 0) out[it->second].id = after;

        std::size_t rest = 0;
        for (std::size_t i = 0; i < out.size(); ++i)
            if (i >= gone.size() || !gone[i]) out[rest++] = out[i];
        out.resize(rest);
        for (auto& n : out)
            if (!n.id) n.id = out_.makeId<NoteId>();
        std::sort(out.begin(), out.end(), noteOrder);
        if (lost > 0) conflict(counted(lost, "note") + " in " + name + (lost == 1 ? " was" : " were") + " changed on both sides");
        return out;
    }

    // By position. Kinds at one position keep the order they have in mine or else in theirs, because it matters
    // for messages that belong together, such as registered parameters.
    static void sortLike(std::vector<ControlPoint>& points, const std::vector<ControlPoint>& mine, const std::vector<ControlPoint>& theirs) {
        const auto placeIn = [](const std::vector<ControlPoint>& all, const ControlPoint& c) {
            const auto first = std::lower_bound(all.begin(), all.end(), c.pos, [](const ControlPoint& o, Tick pos) { return o.pos < pos; });
            return std::find_if(first, all.end(), [&](const ControlPoint& o) { return o.pos != c.pos || o.kind == c.kind; }) - all.begin();
        };
        using Place = std::tuple<Tick, std::ptrdiff_t, std::ptrdiff_t>;
        std::vector<std::pair<Place, ControlPoint>> sorted;
        sorted.reserve(points.size());
        for (const auto& c : points) sorted.emplace_back(Place{c.pos, placeIn(mine, c), placeIn(theirs, c)}, c);
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::transform(sorted.begin(), sorted.end(), points.begin(), [](const auto& e) { return e.second; });
    }

    // Linked clips have the same content in every song, so they get the same merged one too.
    Cow<MidiContent> content(const Cow<MidiContent>& base, const Cow<MidiContent>& mine, const Cow<MidiContent>& theirs, const std::string& name) {
        if (equal(base, theirs) || equal(mine, theirs)) return mine;
        if (equal(base, mine)) return theirs;
        const auto [it, isNew] = contents_.try_emplace({base.id(), mine.id(), theirs.id()});
        if (!isNew) return it->second;

        MidiContent merged;
        merged.notes = notes(base->notes, mine->notes, theirs->notes, name);
        std::set<int> kinds;
        for (const auto* side : {&base, &mine, &theirs})
            for (const auto& c : (*side)->controls) kinds.insert(c.kind);
        const auto ofKind = [](const std::vector<ControlPoint>& all, int kind) {
            std::vector<ControlPoint> some;
            std::copy_if(all.begin(), all.end(), std::back_inserter(some), [&](const ControlPoint& c) { return c.kind == kind; });
            return some;
        };
        for (const int kind : kinds) {
            const auto points = timeline(ofKind(base->controls, kind), ofKind(mine->controls, kind), ofKind(theirs->controls, kind), true, "controller " + std::to_string(kind) + " in " + name);
            merged.controls.insert(merged.controls.end(), points.begin(), points.end());
        }
        sortLike(merged.controls, mine->controls, theirs->controls);
        it->second = Cow<MidiContent>(std::move(merged));
        return it->second;
    }

    // The notes of a clip and the clips it shares them with.
    void contents(Clip& out, const Clip& b, const Clip& t, const std::string& name) {
        // A clip gets into a group from before only when somebody takes back that it was made unique. If the
        // other side has worked on it since then, the notes are not the same any more.
        const auto relinked = [&](const Clip& c) { return c.linkGroup != b.linkGroup && c.linkGroup != 0 && c.linkGroup < base_.nextId; };
        const auto workedOn = [&](const Clip& c) { return c.linkGroup != b.linkGroup || !equal(c.midi, b.midi); };
        if (out.linkGroup != t.linkGroup && ((relinked(out) && workedOn(t)) || (relinked(t) && workedOn(out)))) {
            conflict(name + " was linked to other clips on one side and changed on the other: it stays on its own");
            if (relinked(out)) std::tie(out.linkGroup, out.midi) = std::tie(t.linkGroup, t.midi);
            return;
        }
        if (t.linkGroup != b.linkGroup) {
            // Both made linked copies of this clip: all of them belong together now.
            if (out.linkGroup != b.linkGroup && out.linkGroup != t.linkGroup && out.linkGroup != 0 && t.linkGroup != 0) sameGroup_[out.linkGroup] = t.linkGroup;
            out.linkGroup = t.linkGroup;
        }
        out.midi = content(b.midi, out.midi, t.midi, name);
    }

    // ------------------------------------------------------------------------------------ objects
    void clip(Clip& out, const Clip& b, const Clip& t, const std::string& name) {
        field(out, b, t, &Clip::name, "name", name);
        field(out, b, t, &Clip::color, "colour", name);
        field(out, b, t, &Clip::muted, "muting", name);
        field(out, b, t, &Clip::start, "start", name);
        field(out, b, t, &Clip::length, "length", name);
        field(out, b, t, &Clip::offset, "content offset", name);
        field(out, b, t, &Clip::loop, "loop", name);
        field(out, b, t, &Clip::loopLength, "loop length", name);
        contents(out, b, t, name);

        AudioContent& a = out.audio;
        field(a, b.audio, t.audio, &AudioContent::media, "audio file", name);
        field(a, b.audio, t.audio, &AudioContent::offsetSeconds, "file position", name, " s");
        field(a, b.audio, t.audio, &AudioContent::gainDb, "gain", name, " dB");
        field(a, b.audio, t.audio, &AudioContent::fadeIn, "fade-in", name);
        field(a, b.audio, t.audio, &AudioContent::fadeOut, "fade-out", name);
        field(a, b.audio, t.audio, &AudioContent::stretch, "stretching", name);
        field(a, b.audio, t.audio, &AudioContent::bpm, "file tempo", name, " BPM");
        field(a, b.audio, t.audio, &AudioContent::semitones, "pitch", name, " semitones");
        field(a, b.audio, t.audio, &AudioContent::reversed, "reversing", name);
        field(a, b.audio, t.audio, &AudioContent::warp, "time anchors", name);
        a.fadeIn = std::clamp<Tick>(a.fadeIn, 0, out.length);
        a.fadeOut = std::clamp<Tick>(a.fadeOut, 0, out.length - a.fadeIn);
    }

    void device(Device& out, const Device& b, const Device& t, const std::string& name) {
        field(out, b, t, &Device::name, "name", name);
        field(out, b, t, &Device::enabled, "power switch", name);
        field(out, b, t, &Device::plugin, "plug-in", name);
        field(out, b, t, &Device::pluginState, "plug-in state", name);
        params(out.params, b.params, t.params, name);
        if (equal(b.state, t.state)) return;
        Json merged = *out.state;
        json(merged, *b.state, *t.state, "", name);
        out.state = Cow<Json>(std::move(merged));
    }

    void lane(AutomationLane& out, const AutomationLane& b, const AutomationLane& t, const std::string& name) {
        field(out, b, t, &AutomationLane::enabled, "switch", name);
        field(out, b, t, &AutomationLane::visible, nullptr, name);
        out.points = timeline(b.points, out.points, t.points, true, name);
    }

    void strip(Track& out, const Track& b, const Track& t, const std::string& name) {
        field(out, b, t, &Track::name, "name", name);
        field(out, b, t, &Track::color, "colour", name);
        field(out, b, t, &Track::parent, "group", name);
        field(out, b, t, &Track::mute, "mute", name);
        field(out, b, t, &Track::solo, "solo", name);
        field(out, b, t, &Track::volumeDb, "volume", name, " dB");
        field(out, b, t, &Track::pan, "pan", name);
        field(out, b, t, &Track::midiInput, "MIDI input", name);
        field(out, b, t, &Track::midiChannel, "MIDI channel", name);
        field(out, b, t, &Track::audioInput, "audio input", name);
        field(out, b, t, &Track::audioStereo, "stereo input", name);
        field(out, b, t, &Track::locked, "lock", name);
        field(out, b, t, &Track::frozenMedia, "freeze", name);
        field(out, b, t, &Track::armed, nullptr, name);
        field(out, b, t, &Track::monitor, nullptr, name);
        field(out, b, t, &Track::height, nullptr, name);
        field(out, b, t, &Track::folded, nullptr, name);
        out.sends = list(b.sends, out.sends, t.sends, [](const Send& s) { return s.target; },
            [&](Send& s, const Send& sb, const Send& st, const std::string& send) {
                field(s, sb, st, &Send::levelDb, "level", send, " dB");
                field(s, sb, st, &Send::preFader, "pre-fader switch", send);
                field(s, sb, st, &Send::enabled, "switch", send);
            },
            [&](const Send& s) { return "send of " + name + " to " + s.target.str(); });
    }

    void song() {
        const std::string name = "the song";
        field(out_, base_, theirs_, &Project::name, "name", name);
        field(out_, base_, theirs_, &Project::author, "author", name);
        field(out_, base_, theirs_, &Project::notes, "text", name);
        field(out_, base_, theirs_, &Project::key, "key", name);
        field(out_, base_, theirs_, &Project::swing, "swing", name);
        field(out_, base_, theirs_, &Project::loop, nullptr, name);
        field(out_, base_, theirs_, &Project::viewState, nullptr, name);
        out_.meters = timeline(base_.meters, mine_.meters, theirs_.meters, false, "the meter");
        out_.markers = list(base_.markers, mine_.markers, theirs_.markers, [](const Marker& m) { return m.id; },
            [&](Marker& m, const Marker& b, const Marker& t, const std::string& marker) {
                field(m, b, t, &Marker::pos, "position", marker);
                field(m, b, t, &Marker::length, "length", marker);
                field(m, b, t, &Marker::name, "name", marker);
                field(m, b, t, &Marker::color, "colour", marker);
            },
            [](const Marker& m) { return "marker " + inQuotes(m.name); });
        out_.media = list(base_.media, mine_.media, theirs_.media, [](const Media& m) { return m.id; },
            [&](Media& m, const Media& b, const Media& t, const std::string& media) {
                field(m, b, t, &Media::name, "name", media);
                field(m, b, t, &Media::bpm, "tempo", media, " BPM");
                if (m.file == b.file) std::tie(m.file, m.sampleRate, m.channels, m.frames) = std::tie(t.file, t.sampleRate, t.channels, t.frames);
                else if (t.file != b.file) field(m, b, t, &Media::file, "file", media);
            },
            [](const Media& m) { return "audio file " + inQuotes(m.name); });
        // Which track a device parameter belongs to follows from the device.
        const auto mapping = [](const MidiMapping& m) { return std::make_tuple(m.device, m.channel, m.controller, m.target.device ? TrackId{} : m.track, m.target.device, m.target.param); };
        out_.midiMap = list(base_.midiMap, mine_.midiMap, theirs_.midiMap, mapping,
            [&](MidiMapping& m, const MidiMapping& b, const MidiMapping& t, const std::string& controller) {
                field(m, b, t, &MidiMapping::track, nullptr, controller);
                field(m, b, t, &MidiMapping::from, "start", controller);
                field(m, b, t, &MidiMapping::to, "end", controller);
            },
            [](const MidiMapping& m) { return "the range of controller " + std::to_string(m.controller) + " for " + m.target.param; });
        for (auto& m : out_.midiMap) {
            const Track* owner = nullptr;
            if (m.target.device && out_.findDevice(m.target.device, &owner)) m.track = owner->id;
        }
    }

    // Unstretched audio lasts a number of seconds, so its length in ticks depends on the tempo. Once all three
    // songs have the merged tempo, their clips can be compared and used together.
    void shareTempo() {
        const auto tempo = timeline(base_.tempo, mine_.tempo, theirs_.tempo, false, "the tempo");
        for (Project* p : {&base_, &mine_, &theirs_}) {
            if (equal(p->tempo, tempo)) continue;
            const TempoMap before(*p);
            p->tempo = tempo;
            edit::keepAudioDurations(*p, before);
        }
    }

    // ---------------------------------------------------------------------------- what is there at all
    template <class T>
    static const T* get(const Placed<T>& p) { return p.item ? &**p.item : nullptr; }

    void collect() {
        const auto addTracks = [&](const Project& p, Placed<Track> Versions<Track>::* side) {
            for (const auto& t : p.tracks) tracks_[t->id].*side = {&t, &*t};
            tracks_[p.master->id].*side = {&p.master, &*p.master};
        };
        addTracks(base_, &Versions<Track>::base);
        addTracks(mine_, &Versions<Track>::mine);
        addTracks(theirs_, &Versions<Track>::theirs);
        for (const auto& [id, v] : tracks_) {
            if (!isInvolved(v)) continue;
            addObjects(v.base.track, &Versions<Clip>::base, &Versions<Device>::base, &Versions<AutomationLane>::base);
            addObjects(v.mine.track, &Versions<Clip>::mine, &Versions<Device>::mine, &Versions<AutomationLane>::mine);
            addObjects(v.theirs.track, &Versions<Clip>::theirs, &Versions<Device>::theirs, &Versions<AutomationLane>::theirs);
        }
    }

    // A track that is the same everywhere needs no work.
    static bool isInvolved(const Versions<Track>& v) {
        return !v.base.item || !v.mine.item || !v.theirs.item || !v.base.item->same(*v.mine.item) || !v.base.item->same(*v.theirs.item);
    }

    void addObjects(const Track* t, Placed<Clip> Versions<Clip>::* clips, Placed<Device> Versions<Device>::* devices, Placed<AutomationLane> Versions<AutomationLane>::* lanes) {
        if (!t) return;
        for (const auto& c : t->clips) clips_[c->id].*clips = {&c, t};
        for (const auto& d : t->devices) devices_[d->id].*devices = {&d, t};
        for (const auto& l : t->automation) lanes_[l->id].*lanes = {&l, t};
    }

    // New objects take their numbers from Project::nextId. When both songs gave the same number to different
    // things, their references cannot be told apart. Smaller numbers are no problem: they belong to something
    // that existed before, was removed in base, and has come back.
    Result<void> checkIds() const {
        std::unordered_map<std::uint32_t, std::string> mine;
        std::optional<Error> error;
        const auto addMine = [&](const auto& id, bool isNew) { if (isNew && id.value >= base_.nextId) mine[id.value] = id.str(); };
        const auto check = [&](const auto& id, bool isNew, auto&& isSame) {
            const auto it = isNew && !error ? mine.find(id.value) : mine.end();
            if (it == mine.end() || (it->second == id.str() && isSame())) return;
            error = makeError("id_conflict", "Both versions of the song have created something with the number " + std::to_string(id.value) + " (" + it->second + " and " + id.str() + "), so they cannot be merged.", "Make the changes of one of them again in the other one.");
        };
        const auto each = [&](auto&& fn) {
            for (const auto& [id, v] : tracks_) fn(id, v);
            for (const auto& [id, v] : clips_) fn(id, v);
            for (const auto& [id, v] : devices_) fn(id, v);
            for (const auto& [id, v] : lanes_) fn(id, v);
        };
        const auto find = [](const auto& list, const auto& e) {
            const auto it = std::find_if(list.begin(), list.end(), [&](const auto& o) { return o.id == e.id; });
            return it == list.end() ? nullptr : &*it;
        };
        each([&](const auto& id, const auto& v) { addMine(id, v.mine.item && !v.base.item); });
        for (const auto& m : mine_.markers) addMine(m.id, !find(base_.markers, m));
        for (const auto& m : mine_.media) addMine(m.id, !find(base_.media, m));
        each([&](const auto& id, const auto& v) { check(id, v.theirs.item && !v.base.item, [&] { return v.mine.item && identical(*v.mine.item, *v.theirs.item); }); });
        const auto checkList = [&](const auto& base, const auto& own, const auto& theirs) {
            for (const auto& t : theirs) check(t.id, !find(base, t), [&] { const auto* m = find(own, t); return m && equal(*m, t); });
        };
        checkList(base_.markers, mine_.markers, theirs_.markers);
        checkList(base_.media, mine_.media, theirs_.media);
        if (error) return *error;
        return {};
    }

    // Has a song worked on a track? Taking things away from it does not count: that is no reason to keep it.
    static bool workedOn(const Track& before, const Track& after) {
        const auto anyNew = [&](auto list) {
            return std::any_of((after.*list).begin(), (after.*list).end(), [&](const auto& item) {
                return std::none_of((before.*list).begin(), (before.*list).end(), [&](const auto& old) { return identical(old, item); });
            });
        };
        return !equalStrip(before, after) || anyNew(&Track::clips) || anyNew(&Track::devices) || anyNew(&Track::automation);
    }

    void decideTracks() {
        for (const auto& [id, v] : tracks_) {
            const Track *b = v.base.track, *m = v.mine.track, *t = v.theirs.track;
            if (!b || (m && t)) {
                present_.insert(id);
            } else if (m) {
                if (workedOn(*b, *m)) conflict("track " + trackText(*m) + kGone);
            } else if (t && workedOn(*b, *t)) {
                conflict("track " + trackText(*t) + kStays);
                present_.insert(id);
            }
        }
    }

    // Decides for each object whether it is part of the result and on which track, and merges it.
    template <class T, class Merge, class Name>
    KeptObjects<T> kept(const Objects<T>& objects, Merge&& merge, Name&& name) {
        KeptObjects<T> out;
        const auto keep = [&](const Placed<T>& p, std::initializer_list<TrackId> tracks) {
            for (const TrackId id : tracks)
                if (present_.count(id) != 0) {
                    out.emplace((*p.item)->id, Kept<T>{*p.item, id});
                    return;
                }
        };
        for (const auto& [id, v] : objects) {
            const Placed<T> &b = v.base, &m = v.mine, &t = v.theirs;
            const auto changed = [&, &b = v.base](const Placed<T>& p) { return p.track->id != b.track->id || !identical(*p.item, *b.item); };
            if (!b.item) {
                if (m.item && t.item && !identical(*m.item, *t.item)) conflict(name(t) + kTwice);
                const Placed<T>& added = t.item ? t : m;
                keep(added, {added.track->id});
            } else if (m.item && t.item) {
                const bool movedByMine = m.track->id != b.track->id, movedByTheirs = t.track->id != b.track->id;
                if (movedByMine && movedByTheirs && m.track->id != t.track->id) conflict("track of " + name(m) + ": " + inQuotes(t.track->name) + " instead of " + inQuotes(m.track->name));
                keep(m, {movedByTheirs ? t.track->id : m.track->id, t.track->id, m.track->id});
                const auto it = out.find(id);
                if (it == out.end() || identical(*t.item, *b.item)) continue;
                if (identical(*m.item, *b.item)) it->second.item = *t.item;
                else merge(it->second.item.edit(), **b.item, **t.item, name(m));
            } else if (m.item) {
                // Off to another track before theirs removed the old one with everything on it: it stays there.
                const bool withTrack = !theirs_.findTrack(b.track->id);
                if (withTrack && m.track->id != b.track->id) keep(m, {m.track->id});
                else if (!withTrack && changed(m)) conflict(name(m) + kGone);
            } else if (t.item) {
                const bool withTrack = !mine_.findTrack(b.track->id);
                if (!changed(t) && !(withTrack && present_.count(b.track->id) != 0)) continue;
                if (!withTrack) conflict(name(t) + kStays);
                keep(t, {t.track->id});
            }
        }
        return out;
    }

    // When both sides put something else in the place of a device, or mine replaced what theirs worked on, only
    // one of the two can be there: a track has one instrument.
    void dropSecondReplacements(KeptObjects<Device>& devices) {
        for (const auto& [id, v] : tracks_) {
            if (!v.base.item || !v.mine.item || !v.theirs.item || !isInvolved(v)) continue;
            const auto base = idsOf(v.base.track->devices), mine = idsOf(v.mine.track->devices), theirs = idsOf(v.theirs.track->devices);
            for (const DeviceId old : base) {
                if (std::find(mine.begin(), mine.end(), old) != mine.end()) continue;
                const auto it = devices.find(old);
                const bool stays = it != devices.end() && it->second.track == id;
                const bool replaced = std::find(theirs.begin(), theirs.end(), old) == theirs.end() && !replacementsOf(old, base, theirs).empty();
                if (!stays && !replaced) continue;
                for (const DeviceId second : replacementsOf(old, base, mine)) {
                    const Versions<Device>& other = devices_.at(second);
                    if (other.base.item || other.theirs.item || devices.erase(second) == 0) continue;
                    conflict("device " + inQuotes((*other.mine.item)->name) + " on " + inQuotes(v.mine.track->name) + " is gone: its place was taken on both sides");
                }
            }
        }
    }

    // -------------------------------------------------------------------------------------- links
    // Clips of one group have to share their content. The merged one is with those that were in the group
    // before; clips that came to it since then follow, first of all the one that copies were made of.
    void joinLinks(KeptObjects<Clip>& clips) const {
        for (auto& [id, c] : clips)
            if (const auto it = sameGroup_.find(c.item->linkGroup); it != sameGroup_.end()) c.item.edit().linkGroup = it->second;
        const auto rank = [&](const Clip& c) {
            const Clip* before = get(clips_.at(c.id).base);
            return !before ? 2 : before->linkGroup != c.linkGroup ? 1 : 0;
        };
        std::unordered_map<std::uint32_t, Cow<MidiContent>> shared;
        for (const int now : {0, 1, 2})
            for (auto& [id, c] : clips)
                if (c.item->linkGroup != 0 && rank(*c.item) == now) {
                    const auto it = shared.emplace(c.item->linkGroup, c.item->midi).first;
                    if (!it->second.same(c.item->midi)) c.item.edit().midi = it->second;
                }
    }

    // Notes belong to one clip or to one group of linked clips. The same ones are in two places when one side
    // worked on a clip that the other side has unlinked or removed after linking copies to it, or when both
    // have given the same numbers to new notes.
    void separateNoteIds(KeptObjects<Clip>& clips) {
        std::unordered_set<NoteId> taken;
        std::unordered_map<std::uint32_t, Cow<MidiContent>> groups;     // the ones that are done
        const auto isTaken = [&](const Note& n) { return taken.count(n.id) != 0; };
        for (auto& [id, c] : clips) {
            if (const auto it = groups.find(c.item->linkGroup); it != groups.end()) {
                if (!it->second.same(c.item->midi)) c.item.edit().midi = it->second;
                continue;
            }
            if (std::any_of(c.item->midi->notes.begin(), c.item->midi->notes.end(), isTaken)) {
                auto& notes = c.item.edit().midi.edit().notes;
                for (auto& n : notes)
                    if (isTaken(n)) n.id = out_.makeId<NoteId>();
                std::sort(notes.begin(), notes.end(), noteOrder);
            }
            for (const auto& n : c.item->midi->notes) taken.insert(n.id);
            if (c.item->linkGroup != 0) groups.emplace(c.item->linkGroup, c.item->midi);
        }
    }

    // --------------------------------------------------------------------------------- automation lanes
    // Lanes are on the track of their device, and there is one for each parameter.
    void followDevices(KeptObjects<AutomationLane>& lanes, const KeptObjects<Device>& devices) {
        std::map<std::tuple<TrackId, DeviceId, std::string>, LaneId> taken;
        for (auto it = lanes.begin(); it != lanes.end();) {
            Kept<AutomationLane>& l = it->second;
            const ParamRef& target = l.item->target;
            if (target.device) {
                const auto device = devices.find(target.device);
                if (device == devices.end()) {
                    it = lanes.erase(it);
                    continue;
                }
                l.track = device->second.track;
            }
            const auto [other, isFirst] = taken.try_emplace({l.track, target.device, target.param}, it->first);
            if (isFirst) {
                ++it;
                continue;
            }
            conflict("automation of " + target.param + " on " + inQuotes(nameOf(l.track)) + " was drawn on both sides");
            const bool theirs = lanes_.at(it->first).theirs.item != nullptr;
            if (theirs) lanes.erase(std::exchange(other->second, it->first));
            it = theirs ? std::next(it) : lanes.erase(it);
        }
    }

    std::string nameOf(TrackId id) const {
        const Versions<Track>& v = tracks_.at(id);
        return (v.mine.track ? v.mine.track : v.theirs.track)->name;
    }

    // ----------------------------------------------------------------------------------- the result
    // The order of what is in any of the lists: theirs if they have moved something, otherwise mine. What is
    // missing there comes behind the neighbour it has in its own list.
    template <class AnyId>
    std::vector<AnyId> order(const std::vector<AnyId>& base, const std::vector<AnyId>& mine, const std::vector<AnyId>& theirs, const std::string& what) {
        const bool byTheirs = !movedIds(base, theirs).empty();
        if (byTheirs && !movedIds(base, mine).empty() && !movedIds(mine, theirs).empty()) conflict("the order of " + what + " was changed on both sides");
        std::vector<AnyId> out = byTheirs ? theirs : mine;
        const std::vector<AnyId>& other = byTheirs ? mine : theirs;
        std::unordered_set<AnyId> known(out.begin(), out.end());
        for (std::size_t i = 0; i < other.size(); ++i)
            if (known.insert(other[i]).second) out.insert(i == 0 ? out.begin() : std::find(out.begin(), out.end(), other[i - 1]) + 1, other[i]);
        return out;
    }

    template <class T>
    static void arrange(std::vector<Cow<T>>& items, const std::vector<IdType<T>>& order) {
        std::unordered_map<IdType<T>, std::size_t> place;
        for (std::size_t i = 0; i < order.size(); ++i) place[order[i]] = i;
        const auto at = [&](const Cow<T>& item) { const auto it = place.find(item->id); return it == place.end() ? order.size() : it->second; };
        std::stable_sort(items.begin(), items.end(), [&](const Cow<T>& a, const Cow<T>& b) { return at(a) < at(b); });
    }

    void assemble(KeptObjects<Clip>& clips, KeptObjects<Device>& devices, KeptObjects<AutomationLane>& lanes) {
        std::unordered_map<TrackId, Track> contents;            // only the lists are used
        for (auto& [id, c] : clips) contents[c.track].clips.push_back(std::move(c.item));
        for (auto& [id, d] : devices) contents[d.track].devices.push_back(std::move(d.item));
        for (auto& [id, l] : lanes) contents[l.track].automation.push_back(std::move(l.item));

        const auto build = [&](TrackId id) -> Cow<Track> {
            const Versions<Track>& v = tracks_.at(id);
            if (!isInvolved(v)) return *v.mine.item;
            const Track *b = v.base.track, *m = v.mine.track, *t = v.theirs.track;
            Track out = m && (b || !t) ? *m : *t;
            if (b && m && t) strip(out, *b, *t, trackText(*m));
            if (!b && m && t && !equalStrip(*m, *t)) conflict("track " + trackText(*t) + kTwice);
            Track& lists = contents[id];
            std::sort(lists.clips.begin(), lists.clips.end(), [](const auto& x, const auto& y) { return x->start < y->start || (x->start == y->start && x->id < y->id); });
            const auto ids = [](const Track* track, auto list) { return track ? idsOf(track->*list) : decltype(idsOf(track->*list)){}; };
            arrange(lists.devices, order(ids(b, &Track::devices), ids(m, &Track::devices), ids(t, &Track::devices), "the devices on " + inQuotes(out.name)));
            arrange(lists.automation, order(ids(b, &Track::automation), ids(m, &Track::automation), ids(t, &Track::automation), "the automation on " + inQuotes(out.name)));
            out.clips = std::move(lists.clips);
            out.devices = std::move(lists.devices);
            out.automation = std::move(lists.automation);

            // A track that is the same as on one side stays the same object, so that others see that at once.
            const auto same = [](const auto& x, const auto& y) { return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const auto& p, const auto& q) { return p.same(q); }); };
            for (const auto* side : {v.mine.item, v.theirs.item})
                if (side && equalStrip(**side, out) && equalSession(**side, out) && same((*side)->clips, out.clips) && same((*side)->devices, out.devices) && same((*side)->automation, out.automation)) return *side;
            return Cow<Track>(std::move(out));
        };
        out_.tracks.clear();
        for (const TrackId id : order(idsOf(base_.tracks), idsOf(mine_.tracks), idsOf(theirs_.tracks), "the tracks"))
            if (present_.count(id) != 0) out_.tracks.push_back(build(id));
        out_.master = build(mine_.master->id);
    }

    // Clips of the two sides may lie on top of each other now. Those of mine do not overlap each other, so it
    // is enough to make room for every clip that is not where mine has it.
    Result<void> makeRoomForTheirs() {
        std::vector<std::pair<TrackId, ClipId>> placed;
        for (const auto& t : out_.tracks) {
            const auto& clips = t->clips;
            const auto overlap = std::adjacent_find(clips.begin(), clips.end(), [](const auto& a, const auto& b) { return a->end() > b->start; });
            if (overlap == clips.end()) continue;
            for (const auto& c : clips) {
                const Placed<Clip>& own = clips_.at(c->id).mine;
                if (!own.item || own.track->id != t->id || (*own.item)->start != c->start || (*own.item)->length != c->length) placed.emplace_back(t->id, c->id);
            }
        }
        for (const auto& [trackId, id] : placed) {
            const Track* track = nullptr;
            const Clip* c = out_.findClip(id, &track);
            if (!c) continue;                                   // has given way to another one itself
            const Tick start = c->start, end = c->end();
            if (std::none_of(track->clips.begin(), track->clips.end(), [&](const auto& other) { return other->id != id && other->start < end && other->end() > start; })) continue;
            conflict("clip " + clipText(*c, *track) + " has cut other clips on " + inQuotes(track->name) + " from beat " + beatsText(start) + " to " + beatsText(end));
            if (const auto r = edit::makeRoom(out_, trackId, start, end, {id}); !r) return r;
        }
        return {};
    }

    // Sends that are fine on their own can form a loop together. Theirs has none, so one of mine is in it.
    void breakLoops() {
        for (auto& ref : out_.tracks) {
            const Track* theirs = theirs_.findTrack(ref->id);
            for (std::size_t i = 0; i < ref->sends.size();) {
                const TrackId target = ref->sends[i].target;
                const bool isTheirs = theirs && std::any_of(theirs->sends.begin(), theirs->sends.end(), [&](const Send& s) { return s.target == target; });
                if (isTheirs || !out_.findTrack(target) || edit::canSendTo(out_, ref->id, target)) {
                    ++i;
                    continue;
                }
                conflict("send of " + trackText(*ref) + " to " + target.str() + " is gone, because it would create a feedback loop");
                auto& sends = ref.edit().sends;
                sends.erase(sends.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
    }

    // An audio file that one side has taken out of the song stays when the result uses it. Devices name files
    // by their id anywhere in their state.
    void keepUsedMedia() {
        const auto isUsed = [&](const std::string& id) {
            const auto usedOn = [&](const Track& t) {
                return t.frozenMedia.str() == id || std::any_of(t.clips.begin(), t.clips.end(), [&](const auto& c) { return c->type == ClipType::audio && c->audio.media.str() == id; })
                    || std::any_of(t.devices.begin(), t.devices.end(), [&](const auto& d) { return mentions(*d->state, id); });
            };
            return usedOn(*out_.master) || std::any_of(out_.tracks.begin(), out_.tracks.end(), [&](const auto& t) { return usedOn(*t); });
        };
        for (const Project* side : {&mine_, &theirs_})
            for (const auto& m : side->media)
                if (!out_.findMedia(m.id) && isUsed(m.id.str())) out_.media.push_back(m);
    }

    static constexpr const char* kGone = " was changed on one side and removed on the other: it is gone";
    static constexpr const char* kStays = " was changed on one side and removed on the other: it stays";
    static constexpr const char* kTwice = " was added on both sides, but not in the same way";

    Project base_, mine_, theirs_, out_;
    Objects<Track> tracks_;                                     // all of them
    Objects<Clip> clips_;                                       // only those on tracks that differ
    Objects<Device> devices_;
    Objects<AutomationLane> lanes_;
    std::unordered_set<TrackId> present_;                       // tracks of the result
    std::map<std::tuple<const void*, const void*, const void*>, Cow<MidiContent>> contents_;
    std::unordered_map<std::uint32_t, std::uint32_t> sameGroup_;
};

// Not even the session state differs.
bool identical(const Project& a, const Project& b) {
    const auto track = [](const Cow<Track>& x, const Cow<Track>& y) { return x.same(y) || (x->id == y->id && identical(*x, *y) && equalSession(*x, *y)); };
    return equalInfo(a, b) && equal(a.tempo, b.tempo) && equal(a.meters, b.meters) && equal(a.key, b.key) && equal(a.markers, b.markers) && equal(a.loop, b.loop) && equal(a.viewState, b.viewState)
        && std::equal(a.tracks.begin(), a.tracks.end(), b.tracks.begin(), b.tracks.end(), track) && track(a.master, b.master);
}

}  // namespace

Result<Project> mergeProjects(const Project& base, const Project& mine, const Project& theirs, std::vector<std::string>* conflicts) {
    if (base.master->id != mine.master->id || base.master->id != theirs.master->id) return makeError("invalid_params", "These are different songs, not versions of one song.");
    const bool onlyTheirs = identical(base, mine);
    if (onlyTheirs || identical(base, theirs)) {
        Project out = onlyTheirs ? theirs : mine;
        out.nextId = std::max({base.nextId, mine.nextId, theirs.nextId});
        return out;
    }
    Merger merger(base, mine, theirs);
    auto merged = merger.run();
    if (merged && conflicts) conflicts->insert(conflicts->end(), merger.conflicts.begin(), merger.conflicts.end());
    return merged;
}

}  // namespace bitlody
