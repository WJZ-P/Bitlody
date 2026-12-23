// Editing operations on tracks: order, groups, copies and sends.
#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace bitlody::edit {

namespace {

using TrackSet = std::unordered_set<TrackId>;

constexpr int kTrackColors = 15;    // the 16th is the master's
constexpr int kLastColor = 15;

std::string quoted(const Track& t) { return t.id.str() + " \"" + t.name + "\""; }

// ------------------------------------------------------------------------------------------ names
const char* baseName(TrackType type, bool chinese) {
    switch (type) {
        case TrackType::instrument: return chinese ? "乐器" : "Instrument";
        case TrackType::audio: return chinese ? "音频" : "Audio";
        case TrackType::group: return chinese ? "编组" : "Group";
        case TrackType::fxReturn: return chinese ? "返回" : "Return";
        case TrackType::master: return chinese ? "总线" : "Master";
    }
    return "Track";
}

std::unordered_set<std::string> namesOf(const Project& p) {
    std::unordered_set<std::string> names;
    for (const auto& t : p.tracks) names.insert(t->name);
    return names;
}

// "Lead" -> "Lead 2" -> "Lead 3". Longer numbers are part of the name: "Kick 808" -> "Kick 808 2".
std::string copyName(const std::string& name, const std::unordered_set<std::string>& taken) {
    if (name.empty()) return name;
    std::string base = name;
    int number = 1;
    if (const auto space = name.rfind(' '); space != std::string::npos && space > 0 && name.size() - space <= 3 && space + 1 < name.size()) {
        const std::string_view digits = std::string_view(name).substr(space + 1);
        if (std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            base = name.substr(0, space);
            number = std::stoi(std::string(digits));
        }
    }
    std::string next;
    do next = base + " " + std::to_string(++number);
    while (taken.count(next) != 0);
    return next;
}

// -------------------------------------------------------------------------------------- hierarchy
// The groups above each track, without searching the track list at every step.
class Ancestry {
public:
    explicit Ancestry(const Project& p) {
        for (const auto& t : p.tracks) parents_[t->id] = t->parent;
    }
    TrackId parentOf(TrackId id) const {
        const auto it = parents_.find(id);
        return it == parents_.end() ? TrackId{} : it->second;
    }
    // The groups around a track, innermost first.
    std::vector<TrackId> above(TrackId id) const {
        std::vector<TrackId> out;
        for (TrackId g = parentOf(id); g && out.size() < parents_.size(); g = parentOf(g)) out.push_back(g);
        return out;
    }
    bool isInside(TrackId id, const TrackSet& groups) const {
        const auto around = above(id);
        return std::any_of(around.begin(), around.end(), [&](TrackId g) { return groups.count(g) != 0; });
    }

private:
    std::unordered_map<TrackId, TrackId> parents_;
};

struct Selection {
    std::vector<TrackId> top;       // the tracks that are not inside another selected one, in display order
    TrackSet all;                   // these and everything inside them
};

Result<Selection> select(const Project& p, const std::vector<TrackId>& ids) {
    if (ids.empty()) return makeError("invalid_params", "No tracks were given.");
    TrackSet given;
    for (const TrackId id : ids) {
        const auto track = requireTrack(p, id);
        if (!track) return track.error();
        if ((*track)->type == TrackType::master) return makeError("wrong_type", "The master track always stays where it is.", "Choose other tracks.");
        given.insert(id);
    }
    Selection s;
    const Ancestry ancestry(p);
    for (const auto& t : p.tracks) {
        const bool inside = ancestry.isInside(t->id, given);
        if (given.count(t->id) != 0 && !inside) s.top.push_back(t->id);
        if (given.count(t->id) != 0 || inside) s.all.insert(t->id);
    }
    return s;
}

Result<void> checkGroup(const Project& p, TrackId group) {
    if (!group) return {};
    const auto track = requireTrack(p, group);
    if (!track) return track.error();
    if ((*track)->type != TrackType::group) return makeError("wrong_type", quoted(**track) + " is not a group.", "Give the id of a group track, or leave it out for the top level.");
    return {};
}

std::size_t placeInList(const Project& p, int index) {
    return index < 0 ? p.tracks.size() : std::min(static_cast<std::size_t>(index), p.tracks.size());
}

// ------------------------------------------------------------------------------- references to tracks
// The return a "send:<track id>" automation target belongs to.
TrackId sendTarget(const std::string& param) {
    constexpr std::string_view prefix = "send:";
    if (param.compare(0, prefix.size(), prefix) != 0) return {};
    return TrackId::parse(std::string_view(param).substr(prefix.size())).value_or(TrackId{});
}

// The track a device listens to: the entry "sidechain" of its state, see ProcessInfo in devices/Device.h.
constexpr const char* kSidechain = "sidechain";

TrackId sidechainOf(const Device& d) {
    const Json& state = *d.state;
    if (!state.is_object()) return {};
    const auto it = state.find(kSidechain);
    if (it == state.end() || !it->is_string()) return {};
    return TrackId::parse(it->get_ref<const std::string&>()).value_or(TrackId{});
}

// Does the track have what an automation lane or a MIDI mapping wants to control?
bool hasTarget(const Track& t, const ParamRef& target) {
    if (target.device) return std::any_of(t.devices.begin(), t.devices.end(), [&](const auto& d) { return d->id == target.device; });
    const TrackId to = sendTarget(target.param);
    return !to || std::any_of(t.sends.begin(), t.sends.end(), [&](const Send& s) { return s.target == to; });
}

// Can audio that enters return `from` get to return `to` through sends?
bool feedsInto(const Project& p, TrackId from, TrackId to) {
    std::vector<TrackId> pending{from};
    TrackSet seen{from};
    while (!pending.empty()) {
        const TrackId id = pending.back();
        pending.pop_back();
        if (id == to) return true;
        if (const Track* t = p.findTrack(id))
            for (const auto& s : t->sends)
                if (seen.insert(s.target).second) pending.push_back(s.target);
    }
    return false;
}

// ----------------------------------------------------------------------------------------- copying
// Copies tracks with new ids. References among the copied tracks lead to the copies afterwards.
class TrackCopier {
public:
    TrackCopier(Project& p, const TrackSet& tracks) : project_(p) {
        for (const auto& t : p.tracks) {
            if (tracks.count(t->id) == 0) continue;
            tracks_[t->id] = p.makeId<TrackId>();
            for (const auto& c : t->clips)
                if (c->linkGroup != 0) ++links_[c->linkGroup].clips;
        }
    }

