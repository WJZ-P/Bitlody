// track_edit and the single commands for tracks: adding, mixing, order, groups, sends, recording inputs.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "core/ProjectJson.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace bitlody::cmd {

namespace {

// ----------------------------------------------------------------------------------------- reading
constexpr std::array<const char*, 16> kColors = {"red", "orange", "yellow", "lime", "green", "teal", "cyan", "blue", "indigo", "violet", "magenta", "pink", "rose", "brown", "grey", "white"};

std::string freshName(EditScope& s, TrackType type) { return edit::defaultTrackName(s.song, type, s.session().chinese()); }

// "Drums" or "none"; an empty id means out of all groups.
Result<TrackId> readGroup(EditScope& s, const Args& a) {
    const auto text = a.text("group");
    if (sameName(text, "none") || trimmed(text).empty()) return TrackId{};
    const auto id = findTrack(s.song, text);
    if (!id) return id.error();
    if (const Track* t = s.song.findTrack(*id); t->type != TrackType::group) return makeError("wrong_type", trackName(*t) + " is no group.", "Create one with the operation \"group\".");
    return *id;
}

// A place in front of `before`, as an index for core/Edit.h.
Result<int> readBefore(EditScope& s, const Args& a) {
    const auto id = findTrack(s.song, a.text("before"));
    if (!id) return id.error();
    const int index = s.song.trackIndex(*id);
    if (index < 0) return makeError("invalid_params", "before: the master is always last.");
    return index;
}

Result<void> putSound(EditScope& s, Memory& memory, TrackId id, const std::string& text) {
    if (sameName(text, "none")) return {};
    const bool instrument = s.song.findTrack(id)->type == TrackType::instrument;
    const auto sound = findSound(s.session(), memory.presets(s.session()), text, instrument ? DeviceKind::instrument : DeviceKind::audioEffect);
    if (!sound) return sound.error();
    const auto added = edit::addDevice(s.song, id, sound->device, roleOf(s.session()));
    return added ? Result<void>() : Result<void>(added.error());
}

std::string firstInstrument() {
    for (const auto& d : builtinDevices())
        if (d.kind == DeviceKind::instrument) return d.type;
    return "none";
}

Result<void> putSends(EditScope& s, TrackId id, const Json& sends) {
    for (auto it = sends.begin(); it != sends.end(); ++it) {
        const auto to = findTrack(s.song, it.key());
        if (!to) {
            Error e = to.error();
            e.hint += " A send goes to a track of type \"return\"; add that first.";
            return e;
        }
        if (it.value().is_null() || it.value() == "off") {
            if (auto r = edit::removeSend(s.song, id, *to); !r) return r;
            continue;
        }
        Send send{*to};
        for (const auto& old : s.song.findTrack(id)->sends)
            if (old.target == *to) send = old;
        const auto level = readValue(it.value(), *mixerParam("send:"), "sends." + it.key(), s.warnings, send.levelDb);
        if (!level) return level.error();
        send.levelDb = *level;
        send.enabled = true;
        if (auto r = edit::setSend(s.song, id, send); !r) return r;
    }
    return {};
}

// What "add" and "set" have in common.
Result<void> putMix(EditScope& s, TrackId id, const Args& a) {
    const Track before = *s.song.findTrack(id);
    if (a.has("volume")) {
        const auto v = readValue(a["volume"], *mixerParam("volume"), "volume", s.warnings, before.volumeDb);
        if (!v) return v.error();
        s.song.editTrack(id)->volumeDb = *v;
        for (const auto& lane : before.automation)
            if (lane->enabled && !lane->target.device && lane->target.param == "volume" && !lane->points.empty())
                s.warnings.add("The volume of " + trackName(before) + " is automated (" + lane->id.str() + "), so its fader has no effect.", Warnings::Level::serious);
    }
    if (a.has("pan")) {
        const auto v = readPan(a["pan"], "pan", s.warnings);
        if (!v) return v.error();
        s.song.editTrack(id)->pan = *v;
    }
    if (before.type == TrackType::master && (a.has("mute") || a.has("solo") || a.has("group") || a.has("sends"))) return makeError("wrong_type", "The master has only a volume, a pan and effects.");
    if (a.has("mute")) s.song.editTrack(id)->mute = a.boolean("mute");
    if (a.has("solo")) s.song.editTrack(id)->solo = a.boolean("solo");
    if (a.has("color")) {
        const auto c = readColor(a["color"], "color");
        if (!c) return c.error();
        s.song.editTrack(id)->color = *c;
    }
    if (a.has("sends"))
        if (auto r = putSends(s, id, a["sends"]); !r) return r;
    return {};
}

const Json& soundSchema() {
    static const Json s = schema::text("Instrument (effect on other tracks): preset, device type or plug-in, e.g. \"chip\", \"drums\"; see library_search");
    return s;
}
std::vector<CommandParam> mixParams() {
    return {untyped("volume", "\"-6dB\""), untyped("pan", "\"30L\", \"C\", \"30R\""), optional("mute", schema::boolean({})), optional("solo", schema::boolean({})), untyped("color", "0-15 or \"blue\""),
            optional("group", schema::text("Group track, or \"none\"")), optional("sends", schema::map(Json::object(), "{\"Reverb\": \"-12dB\"} to return tracks, null removes"))};
}
std::vector<CommandParam> with(std::vector<CommandParam> a, const std::vector<CommandParam>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

Json idList(const std::vector<TrackId>& ids) {
    Json list = Json::array();
    for (const TrackId id : ids) list.push_back(id.str());
    return list;
}

Outcome tracksOutcome(EditScope& s, const std::vector<TrackId>& ids) {
    Outcome out;
    out.data = {{"track", ids.front().str()}};
    if (ids.size() > 1) out.data["tracks"] = idList(ids);
    Session& session = s.session();
    out.text = [&session, ids](const Project& p) {
        std::vector<std::string> lines;
        for (const TrackId id : ids) lines.push_back(trackText(session, p, id));
        return joined(lines, "\n");
    };
    out.select = [id = ids.front()](EditorState& e) {
        e.track = id;
        e.device = {};
    };
    return out;
}

// ---------------------------------------------------------------------------- losing people's work
std::string contents(const Track& t) {
    int notes = 0;
    for (const auto& c : t.clips) notes += static_cast<int>(c->midi->notes.size());
    std::vector<std::string> parts;
    if (!t.clips.empty()) parts.push_back(plural(static_cast<int>(t.clips.size()), "clip"));
    if (notes > 0) parts.push_back(plural(notes, "note"));
    if (!t.devices.empty()) parts.push_back(plural(static_cast<int>(t.devices.size()), "device"));
    if (!t.automation.empty()) parts.push_back(plural(static_cast<int>(t.automation.size()), "automation lane"));
    return parts.empty() ? "empty" : joined(parts);
}

// Whether a person worked on the track, as far as the history tells. What was there when the song was
// opened counts as somebody's work.
bool madeByPeople(const Document& doc, TrackId id) {
    // Not in the last recorded state: it was made in the undo group that is still open, so by the caller itself.
    if (const auto at = doc.historyPosition(); at > 0 && !doc.history()[at - 1].after->findTrack(id)) return false;
    bool created = false;
    for (std::size_t i = 0; i < doc.historyPosition(); ++i) {
        const auto& e = doc.history()[i];
        const Track* before = e.before->findTrack(id);
        const Track* after = e.after->findTrack(id);
        if (before == after) continue;                  // the same node: untouched
        if (!e.actor.isAi()) return true;
        if (!before) created = true;
    }
    return !created;
}

// Four letters that stand for the state of a track. They change when somebody edits it.
std::string confirmCode(const Track& t) {
    std::uint32_t h = 2166136261u;
    for (const char c : trackToJson(t).dump(-1, ' ', false, Json::error_handler_t::replace)) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    std::string code;
    for (int i = 0; i < 4; ++i, h /= 32) code += "abcdefghjkmnpqrstuvwxyz23456789a"[h % 32];
    return code;
}

// ------------------------------------------------------------------------------------- operations
// Number of tracks that belong to the group at `index`, on all levels.
int membersBelow(const Project& p, int index) {
    const TrackId group = p.tracks[static_cast<std::size_t>(index)]->id;
    int count = 0;
    for (std::size_t i = static_cast<std::size_t>(index) + 1; i < p.tracks.size(); ++i) {
        TrackId up = p.tracks[i]->parent;
        while (up && up != group) up = p.findTrack(up)->parent;
        if (!up) break;
        ++count;
    }
    return count;
}

Result<Outcome> addOne(EditScope& s, const Args& a, Memory& memory) {
    const auto type = parseTrackType(a.text("type", "instrument"));
    edit::NewTrack options;
    options.type = *type;
    options.name = std::string(trimmed(a.text("name")));
    if (options.name.empty()) options.name = freshName(s, *type);
    if (a.has("before")) {
        const auto index = readBefore(s, a);
        if (!index) return index.error();
        options.index = *index;
        options.parent = s.song.tracks[static_cast<std::size_t>(*index)]->parent;
    } else if (s.useSelection && *type != TrackType::fxReturn) {
        // People expect a new track below the one they are working on.
        if (const int selected = s.song.trackIndex(s.session().editor().track); selected >= 0 && s.song.tracks[static_cast<std::size_t>(selected)]->type != TrackType::group) {
            options.index = selected + 1;
            options.parent = s.song.tracks[static_cast<std::size_t>(selected)]->parent;
        }
    }
    if (a.has("group")) {
        const auto group = readGroup(s, a);
        if (!group) return group.error();
        if (*type == TrackType::fxReturn && *group) return makeError("wrong_type", "A return track cannot be in a group.");
        options.parent = *group;
    }
    const auto id = edit::addTrack(s.song, options);
    if (!id) return id.error();
    // Without an instrument nobody would hear what is written next.
    if (a.has("sound") || *type == TrackType::instrument)
        if (auto r = putSound(s, memory, *id, a.text("sound", firstInstrument())); !r) return r.error();
    if (a.has("effects"))
        for (const auto& e : a["effects"]) {
            const auto effect = findSound(s.session(), memory.presets(s.session()), e.get<std::string>());
            if (!effect) return effect.error();
            if (effect->kind == DeviceKind::instrument) return makeError("wrong_kind", "effects: \"" + e.get<std::string>() + "\" is an instrument.", "Give it as \"sound\".");
            if (const auto added = edit::addDevice(s.song, *id, effect->device, roleOf(s.session())); !added) return added.error();
        }
    if (auto r = putMix(s, *id, a); !r) return r.error();
    return tracksOutcome(s, {*id});
}

Result<Outcome> setSome(EditScope& s, const Args& a, Memory& memory) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    if (a.has("name") && ids->size() > 1) return makeError("invalid_params", "name: only one track at a time can get a name.");
    if (a.has("name") && trimmed(a.text("name")).empty()) return makeError("invalid_params", "name: a track needs a name.");
    if (a.has("group")) {
        const auto group = readGroup(s, a);
        if (!group) return group.error();
        // Behind the last member of the group, or directly behind the group that the track leaves.
        const Track* moved = s.song.findTrack(ids->front());
        const TrackId neighbour = *group ? *group : moved->parent;
        const int at = s.song.trackIndex(neighbour);
        if (*group || neighbour)
            if (auto r = edit::moveTracks(s.song, *ids, at < 0 ? -1 : at + 1 + membersBelow(s.song, at), *group); !r) return r.error();
    }
    for (const TrackId id : *ids) {
        if (a.has("name")) s.song.editTrack(id)->name = std::string(trimmed(a.text("name")));
        if (a.has("sound"))
            if (auto r = putSound(s, memory, id, a.text("sound")); !r) return r.error();
        if (auto r = putMix(s, id, a); !r) return r.error();
    }
    Outcome out = tracksOutcome(s, *ids);
    out.select = nullptr;
    return out;
}

Result<Outcome> removeSome(EditScope& s, const Args& a) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    const bool keep = a.boolean("keep_members");
    const bool asks = s.context.actor.isAi() && !s.context.isProposal();
    std::vector<TrackId> all;
    std::vector<std::string> lost, theirs, codes;
    for (const TrackId id : *ids) {
        const Track* t = s.song.findTrack(id);
        if (t->type == TrackType::master) return makeError("wrong_type", "The master track cannot be removed.");
        std::vector<const Track*> affected{t};
        if (t->type == TrackType::group && !keep)
            for (const auto& other : s.song.tracks)
                for (TrackId up = other->parent; up; up = s.song.findTrack(up)->parent)
                    if (up == id) affected.push_back(&*other);
        for (const Track* gone : affected) {
            if (std::find(all.begin(), all.end(), gone->id) != all.end()) continue;       // a group and one of its members
            all.push_back(gone->id);
            const std::string what = trackName(*gone) + " (" + contents(*gone) + ")";
            lost.push_back("removed " + what);
            if (!asks || gone->clips.empty() || !madeByPeople(s.context.doc, gone->id)) continue;
            theirs.push_back(what);
            codes.push_back(confirmCode(*gone));
        }
    }
    // One code for all of them: it stands for exactly what the user has been asked about.
    if (const std::string code = joined(codes, "-"); !codes.empty() && a.text("confirm") != code)
        return makeError("needs_ok", "This deletes " + joined(theirs) + ", which is the user's own work.", "Ask the user first. To go ahead, repeat this operation with \"confirm\": \"" + code + "\".");
    // Somebody who deletes one track after the other wants the next one selected.
    TrackId next;
    const int first = s.song.trackIndex(ids->front());
    if (auto r = edit::removeTracks(s.song, *ids, keep ? edit::GroupMembers::keep : edit::GroupMembers::remove); !r) return r.error();
    if (!s.song.tracks.empty()) next = s.song.tracks[static_cast<std::size_t>(std::clamp(first, 0, static_cast<int>(s.song.tracks.size()) - 1))]->id;
    Outcome out;
    out.data = {{"removed", idList(*ids)}};
    out.text = [lost](const Project&) { return joined(lost, "\n"); };
    out.select = [next](EditorState& e) { e.track = next; };
    return out;
}

