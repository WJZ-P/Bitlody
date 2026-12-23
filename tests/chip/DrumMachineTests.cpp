#include "chip/Support.h"
#include "devices/chip/ChipInstruments.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const DeviceSpec& drums() {
    static const DeviceSpec spec = drumMachineSpec();
    return spec;
}

int noteOf(const std::string& id) {
    for (const auto& pad : drumPads())
        if (id == pad.id) return pad.note;
    throw std::runtime_error("no pad " + id);
}

// One hit without any chance in it.
Stereo hit(const std::string& pad, std::initializer_list<std::pair<const char*, double>> values, const Json& state = {}, double seconds = 1.0, int velocity = 127) {
    Player p(drums(), values);
    p.set("humanize", 0);
    p.state(state);
    p.note(noteOf(pad), 0.0, 0.1, velocity);
    return p.run(seconds);
}
Json padState(const char* pad, const Json& settings) { return {{"pads", {{pad, settings}}}}; }

// Share of the energy above `hz`, 0..1.
double shareAbove(const std::vector<float>& x, double hz) {
    dsp::Svf a, b;
    a.set(hz, 0.54, kRate);
    b.set(hz, 1.31, kRate);
    std::vector<float> high(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) high[i] = b.process(a.process(x[i]).high).high;
    return std::pow(rmsOf(high) / rmsOf(x), 2.0);
}
// Seconds until the signal stays 40 dB below its peak.
double lengthOf(const std::vector<float>& x) {
    const double limit = 0.01 * peakOf(x);
    std::size_t i = x.size();
    while (i > 0 && std::abs(x[i - 1]) < limit) --i;
    return static_cast<double>(i) / kRate;
}
// Zero crossings of the lowest partial after the attack.
double lowPitch(const std::vector<float>& x, double from, double to) {
    double best = 0.0, level = 0.0;
    const auto part = cut(x, from, to);
    for (double hz = 30.0; hz < 1200.0; hz *= 1.015)
        if (const double l = partial(part, hz); l > level) { level = l; best = hz; }
    return best;
}

std::shared_ptr<AudioData> sine(double hz, double seconds, double rate = kRate, int channels = 1) {
    auto a = std::make_shared<AudioData>(AudioData::silence(channels, static_cast<std::int64_t>(seconds * rate), rate));
    for (auto& c : a->channels)
        for (std::size_t i = 0; i < c.size(); ++i) c[i] = 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    return a;
}

}  // namespace

TEST_CASE("the pads lie on the General MIDI drum notes") {
    const auto names = drums().noteNames(Json());
    REQUIRE(names.size() == 16);
    const std::map<int, std::string> byNote(names.begin(), names.end());
    CHECK(byNote.size() == 16);
    for (const auto& [note, name] : std::vector<std::pair<int, std::string>>{{36, "Kick"}, {37, "Rim"}, {38, "Snare"}, {39, "Clap"}, {41, "Low Tom"}, {42, "Closed Hat"}, {45, "Mid Tom"}, {46, "Open Hat"},
                                                                              {48, "High Tom"}, {49, "Crash"}, {51, "Ride"}, {56, "Cowbell"}, {70, "Shaker"}, {75, "Claves"}}) {
        INFO(note);
        REQUIRE(byNote.count(note) == 1);
        CHECK(byNote.at(note) == name);
    }

    const auto custom = drums().noteNames(Json::parse(R"({"pads": {"perc1": {"name": "Dog", "note": 84}}})"));
    CHECK(std::find(custom.begin(), custom.end(), std::pair{84, std::string("Dog")}) != custom.end());

    SECTION("notes without a pad play a relative or nothing") {
        const auto play = [](int note, const Json& state = {}) {
            Player p(drums(), {{"humanize", 0}});
            p.state(state);
            p.note(note, 0.0, 0.1);
            return p.run(0.3);
        };
        CHECK(largestDifference(play(35), play(36)) == 0.0);
        CHECK(largestDifference(play(40), play(38)) == 0.0);
        CHECK(largestDifference(play(57), play(49)) == 0.0);
        CHECK(peakOf(play(20)) == 0.0);
        CHECK(peakOf(play(100)) == 0.0);
        const auto moved = Json::parse(R"({"pads": {"kick": {"note": 100}}})");
        CHECK(largestDifference(play(100, moved), play(36)) == 0.0);
        CHECK(peakOf(play(36, moved)) == 0.0);
    }
}