    Track copy(const Track& source) {
        Track t = source;
        t.id = mapped(source.id);
        t.parent = mapped(source.parent);
        t.armed = false;
        for (auto& s : t.sends) s.target = mapped(s.target);

        std::unordered_map<DeviceId, DeviceId> devices;
        for (auto& ref : t.devices) {
            Device& d = ref.edit();
            const DeviceId old = std::exchange(d.id, project_.makeId<DeviceId>());
            devices[old] = d.id;
            if (const TrackId heard = sidechainOf(d); heard && mapped(heard) != heard) d.state.edit()[kSidechain] = mapped(heard).str();
        }
        for (auto& ref : t.automation) {
            AutomationLane& l = ref.edit();
            l.id = project_.makeId<LaneId>();
            if (const auto it = devices.find(l.target.device); it != devices.end()) l.target.device = it->second;
            else if (const TrackId to = sendTarget(l.target.param); !l.target.device && to) l.target.param = "send:" + mapped(to).str();
        }
        for (auto& ref : t.clips) {
            Clip& c = ref.edit();
            c.id = project_.makeId<ClipId>();
            if (c.type == ClipType::midi) copyNotes(c);
        }
        return t;
    }

private:
    struct Link {
        int clips = 0;                  // copied clips of the group
        std::uint32_t copy = 0;         // group of the copies, once there is one
        Cow<MidiContent> notes;
    };

    TrackId mapped(TrackId id) const {
        const auto it = tracks_.find(id);
        return it == tracks_.end() ? id : it->second;
    }

    void copyNotes(Clip& c) {
        Link* link = c.linkGroup != 0 ? &links_[c.linkGroup] : nullptr;
        if (link && link->copy != 0) {
            c.linkGroup = link->copy;
            c.midi = link->notes;
            return;
        }
        for (auto& n : c.midi.edit().notes) n.id = project_.makeId<NoteId>();
        c.linkGroup = 0;
        if (link && link->clips > 1) {
            c.linkGroup = link->copy = project_.nextId++;
            link->notes = c.midi;
        }
    }