Result<Outcome> duplicateSome(EditScope& s, const Args& a) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    const auto copies = edit::duplicateTracks(s.song, *ids);
    if (!copies) return copies.error();
    if (a.has("name")) {
        if (copies->size() > 1) return makeError("invalid_params", "name: only one track at a time can get a name.");
        s.song.editTrack(copies->front())->name = std::string(trimmed(a.text("name")));
    }
    return tracksOutcome(s, *copies);
}

Result<Outcome> moveSome(EditScope& s, const Args& a) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    const int first = s.song.trackIndex(ids->front());
    if (first < 0) return makeError("wrong_type", "The master is always last.");
    TrackId parent = s.song.findTrack(ids->front())->parent;
    int index = -1;
    if (a.has("before")) {
        const auto at = readBefore(s, a);
        if (!at) return at.error();
        index = *at;
        parent = s.song.tracks[static_cast<std::size_t>(*at)]->parent;
    } else if (a.has("by")) {
        // Steps over neighbours in the same group; a group counts as one step, however many members it has.
        const bool isReturn = s.song.tracks[static_cast<std::size_t>(first)]->type == TrackType::fxReturn;
        std::vector<int> siblings;
        for (std::size_t i = 0; i < s.song.tracks.size(); ++i)
            if (const auto& t = s.song.tracks[i]; t->parent == parent && (t->type == TrackType::fxReturn) == isReturn) siblings.push_back(static_cast<int>(i));
        const auto own = static_cast<int>(std::find(siblings.begin(), siblings.end(), first) - siblings.begin());
        const int wanted = std::clamp(own + a.integer("by"), 0, static_cast<int>(siblings.size()) - 1);
        const int neighbour = siblings[static_cast<std::size_t>(wanted)];
        index = wanted <= own ? neighbour : neighbour + 1 + membersBelow(s.song, neighbour);
    } else {
        return makeError("invalid_params", "Where should it go?", "Give \"before\" (a track) or \"by\" (places, negative = up).");
    }
    if (a.has("group")) {
        const auto group = readGroup(s, a);
        if (!group) return group.error();
        parent = *group;
    }
    if (auto r = edit::moveTracks(s.song, *ids, index, parent); !r) return r.error();
    Outcome out = tracksOutcome(s, *ids);
    out.text = [](const Project& p) {
        std::vector<std::string> names;
        for (const auto& t : p.tracks) names.push_back(trackName(*t));
        return "order: " + joined(names);
    };
    out.select = nullptr;
    return out;
}

