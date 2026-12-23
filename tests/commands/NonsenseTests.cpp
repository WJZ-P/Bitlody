// AIs guess. Whatever they send, a command answers with a result or an error that helps, and the song stays whole.
#include "Rig.h"

#include "core/ProjectJson.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// Commands that reach outside of the song: files, the sound card, the list of plug-ins. They have tests of their own.
bool reachesOutside(const Command& c) {
    static const std::set<std::string> more{"plugin_scan", "plugin_favourite", "plugin_folder_add", "plugin_folder_remove", "audio_device_set", "midi_input_set"};
    return c.kind == CommandKind::file || more.count(c.name) > 0;
}

// What the rest of the program relies on.
void checkWhole(const Project& p) {
    std::set<std::uint32_t> ids;
    const auto fresh = [&](std::uint32_t id) { CHECK((id > 0 && id < p.nextId && ids.insert(id).second)); };
    const auto look = [&](const Track& t) {
        fresh(t.id.value);
        CHECK((std::isfinite(t.volumeDb) && t.pan >= -1.0 && t.pan <= 1.0));
        CHECK((!t.parent || p.findTrack(t.parent) != nullptr));
        for (const auto& s : t.sends) CHECK(p.findTrack(s.target) != nullptr);
        Tick end = 0;
        for (const auto& c : t.clips) {
            fresh(c->id.value);
            CHECK((c->start >= end && c->length > 0));
            end = c->end();
            for (const auto& n : c->midi->notes) CHECK((n.pitch >= 0 && n.pitch <= 127 && n.velocity >= 1 && n.velocity <= 127 && n.length > 0));
            CHECK(std::is_sorted(c->midi->notes.begin(), c->midi->notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; }));
        }
        for (const auto& d : t.devices) fresh(d->id.value);
        for (const auto& lane : t.automation) {
            fresh(lane->id.value);
            CHECK(std::is_sorted(lane->points.begin(), lane->points.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; }));
        }
    };
    for (const auto& t : p.tracks) look(*t);
    look(*p.master);
    CHECK((!p.tempo.empty() && p.tempo.front().pos == 0 && !p.meters.empty() && p.meters.front().pos == 0));
}

struct Studio : Rig {
    Studio() {
        ok("track_edit", Json::parse(R"({"ops":[{"op":"add","name":"Drums","sound":"drums"},{"op":"add","name":"Bass","sound":"poly"},{"op":"add","name":"Vox","type":"audio"},{"op":"add","name":"Space","type":"return","sound":"reverb"},
            {"op":"group","track":["Drums","Bass"],"name":"Band"},{"op":"set","track":"Bass","sends":{"Space":"-12dB"}}]})"));
        ok("notes_write", Json::parse(R"({"text":"[Drums]\nkick/16: X--- ---- X--- ---- | %x3\n[Bass]\nbass/8: A1 - A1 A2 - A1 G1 A1 | % | F1 - F1 F2 - F1 E1 F1 | %"})"));
        ok("automation_write", Json::parse(R"({"ops":[{"op":"shape","track":"Bass","param":"cutoff","shape":"ramp","bars":"1-4","from":"300Hz","to":"6kHz"}]})"));
        editor().track = track("Bass").id;
        editor().clip = track("Bass").clips.front()->id;
        editor().clips = {editor().clip};
        whole = session.document().snapshot();
    }
    EditorState& editor() { return session.editor(); }

    void tryIt(const Command& c, const Json& params, const Actor& actor) {
        INFO(c.name << " " << params.dump());
        const auto before = session.document().snapshot();
        const auto r = call(c.name, params, actor);
        CHECK_FALSE(session.document().inGroup());
        if (r) {
            CHECK((!r->text.empty() || !r->data.is_null()));
        } else {
            CHECK_FALSE(r.error().code.empty());
            CHECK_FALSE(r.error().message.empty());
            CHECK(r.error().code != "internal");            // an exception: somebody forgot a case
            CHECK(r.error().code != "timeout");
            CHECK(diffProjects(*before, song()).empty());
        }
        if (session.document().snapshot() == before) return;
        checkWhole(song());
        // Back to the song from before, so that every call finds something to work on.
        while (session.document().snapshot() != whole && session.document().canUndo()) session.document().undo();
    }

    ProjectPtr whole;
};