    Project& project_;
    std::unordered_map<TrackId, TrackId> tracks_;
    std::unordered_map<std::uint32_t, Link> links_;
};

}  // namespace

// ------------------------------------------------------------------------------------------- order
void restoreTrackOrder(Project& p) {
    TrackSet groups;
    for (const auto& t : p.tracks)
        if (t->type == TrackType::group) groups.insert(t->id);

    std::vector<std::size_t> top, returns;
    std::unordered_map<TrackId, std::vector<std::size_t>> members;
    for (std::size_t i = 0; i < p.tracks.size(); ++i) {
        const Track& t = *p.tracks[i];
        (t.type == TrackType::fxReturn ? returns : groups.count(t.parent) != 0 ? members[t.parent] : top).push_back(i);
    }
    top.insert(top.end(), returns.begin(), returns.end());

    std::vector<std::size_t> order;
    std::vector<bool> placed(p.tracks.size(), false);
    std::vector<std::size_t> pending(top.rbegin(), top.rend());
    while (!pending.empty()) {
        const std::size_t i = pending.back();
        pending.pop_back();
        order.push_back(i);
        placed[i] = true;
        if (const auto it = members.find(p.tracks[i]->id); it != members.end()) pending.insert(pending.end(), it->second.rbegin(), it->second.rend());
    }
    // Groups that contain each other (only in damaged files) cannot be reached from the top level.
    for (std::size_t i = 0; i < placed.size(); ++i)
        if (!placed[i]) order.push_back(i);

    if (std::is_sorted(order.begin(), order.end())) return;
    std::vector<Cow<Track>> sorted;
    sorted.reserve(order.size());
    for (const std::size_t i : order) sorted.push_back(std::move(p.tracks[i]));
    p.tracks = std::move(sorted);
}

std::string defaultTrackName(const Project& p, TrackType type, bool chinese) {
    const auto taken = namesOf(p);
    auto number = std::count_if(p.tracks.begin(), p.tracks.end(), [&](const auto& t) { return t->type == type; });
    std::string name;
    do name = std::string(baseName(type, chinese)) + " " + std::to_string(++number);
    while (taken.count(name) != 0);
    return name;
}

int nextTrackColor(const Project& p) {
    int uses[kTrackColors] = {};
    for (const auto& t : p.tracks)
        if (t->color >= 0 && t->color < kTrackColors) ++uses[t->color];
    return static_cast<int>(std::min_element(uses, uses + kTrackColors) - uses);
}

void dropDanglingReferences(Project& p) {
    TrackSet tracks{p.master->id}, returns;
    for (const auto& t : p.tracks) {
        tracks.insert(t->id);
        if (t->type == TrackType::fxReturn) returns.insert(t->id);
    }
    const auto clean = [&](Cow<Track>& ref) {
        const auto noReturn = [&](const Send& s) { return returns.count(s.target) == 0; };
        if (std::any_of(ref->sends.begin(), ref->sends.end(), noReturn)) {
            auto& sends = ref.edit().sends;
            sends.erase(std::remove_if(sends.begin(), sends.end(), noReturn), sends.end());
        }
        const auto noTarget = [&](const Cow<AutomationLane>& l) { return !hasTarget(*ref, l->target); };
        if (std::any_of(ref->automation.begin(), ref->automation.end(), noTarget)) {
            Track& t = ref.edit();
            t.automation.erase(std::remove_if(t.automation.begin(), t.automation.end(), noTarget), t.automation.end());
        }
        for (std::size_t i = 0; i < ref->devices.size(); ++i)
            if (const TrackId heard = sidechainOf(*ref->devices[i]); heard && tracks.count(heard) == 0) ref.edit().devices[i].edit().state.edit().erase(kSidechain);
    };
    for (auto& t : p.tracks) clean(t);
    clean(p.master);
    p.midiMap.erase(std::remove_if(p.midiMap.begin(), p.midiMap.end(), [&](const MidiMapping& m) {
        const Track* t = p.findTrack(m.track);
        return !t || !hasTarget(*t, m.target);
    }), p.midiMap.end());
}