Result<Outcome> groupSome(EditScope& s, const Args& a) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    std::string name(trimmed(a.text("name")));
    if (name.empty()) name = freshName(s, TrackType::group);
    const auto group = edit::groupTracks(s.song, *ids, name);
    if (!group) return group.error();
    Outcome out = tracksOutcome(s, {*group});
    out.text = [id = *group](const Project& p) {
        std::vector<std::string> members;
        for (const auto& t : p.tracks)
            if (t->parent == id) members.push_back(trackName(*t));
        return "group " + trackName(p, id) + ": " + joined(members);
    };
    return out;
}

Result<Outcome> ungroupSome(EditScope& s, const Args& a) {
    auto ids = s.tracks(a);
    if (!ids) return ids.error();
    for (TrackId& id : *ids) {
        const Track* t = s.song.findTrack(id);
        if (t->type != TrackType::group && t->parent && s.useSelection) id = t->parent;       // a member is selected
        if (s.song.findTrack(id)->type != TrackType::group) return makeError("wrong_type", trackName(s.song, id) + " is no group.");
    }
    std::sort(ids->begin(), ids->end());
    ids->erase(std::unique(ids->begin(), ids->end()), ids->end());
    std::vector<std::string> names;
    for (const TrackId id : *ids) names.push_back(trackName(s.song, id));
    if (auto r = edit::removeTracks(s.song, *ids, edit::GroupMembers::keep); !r) return r.error();
    Outcome out;
    out.data = {{"removed", idList(*ids)}};
    out.text = [names](const Project&) { return "dissolved " + joined(names); };
    return out;
}

