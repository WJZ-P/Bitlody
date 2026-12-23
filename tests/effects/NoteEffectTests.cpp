#include "NoteHarness.h"
#include "core/Music.h"
#include "devices/effects/ArpPattern.h"
#include "devices/effects/Sync.h"

#include <chrono>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;
using Type = Event::Type;

namespace {

const std::vector<const DeviceSpec*>& noteEffects() {
    static const std::vector<const DeviceSpec*> list = [] {
        std::vector<const DeviceSpec*> l;
        for (const auto& s : allEffects())
            if (s.kind == DeviceKind::noteEffect) l.push_back(&s);
        return l;
    }();
    return list;
}

double rate(const char* name) { return fx::kRateChoice.at(name); }
double length(const char* name) { return fx::kLengthChoice.at(name); }

const std::vector<SourceNote> kChord = {{0, 4, 60, 0.8f, 1}, {0, 4, 64, 0.6f, 2}, {0, 4, 67, 0.4f, 3}};     // C E G for a bar

std::vector<int> firstPitches(const NoteRig& r, std::size_t count) {
    auto p = r.pitches();
    p.resize(std::min(p.size(), count));
    return p;
}

double randomValue(const ParamSpec& p, dsp::Random& random) { return random.unit() < 0.2f ? (random.unit() < 0.5f ? p.min : p.max) : p.fromNormal(random.unit()); }

}  // namespace

// ------------------------------------------------------------------------------------ all of them
TEST_CASE("notes never hang, whatever happens") {
    dsp::Random random(3);
    for (const auto* spec : noteEffects()) {
        for (int round = 0; round < 40; ++round) {
            INFO(spec->type << " round " << round);
            NoteRig r(spec->type);
            if (spec->type == "arp" && round % 3 == 0) r.rig.device->setState(arpSteps(Json::array({1, 0, Json::object({{"vel", 0.5}, {"pitch", 12}, {"length", 4}}), 0.3})), {});
            r.rig.info.playing = round % 2 == 0;
            std::set<int> live;                                                         // keys that are down
            std::map<std::uint32_t, int> song;                                          // notes of the song that sound: id -> pitch
            std::uint32_t id = 0;
            for (int block = 0; block < 400; ++block) {
                const int frames = 1 + static_cast<int>(random.unit() * 300.0f);
                std::vector<Event> in;
                const auto releaseSong = [&] { for (const auto& [n, pitch] : song) in.push_back(NoteRig::event(Type::noteOff, pitch, 0, 0.0f, n)); song.clear(); };
                if (random.unit() < 0.02f) {                                            // play or stop
                    r.rig.info.playing = !r.rig.info.playing;
                    releaseSong();
                } else if (r.rig.info.playing && random.unit() < 0.02f) {               // loop or jump
                    r.rig.info.beat = std::floor(64.0 * static_cast<double>(random.unit())) * 0.25;
                    releaseSong();
                }
                if (random.unit() < 0.01f) {
                    in.push_back(NoteRig::event(random.unit() < 0.5f ? Type::allNotesOff : Type::allSoundOff, 0, 0));
                    live.clear();
                    song.clear();
                }
                for (int frame = 0; frame < frames; frame += 1 + static_cast<int>(random.unit() * 120.0f)) {
                    const int pitch = random.unit() < 0.1f ? static_cast<int>(random.unit() * 127.0f) : 55 + static_cast<int>(random.unit() * 12.0f);
                    if (random.unit() < 0.5f) {
                        if (live.erase(pitch)) in.push_back(NoteRig::event(Type::noteOff, pitch, frame));
                        else { live.insert(pitch); in.push_back(NoteRig::event(Type::noteOn, pitch, frame, 0.01f + 0.99f * random.unit())); }
                    } else if (r.rig.info.playing) {
                        if (song.size() > 4 || (!song.empty() && random.unit() < 0.4f)) { const auto n = *song.begin(); song.erase(song.begin()); in.push_back(NoteRig::event(Type::noteOff, n.second, frame, 0.0f, n.first)); }
                        else { song[++id] = pitch; in.push_back(NoteRig::event(Type::noteOn, pitch, frame, 0.7f, id)); }
                    }
                }
                if (random.unit() < 0.1f)
                    for (const auto& p : spec->params)
                        if (random.unit() < 0.5f) r.rig.set(p.id, randomValue(p, random));
                r.rig.info.bpm = 40.0 + 200.0 * static_cast<double>(random.unit());
                r.process(in, frames);
                if (r.rig.info.playing) r.rig.info.beat += frames * r.rig.info.bpm / (60.0 * 48000.0);
            }
            // The end: the song stops and all keys are lifted. Everything has to be silent soon.
            r.rig.info.bpm = 120.0;
            if (spec->paramIndex("hold") >= 0) r.rig.set("hold", 0);
            r.rig.info.playing = false;
            std::vector<Event> in;
            for (const auto& [n, pitch] : song) in.push_back(NoteRig::event(Type::noteOff, pitch, 0, 0.0f, n));
            for (const int pitch : live) in.push_back(NoteRig::event(Type::noteOff, pitch, 0));
            r.process(in, 128);
            for (int i = 0; i < 200 && !r.sounding.empty(); ++i) r.wait(48000, 4096);
            CHECK(r.sounding.empty());
            CHECK(r.rig.device->visuals.voices.load() == 0);
            CHECK(r.strayOffs == 0);
        }
    }
}