// --------------------------------------------------------------------------------------- operations
Result<TrackId> addTrack(Project& p, const NewTrack& options) {
    if (options.type == TrackType::master) return makeError("invalid_params", "A song has exactly one master track.", "Use the type instrument, audio, group or return.");
    if (const auto r = checkGroup(p, options.parent); !r) return r.error();
    if (options.parent && options.type == TrackType::fxReturn) return makeError("not_possible", "A return track cannot be inside a group.", "Add it without a group.");

    Track t;
    t.type = options.type;
    t.name = options.name.empty() ? defaultTrackName(p, options.type) : options.name;
    t.color = options.color < 0 ? nextTrackColor(p) : std::min(options.color, kLastColor);
    t.parent = options.parent;
    const TrackId id = t.id = p.makeId<TrackId>();
    p.tracks.insert(p.tracks.begin() + static_cast<std::ptrdiff_t>(placeInList(p, options.index)), Cow<Track>(std::move(t)));
    restoreTrackOrder(p);
    return id;
}

Result<void> removeTracks(Project& p, const std::vector<TrackId>& ids, GroupMembers members) {
    const auto selection = select(p, ids);
    if (!selection) return selection.error();
    const TrackSet gone = members == GroupMembers::remove ? selection->all : TrackSet(ids.begin(), ids.end());

    const Ancestry ancestry(p);
    for (auto& ref : p.tracks) {
        if (gone.count(ref->id) != 0 || gone.count(ref->parent) == 0) continue;
        const auto around = ancestry.above(ref->id);
        const auto home = std::find_if(around.begin(), around.end(), [&](TrackId g) { return gone.count(g) == 0; });
        ref.edit().parent = home == around.end() ? TrackId{} : *home;
    }
    p.tracks.erase(std::remove_if(p.tracks.begin(), p.tracks.end(), [&](const auto& t) { return gone.count(t->id) != 0; }), p.tracks.end());
    dropDanglingReferences(p);
    restoreTrackOrder(p);
    return {};
}

Result<void> moveTracks(Project& p, const std::vector<TrackId>& ids, int index, TrackId parent) {
    const auto selection = select(p, ids);
    if (!selection) return selection.error();
    if (const auto r = checkGroup(p, parent); !r) return r;
    if (selection->all.count(parent) != 0) return makeError("not_possible", "The group " + quoted(*p.findTrack(parent)) + " cannot be moved into itself.", "Choose a group outside of the moved tracks.");
    if (parent)
        for (const TrackId id : selection->top)
            if (const Track& t = *p.findTrack(id); t.type == TrackType::fxReturn) return makeError("not_possible", "The return track " + quoted(t) + " cannot be put into a group.", "Leave the group out.");

    std::vector<Cow<Track>> moved, order;
    const std::size_t at = placeInList(p, index), count = p.tracks.size();
    for (const auto& t : p.tracks)
        if (selection->all.count(t->id) != 0) moved.push_back(t);
    for (std::size_t i = 0; i <= count; ++i) {
        if (i == at) order.insert(order.end(), moved.begin(), moved.end());
        if (i < count && selection->all.count(p.tracks[i]->id) == 0) order.push_back(p.tracks[i]);
    }
    moved.clear();
    p.tracks = std::move(order);
    for (const TrackId id : selection->top)
        if (p.findTrack(id)->parent != parent) p.editTrack(id)->parent = parent;
    restoreTrackOrder(p);
    return {};
}

Result<std::vector<TrackId>> duplicateTracks(Project& p, const std::vector<TrackId>& ids) {
    const auto selection = select(p, ids);
    if (!selection) return selection.error();

    // Copies go behind the last original inside the same group, so that A B becomes A B A2 B2.
    std::unordered_map<TrackId, TrackId> lastInGroup;
    for (const TrackId id : selection->top) lastInGroup[p.findTrack(id)->parent] = id;

    TrackCopier copier(p, selection->all);
    const Ancestry ancestry(p);
    auto names = namesOf(p);
    std::vector<TrackId> result;
    std::unordered_map<TrackId, std::vector<Cow<Track>>> behind;    // original -> copies that follow it
    for (const auto& ref : p.tracks) {
        if (selection->all.count(ref->id) == 0) continue;
        const bool top = std::find(selection->top.begin(), selection->top.end(), ref->id) != selection->top.end();
        Track copy = copier.copy(*ref);
        TrackId root = ref->id;
        if (top) {
            copy.name = copyName(ref->name, names);
            names.insert(copy.name);
            result.push_back(copy.id);
        } else {
            for (const TrackId g : ancestry.above(ref->id))
                if (selection->all.count(g) != 0) root = g;
        }
        behind[lastInGroup[ancestry.parentOf(root)]].emplace_back(std::move(copy));
    }

    std::vector<Cow<Track>> order;
    for (const auto& ref : p.tracks) {
        order.push_back(ref);
        if (const auto it = behind.find(ref->id); it != behind.end()) order.insert(order.end(), it->second.begin(), it->second.end());
    }
    behind.clear();
    p.tracks = std::move(order);
    restoreTrackOrder(p);
    return result;
}