Result<Outcome> setOneSend(EditScope& s, const Args& a) {
    const auto id = s.track(a);
    if (!id) return id.error();
    const auto to = findTrack(s.song, a.text("to"));
    if (!to) return to.error();
    if (a.boolean("remove")) {
        if (auto r = edit::removeSend(s.song, *id, *to); !r) return r.error();
    } else {
        Send send{*to};
        for (const auto& old : s.song.findTrack(*id)->sends)
            if (old.target == *to) send = old;
        if (a.has("level")) {
            const auto level = readValue(a["level"], *mixerParam("send:"), "level", s.warnings, send.levelDb);
            if (!level) return level.error();
            send.levelDb = *level;
        }
        send.preFader = a.boolean("pre_fader", send.preFader);
        send.enabled = a.boolean("on", send.enabled);
        if (auto r = edit::setSend(s.song, *id, send); !r) return r.error();
    }
    Outcome out = tracksOutcome(s, {*id});
    out.select = nullptr;
    return out;
}

// ------------------------------------------------------------------------------- mute, solo, arm...
// Switches one property of tracks: to `on`, or to the opposite of what the first one has.
template <class Get, class Set>
Result<Outcome> switchSome(EditScope& s, const Args& a, Get&& get, Set&& set) {
    const auto ids = s.tracks(a);
    if (!ids) return ids.error();
    for (const TrackId id : *ids)
        if (s.song.trackIndex(id) < 0) return makeError("wrong_type", "This does not work on the master.");
    const bool on = a.boolean("on", !get(*s.song.findTrack(ids->front())));
    if (a.boolean("exclusive"))
        for (auto& t : s.song.tracks)
            if (get(*t) && std::find(ids->begin(), ids->end(), t->id) == ids->end()) set(t.edit(), false);
    for (const TrackId id : *ids)
        if (get(*s.song.findTrack(id)) != on) set(*s.song.editTrack(id), on);
    Outcome out = tracksOutcome(s, *ids);
    out.data["on"] = on;
    out.select = nullptr;
    return out;
}