TEST_CASE("all notes off and all sound off silence note effects at once") {
    for (const auto* spec : noteEffects()) {
        for (const auto type : {Type::allNotesOff, Type::allSoundOff}) {
            INFO(spec->type);
            NoteRig r(spec->type);
            if (spec->paramIndex("hold") >= 0) r.rig.set("hold", 1);
            if (spec->paramIndex("chance") >= 0) r.rig.set("chance", 100);
            r.play(kChord, 1.0);
            REQUIRE_FALSE(r.notes.empty());
            r.down.clear();
            r.process({NoteRig::event(type, 0, 17)}, 128);
            CHECK(r.sounding.empty());
            const auto count = r.notes.size();
            r.play({}, 8.0);
            CHECK(r.notes.size() == count);             // nothing is on its way any more
            REQUIRE(r.others.size() == 1);              // the instrument is told as well
            CHECK(r.others[0].type == type);
            CHECK(r.others[0].frame == 17);
        }
    }
}

TEST_CASE("a note effect that is switched off shows no notes") {
    NoteRig r("chord", {{"strum", 0}});
    r.process({NoteRig::event(Event::Type::noteOn, 60, 0, 0.8f)}, 128);
    CHECK(r.rig.device->visuals.voices.load() == static_cast<int>(r.notes.size()));
    CHECK(r.notes.size() >= 3);
    r.rig.device->reset();                                  // what the engine does then
    CHECK(r.rig.device->visuals.voices.load() == 0);
}

TEST_CASE("the stop button ends what comes from the song and leaves live playing alone") {
    for (const auto* spec : noteEffects()) {
        INFO(spec->type);
        NoteRig r(spec->type);
        if (spec->paramIndex("hold") >= 0) r.rig.set("hold", 1);
        if (spec->type == "note_echo") r.rig.set("repeats", 16);
        r.play(kChord, 1.1);
        r.stop();
        r.wait(128);
        CHECK(r.sounding.empty());
        const auto count = r.notes.size();
        r.wait(200000);
        CHECK(r.notes.size() == count);

        NoteRig live(spec->type);
        live.process({NoteRig::event(Type::noteOn, 60, 0, 0.9f)}, 128);
        live.play({}, 1.0);
        live.stop();
        live.wait(48000);
        if (spec->type == "arp") CHECK(live.notes.back().start > live.time - 12000);        // goes on
        else if (spec->type != "note_echo") CHECK(live.sounding.size() >= 1);
        live.process({NoteRig::event(Type::noteOff, 60, 0)}, 128);
        live.wait(480000);
        CHECK(live.sounding.empty());
    }
}

TEST_CASE("controllers pass through note effects unchanged") {
    for (const auto* spec : noteEffects()) {
        INFO(spec->type);
        NoteRig r(spec->type);
        r.process({NoteRig::event(Type::control, 1, 5, 0.3f), NoteRig::event(Type::pitchBend, 0, 5, -0.5f), NoteRig::event(Type::pressure, 0, 90, 0.7f), NoteRig::event(Type::noteOff, 40, 100)}, 128);
        REQUIRE(r.others.size() == 3);
        CHECK(r.others[0].value == 0.3f);
        CHECK(r.others[1].value == -0.5f);
        CHECK(r.others[2].frame == 90);
        CHECK(r.strayOffs == 1);                        // of a note from before the effect was there
    }
}