TEST_CASE("every kit sounds like drums") {
    for (int kit = 0; kit < 7; ++kit) {
        INFO("kit " << kit);
        const auto play = [&](const char* pad) { return mono(hit(pad, {{"kit", kit}}, {}, 3.0)); };
        const auto kick = play("kick"), snare = play("snare"), closed = play("closed_hat"), open = play("open_hat"), crash = play("crash");
        CHECK(shareAbove(kick, 400.0) < 0.35);
        CHECK(shareAbove(snare, 1000.0) > 0.15);            // wires ...
        CHECK(shareAbove(snare, 1000.0) < 0.95);            // ... and a drum
        CHECK(shareAbove(closed, 3000.0) > 0.7);
        CHECK(shareAbove(open, 3000.0) > 0.7);
        CHECK(lengthOf(open) > 2.5 * lengthOf(closed));
        CHECK(lengthOf(crash) > 1.5 * lengthOf(open));
        CHECK(lengthOf(closed) < 0.12);
        const double low = lowPitch(play("low_tom"), 0.08, 0.2), mid = lowPitch(play("mid_tom"), 0.08, 0.2), high = lowPitch(play("high_tom"), 0.08, 0.2);
        INFO("toms at " << low << ", " << mid << " and " << high << " Hz");
        CHECK(low * 1.15 < mid);
        CHECK(mid * 1.15 < high);
        for (int other = 0; other < kit; ++other) CHECK(largestDifference(hit("snare", {{"kit", kit}}), hit("snare", {{"kit", other}})) > 0.05);
    }
}

TEST_CASE("choke groups") {
    const auto play = [](const Json& state, int second) {
        Player p(drums(), {{"kit", 4}, {"humanize", 0}});
        p.state(state);
        p.note(46, 0.0, 0.1);
        if (second > 0) p.note(second, 0.1, 0.05);
        return mono(p.run(0.4));
    };
    const double open = rmsOf(cut(play({}, 0), 0.25, 0.4));
    CHECK(rmsOf(cut(play({}, 42), 0.25, 0.4)) < 0.03 * open);           // the closed hat ends the open one
    CHECK(rmsOf(cut(play({}, 36), 0.25, 0.4)) > 0.5 * open);
    CHECK(rmsOf(cut(play(Json::parse(R"({"pads": {"open_hat": {"choke": 0}}})"), 42), 0.25, 0.4)) > 0.9 * open);
    CHECK(rmsOf(cut(play(Json::parse(R"({"pads": {"claves": {"choke": 1}}})"), 75), 0.25, 0.4)) < 0.1 * open);
}

TEST_CASE("velocity") {
    const auto level = [](int velocity, const Json& state) { return toDb(peakOf(hit("low_tom", {{"kit", 1}}, state, 0.5, velocity))); };
    CHECK(level(127, {}) > level(80, {}) + 2.0);
    CHECK(level(80, {}) > level(40, {}) + 2.0);
    CHECK(std::abs(level(127, padState("low_tom", {{"velocity", 0}})) - level(20, padState("low_tom", {{"velocity", 0}}))) < 0.1);
    CHECK(shareAbove(mono(hit("snare", {{"kit", 2}}, {}, 0.5, 30)), 5000.0) < shareAbove(mono(hit("snare", {{"kit", 2}}, {}, 0.5, 127)), 5000.0));     // softer is darker
}

TEST_CASE("settings of a pad") {
    const auto tom = [](const Json& settings) { return mono(hit("mid_tom", {{"kit", 1}}, padState("mid_tom", settings), 2.0)); };
    CHECK(std::abs(lowPitch(tom({{"tune", 12}}), 0.1, 0.25) / lowPitch(tom({}), 0.1, 0.25) - 2.0) < 0.06);
    CHECK(std::abs(lengthOf(tom({{"decay", 200}})) / lengthOf(tom({})) - 2.0) < 0.3);
    CHECK(std::abs(toDb(peakOf(tom({{"level", -12}})) / peakOf(tom({}))) + 12.0) < 0.1);
    CHECK(largestDifference(hit("kick", {}, padState("mid_tom", {{"tune", 12}, {"level", 6}})), hit("kick", {})) == 0.0);       // nobody else changes

    const auto snare = [](const Json& settings) { return mono(hit("snare", {{"kit", 2}}, padState("snare", settings), 1.0)); };
    CHECK(shareAbove(snare({{"tone", 90}}), 5000.0) > shareAbove(snare({}), 5000.0));
    CHECK(shareAbove(snare({{"tone", 10}}), 5000.0) < 0.5 * shareAbove(snare({}), 5000.0));
    CHECK(shareAbove(snare({{"noise", 0}}), 2000.0) < 0.2 * shareAbove(snare({}), 2000.0));
    CHECK(shareAbove(snare({{"noise", 100}}), 2000.0) > shareAbove(snare({}), 2000.0));

    const auto kick = [](double punch) { return cut(mono(hit("kick", {{"kit", 2}}, padState("kick", {{"punch", punch}}), 1.0)), 0.0, 0.02); };
    CHECK(shareAbove(kick(100), 300.0) > 1.5 * shareAbove(kick(0), 300.0));

    const auto left = hit("kick", {}, padState("kick", {{"pan", -1}}));
    CHECK(peakOf(left.right) == 0.0);
    CHECK(peakOf(left.left) > 0.1);
}