Command switchCommand(std::string name, std::string title, std::string titleZh, std::string description, std::function<Result<Outcome>(EditScope&, const Args&)> run, bool exclusive) {
    Command c;
    c.name = std::move(name);
    c.title = title;
    c.titleZh = std::move(titleZh);
    c.description = std::move(description);
    c.kind = CommandKind::edit;
    c.params = {untyped("track", "Track id or name, or a list. Default: the selected track"), optional("on", schema::boolean("Default: the opposite of now"))};
    if (exclusive) c.params.push_back(optional("exclusive", schema::boolean("Also switch it off on all other tracks")));
    c.advanced = c.palette = true;
    c.run = [title, run = std::move(run)](CommandContext& context, const Args& args) { return runEdit(context, title, [&](EditScope& s) { return run(s, args); }); };
    return c;
}

Result<Outcome> setInput(EditScope& s, const Args& a) {
    const auto id = s.track(a);
    if (!id) return id.error();
    if (s.song.trackIndex(*id) < 0) return makeError("wrong_type", "The master does not record.");
    if (a.has("midi_input") && !trimmed(a.text("midi_input")).empty()) {
        std::vector<std::string> names;
        for (const auto& i : s.session().engine().midi().inputs()) names.push_back(i.name);
        if (std::find(names.begin(), names.end(), a.text("midi_input")) == names.end()) s.warnings.add("There is no MIDI input \"" + a.text("midi_input") + "\" right now." + (names.empty() ? "" : " Connected: " + joined(names) + "."));
    }
    Track& t = *s.song.editTrack(*id);
    if (a.has("midi_input")) t.midiInput = std::string(trimmed(a.text("midi_input")));
    if (a.has("midi_channel")) t.midiChannel = a.integer("midi_channel");
    if (a.has("audio_input")) t.audioInput = a.integer("audio_input") - 1;
    if (a.has("stereo")) t.audioStereo = a.boolean("stereo");
    if (a.has("monitor")) t.monitor = *parseMonitorMode(a.text("monitor"));
    Outcome out;
    out.data = {{"track", id->str()}, {"midi_input", t.midiInput}, {"midi_channel", t.midiChannel}, {"audio_input", t.audioInput + 1}, {"stereo", t.audioStereo}, {"monitor", toString(t.monitor)}};
    out.text = [id = *id](const Project& p) {
        const Track& now = *p.findTrack(id);
        return trackName(now) + " | " + (now.type == TrackType::audio ? "input " + std::to_string(now.audioInput + 1) + (now.audioStereo ? "+" + std::to_string(now.audioInput + 2) : "")
                                                                      : "MIDI from " + (now.midiInput.empty() ? std::string("all inputs") : now.midiInput) + (now.midiChannel > 0 ? ", channel " + std::to_string(now.midiChannel) : ""))
            + " | monitoring " + toString(now.monitor);
    };
    return out;
}

}  // namespace