TEST_CASE("note effects do not depend on the block size") {
    dsp::Random random(8);
    std::vector<SourceNote> song;
    for (std::uint32_t i = 0; i < 60; ++i) song.push_back({std::floor(random.unit() * 128.0f) / 8.0, 0.1 + 0.9 * static_cast<double>(random.unit()), 48 + static_cast<int>(random.unit() * 24.0f), 0.2f + 0.8f * random.unit(), i + 1});
    for (const auto* spec : noteEffects()) {
        for (int variant = 0; variant < 12; ++variant) {
            INFO(spec->type << " variant " << variant);
            ParamValues values;
            if (variant > 0)
                for (const auto& p : spec->params) values[p.id] = randomValue(p, random);
            std::vector<std::vector<Played>> results;
            for (const int block : {1024, 128, 37, 1}) {
                NoteRig r(spec->type, values);
                r.rig.info.bpm = variant % 2 == 0 ? 120.0 : 133.7;
                r.rig.info.sampleRate = 48000.0;
                r.play(song, 8.0, block);
                results.push_back(r.notes);
            }
            for (std::size_t k = 1; k < results.size(); ++k) {
                REQUIRE(results[k].size() == results[0].size());
                for (std::size_t i = 0; i < results[0].size(); ++i) {
                    CHECK(results[k][i].start == results[0][i].start);
                    CHECK(results[k][i].end == results[0][i].end);
                    CHECK(results[k][i].pitch == results[0][i].pitch);
                    CHECK(results[k][i].velocity == Catch::Approx(results[0][i].velocity));
                }
            }
        }
    }
}

TEST_CASE("note effects never allocate") {
    for (const auto* spec : noteEffects()) {
        INFO(spec->type);
        Rig r(spec->type);
        r.info.playing = true;
        r.info.frames = 128;
        dsp::Random random(12);
        const NoAllocScope guard;
        for (int block = 0; block < 2000; ++block) {
            r.events.clear();
            for (int i = 0; i < 3; ++i) r.events.add(NoteRig::event(random.unit() < 0.5f ? Type::noteOn : Type::noteOff, 40 + static_cast<int>(random.unit() * 40.0f), i * 40, 0.5f));
            if (block % 50 == 0)
                for (int p = 0; p < static_cast<int>(spec->params.size()); ++p) r.device->setParam(p, static_cast<float>(randomValue(spec->params[static_cast<std::size_t>(p)], random)));
            r.device->process(r.info, r.events, nullptr, nullptr);
            r.info.beat += 128 * 120.0 / (60.0 * 48000.0);
        }
        r.device->reset();
        CHECK(guard.count() == 0);
    }
}

TEST_CASE("CPU load of note effects", "[cpu]") {
    using Clock = std::chrono::steady_clock;
    for (const auto* spec : noteEffects()) {
        Rig r(spec->type);
        r.info.playing = true;
        r.info.frames = 128;
        dsp::Random random(5);
        double best = 1.0e9;
        for (int second = 0; second < 8; ++second) {
            const auto start = Clock::now();
            for (int block = 0; block < 375; ++block) {         // a bar of dense chords in every second
                r.events.clear();
                if (block % 24 == 0)
                    for (int i = 0; i < 8; ++i) r.events.add(NoteRig::event(block % 48 == 0 ? Type::noteOn : Type::noteOff, 50 + 3 * i, i, 0.5f, 1));
                r.device->process(r.info, r.events, nullptr, nullptr);
                r.info.beat += 128 * 120.0 / (60.0 * 48000.0);
            }
            best = std::min(best, std::chrono::duration<double>(Clock::now() - start).count());
        }
        std::cout << "  CPU " << spec->type << ": " << best * 100.0 << " % of a core\n";
#if defined(NDEBUG)
        CHECK(best < 0.005);
#endif
    }
}

// ------------------------------------------------------------------------------------- arpeggiator
TEST_CASE("arp plays the chord in the chosen order") {
    const auto play = [](double order, double octaves = 1, double beats = 2.0) {
        NoteRig r("arp", {{"order", order}, {"octaves", octaves}});
        r.play(kChord, beats);
        return r;
    };
    CHECK(firstPitches(play(0), 6) == std::vector<int>{60, 64, 67, 60, 64, 67});
    CHECK(firstPitches(play(1), 6) == std::vector<int>{67, 64, 60, 67, 64, 60});
    CHECK(firstPitches(play(2), 8) == std::vector<int>{60, 64, 67, 64, 60, 64, 67, 64});
    CHECK(firstPitches(play(3), 8) == std::vector<int>{67, 64, 60, 64, 67, 64, 60, 64});
    CHECK(firstPitches(play(0, 2), 7) == std::vector<int>{60, 64, 67, 72, 76, 79, 60});
    CHECK(firstPitches(play(1, 2), 7) == std::vector<int>{79, 76, 72, 67, 64, 60, 79});
    CHECK(firstPitches(play(6), 6) == std::vector<int>{60, 64, 67, 60, 64, 67});           // three at a time
    CHECK(play(6).notes[2].start == play(6).notes[0].start);

    // As played: the order in which the keys went down.
    NoteRig r("arp", {{"order", 4}});
    r.play({{0, 4, 67, 0.8f, 1}, {0.01, 4, 60, 0.8f, 2}, {0.02, 4, 64, 0.8f, 3}}, 2.0);
    CHECK(firstPitches(r, 6) == std::vector<int>{67, 60, 64, 67, 60, 64});

    // Random: every note gets its turn, and the same song gives the same notes.
    const auto first = play(5, 2, 4.0).pitches(), again = play(5, 2, 4.0).pitches();
    CHECK(first == again);
    CHECK(std::set<int>(first.begin(), first.end()).size() >= 5);
}