Result<TrackId> groupTracks(Project& p, const std::vector<TrackId>& ids, std::string name) {
    const auto selection = select(p, ids);
    if (!selection) return selection.error();
    for (const TrackId id : selection->top)
        if (const Track& t = *p.findTrack(id); t.type == TrackType::fxReturn) return makeError("not_possible", "The return track " + quoted(t) + " cannot be put into a group.", "Group only instrument, audio and group tracks.");

    // The new group sits in the innermost group that contains all of the tracks.
    const Ancestry ancestry(p);
    NewTrack group;
    group.type = TrackType::group;
    group.name = std::move(name);
    group.index = p.trackIndex(selection->top.front());
    for (const TrackId candidate : ancestry.above(selection->top.front()))
        if (std::all_of(selection->top.begin(), selection->top.end(), [&](TrackId id) { return ancestry.isInside(id, {candidate}); })) {
            group.parent = candidate;
            break;
        }
    const auto id = addTrack(p, group);
    if (!id) return id;
    for (const TrackId member : selection->top) p.editTrack(member)->parent = *id;
    restoreTrackOrder(p);
    return id;
}

// ------------------------------------------------------------------------------------------- sends
bool canSendTo(const Project& p, TrackId track, TrackId target) {
    const Track *from = p.findTrack(track), *to = p.findTrack(target);
    return from && to && from->type != TrackType::master && to->type == TrackType::fxReturn && !feedsInto(p, target, track);
}

Result<void> setSend(Project& p, TrackId track, const Send& send) {
    const auto source = requireTrack(p, track);
    if (!source) return source.error();
    if ((*source)->type == TrackType::master) return makeError("wrong_type", "The master track has no sends.", "Put the effect directly on the master, or send from the tracks.");
    const auto target = requireTrack(p, send.target);
    if (!target) return target.error();
    if ((*target)->type != TrackType::fxReturn) return makeError("wrong_type", quoted(**target) + " is not a return track.", "Sends go to return tracks; add one with the type \"return\" first.");
    if (!canSendTo(p, track, send.target)) return makeError("not_possible", "A send from " + quoted(**source) + " to " + quoted(**target) + " would create a feedback loop.", "Remove the send in the other direction first.");
    if (!std::isfinite(send.levelDb)) return makeError("invalid_params", "The send level must be a number in dB.");

    Send s = send;
    s.levelDb = std::clamp(s.levelDb, kSilenceDb, 12.0);
    auto& sends = p.editTrack(track)->sends;
    const auto existing = std::find_if(sends.begin(), sends.end(), [&](const Send& e) { return e.target == s.target; });
    if (existing != sends.end()) *existing = s;
    else sends.push_back(s);
    return {};
}

Result<void> removeSend(Project& p, TrackId track, TrackId target) {
    const auto source = requireTrack(p, track);
    if (!source) return source.error();
    const auto isIt = [&](const Send& s) { return s.target == target; };
    if (std::none_of((*source)->sends.begin(), (*source)->sends.end(), isIt)) {
        const auto to = requireTrack(p, target);
        return to ? makeError("not_found", quoted(**source) + " has no send to " + quoted(**to) + ".") : to.error();
    }
    auto& sends = p.editTrack(track)->sends;
    sends.erase(std::remove_if(sends.begin(), sends.end(), isIt), sends.end());
    dropDanglingReferences(p);
    return {};
}

}  // namespace bitlody::edit