Result<int> readColor(const Json& value, const std::string& name) {
    if (value.is_number() && value.get<double>() >= 0 && value.get<double>() <= 15) return static_cast<int>(value.get<double>());
    if (value.is_string()) {
        for (std::size_t i = 0; i < kColors.size(); ++i)
            if (sameName(value.get<std::string>(), kColors[i])) return static_cast<int>(i);
        if (sameName(value.get<std::string>(), "gray")) return 14;
        if (sameName(value.get<std::string>(), "purple")) return 9;
    }
    return makeError("invalid_params", name + ": " + value.dump() + " is not a colour.", "Give a number from 0 to 15 or one of: " + joined({kColors.begin(), kColors.end()}) + ".");
}

void addTrackCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    const auto target = [](const char* text = "Track id or name, or a list") { return untyped("track", text, true); };
    const auto selected = [](const char* text = "Track id or name, or a list. Default: the selected track") { return untyped("track", text); };
    const auto name = optional("name", schema::text({}));
    const auto sound = optional("sound", soundSchema());
    const auto before = optional("before", schema::text("Track that should follow; default: the end"));

    Tool tool;
    tool.name = "track_edit";
    tool.title = "Edit tracks";
    tool.titleZh = "编辑轨道";
    tool.description = "Adds, changes, orders and removes tracks: instrument, volume, pan, mute, solo, groups, sends. Put a whole band into one call: "
                       "{\"ops\":[{\"op\":\"add\",\"name\":\"Bass\",\"sound\":\"chip\",\"volume\":\"-8dB\"},{\"op\":\"set\",\"track\":\"Lead\",\"pan\":\"20R\"}]}. "
                       "Notes: notes_write. Effects: device_edit. Everything can be undone.";
    tool.operations = {
        {"add", "track_add", "Add track", "添加轨道",
         "Adds a track. Without a \"sound\" an instrument track gets the chip synth; library_search lists sounds. Example: {\"name\":\"Bass\",\"sound\":\"chip\",\"volume\":\"-8dB\"}. "
         "Type \"return\" makes an effect bus for sends, e.g. {\"type\":\"return\",\"name\":\"Reverb\",\"sound\":\"reverb\"}.",
         with(with({name, optional("type", schema::oneOf({"instrument", "audio", "group", "return"}, "Default instrument")), sound, optional("effects", schema::list(schema::text({}), "Effects to add, e.g. [\"eq\",\"compressor\"]"))},
                   mixParams()), {before}),
         true, [memory](EditScope& s, const Args& a) { return addOne(s, a, *memory); }},
        {"set", "track_set", "Change track", "修改轨道",
         "Changes properties of one or several tracks: name, sound, volume, pan, mute, solo, colour, group, sends. Only what is given changes. Example: {\"track\":\"Bass\",\"volume\":\"-9dB\",\"sends\":{\"Reverb\":\"-15dB\"}}. "
         "A new \"sound\" replaces the instrument and its automation.",
         with({target(), name, sound}, mixParams()), false, [memory](EditScope& s, const Args& a) { return setSome(s, a, *memory); }},
        {"remove", "track_remove", "Delete track", "删除轨道",
         "Deletes tracks with everything on them. The members of a group go too, unless keep_members is true. When an AI would delete the user's own work, the first call asks for a confirmation.",
         {selected(), optional("keep_members", schema::boolean("Keep the tracks of a removed group")), optional("confirm", schema::text("Code from an earlier refusal"))}, true, removeSome},
        {"duplicate", "track_duplicate", "Duplicate track", "复制轨道", "Copies tracks with their clips, devices and automation. The copies come right behind the originals.", {selected(), name}, true, duplicateSome},
        {"move", "track_move", "Move track", "移动轨道", "Changes the order of tracks: in front of the track \"before\", or \"by\" a number of places (negative = up). \"group\" moves them into a group or, with \"none\", out of it.",
         {selected(), before, optional("by", schema::integer("Places down, negative = up")), optional("group", schema::text("Group track, or \"none\""))}, false, moveSome},
        {"group", "track_group", "Group tracks", "编组轨道", "Puts tracks into a new group with its own volume and effects, e.g. all drums. Example: {\"track\":[\"Kick\",\"Snare\"],\"name\":\"Drums\"}.", {selected(), name}, true, groupSome},
        {"ungroup", "track_ungroup", "Ungroup tracks", "解散编组", "Removes a group and keeps its tracks. The effects of the group are lost.", {selected("Group track. Default: the selected one")}, true, ungroupSome},
        {"", "send_set", "Set send", "设置发送", "Sends a part of a track to a return track such as a reverb. Example: {\"track\":\"Lead\",\"to\":\"Reverb\",\"level\":\"-12dB\"}.",
         {selected("Track id or name. Default: the selected track"), required("to", schema::text("Return track")), untyped("level", "\"-12dB\", the default of a new send"), optional("pre_fader", schema::boolean("Send before the volume fader")),
          optional("on", schema::boolean({})), optional("remove", schema::boolean({}))},
         false, setOneSend},
    };
    addTool(registry, std::move(tool));

    registry.add(switchCommand("track_mute", "Mute track", "静音轨道", "Mutes tracks or makes them sound again.",
                               [](EditScope& s, const Args& a) { return switchSome(s, a, [](const Track& t) { return t.mute; }, [](Track& t, bool on) { t.mute = on; }); }, true));
    registry.add(switchCommand("track_solo", "Solo track", "独奏轨道", "While any track is soloed, only soloed tracks are heard.",
                               [](EditScope& s, const Args& a) { return switchSome(s, a, [](const Track& t) { return t.solo; }, [](Track& t, bool on) { t.solo = on; }); }, true));
    registry.add(switchCommand("track_lock", "Lock track", "锁定轨道", "Protects tracks and what is on them from changes by AIs. Only the user can unlock them again.",
                               [](EditScope& s, const Args& a) { return switchSome(s, a, [](const Track& t) { return t.locked; }, [](Track& t, bool on) { t.locked = on; }); }, false));

    const auto clearAll = [&](std::string command, std::string title, std::string titleZh, std::string description, bool Track::* member) {
        Command c;
        c.name = std::move(command);
        c.title = title;
        c.titleZh = std::move(titleZh);
        c.description = std::move(description);
        c.kind = CommandKind::edit;
        c.advanced = c.palette = true;
        c.run = [title, member](CommandContext& context, const Args&) {
            return runEdit(context, title, [&](EditScope& s) -> Result<Outcome> {
                std::vector<std::string> names;
                for (auto& t : s.song.tracks)
                    if ((*t).*member) {
                        t.edit().*member = false;
                        names.push_back(trackName(*t));
                    }
                Outcome out;
                out.data = {{"count", names.size()}};
                out.text = [names](const Project&) { return names.empty() ? std::string("none was on") : "off: " + joined(names); };
                return out;
            });
        };
        registry.add(std::move(c));
    };
    clearAll("track_unmute_all", "Unmute all tracks", "取消所有静音", "Switches mute off on every track.", &Track::mute);
    clearAll("track_unsolo_all", "Unsolo all tracks", "取消所有独奏", "Switches solo off on every track.", &Track::solo);

    Command arm = switchCommand("track_arm", "Arm track for recording", "轨道待录", "Decides which tracks transport_record records.", {}, true);
    arm.kind = CommandKind::control;
    arm.run = [](CommandContext& context, const Args& args) {
        return runSessionEdit(context, "Arm track", [&](EditScope& s) {
            auto r = switchSome(s, args, [](const Track& t) { return t.armed; }, [](Track& t, bool on) { t.armed = on; });
            if (r) r->text = [data = r->data](const Project& p) {
                std::vector<std::string> armed;
                for (const auto& t : p.tracks)
                    if (t->armed) armed.push_back(trackName(*t));
                return armed.empty() ? std::string("no track is armed") : "armed: " + joined(armed);
            };
            return r;
        });
    };
    registry.add(std::move(arm));

    Command input;
    input.name = "track_input";
    input.title = "Set recording input";
    input.titleZh = "设置录音输入";
    input.description = "Chooses where a track records from and whether you hear the input. midi_inputs and audio_status list what is connected.";
    input.kind = CommandKind::control;
    input.advanced = true;
    input.params = {selected("Track id or name. Default: the selected track"), optional("midi_input", schema::text("Name of a MIDI input, empty = all")), optional("midi_channel", schema::integer("1-16, 0 = all", 0, 16)),
                    optional("audio_input", schema::integer("First input channel, counted from 1", 1, 256)), optional("stereo", schema::boolean("Record this channel and the next one")), optional("monitor", schema::oneOf({"auto", "on", "off"}, "Hear the input: auto = while armed and not playing"))};
    input.run = [](CommandContext& context, const Args& args) { return runSessionEdit(context, "Set input", [&](EditScope& s) { return setInput(s, args); }); };
    registry.add(std::move(input));

    Command view;
    view.name = "track_view";
    view.title = "Fold or resize track";
    view.titleZh = "折叠或调整轨道高度";
    view.description = "How a track looks in the arrangement: folds a group or sets the height. Does not change the sound.";
    view.kind = CommandKind::control;
    view.advanced = true;
    view.params = {selected(), optional("folded", schema::boolean("Hide the tracks of a group")), optional("height", schema::integer("Height in points, 0 = default", 0, 400))};
    view.run = [](CommandContext& context, const Args& args) {
        return runSessionEdit(context, "Track view", [&](EditScope& s) -> Result<Outcome> {
            const auto ids = s.tracks(args);
            if (!ids) return ids.error();
            for (const TrackId id : *ids) {
                Track& t = *s.song.editTrack(id);
                if (args.has("folded")) t.folded = args.boolean("folded");
                if (args.has("height")) t.height = args.integer("height") == 0 ? 0 : std::max(24, args.integer("height"));
            }
            const Track& t = *s.song.findTrack(ids->front());
            Outcome out;
            out.data = {{"track", t.id.str()}, {"folded", t.folded}, {"height", t.height}};
            return out;
        });
    };
    registry.add(std::move(view));
}

}  // namespace bitlody::cmd