TEST_CASE("arp steps are where the note lengths say") {
    const std::map<const char*, double> frames = {{"1/16", 6000}, {"1/8", 12000}, {"1/8T", 8000}, {"1/16D", 9000}, {"1/4", 24000}, {"1/64", 1500}};
    for (const auto& [name, step] : frames) {
        INFO(name);
        NoteRig r("arp", {{"rate", rate(name)}, {"gate", 50}});
        r.play(kChord, 4.0);
        REQUIRE(r.notes.size() == static_cast<std::size_t>(std::ceil(96000 / step)));
        for (std::size_t i = 0; i < r.notes.size(); ++i) {
            CHECK(std::abs(r.notes[i].start - (step * static_cast<double>(i) + 2)) <= 1.0);
            CHECK(std::abs(static_cast<double>(r.notes[i].end - r.notes[i].start) - 0.5 * step) <= 1.0);
        }
    }
    // Swing moves every second step, 100 % by half a step.
    NoteRig r("arp", {{"swing", 100}});
    r.play(kChord, 1.0);
    REQUIRE(r.notes.size() == 4);
    CHECK(r.notes[1].start == 9002);
    CHECK(r.notes[2].start == 12002);
    CHECK(r.notes[3].start == 21002);
}

TEST_CASE("arp loses and doubles no step when the rate changes") {
    // Between 1/8 and 1/16 every eighth has its step, wherever the change happens.
    for (int offset = 0; offset < 40; ++offset) {
        NoteRig r("arp", {{"rate", rate("1/8")}, {"gate", 20}});
        r.play(kChord, 0.5 + (offset - 20) / 24000.0, 37);
        r.rig.set("rate", rate("1/16"));
        r.play(kChord, 1.0, 37);
        r.rig.set("rate", rate("1/8"));
        r.play(kChord, 1.5, 37);
        INFO("offset " << offset);
        std::set<std::int64_t> starts;
        for (const auto& n : r.notes) {
            CHECK(starts.insert(n.start).second);
            CHECK((n.start - 2) % 6000 == 0);
        }
        for (std::int64_t eighth = 0; eighth < 6; ++eighth) CHECK(starts.count(eighth * 12000 + 2) == 1);
        starts.erase(6 * 12000 + 2);        // some of the runs last a little longer
        CHECK(starts.size() == 8);
    }
}

TEST_CASE("arp velocities: as played, fixed, accents") {
    NoteRig played("arp");
    played.play(kChord, 0.75);
    CHECK(played.notes[0].velocity == Catch::Approx(0.8f));
    CHECK(played.notes[1].velocity == Catch::Approx(0.6f));
    CHECK(played.notes[2].velocity == Catch::Approx(0.4f));
    NoteRig fixed("arp", {{"velocity_mode", 1}, {"velocity", 64}});
    fixed.play(kChord, 1.0);
    for (const auto& n : fixed.notes) CHECK(n.velocity == Catch::Approx(64.0f / 127.0f));
    NoteRig accents("arp", {{"velocity_mode", 2}, {"velocity", 127}});
    accents.play(kChord, 2.0);
    for (std::size_t i = 0; i < accents.notes.size(); ++i) CHECK(accents.notes[i].velocity == Catch::Approx(i % 4 == 0 ? 1.0f : 0.6f));
}

TEST_CASE("arp is locked to the song: starting later gives the same notes") {
    std::vector<SourceNote> song;
    for (std::uint32_t bar = 0; bar < 4; ++bar)
        for (std::uint32_t i = 0; i < 3 + bar % 2; ++i) song.push_back({4.0 * bar, 4.0, 60 + static_cast<int>(bar) + 4 * static_cast<int>(i), 0.8f, 10 * bar + i + 1});
    for (const double order : {0.0, 2.0, 5.0}) {
        for (const double restart : {0.0, 1.0}) {
            const ParamValues values = {{"order", order}, {"restart", restart}, {"octaves", 2}, {"rate", rate("1/8T")}};
            NoteRig whole("arp", values), later("arp", values);
            whole.play(song, 16.0);
            later.rig.info.beat = 8.0;
            later.play(song, 8.0);
            const std::size_t skipped = whole.notes.size() - later.notes.size();
            REQUIRE(skipped == 24);
            for (std::size_t i = 0; i < later.notes.size(); ++i) {
                CHECK(later.notes[i].pitch == whole.notes[i + skipped].pitch);
                CHECK(later.notes[i].start == whole.notes[i + skipped].start - 8 * 24000);
            }
        }
    }
}

