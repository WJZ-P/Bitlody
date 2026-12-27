#include "core/ProjectJson.h"

#include "core/AudioTime.h"
#include "core/Music.h"

#include <unordered_map>

namespace bitlody {

namespace {

// ------------------------------------------------------------------------------------- writing
Json noteToJson(const Note& n) {
    Json j = Json::array({n.start, n.length, n.pitch, n.velocity});
    if (n.chance != 100 || n.muted) j.push_back(n.chance);
    if (n.muted) j.push_back(1);
    return j;
}

Json laneToJson(const AutomationLane& l) {
    Json pts = Json::array();
    for (const auto& p : l.points) {
        Json q = Json::array({p.pos, roundTo(p.value, 6)});
        if (p.curve != 0.0 || p.hold) q.push_back(roundTo(p.curve, 4));
        if (p.hold) q.push_back(1);
        pts.push_back(std::move(q));
    }
    Json j = {{"id", l.id.str()}};
    if (l.target.device) j["device"] = l.target.device.str();
    j["param"] = l.target.param;
    if (!l.enabled) j["enabled"] = false;
    if (!l.visible) j["visible"] = false;
    j["points"] = std::move(pts);
    return j;
}

// ------------------------------------------------------------------------------------- reading
// Reads optional fields with defaults and strict types. Throws Fail, caught at the entry points.
struct Fail { std::string message; };

template <class AnyId>
AnyId readId(const Json& j, const char* key, bool required = false) {
    const auto it = j.find(key);
    if (it == j.end() || it->is_null() || (it->is_string() && it->get_ref<const std::string&>().empty())) {
        if (required) throw Fail{std::string("missing \"") + key + "\""};
        return {};
    }
    if (!it->is_string()) throw Fail{std::string("\"") + key + "\" must be an id string"};
    const auto id = AnyId::parse(it->get<std::string>());
    if (!id) throw Fail{std::string("\"") + key + "\" is not a valid id: " + it->dump()};
    return *id;
}

Note noteFromJson(const Json& j) {
    if (!j.is_array() || j.size() < 4) throw Fail{"a note must be [start, length, pitch, velocity, ...]"};
    Note n;
    n.start = j[0].get<Tick>();
    n.length = j[1].get<Tick>();
    n.pitch = static_cast<std::uint8_t>(std::clamp(j[2].get<int>(), 0, 127));
    n.velocity = static_cast<std::uint8_t>(std::clamp(j[3].get<int>(), 1, 127));
    if (j.size() > 4) n.chance = static_cast<std::uint8_t>(std::clamp(j[4].get<int>(), 0, 100));
    if (j.size() > 5) n.muted = j[5].get<int>() != 0;
    return n;
}

Device readDevice(const Json& j) {
    Device d;
    d.id = readId<DeviceId>(j, "id");
    d.type = j.at("type").get<std::string>();
    d.name = j.value("name", std::string());
    d.enabled = j.value("enabled", true);
    if (const auto it = j.find("params"); it != j.end())
        for (auto p = it->begin(); p != it->end(); ++p) d.params[p.key()] = p.value().get<double>();
    if (const auto it = j.find("state"); it != j.end()) d.state = Cow<Json>(*it);
    if (const auto it = j.find("plugin"); it != j.end()) {
        d.plugin.format = it->value("format", std::string());
        d.plugin.identifier = it->value("identifier", std::string());
        d.plugin.name = it->value("name", std::string());
        d.plugin.vendor = it->value("vendor", std::string());
        d.plugin.version = it->value("version", std::string());
        d.plugin.path = it->value("path", std::string());
    }
    if (const auto it = j.find("pluginState"); it != j.end()) d.pluginState = Cow<std::string>(it->get<std::string>());
    return d;
}

AutomationLane readLane(const Json& j) {
    AutomationLane l;
    l.id = readId<LaneId>(j, "id");
    l.target.device = readId<DeviceId>(j, "device");
    l.target.param = j.at("param").get<std::string>();
    l.enabled = j.value("enabled", true);
    l.visible = j.value("visible", true);
    for (const auto& q : j.at("points")) {
        if (!q.is_array() || q.size() < 2) throw Fail{"an automation point must be [pos, value, ...]"};
        AutomationPoint p;
        p.pos = q[0].get<Tick>();
        p.value = q[1].get<double>();
        if (q.size() > 2) p.curve = q[2].get<double>();
        if (q.size() > 3) p.hold = q[3].get<int>() != 0;
        l.points.push_back(p);
    }
    return l;
}

Clip readClip(const Json& j) {
    Clip c;
    c.id = readId<ClipId>(j, "id");
    c.type = j.value("type", std::string("midi")) == "audio" ? ClipType::audio : ClipType::midi;
    c.name = j.value("name", std::string());
    c.color = j.value("color", -1);
    c.muted = j.value("muted", false);
    c.start = j.at("start").get<Tick>();
    c.length = j.at("length").get<Tick>();
    c.offset = j.value("offset", Tick{0});
    c.loopLength = j.value("loopLength", Tick{0});
    c.loop = c.loopLength > 0 && j.value("loop", true);
    c.linkGroup = j.value("link", 0u);
    if (c.type == ClipType::midi) {
        MidiContent m;
        if (const auto it = j.find("notes"); it != j.end())
            for (const auto& n : *it) m.notes.push_back(noteFromJson(n));
        if (const auto it = j.find("controls"); it != j.end())
            for (const auto& q : *it) m.controls.push_back({q.at(0).get<Tick>(), q.at(1).get<int>(), q.at(2).get<int>()});
        c.midi = Cow<MidiContent>(std::move(m));
    } else if (const auto it = j.find("audio"); it != j.end()) {
        auto& a = c.audio;
        a.media = readId<MediaId>(*it, "media", true);
        a.offsetSeconds = it->value("offset", 0.0);
        a.gainDb = it->value("gain", 0.0);
        a.fadeIn = it->value("fadeIn", Tick{0});
        a.fadeOut = it->value("fadeOut", Tick{0});
        a.stretch = parseStretchMode(it->value("stretch", std::string("off"))).value_or(StretchMode::off);
        a.bpm = it->value("bpm", 0.0);
        a.semitones = it->value("semitones", 0.0);
        a.reversed = it->value("reversed", false);
        if (const auto points = it->find("warp"); points != it->end()) {
            if (!points->is_array() || points->size() > kMaxAudioAnchors + 1) throw Fail{"invalid audio time map"};
            for (const auto& point : *points) {
                if (!point.is_array() || point.size() != 2 || !point[0].is_number_integer() || !point[1].is_number_integer()) throw Fail{"expected [at, source] for an audio time anchor"};
                a.warp.push_back({point[0].get<Tick>(), point[1].get<Tick>()});
            }
            if (!validAudioWarp(a.warp)) throw Fail{"audio time anchors must increase in both coordinates and end at a fixed point"};
        }
    }
    return c;
}

Track readTrack(const Json& j) {
    Track t;
    t.id = readId<TrackId>(j, "id", true);
    const auto type = j.value("type", std::string("instrument"));
    const auto parsed = parseTrackType(type);
    if (!parsed) throw Fail{"unknown track type \"" + type + "\""};
    t.type = *parsed;
    t.name = j.value("name", std::string());
    t.color = j.value("color", 0);
    t.parent = readId<TrackId>(j, "parent");
    t.mute = j.value("mute", false);
    t.solo = j.value("solo", false);
    t.volumeDb = j.value("volume", 0.0);
    t.pan = j.value("pan", 0.0);
    t.armed = j.value("armed", false);
    t.locked = j.value("locked", false);
    t.frozenMedia = readId<MediaId>(j, "frozenMedia");
    t.monitor = parseMonitorMode(j.value("monitor", std::string("auto"))).value_or(MonitorMode::automatic);
    t.midiInput = j.value("midiInput", std::string());
    t.midiChannel = j.value("midiChannel", 0);
    t.audioInput = j.value("audioInput", 0);
    t.audioStereo = j.value("audioStereo", false);
    t.height = j.value("height", 0);
    t.folded = j.value("folded", false);
    if (const auto it = j.find("sends"); it != j.end())
        for (const auto& s : *it) {
            Send send;
            send.target = readId<TrackId>(s, "to", true);
            send.levelDb = s.value("level", -12.0);
            send.preFader = s.value("pre", false);
            send.enabled = s.value("enabled", true);
            t.sends.push_back(send);
        }
    if (const auto it = j.find("devices"); it != j.end())
        for (const auto& d : *it) t.devices.emplace_back(readDevice(d));
    if (const auto it = j.find("clips"); it != j.end())
        for (const auto& c : *it) t.clips.emplace_back(readClip(c));
    if (const auto it = j.find("automation"); it != j.end())
        for (const auto& l : *it) t.automation.emplace_back(readLane(l));
    return t;
}

}  // namespace

Json deviceToJson(const Device& d) {
    Json j = {{"id", d.id.str()}, {"type", d.type}, {"name", d.name}};
    if (!d.enabled) j["enabled"] = false;
    if (d.isPlugin())
        j["plugin"] = {{"format", d.plugin.format}, {"identifier", d.plugin.identifier}, {"name", d.plugin.name},
                       {"vendor", d.plugin.vendor}, {"version", d.plugin.version}, {"path", d.plugin.path}};
    if (!d.params.empty()) {
        Json p = Json::object();
        for (const auto& [id, value] : d.params) p[id] = roundTo(value, 6);
        j["params"] = std::move(p);
    }
    if (!d.state->is_null() && !d.state->empty()) j["state"] = *d.state;
    if (!d.pluginState->empty()) j["pluginState"] = *d.pluginState;
    return j;
}

Result<Device> deviceFromJson(const Json& json) {
    try {
        return readDevice(json);
    } catch (const Fail& f) {
        return makeError("bad_device", f.message);
    } catch (const std::exception& e) {
        return makeError("bad_device", e.what());
    }
}

Json clipToJson(const Clip& c, bool withNotes) {
    Json j = {{"id", c.id.str()}, {"type", toString(c.type)}, {"name", c.name}};
    if (c.color >= 0) j["color"] = c.color;
    if (c.muted) j["muted"] = true;
    j["start"] = c.start;
    j["length"] = c.length;
    if (c.offset != 0) j["offset"] = c.offset;
    if (c.loopLength > 0) {
        j["loop"] = c.loop;
        j["loopLength"] = c.loopLength;
    }
    if (c.linkGroup != 0) j["link"] = c.linkGroup;
    if (c.type == ClipType::audio) {
        const auto& a = c.audio;
        Json q = {{"media", a.media.str()}};
        if (a.offsetSeconds != 0.0) q["offset"] = roundTo(a.offsetSeconds, 9);
        if (a.gainDb != 0.0) q["gain"] = roundTo(a.gainDb, 3);
        if (a.fadeIn != 0) q["fadeIn"] = a.fadeIn;
        if (a.fadeOut != 0) q["fadeOut"] = a.fadeOut;
        if (a.stretch != StretchMode::off) q["stretch"] = toString(a.stretch);
        if (a.bpm != 0.0) q["bpm"] = roundTo(a.bpm, 4);
        if (a.semitones != 0.0) q["semitones"] = roundTo(a.semitones, 4);
        if (a.reversed) q["reversed"] = true;
        if (!a.warp.empty()) {
            auto& points = q["warp"] = Json::array();
            for (const auto& point : a.warp) points.push_back(Json::array({point.at, point.source}));
        }
        j["audio"] = std::move(q);
    } else if (withNotes) {
        Json notes = Json::array();
        for (const auto& n : c.midi->notes) notes.push_back(noteToJson(n));
        j["notes"] = std::move(notes);
        if (!c.midi->controls.empty()) {
            Json controls = Json::array();
            for (const auto& p : c.midi->controls) controls.push_back(Json::array({p.pos, p.kind, p.value}));
            j["controls"] = std::move(controls);
        }
    }
    return j;
}

Json trackToJson(const Track& t) {
    Json j = {{"id", t.id.str()}, {"type", toString(t.type)}, {"name", t.name}, {"color", t.color}};
    if (t.parent) j["parent"] = t.parent.str();
    if (t.mute) j["mute"] = true;
    if (t.solo) j["solo"] = true;
    j["volume"] = roundTo(t.volumeDb, 3);
    j["pan"] = roundTo(t.pan, 4);
    if (t.armed) j["armed"] = true;
    if (t.locked) j["locked"] = true;
    if (t.frozenMedia) j["frozenMedia"] = t.frozenMedia.str();
    if (t.monitor != MonitorMode::automatic) j["monitor"] = toString(t.monitor);
    if (!t.midiInput.empty()) j["midiInput"] = t.midiInput;
    if (t.midiChannel != 0) j["midiChannel"] = t.midiChannel;
    if (t.audioInput != 0) j["audioInput"] = t.audioInput;
    if (t.audioStereo) j["audioStereo"] = true;
    if (t.height != 0) j["height"] = t.height;
    if (t.folded) j["folded"] = true;
    if (!t.sends.empty()) {
        Json sends = Json::array();
        for (const auto& s : t.sends) {
            Json q = {{"to", s.target.str()}, {"level", roundTo(s.levelDb, 3)}};
            if (s.preFader) q["pre"] = true;
            if (!s.enabled) q["enabled"] = false;
            sends.push_back(std::move(q));
        }
        j["sends"] = std::move(sends);
    }
    Json devices = Json::array();
    for (const auto& d : t.devices) devices.push_back(deviceToJson(*d));
    j["devices"] = std::move(devices);
    if (t.type != TrackType::master) {
        Json clips = Json::array();
        for (const auto& c : t.clips) clips.push_back(clipToJson(*c));
        j["clips"] = std::move(clips);
    }
    if (!t.automation.empty()) {
        Json lanes = Json::array();
        for (const auto& l : t.automation) lanes.push_back(laneToJson(*l));
        j["automation"] = std::move(lanes);
    }
    return j;
}

Json projectToJson(const Project& p) {
    Json j = {{"format", "bitlody-song"}, {"version", kSongFileVersion}, {"ticksPerBeat", kTicksPerBeat}, {"name", p.name}};
    if (!p.author.empty()) j["author"] = p.author;
    if (!p.notes.empty()) j["notes"] = p.notes;

    j["tempo"] = Json::array();
    for (const auto& t : p.tempo) {
        Json q = {{"pos", t.pos}, {"bpm", roundTo(t.bpm, 4)}};
        if (t.ramp) q["ramp"] = true;
        j["tempo"].push_back(std::move(q));
    }
    j["meters"] = Json::array();
    for (const auto& m : p.meters) j["meters"].push_back({{"pos", m.pos}, {"num", m.num}, {"den", m.den}});
    j["key"] = {{"root", pitchClassName(p.key.root)}, {"scale", p.key.scale}};
    if (p.swing != 0.0) j["swing"] = roundTo(p.swing, 4);
    j["loop"] = {{"enabled", p.loop.enabled}, {"start", p.loop.start}, {"end", p.loop.end}};
    if (!p.markers.empty()) {
        j["markers"] = Json::array();
        for (const auto& m : p.markers) j["markers"].push_back({{"id", m.id.str()}, {"pos", m.pos}, {"length", m.length}, {"name", m.name}, {"color", m.color}});
    }
    if (!p.media.empty()) {
        j["media"] = Json::array();
        for (const auto& m : p.media) {
            Json q = {{"id", m.id.str()}, {"name", m.name}, {"file", m.file}, {"sampleRate", m.sampleRate}, {"channels", m.channels}, {"frames", m.frames}};
            if (m.bpm != 0.0) q["bpm"] = roundTo(m.bpm, 4);
            j["media"].push_back(std::move(q));
        }
    }
    j["tracks"] = Json::array();
    // Linked clips share their notes: only the first of a group writes them.
    std::unordered_map<std::uint32_t, bool> groupWritten;
    for (const auto& t : p.tracks) {
        Json q = trackToJson(*t);
        for (std::size_t i = 0; i < t->clips.size(); ++i)
            if (const auto group = t->clips[i]->linkGroup; group != 0) {
                if (groupWritten[group]) {
                    q["clips"][i].erase("notes");
                    q["clips"][i].erase("controls");
                }
                groupWritten[group] = true;
            }
        j["tracks"].push_back(std::move(q));
    }
    j["master"] = trackToJson(*p.master);
    if (!p.midiMap.empty()) {
        j["midiMap"] = Json::array();
        for (const auto& k : p.midiMap) {
            Json q = {{"controller", k.controller}, {"track", k.track.str()}, {"param", k.target.param}};
            if (k.target.device) q["device"] = k.target.device.str();
            if (!k.device.empty()) q["input"] = k.device;
            if (k.channel != 0) q["channel"] = k.channel;
            if (k.from != 0.0 || k.to != 1.0) { q["from"] = roundTo(k.from, 4); q["to"] = roundTo(k.to, 4); }
            j["midiMap"].push_back(std::move(q));
        }
    }
    if (!p.viewState->is_null() && !p.viewState->empty()) j["view"] = *p.viewState;
    j["nextId"] = p.nextId;
    return j;
}

Result<Project> projectFromJson(const Json& j) {
    try {
        if (!j.is_object() || j.value("format", std::string()) != "bitlody-song")
            return makeError("bad_file", "This is not a Bitlody song.");
        if (const int v = j.value("version", 0); v > kSongFileVersion)
            return makeError("newer_file", "The song was saved by a newer version of Bitlody (file version " + std::to_string(v) + ").", "Update Bitlody to open it.");
        if (j.value("ticksPerBeat", kTicksPerBeat) != kTicksPerBeat)
            return makeError("bad_file", "Unsupported ticksPerBeat value.");

        Project p;
        p.name = j.value("name", std::string("Untitled"));
        p.author = j.value("author", std::string());
        p.notes = j.value("notes", std::string());
        if (const auto it = j.find("tempo"); it != j.end()) {
            p.tempo.clear();
            for (const auto& t : *it) p.tempo.push_back({t.at("pos").get<Tick>(), t.at("bpm").get<double>(), t.value("ramp", false)});
        }
        if (const auto it = j.find("meters"); it != j.end()) {
            p.meters.clear();
            for (const auto& m : *it) p.meters.push_back({m.at("pos").get<Tick>(), m.at("num").get<int>(), m.at("den").get<int>()});
        }
        if (const auto it = j.find("key"); it != j.end()) {
            p.key.root = parsePitchClass(it->value("root", std::string("C"))).value_or(0);
            p.key.scale = it->value("scale", std::string("major"));
        }
        p.swing = j.value("swing", 0.0);
        if (const auto it = j.find("loop"); it != j.end())
            p.loop = {it->value("enabled", false), it->value("start", Tick{0}), it->value("end", kTicksPerBeat * 16)};
        if (const auto it = j.find("markers"); it != j.end())
            for (const auto& m : *it) p.markers.push_back({readId<MarkerId>(m, "id"), m.at("pos").get<Tick>(), m.value("length", Tick{0}), m.value("name", std::string()), m.value("color", 0)});
        if (const auto it = j.find("media"); it != j.end())
            for (const auto& m : *it) {
                Media media;
                media.id = readId<MediaId>(m, "id", true);
                media.name = m.value("name", std::string());
                media.file = m.value("file", std::string());
                media.sampleRate = m.value("sampleRate", 48000.0);
                media.channels = m.value("channels", 2);
                media.frames = m.value("frames", std::int64_t{0});
                media.bpm = m.value("bpm", 0.0);
                p.media.push_back(std::move(media));
            }
        if (const auto it = j.find("tracks"); it != j.end())
            for (const auto& t : *it) p.tracks.emplace_back(readTrack(t));
        if (const auto it = j.find("master"); it != j.end()) {
            p.master = Cow<Track>(readTrack(*it));
        }
        p.master.edit().type = TrackType::master;
        if (const auto it = j.find("midiMap"); it != j.end())
            for (const auto& k : *it)
                p.midiMap.push_back({k.value("input", std::string()), k.value("channel", 0), k.at("controller").get<int>(), readId<TrackId>(k, "track", true),
                                     {readId<DeviceId>(k, "device"), k.at("param").get<std::string>()}, k.value("from", 0.0), k.value("to", 1.0)});
        if (const auto it = j.find("view"); it != j.end()) p.viewState = Cow<Json>(*it);

        // Give ids to everything that has none, then make sure no id is used twice.
        std::uint32_t highest = 0;
        std::unordered_map<std::uint32_t, bool> used;
        const auto see = [&](std::uint32_t v) {
            if (v == 0) return;
            if (used[v]) throw Fail{"the id number " + std::to_string(v) + " is used twice"};
            used[v] = true;
            highest = std::max(highest, v);
        };
        const auto seeTrack = [&](const Track& t) {
            see(t.id.value);
            for (const auto& d : t.devices) see(d->id.value);
            for (const auto& c : t.clips) see(c->id.value);
            for (const auto& l : t.automation) see(l->id.value);
        };
        seeTrack(*p.master);
        for (const auto& t : p.tracks) seeTrack(*t);
        for (const auto& m : p.markers) see(m.id.value);
        for (const auto& m : p.media) see(m.id.value);
        p.nextId = std::max(j.value("nextId", 1u), highest + 1);

        std::unordered_map<std::uint32_t, Cow<MidiContent>> groups;
        const auto finishTrack = [&](Track& t) {
            if (!t.id) t.id = p.makeId<TrackId>();
            for (auto& d : t.devices)
                if (!d->id) d.edit().id = p.makeId<DeviceId>();
            for (auto& l : t.automation)
                if (!l->id) l.edit().id = p.makeId<LaneId>();
            for (auto& c : t.clips) {
                Clip& clip = c.edit();
                if (!clip.id) clip.id = p.makeId<ClipId>();
                if (clip.type != ClipType::midi) continue;
                if (clip.linkGroup != 0)
                    if (const auto it = groups.find(clip.linkGroup); it != groups.end()) {
                        clip.midi = it->second;
                        continue;
                    }
                auto& notes = clip.midi.edit().notes;
                for (auto& n : notes) n.id = p.makeId<NoteId>();
                std::sort(notes.begin(), notes.end(), noteOrder);
                if (clip.linkGroup != 0) groups.emplace(clip.linkGroup, clip.midi);
            }
        };
        finishTrack(p.master.edit());
        for (auto& t : p.tracks) finishTrack(t.edit());
        for (auto& m : p.markers)
            if (!m.id) m.id = p.makeId<MarkerId>();
        p.normalise();
        return p;
    } catch (const Fail& f) {
        return makeError("bad_file", "The song file is damaged: " + f.message);
    } catch (const std::exception& e) {
        return makeError("bad_file", std::string("The song file is damaged: ") + e.what());
    }
}

}  // namespace bitlody