TEST_CASE("knobs of the kit") {
    CHECK(std::abs(lowPitch(mono(hit("mid_tom", {{"kit", 1}, {"tune", 12}})), 0.1, 0.25) / lowPitch(mono(hit("mid_tom", {{"kit", 1}})), 0.1, 0.25) - 2.0) < 0.06);
    CHECK(lengthOf(mono(hit("kick", {{"kit", 1}, {"decay", 50}}))) < 0.7 * lengthOf(mono(hit("kick", {{"kit", 1}}))));

    // Each level knob moves its own drums and no others.
    const std::map<DrumGroup, const char*> knob = {{DrumGroup::kick, "level_kick"}, {DrumGroup::snare, "level_snare"}, {DrumGroup::hats, "level_hats"}, {DrumGroup::toms, "level_toms"}, {DrumGroup::percussion, "level_perc"}};
    for (const auto& pad : drumPads())
        for (const auto& [group, id] : knob) {
            INFO(pad.id << " with " << id);
            const double change = toDb(peakOf(hit(pad.id, {{id, -12}}, {}, 0.3)) / peakOf(hit(pad.id, {}, {}, 0.3)));
            CHECK(std::abs(change - (group == pad.group ? -12.0 : 0.0)) < 0.2);
        }

    SECTION("drive makes the kit denser, not louder at the peaks") {
        const auto groove = [](double drive) {
            Player p(drums(), {{"kit", 4}, {"humanize", 0}, {"drive", drive}});
            for (int i = 0; i < 8; ++i) p.note(i % 2 == 0 ? 36 : 38, i * 0.2, 0.1);
            return mono(p.run(1.6));
        };
        const auto clean = groove(0), driven = groove(80);
        CHECK(std::abs(toDb(peakOf(driven) / peakOf(clean))) < 4.0);
        CHECK(toDb(rmsOf(driven) / peakOf(driven)) > toDb(rmsOf(clean) / peakOf(clean)) + 5.0);
    }
    SECTION("room") {
        const auto dry = hit("rim", {{"kit", 4}}), wet = hit("rim", {{"kit", 4}, {"room", 80}});
        CHECK(rmsOf(cut(mono(dry), 0.15, 0.3)) < 1.0e-5);
        CHECK(rmsOf(cut(mono(wet), 0.15, 0.3)) > 1.0e-4);
        CHECK(rmsOf(cut(mono(wet), 0.8, 1.0)) < 1.0e-5);        // a small room

        const auto reopened = [](double before) {               // the room is closed after 0.1 s and opened again at 0.5 s
            Player p(drums(), {{"kit", 4}, {"humanize", 0}, {"room", before}});
            p.note(38, 0.0, 0.1);
            p.run(0.1);
            p.set("room", 0);
            p.run(0.5);
            p.set("room", 100);
            return p.run(1.0);
        };
        CHECK(largestDifference(reopened(100), reopened(0)) < 1.0e-6);      // no echo from the time before
    }
    SECTION("humanize") {
        const auto pair = [](double amount) {                   // the same note twice, on a pad without noise
            Player p(drums(), {{"kit", 6}, {"humanize", amount}});
            p.note(60, 0.0, 0.1);
            const auto first = p.run(1.0);
            p.note(60, 1.0, 0.1);
            return largestDifference(first, p.run(2.0));
        };
        CHECK(pair(0) < 1.0e-5);
        CHECK(pair(100) > 0.05);
    }
}