TEST_CASE("arp loops cleanly") {
    NoteRig r("arp", {{"rate", rate("1/16")}, {"gate", 100}});
    const std::vector<SourceNote> song = {{0, 1.5, 60, 0.8f, 1}, {0, 1.5, 64, 0.8f, 2}, {1.5, 1, 62, 0.8f, 3}, {1.5, 1, 65, 0.8f, 4}};
    for (int pass = 0; pass < 3; ++pass) {
        r.play(song, 2.0);
        r.jump(0.0);
    }
    REQUIRE(r.notes.size() == 24);
    for (std::size_t i = 0; i < 8; ++i) {
        CHECK(r.notes[i + 8].pitch == r.notes[i].pitch);
        CHECK(r.notes[i + 16].pitch == r.notes[i].pitch);
        CHECK(r.notes[i + 8].start - r.notes[i].start == 48000);
    }
}

TEST_CASE("arp holds a chord until the next one") {
    NoteRig r("arp", {{"hold", 1}, {"rate", rate("1/8")}});
    r.play({{0, 0.2, 60, 0.8f, 1}, {0, 0.2, 64, 0.8f, 2}, {2, 0.2, 72, 0.8f, 3}}, 4.0);
    CHECK(r.pitches() == std::vector<int>{60, 64, 60, 64, 72, 72, 72, 72});
    r.rig.set("hold", 0);
    const auto count = r.notes.size();
    r.play({}, 2.0);
    CHECK(r.notes.size() == count);
}

TEST_CASE("arp forgives keys that come a little late") {
    NoteRig r("arp", {{"rate", rate("1/8")}});
    r.play({{1.02, 1, 60, 0.8f, 1}}, 2.0);          // 10 ms late: still gets the step at beat 1
    REQUIRE(r.notes.size() >= 2);
    CHECK(r.notes[0].start == 24480);
    CHECK(r.notes[1].start == 36002);
    NoteRig late("arp", {{"rate", rate("1/8")}});
    late.play({{1.2, 1, 60, 0.8f, 1}}, 2.0);        // much too late: waits for the next one
    CHECK(late.notes[0].start == 36002);
}

TEST_CASE("arp starts at once when the song is stopped") {
    NoteRig r("arp", {{"rate", rate("1/8")}});
    r.stop();
    r.wait(10000);
    r.process({NoteRig::event(Type::noteOn, 60, 50, 0.9f), NoteRig::event(Type::noteOn, 67, 50, 0.9f)}, 128);
    r.wait(30000);
    REQUIRE(r.notes.size() >= 3);
    const auto pressed = r.notes[0].start - 2;
    CHECK(pressed >= 10000);
    CHECK(pressed < 10000 + 256 + 50);
    CHECK(r.notes[1].start - r.notes[0].start == 12000);
    CHECK(firstPitches(r, 3) == std::vector<int>{60, 67, 60});
}

TEST_CASE("arp step patterns") {
    NoteRig r("arp", {{"rate", rate("1/16")}, {"gate", 50}, {"velocity_mode", 1}, {"velocity", 127}}, arpSteps(Json::array({1, 0, 0.5, Json::object({{"vel", 0.25}, {"pitch", 12}, {"length", 2}})})));
    r.play(kChord, 2.0);
    // Rests do not use up notes of the chord.
    CHECK(r.pitches() == std::vector<int>{60, 64, 79, 60, 64, 79});
    CHECK(r.notes[1].start == 12002);
    CHECK(r.notes[0].velocity == Catch::Approx(1.0f));
    CHECK(r.notes[1].velocity == Catch::Approx(0.5f));
    CHECK(r.notes[2].velocity == Catch::Approx(0.25f));
    CHECK(r.notes[2].end - r.notes[2].start == 6000);
    CHECK(r.rig.device->visuals.values[2].load() == 3.0f);
}