// Something of every kind, right and wrong.
const std::vector<Json>& guesses() {
    static const std::vector<Json> all = {
        nullptr, true, false, 0, 1, -1, 7, 1.5, -0.25, 1.0e18, -1.0e18, 2147483648.0, "", " ", "1", "-1", "0", "5", "1-4", "4-1", "0-0", "2:3", "1:1.5", "99999", "Bass", "Drums", "bass", "master", "Space", "Band", "Vox", "t2", "c9999", "all", "none", "selected",
        "-6dB", "-inf", "300Hz", "6kHz", "50%", "-50%", "1000%", "1/16", "1/0", "0/4", "1/8t", "2 bars", "-1 bar", "1e400", "nan", "C4", "A minor", "Am F C G", "ramp", "add", "\xF0\x9F\x8E\xB9 \xE9\x92\xA2\xE7\x90\xB4", std::string(5000, 'x'), "[Bass]\nbass/8: A1 A1", "\"\\\n\t",
        Json::array(), Json::array({"Bass", "Drums"}), Json::array({1, "x", nullptr}), Json::object(), Json::parse(R"({"op":"add"})"), Json::parse(R"([{"op":"remove","track":"Bass"}])"), Json::parse(R"([{"at":"1","value":0}])")};
    return all;
}

}  // namespace

TEST_CASE("every command answers when it is called without parameters") {
    Studio s;
    int calls = 0;
    for (const auto& c : s.session.commands().all()) {
        if (reachesOutside(*c)) continue;
        s.tryIt(*c, Json::object(), Actor::user());
        s.tryIt(*c, Json::object(), Actor::ai("Tester"));
        ++calls;
    }
    CHECK(calls > 100);
}

TEST_CASE("nonsense never harms the song") {
    // The numbers are the same on every run; another seed finds other mistakes.
    std::mt19937 random(20261223u);
    const auto pick = [&](const auto& list) -> const auto& { return list[random() % list.size()]; };
    Studio s;
    for (const auto& c : s.session.commands().all()) {
        if (reachesOutside(*c) || c->params.empty()) continue;
        // One parameter at a time with a required rest that is often right...
        for (const auto& p : c->params) {
            for (int i = 0; i < 6; ++i) {
                Json params = {{p.name, pick(guesses())}};
                for (const auto& other : c->params)
                    if (other.required && other.name != p.name) params[other.name] = pick(guesses());
                s.tryIt(*c, params, random() % 2 == 0 ? Actor::user() : Actor::ai("Tester"));
            }
        }
        // ... and all of them at once.
        for (int i = 0; i < 6; ++i) {
            Json params = Json::object();
            for (const auto& p : c->params)
                if (p.required || random() % 2 == 0) params[p.name] = pick(guesses());
            s.tryIt(*c, params, Actor::ai("Tester"));
        }
    }
}

TEST_CASE("operations with nonsense inside never harm the song") {
    std::mt19937 random(7u);
    const auto pick = [&](const auto& list) -> const auto& { return list[random() % list.size()]; };
    Studio s;
    // The words that the operations of these tools know, mixed at random.
    const std::vector<std::string> words = {"track", "clip", "bars", "at", "to", "by", "length", "name", "sound", "volume", "pan", "mute", "param", "points", "value", "shape", "from", "rate", "times", "linked", "start", "end", "grid", "amount", "semitones", "velocity", "device", "params", "bpm", "meter", "key", "section", "before", "group", "text", "type", "color", "sends"};
    const std::array<std::pair<const char*, std::vector<std::string>>, 6> tools{{
        {"song_edit", {"tempo", "meter", "key", "swing", "section", "section_set", "section_remove", "insert", "delete", "duplicate", "info"}},
        {"track_edit", {"add", "set", "remove", "duplicate", "move", "group", "ungroup"}},
        {"clip_edit", {"add", "set", "move", "copy", "split", "join", "resize", "loop", "unlink", "clear", "remove"}},
        {"notes_transform", {"quantize", "humanize", "transpose", "scale_snap", "velocity", "length", "legato", "shift", "stretch", "reverse", "invert", "strum", "chop", "glue", "arpeggiate", "variation", "thin", "remove"}},
        {"device_edit", {"add", "set", "move", "duplicate", "remove"}},
        {"automation_write", {"points", "shape", "clear"}},
    }};
    for (const auto& [name, operations] : tools) {
        const Command* tool = s.session.commands().find(name);
        REQUIRE(tool != nullptr);
        for (int round = 0; round < 150; ++round) {
            Json ops = Json::array();
            for (int i = 0; i <= static_cast<int>(random() % 3); ++i) {
                Json op = {{"op", pick(operations)}};
                if (random() % 4 != 0) op["track"] = "Bass";
                for (int k = 0; k < static_cast<int>(random() % 5); ++k) op[pick(words)] = pick(guesses());
                ops.push_back(op);
            }
            Json params = {{"ops", ops}};
            if (std::string(name) == "notes_transform") params["track"] = "Bass";
            s.tryIt(*tool, params, Actor::ai("Tester"));
        }
    }
}