TEST_CASE("all sound off") {
    const auto stopped = [](double humanize, double room, double at) {
        Player p(drums(), {{"kit", 4}, {"humanize", humanize}, {"room", room}});
        for (const auto& pad : drumPads()) p.note(pad.note, 0.0, 0.1);
        p.event(Event::Type::allSoundOff, 0, 0.0f, at);
        return mono(p.run(0.3));
    };
    CHECK(largestJump(cut(stopped(100, 0, 0.001), 0.004, 0.3)) < 1.0e-4);       // hits that wait for their moment do not come
    CHECK(largestJump(cut(stopped(0, 100, 0.1), 0.16, 0.3)) < 1.0e-4);          // the room falls silent, too
    CHECK(largestJump(cut(stopped(0, 100, 0.3), 0.16, 0.3)) > 1.0e-3);

    Player p(drums(), {{"kit", 4}, {"humanize", 0}, {"room", 100}});            // and is there again for the next hit
    p.note(38, 0.0, 0.1);
    const auto before = mono(p.run(0.4));
    p.event(Event::Type::allSoundOff, 0, 0.0f, 0.4);
    p.note(38, 0.6, 0.1);
    p.run(0.6);
    const auto after = mono(p.run(1.0));
    CHECK(std::abs(toDb(rmsOf(cut(after, 0.15, 0.3)) / rmsOf(cut(before, 0.15, 0.3)))) < 2.0);
}

TEST_CASE("many hits at once") {
    Player p(drums(), &drums().presets[4]);
    for (int i = 0; i < 400; ++i) p.note(drumPads()[static_cast<std::size_t>(i * 7 % 16)].note, i * 0.0031, 0.01);
    int most = 0;
    for (int i = 1; i <= 26; ++i) {
        CHECK(allNormal(p.run(i * 0.05)));
        most = std::max(most, p.device().visuals.voices.load());
    }
    CHECK(most > 16);
    CHECK(most <= 32);
    CHECK(p.device().visuals.values[0].load() > 0.0f);          // the pads light up
    p.event(Event::Type::allSoundOff, 0, 0.0f, 1.31);
    p.run(1.9);
    CHECK(p.device().visuals.voices.load() == 0);
    CHECK(p.device().visuals.values[0].load() == 0.0f);
}