TEST_CASE("arp patterns are read and written") {
    std::vector<std::string> complaints;
    const auto report = [&](const std::string& s) { complaints.push_back(s); };
    CHECK(parseArpPattern(nullptr, report).count == 1);
    CHECK(parseArpPattern(Json::object(), report).steps[0].velocity == 1.0f);
    CHECK(parseArpPattern(arpSteps(Json::array()), report).count == 1);
    CHECK(complaints.empty());
    CHECK(parseArpPattern(arpSteps("x.x."), report).count == 1);
    CHECK(complaints.size() == 1);
    const auto mixed = parseArpPattern(arpSteps(Json::array({5, -1, "no", Json::object({{"pitch", "up"}}), Json::object({{"pitch", 99}, {"length", 0}})})), report);
    REQUIRE(mixed.count == 5);
    CHECK(mixed.steps[0].velocity == 1.0f);
    CHECK(mixed.steps[1].velocity == 0.0f);
    CHECK(mixed.steps[2].velocity == 1.0f);
    CHECK(mixed.steps[3].pitch == 0);
    CHECK(mixed.steps[4].pitch == 48);
    CHECK(mixed.steps[4].length == 0.05f);
    CHECK(complaints.size() == 3);
    Json many = Json::array();
    for (int i = 0; i < 100; ++i) many.push_back(0.5);
    CHECK(parseArpPattern(arpSteps(many), report).count == 64);
    CHECK(complaints.size() == 4);

    const Json original = Json::array({1.0, 0.0, 0.6, Json::object({{"vel", 0.8}, {"pitch", 12}, {"length", 2.0}}), Json::object({{"vel", 1.0}, {"pitch", -5}})});
    CHECK(arpPatternToJson(parseArpPattern(arpSteps(original))) == original);
}

TEST_CASE("arp presets bring the patterns that they promise") {
    const auto patternOf = [](const std::string& name) {
        const auto& presets = specOf("arp").presets;
        const auto it = std::find_if(presets.begin(), presets.end(), [&](const DevicePreset& p) { return p.name == name; });
        REQUIRE(it != presets.end());
        return parseArpPattern(it->state, [](const std::string& complaint) { FAIL(complaint); });
    };
    CHECK(patternOf("Sixteenths up").count == 1);
    const auto stabs = patternOf("Offbeat stabs"), gallop = patternOf("Gallop"), bass = patternOf("Synth-pop bass");
    REQUIRE(stabs.count == 2);
    CHECK(stabs.steps[0].velocity == 0.0f);
    CHECK(stabs.steps[1].velocity == 1.0f);
    REQUIRE(gallop.count == 4);
    CHECK(gallop.steps[2].velocity == 0.7f);
    REQUIRE(bass.count == 4);
    CHECK(bass.steps[2].velocity == 0.9f);
    CHECK(bass.steps[2].pitch == 12);
}

TEST_CASE("arp takes over a new pattern while it plays") {
    NoteRig r("arp");
    r.play(kChord, 1.0);
    CHECK(r.notes.size() == 4);
    r.rig.device->setState(arpSteps(Json::array({0})), {});
    r.play(kChord, 1.0);
    CHECK(r.notes.size() == 4);
    r.rig.device->setState(nullptr, {});
    r.play(kChord, 1.0);
    CHECK(r.notes.size() == 8);
}

// ------------------------------------------------------------------------------------------- chord
namespace {
std::vector<int> chordOf(int pitch, const ParamValues& values) {
    NoteRig r("chord", values);
    r.process({NoteRig::event(Type::noteOn, pitch, 0, 0.8f)}, 128);
    auto p = r.pitches();
    std::sort(p.begin(), p.end());
    r.process({NoteRig::event(Type::noteOff, pitch, 0)}, 128);
    CHECK(r.sounding.empty());
    return p;
}
double named(const std::string& type, const std::string& param, const std::string& choice) {
    const auto& spec = specOf(type);
    const auto& c = spec.params[static_cast<std::size_t>(spec.paramIndex(param))].choices;
    const auto it = std::find(c.begin(), c.end(), choice);
    REQUIRE(it != c.end());
    return static_cast<double>(it - c.begin());
}
}  // namespace

TEST_CASE("chord shapes, in key and fixed") {
    CHECK(chordOf(60, {}) == std::vector<int>{60, 64, 67});                         // C
    CHECK(chordOf(62, {}) == std::vector<int>{62, 65, 69});                         // Dm
    CHECK(chordOf(71, {}) == std::vector<int>{71, 74, 77});                         // B diminished
    CHECK(chordOf(61, {}) == std::vector<int>{60, 64, 67});                         // not in the key: the closest that is
    const double minor = named("chord", "scale", "Natural minor");
    CHECK(chordOf(57, {{"root", 9}, {"scale", minor}, {"chord", 1}}) == std::vector<int>{57, 60, 64, 67});      // Am7
    CHECK(chordOf(60, {{"chord", named("chord", "chord", "minor 7")}}) == std::vector<int>{60, 63, 67, 70});
    CHECK(chordOf(60, {{"inversion", 1}}) == std::vector<int>{64, 67, 72});
    CHECK(chordOf(60, {{"inversion", 3}}) == std::vector<int>{72, 76, 79});
    CHECK(chordOf(60, {{"spread", 1}}) == std::vector<int>{60, 67, 76});
    CHECK(chordOf(60, {{"chord", 1}, {"spread", 2}}) == std::vector<int>{60, 67, 76, 83});
    CHECK(chordOf(60, {{"bass", 2}}) == std::vector<int>{36, 60, 64, 67});
    CHECK(chordOf(60, {{"chord", named("chord", "chord", "custom")}, {"add_1", -5}, {"add_2", 0}, {"add_3", 12}}) == std::vector<int>{55, 60, 72});
    CHECK(chordOf(125, {{"chord", named("chord", "chord", "major")}}) == std::vector<int>{125});                // the rest is out of range
}

