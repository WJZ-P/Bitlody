// song_edit and the single commands for what belongs to the whole song: tempo, meter, key, swing, sections,
// notes for the people and AIs who work on it, and inserting, deleting or repeating time.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"

#include <algorithm>
#include <cmath>

namespace bitlody::cmd {

namespace {

Outcome lineOutcome(Json data, std::function<std::string(const Project&)> text) {
    Outcome out;
    out.data = std::move(data);
    out.text = std::move(text);
    return out;
}

Tick playhead(EditScope& s) { return std::max<Tick>(0, static_cast<Tick>(std::llround(s.session().engine().transport().tick))); }

// The part of the song that "bars" names, or the time selection of the user.
Result<Span> readBars(EditScope& s, const Args& a) {
    if (a.has("bars")) return s.time().range(a["bars"], "bars");
    const auto& e = s.session().editor();
    if (s.useSelection && e.rangeEnd > e.rangeStart) return Span{e.rangeStart, e.rangeEnd};
    return makeError("missing_target", "Which bars? \"bars\" is missing.", "Write e.g. \"9-16\", or select a range in the arrangement.");
}

// ---------------------------------------------------------------------------- tempo, meter, key
Result<Outcome> setTempo(EditScope& s, const Args& a) {
    static const ParamSpec spec = ParamSpec::linear("bpm", "Tempo", "速度", 10, 999, 120, "BPM");
    const BarTime time = s.time();
    Tick at = 0;
    if (a.has("at")) {
        const auto p = time.position(a["at"], "at");
        if (!p) return p.error();
        at = *p;
    } else if (s.useSelection) {
        // The tempo that is heard at the playhead, wherever it began.
        for (const auto& t : s.song.tempo)
            if (t.pos <= playhead(s)) at = t.pos;
    } else if (s.song.tempo.size() > 1) {
        s.warnings.add("Only the first tempo was set; the song changes its tempo later. Give \"at\" for the other ones.");
    }
    const auto old = std::find_if(s.song.tempo.begin(), s.song.tempo.end(), [&](const auto& t) { return t.pos == at; });
    const auto bpm = readValue(a["bpm"], spec, "bpm", s.warnings);
    if (!bpm) return bpm.error();
    const bool ramp = a.boolean("ramp", old != s.song.tempo.end() && old->ramp);
    if (auto r = edit::setTempo(s.song, at, *bpm, ramp); !r) return r.error();
    return lineOutcome({{"bpm", *bpm}, {"at", time.text(at)}}, [](const Project& p) { return "tempo: " + tempoText(p); });
}

Result<Outcome> removeTempo(EditScope& s, const Args& a) {
    const auto at = s.position(a, "at");
    if (!at) return at.error();
    if (auto r = edit::removeTempo(s.song, *at); !r) return makeError(r.error().code, *at == 0 ? r.error().message : "The tempo does not change at " + s.time().text(*at) + ".", "Tempo: " + tempoText(s.song) + ".");
    return lineOutcome({}, [](const Project& p) { return "tempo: " + tempoText(p); });
}

Result<Outcome> setMeter(EditScope& s, const Args& a) {
    const auto meter = readMeter(a.text("meter"), "meter");
    if (!meter) return meter.error();
    Tick at = 0;
    const BarTime time = s.time();
    if (a.has("at")) {
        const auto p = time.position(a["at"], "at");
        if (!p) return p.error();
        at = *p;
        if (time.barAt(at).start != at) s.warnings.add("A meter changes at the start of a bar, so the change is at bar " + std::to_string(time.map().barIndexAt(at) + 1) + ".");
    } else if (s.useSelection) {
        for (const auto& m : s.song.meters)
            if (m.pos <= playhead(s)) at = m.pos;
    }
    const auto pos = edit::setMeter(s.song, at, meter->num, meter->den);
    if (!pos) return pos.error();
    return lineOutcome({{"meter", meterText(*meter)}, {"at", s.time().text(*pos)}}, [](const Project& p) { return "meter: " + metersText(p); });
}

Result<Outcome> removeMeter(EditScope& s, const Args& a) {
    const auto at = s.position(a, "at");
    if (!at) return at.error();
    const Tick bar = s.time().barAt(*at).start;
    if (auto r = edit::removeMeter(s.song, bar); !r) return makeError(r.error().code, bar == 0 ? r.error().message : "The meter does not change at " + s.time().text(bar) + ".", "Meter: " + metersText(s.song) + ".");
    return lineOutcome({}, [](const Project& p) { return "meter: " + metersText(p); });
}

Result<Outcome> setKey(EditScope& s, const Args& a) {
    const auto key = readKey(a.text("key"), "key");
    if (!key) return key.error();
    s.song.key = *key;
    return lineOutcome({{"key", keyText(*key)}}, [](const Project& p) { return "key: " + keyText(p.key) + " (notes stay as they are)"; });
}

Result<Outcome> setSwing(EditScope& s, const Args& a) {
    const auto swing = readShare(a["amount"], "amount");
    if (!swing) return swing.error();
    s.song.swing = *swing;
    return lineOutcome({{"swing", *swing}}, [](const Project& p) { return "swing: " + numberText(p.swing * 100.0, 0) + "%"; });
}

Result<Outcome> setInfo(EditScope& s, const Args& a) {
    if (a.has("name")) {
        if (trimmed(a.text("name")).empty()) return makeError("invalid_params", "name: a song needs a name.");
        s.song.name = std::string(trimmed(a.text("name")));
    }
    if (a.has("author")) s.song.author = std::string(trimmed(a.text("author")));
    if (a.has("notes")) s.song.notes = a.text("notes");
    if (a.has("add_note") && !trimmed(a.text("add_note")).empty()) {
        if (!s.song.notes.empty() && s.song.notes.back() != '\n') s.song.notes += "\n";
        s.song.notes += std::string(trimmed(a.text("add_note")));
    }
    return lineOutcome({}, [](const Project& p) {
        return "\"" + p.name + "\"" + (p.author.empty() ? "" : " by " + p.author) + (p.notes.empty() ? "" : ", " + plural(1 + std::count(p.notes.begin(), p.notes.end(), '\n'), "line") + " of project notes");
    });
}

// --------------------------------------------------------------------------------------- sections
Outcome sectionsOutcome(MarkerId id) {
    Json data = Json::object();
    if (id) data["marker"] = id.str();
    return lineOutcome(std::move(data), [](const Project& p) {
        const auto all = sectionsText(p);
        return all.empty() ? std::string("no sections") : "sections: " + all;
    });
}

// Two sections at the same time make no sense: the new one cuts what was there, as clips do.
void clearSections(Project& p, const Span& range, MarkerId keep) {
    std::vector<Marker> rest;
    for (Marker m : p.markers) {
        const Tick end = m.pos + m.length;
        if (m.id == keep || m.length <= 0 || !range.overlaps(m.pos, end)) {
            rest.push_back(m);
        } else if (m.pos < range.start) {
            m.length = range.start - m.pos;
            rest.push_back(m);
        } else if (end > range.end) {
            m.pos = range.end;
            m.length = end - range.end;
            rest.push_back(m);
        }
    }
    p.markers = std::move(rest);
}

// Reads where a section or marker is: "bars", or "at" for a marker without length.
struct Place {
    std::optional<Tick> pos, length;
};
Result<Place> readPlace(EditScope& s, const Args& a) {
    Place place;
    const BarTime time = s.time();
    if (a.has("bars")) {
        if (a.has("at")) return makeError("invalid_params", "Give \"bars\" for a section or \"at\" for a marker, not both.");
        const auto range = time.range(a["bars"], "bars");
        if (!range) return range.error();
        place.pos = range->start;
        place.length = range->length();
    } else if (a.has("at")) {
        const auto at = time.position(a["at"], "at");
        if (!at) return at.error();
        place.pos = *at;
    }
    return place;
}

Result<Outcome> addSection(EditScope& s, const Args& a) {
    auto place = readPlace(s, a);
    if (!place) return place.error();
    if (!place->pos) {
        const auto& e = s.session().editor();
        if (!s.useSelection) return makeError("missing_target", "Where? \"bars\" is missing.", "Write e.g. \"9-16\".");
        if (e.rangeEnd > e.rangeStart) place = Place{e.rangeStart, e.rangeEnd - e.rangeStart};
        else place = Place{playhead(s), {}};
    }
    int color = -1;
    if (a.has("color")) {
        const auto c = readColor(a["color"], "color");
        if (!c) return c.error();
        color = *c;
    }
    const Tick length = place->length.value_or(0);
    if (length > 0) clearSections(s.song, {*place->pos, *place->pos + length}, {});
    const auto id = edit::addMarker(s.song, *place->pos, std::string(trimmed(a.text("name"))), length, color);
    if (!id) return id.error();
    return sectionsOutcome(*id);
}

Result<Outcome> setSection(EditScope& s, const Args& a) {
    const auto id = findMarker(s.song, a.text("section"));
    if (!id) return id.error();
    const auto place = readPlace(s, a);
    if (!place) return place.error();
    edit::MarkerChanges changes;
    changes.pos = place->pos;
    changes.length = place->length;
    if (a.has("name")) changes.name = std::string(trimmed(a.text("name")));
    if (a.has("color")) {
        const auto c = readColor(a["color"], "color");
        if (!c) return c.error();
        changes.color = *c;
    }
    if (auto r = edit::setMarker(s.song, *id, changes); !r) return r.error();
    const auto m = *std::find_if(s.song.markers.begin(), s.song.markers.end(), [&](const auto& x) { return x.id == *id; });
    if (m.length > 0) clearSections(s.song, {m.pos, m.pos + m.length}, *id);
    return sectionsOutcome(*id);
}

Result<Outcome> removeSection(EditScope& s, const Args& a) {
    std::vector<MarkerId> ids;
    const Json& wanted = a["section"];
    if (wanted == "all") {
        for (const auto& m : s.song.markers) ids.push_back(m.id);
        if (ids.empty()) return makeError("empty", "The song has no sections or markers.");
    } else {
        for (const auto& text : wanted.is_array() ? wanted : Json::array({wanted})) {
            if (!text.is_string()) return makeError("invalid_params", "section: expected an id or a name, got " + text.dump() + ".");
            const auto id = findMarker(s.song, text.get<std::string>());
            if (!id) return id.error();
            ids.push_back(*id);
        }
    }
    if (auto r = edit::removeMarkers(s.song, ids); !r) return r.error();
    return sectionsOutcome({});
}

// ------------------------------------------------------------------------------------------- time
Outcome timeOutcome(std::string line) {
    return lineOutcome({}, [line = std::move(line)](const Project& p) {
        const auto sections = sectionsText(p);
        return line + "; the song is now " + songLengthText(p) + (sections.empty() ? "" : "\nsections: " + sections);
    });
}

Result<Outcome> insertTime(EditScope& s, const Args& a) {
    const auto at = s.position(a, "at");
    if (!at) return at.error();
    const BarTime time = s.time();
    const Tick where = a.has("at") ? *at : time.barAt(*at).start;
    const auto length = a.has("length") ? time.length(a["length"], where, "length") : Result<Tick>(time.plusBars(where, 1.0) - where);
    if (!length) return length.error();
    if (auto r = edit::insertTime(s.song, where, *length, scaleOf()); !r) return r.error();
    return timeOutcome("inserted " + time.lengthText(*length, where) + " at " + time.text(where));
}

Result<Outcome> deleteTime(EditScope& s, const Args& a) {
    const auto range = readBars(s, a);
    if (!range) return range.error();
    const BarTime time = s.time();
    if (auto r = edit::deleteTime(s.song, range->start, range->end, scaleOf()); !r) return r.error();
    Outcome out = timeOutcome("deleted " + time.text(*range) + " on all tracks");
    out.select = [](EditorState& e) { e.rangeStart = e.rangeEnd = 0; };
    return out;
}

Result<Outcome> duplicateTime(EditScope& s, const Args& a) {
    const auto range = readBars(s, a);
    if (!range) return range.error();
    const BarTime time = s.time();
    const int times = a.integer("times", 1);
    if (auto r = edit::duplicateTime(s.song, range->start, range->end, times, scaleOf()); !r) return r.error();
    Outcome out = timeOutcome("repeated " + time.text(*range) + (times > 1 ? " " + std::to_string(times) + " times" : "") + " from " + time.text(range->end) + " on, and moved everything behind it");
    out.select = [span = *range](EditorState& e) {
        e.rangeStart = span.end;
        e.rangeEnd = span.end + span.length();
    };
    return out;
}

}  // namespace

void addSongCommands(CommandRegistry& registry, const MemoryPtr&) {
    const auto name = optional("name", schema::text({}));
    const auto color = untyped("color", "0-15 or \"blue\"");
    const auto section = [](bool list) { return untyped("section", list ? "Id or name, a list, or \"all\"" : "Id or name", true); };
    const auto bars = [](bool isRequired) { return untyped("bars", "\"9-16\"", isRequired); };
    const auto at = [](const char* text = "bar:beat; default: the start") { return untyped("at", text); };

    Tool tool;
    tool.name = "song_edit";
    tool.title = "Edit song";
    tool.titleZh = "编辑歌曲";
    tool.description = "Changes what belongs to the whole song: tempo, meter, key, swing, named sections (intro, verse, chorus), project notes, and the length: inserts, deletes or repeats bars on all tracks at once. "
                       "Example, a loop becomes a song: {\"ops\":[{\"op\":\"duplicate\",\"bars\":\"1-8\",\"times\":3},{\"op\":\"section\",\"name\":\"intro\",\"bars\":\"1-8\"},{\"op\":\"section\",\"name\":\"verse\",\"bars\":\"9-24\"}]}. "
                       "Ask the user before you change the tempo or key of a song they wrote.";
    tool.operations = {
        {"tempo", "tempo_set", "Set tempo", "设置速度", "Sets the tempo, for the whole song or from a position on. \"ramp\" glides to the next tempo. Audio clips that do not follow the tempo keep their speed.",
         {untyped("bpm", "Beats per minute", true), at("bar:beat; default: the tempo at the playhead"), optional("ramp", schema::boolean("Glide to the next tempo"))}, false, setTempo},
        {"meter", "meter_set", "Set meter", "设置拍号", "Sets the time signature, e.g. \"3/4\", for the whole song or from a bar on. Notes stay where they are.", {required("meter", schema::text("\"3/4\"")), at("bar:beat; default: the meter at the playhead")}, false, setMeter},
        {"key", "key_set", "Set key", "设置调性", "Sets the key that the piano roll, the scale tools and the checks for wrong notes use. It does not move notes; notes_transform does.", {required("key", schema::text("\"A minor\", \"F# dorian\""))}, false, setKey},
        {"swing", "swing_set", "Set swing", "设置摇摆", "Delays every second 16th note during playback: 0% is straight, around 60% a triplet feel. The notes themselves stay on the grid.", {untyped("amount", "\"30%\"", true)}, false, setSwing},
        {"section", "marker_add", "Add marker or section", "添加标记或段落", "Names a part of the song (\"bars\"), or a single position (\"at\"). A new section cuts sections below it. Default: the time selection, otherwise the playhead.",
         {name, bars(false), at("For a marker without length"), color}, true, addSection},
        {"section_set", "marker_set", "Change marker or section", "修改标记或段落", "Renames, moves or colours a section or marker.", {section(false), name, bars(false), at("New position"), color}, false, setSection},
        {"section_remove", "marker_remove", "Delete marker or section", "删除标记或段落", "Removes the name of a part of the song; the music stays.", {section(true)}, false, removeSection},
        {"insert", "time_insert", "Insert time", "插入时间", "Inserts empty time on all tracks and moves everything behind it. Default: one bar at the playhead.", {at("bar:beat; default: the bar at the playhead"), untyped("length", "\"4 bars\"")}, true, insertTime},
        {"delete", "time_delete", "Delete time", "删除时间", "Removes a part of the song on all tracks and closes the gap. To empty bars on some tracks only, use clip_edit.", {bars(false)}, true, deleteTime},
        {"duplicate", "time_duplicate", "Duplicate time", "复制时间", "Repeats a part of the song directly behind it on all tracks, with clips, automation and tempo, and moves everything behind it.",
         {bars(false), optional("times", schema::integer({}, 1, 1000))}, true, duplicateTime},
        {"info", "song_info", "Set song info", "设置歌曲信息", "Name, author, and the project notes that everybody who works on the song reads first (\"bass stays mono\"). \"notes\" replaces them, \"add_note\" adds a line.",
         {name, optional("author", schema::text({})), optional("notes", schema::text({})), optional("add_note", schema::text({}))}, false, setInfo},
        {"", "tempo_remove", "Remove tempo change", "移除速度变化", "Removes the tempo change at a position; the tempo before it goes on.", {at("bar:beat of the change; default: the playhead")}, false, removeTempo},
        {"", "meter_remove", "Remove meter change", "移除拍号变化", "Removes the meter change at a bar; the meter before it goes on.", {at("Bar of the change; default: the playhead")}, false, removeMeter},
    };
    addTool(registry, std::move(tool));
}

}  // namespace bitlody::cmd