TEST_CASE("pads play audio files") {
    std::map<std::string, std::shared_ptr<AudioData>> files = {{"f4", sine(400, 1.0)}, {"/tones/high.wav", sine(1000, 1.0, 24000.0, 2)}};
    const auto host = [&](Player& p) {
        p.host().loadMedia = [&](MediaId id) -> AudioDataPtr { const auto it = files.find(id.str()); return it != files.end() ? it->second : nullptr; };
        p.host().loadFile = [&](const std::string& path) -> AudioDataPtr { const auto it = files.find(path); return it != files.end() ? it->second : nullptr; };
    };
    const auto play = [&](Json settings, double seconds = 1.3) {
        if (!settings.contains("sample")) settings["sample"] = "f4";
        Player p(drums(), {{"humanize", 0}});
        host(p);
        p.state(padState("perc1", settings));
        CHECK(p.reports.empty());
        p.note(60, 0.0, 0.01, 127);
        return mono(p.run(seconds));
    };
    SECTION("pitch, whatever the sample rate of the file") {
        CHECK(std::abs(centsBetween(partialNear(cut(play({}), 0.1, 0.9), 400.0), 400.0)) < 1.0);
        CHECK(std::abs(centsBetween(partialNear(cut(play({{"sample", "/tones/high.wav"}}), 0.1, 0.9), 1000.0), 1000.0)) < 1.0);
        const auto higher = play({{"tune", 7}});
        CHECK(std::abs(centsBetween(partialNear(cut(higher, 0.1, 0.5), 600.0), 400.0) - 700.0) < 1.0);
        CHECK(peakOf(cut(higher, 0.68, 1.3)) < 1.0e-4);         // and shorter
    }
    SECTION("start, end, reverse, decay") {
        auto ramp = std::make_shared<AudioData>(AudioData::silence(1, 48000, kRate));       // gets louder
        for (std::size_t i = 0; i < 48000; ++i) ramp->channels[0][i] = static_cast<float>(i) / 48000.0f * static_cast<float>(std::sin(static_cast<double>(i) * 0.2));
        files["f9"] = ramp;
        const auto level = [&](const Json& settings, double at) { return rmsOf(cut(play(settings), at - 0.01, at + 0.01)); };
        const double whole = level({{"sample", "f9"}}, 0.9);
        CHECK(std::abs(level({{"sample", "f9"}, {"start", 50}}, 0.4) / whole - 1.0) < 0.05);
        CHECK(level({{"sample", "f9"}, {"start", 50}}, 0.6) < 1.0e-4);
        CHECK(level({{"sample", "f9"}, {"end", 50}}, 0.6) < 1.0e-4);
        CHECK(std::abs(level({{"sample", "f9"}, {"reverse", true}}, 0.1) / whole - 1.0) < 0.05);
        CHECK(level({{"sample", "f9"}, {"reverse", true}}, 0.9) < 0.2 * whole);
        CHECK(level({{"sample", "f9"}, {"decay", 40}}, 0.45) < 1.0e-4);
    }
    SECTION("tone") {
        CHECK(rmsOf(play({{"sample", "/tones/high.wav"}, {"tone", 0}})) < 0.5 * rmsOf(play({{"sample", "/tones/high.wav"}})));
        CHECK(rmsOf(play({{"tone", 100}})) < 0.1 * rmsOf(play({})));
    }
    SECTION("no clicks at cuts, restarts and stops") {
        CHECK(toDb(clickiness(play({{"start", 13.1}, {"end", 40.7}}))) < -50.0);
        Player p(drums(), {{"humanize", 0}});
        host(p);
        p.state(padState("perc1", {{"sample", "f4"}}));
        for (int i = 0; i < 9; ++i) p.note(60, i * 0.0471, 0.01);
        p.event(Event::Type::allNotesOff, 0, 0.0f, 0.6);
        const auto x = mono(p.run(1.0));
        CHECK(toDb(clickiness(x)) < -45.0);         // the tone itself starts with a corner
        CHECK(rmsOf(cut(x, 0.55, 0.6)) > 0.05);
        CHECK(peakOf(cut(x, 0.65, 1.0)) < 1.0e-4);
    }
    SECTION("a missing file is reported and the pad keeps its sound") {
        Player p(drums(), {{"humanize", 0}}), plain(drums(), {{"humanize", 0}});
        host(p);
        p.state(Json::parse(R"({"pads": {"kick": {"sample": "f77"}, "snare": {"sample": "/nowhere.wav"}}})"));
        CHECK(p.reports.size() == 2);
        CHECK(p.reports.front().find("f77") != std::string::npos);
        for (Player* x : {&p, &plain}) x->note(36, 0.0, 0.1);
        CHECK(largestDifference(p.run(0.5), plain.run(0.5)) == 0.0);
    }
    SECTION("a file may be replaced while it plays") {          // the player throws if the audio thread frees it
        Player p(drums(), {{"humanize", 0}});
        host(p);
        std::weak_ptr<AudioData> old = files["f4"];
        p.state(padState("perc1", {{"sample", "f4"}}));
        p.note(60, 0.0, 0.01, 127);
        p.run(0.2);
        files["f4"] = sine(700, 0.5);
        p.state(padState("perc1", {{"sample", "f4"}}));
        CHECK(rmsOf(cut(mono(p.run(0.6)), 0.0, 0.4)) > 0.1);    // rings on
        p.run(1.5);
        CHECK_FALSE(old.expired());                             // waits for a thread that may free it
        p.state(Json());
        p.run(1.6);
        CHECK(old.expired());
    }
    SECTION("changing the state all the time") {
        Player p(drums(), {{"humanize", 100}});
        host(p);
        for (int i = 0; i < 300; ++i) {
            files["f4"] = sine(400 + i, 0.3);
            p.state(padState("perc1", {{"sample", "f4"}, {"choke", i % 3}}));
            for (int k = 0; k < i % 5; ++k) p.note(60, i * 0.011 + k * 0.001, 0.01);
            CHECK(allNormal(p.run((i + 1) * 0.011)));
        }
    }
}

TEST_CASE("mistakes in the state are reported and do no harm") {
    const auto reports = [](const Json& state) {
        Player p(drums());
        p.state(state);
        p.note(36, 0.0, 0.1);
        CHECK(peakOf(p.run(0.3)) > 0.05);
        return p.reports.size();
    };
    CHECK(reports(Json()) == 0);
    CHECK(reports(Json::object()) == 0);
    CHECK(reports(Json::parse(R"({"pads": {"36": {"tune": 3}}})")) == 0);           // the note works as a name
    CHECK(reports(Json::parse(R"({"pads": {"kik": {"tune": 3}}})")) == 1);
    CHECK(reports(Json::parse(R"({"pads": {"kick": 3}})")) == 1);
    CHECK(reports(Json::parse(R"({"kick": {"tune": 3}})")) == 1);
    CHECK(reports(Json::parse(R"({"pads": {"kick": {"tune": "high", "decay": 1e99, "pan": -50, "note": 36.4, "end": 0, "start": 100}}})")) == 0);

    const auto settings = drumPadSettings(Json::parse(R"({"pads": {"kick": {"decay": 1e99, "pan": -50}, "42": {"choke": 3}}})"));
    CHECK(settings[0].decay == 400.0);
    CHECK(settings[0].pan == -1.0);
    CHECK(settings[4].choke == 3);
    CHECK(settings[5].choke == 1);
}