TEST_CASE("chord strums, and releases in the same rhythm") {
    NoteRig r("chord", {{"strum", 10}, {"velocity", 50}});
    r.process({NoteRig::event(Type::noteOn, 60, 10, 0.8f)}, 128);
    r.wait(4800);
    REQUIRE(r.pitches() == std::vector<int>{60, 64, 67});
    CHECK(r.notes[0].start == 10);
    CHECK(r.notes[1].start == 490);
    CHECK(r.notes[2].start == 970);
    CHECK(r.notes[0].velocity == Catch::Approx(0.8f));
    CHECK(r.notes[1].velocity == Catch::Approx(0.4f));
    const auto lifted = r.time + 5;
    r.process({NoteRig::event(Type::noteOff, 60, 5)}, 128);
    r.wait(4800);
    CHECK(r.notes[0].end == lifted);
    CHECK(r.notes[2].end == lifted + 960);

    NoteRig alternate("chord", {{"strum", 10}, {"direction", 2}});
    for (int i = 0; i < 2; ++i) {
        alternate.process({NoteRig::event(Type::noteOn, 60, 0, 0.8f)}, 128);
        alternate.wait(4800);
        alternate.process({NoteRig::event(Type::noteOff, 60, 0)}, 128);
        alternate.wait(4800);
    }
    CHECK(alternate.pitches() == std::vector<int>{60, 64, 67, 67, 64, 60});
}

TEST_CASE("a chord ends completely even when the settings change while it sounds") {
    NoteRig r("chord");
    r.process({NoteRig::event(Type::noteOn, 60, 0, 0.8f)}, 128);
    r.rig.set("chord", 10);
    r.rig.set("inversion", 2);
    r.process({NoteRig::event(Type::noteOff, 60, 0)}, 128);
    CHECK(r.notes.size() == 3);
    CHECK(r.sounding.empty());
}

// ------------------------------------------------------------------------------------------- scale
TEST_CASE("scale moves notes into the key") {
    const auto through = [](int pitch, const ParamValues& values) {
        NoteRig r("scale", values);
        r.process({NoteRig::event(Type::noteOn, pitch, 3, 0.8f)}, 128);
        r.process({NoteRig::event(Type::noteOff, pitch, 3)}, 128);
        CHECK(r.sounding.empty());
        return r.notes.empty() ? -1 : r.notes[0].pitch;
    };
    CHECK(through(60, {}) == 60);
    CHECK(through(61, {}) == 60);
    CHECK(through(61, {{"outside", 1}}) == 62);
    CHECK(through(63, {{"outside", 2}}) == 62);
    CHECK(through(61, {{"outside", 3}}) == -1);
    CHECK(through(64, {{"outside", 3}}) == 64);
    CHECK(through(60, {{"shift", 2}}) == 64);
    CHECK(through(62, {{"shift", 2}}) == 65);
    CHECK(through(60, {{"shift", -1}}) == 59);
    CHECK(through(60, {{"shift", 7}}) == 72);
    CHECK(through(60, {{"octave", -2}}) == 36);
    CHECK(through(126, {{"octave", 4}}) == 125);        // back into the range, still in the key
    CHECK(through(1, {{"octave", -4}}) == 0);
    CHECK(through(61, {{"root", 1}}) == 61);

    // Against the reference in core/Music.h, for every scale, root and pitch.
    NoteRig r("scale");
    for (std::size_t scale = 0; scale < allScales().size(); ++scale)
        for (int root = 0; root < 12; root += 5)
            for (int pitch = 12; pitch < 116; pitch += 7) {
                r.rig.set("scale", static_cast<double>(scale));
                r.rig.set("root", root);
                r.rig.set("shift", 3);
                r.process({NoteRig::event(Type::noteOn, pitch, 0, 0.8f), NoteRig::event(Type::noteOff, pitch, 64)}, 128);
                CHECK(r.notes.back().pitch == stepInScale(pitch, 3, root, allScales()[scale].id));
            }
}

TEST_CASE("two keys that become the same note do not leave it hanging") {
    NoteRig r("scale");
    r.process({NoteRig::event(Type::noteOn, 60, 0, 0.8f), NoteRig::event(Type::noteOn, 61, 50, 0.8f)}, 128);
    CHECK(r.pitches() == std::vector<int>{60, 60});
    r.process({NoteRig::event(Type::noteOff, 60, 0)}, 128);
    CHECK(r.sounding.size() == 1);
    r.process({NoteRig::event(Type::noteOff, 61, 0)}, 128);
    CHECK(r.sounding.empty());
}

// --------------------------------------------------------------------------------------- note echo
TEST_CASE("note echo repeats in time, softer and transposed") {
    NoteRig r("note_echo", {{"time", length("1/8T")}, {"repeats", 3}, {"decay", 50}, {"transpose", 7}});
    r.play({{1, 0.1, 60, 0.8f, 5}}, 4.0);
    REQUIRE(r.pitches() == std::vector<int>{60, 67, 74, 81});
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(r.notes[i].start == 24000 + 8000 * static_cast<std::int64_t>(i));
        CHECK(r.notes[i].end - r.notes[i].start == 2400);                       // as short as the note itself
        CHECK(r.notes[i].velocity == Catch::Approx(0.8f * std::pow(0.5f, static_cast<float>(i))));
    }
    NoteRig only("note_echo", {{"original", 0}, {"repeats", 1}});
    only.play({{0, 2, 60, 0.8f, 5}}, 2.0);
    REQUIRE(only.notes.size() == 1);
    CHECK(only.notes[0].start == 12000);
}

TEST_CASE("note echo does not cut off a note that is still held") {
    NoteRig r("note_echo", {{"repeats", 3}, {"time", length("1/8")}, {"gate", 50}});
    r.play({{0, 1.2, 60, 0.8f, 5}}, 4.0);
    REQUIRE(r.notes.size() == 2);                                               // the repeats at 0.5 and 1.0 fall into the note
    CHECK(r.notes[0].end == 28800);
    CHECK(r.notes[1].start == 36000);
    CHECK(r.notes[1].end == 42000);                                             // the gate limits the length
}

// ---------------------------------------------------------------------------------------- humanize
TEST_CASE("humanize stays within its limits and is reproducible") {
    std::vector<SourceNote> song;
    for (std::uint32_t i = 0; i < 400; ++i) song.push_back({i * 0.25, 0.2, 40 + static_cast<int>(i % 7), 0.5f, i + 1});
    const ParamValues values = {{"timing", 20}, {"velocity", 40}};
    NoteRig r("humanize", values), again("humanize", values);
    r.play(song, 101.0);
    again.play(song, 101.0);
    REQUIRE(r.notes.size() == 400);
    double latest = 0.0, softest = 1.0, loudest = 0.0, mean = 0.0;
    for (std::size_t i = 0; i < r.notes.size(); ++i) {
        const double late = static_cast<double>(r.notes[i].start) - 6000.0 * static_cast<double>(i);
        CHECK(late >= 0.0);
        CHECK(late <= 960.0);
        CHECK(std::abs(r.notes[i].end - r.notes[i].start - 4800) <= 1);         // moved, not stretched
        CHECK(r.notes[i].start == again.notes[i].start);
        CHECK(r.notes[i].velocity == again.notes[i].velocity);
        latest = std::max(latest, late);
        mean += late / 400.0;
        softest = std::min(softest, static_cast<double>(r.notes[i].velocity));
        loudest = std::max(loudest, static_cast<double>(r.notes[i].velocity));
    }
    CHECK(latest > 850.0);
    CHECK(mean == Catch::Approx(480.0).margin(60.0));
    CHECK(softest == Catch::Approx(0.3).margin(0.02));
    CHECK(loudest == Catch::Approx(0.7).margin(0.02));

    NoteRig half("humanize", {{"chance", 50}});
    half.play(song, 101.0);
    CHECK(half.notes.size() > 160);
    CHECK(half.notes.size() < 240);
    NoteRig other("humanize", {{"timing", 20}, {"velocity", 40}, {"variation", 2}});
    other.play(song, 101.0);
    CHECK(other.notes[5].start != r.notes[5].start);

    NoteRig off("humanize", {{"timing", 0}, {"velocity", 0}});
    off.play(song, 101.0);
    REQUIRE(off.notes.size() == 400);
    for (std::size_t i = 0; i < 400; ++i) {
        CHECK(off.notes[i].start == 6000 * static_cast<std::int64_t>(i));
        CHECK(off.notes[i].velocity == 0.5f);
    }
}
