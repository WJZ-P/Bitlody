// What holds for all three instruments of the module: complete descriptions, usable presets, clean
// audio whatever the block size, silence after the last note, little work for the CPU.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "chip/Support.h"
#include "devices/chip/ChipInstruments.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <ctime>
#include <functional>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const std::vector<DeviceSpec>& allSpecs() {
    static const std::vector<DeviceSpec> specs = {chipSynthSpec(), fmSynthSpec(), drumMachineSpec()};
    return specs;
}

double paramOf(const DeviceSpec& spec, const DevicePreset& preset, const std::string& id) {
    const auto it = preset.params.find(id);
    return it != preset.params.end() ? it->second : spec.params[static_cast<std::size_t>(spec.paramIndex(id))].def;
}

// What a musician would play to try a preset: a chord, or one note where only one sounds, low for basses.
std::vector<int> typicalNotes(const DeviceSpec& spec, const DevicePreset& preset) {
    if (preset.category == "Bass") return {36};
    if (paramOf(spec, preset, "mode") > 0.5) return {60};
    return {60, 64, 67, 72};
}

// A busy bar with everything that arrives on the audio thread.
void playBusy(Player& p, const DeviceSpec& spec) {
    if (spec.type == "drums") {
        for (int i = 0; i < 16; ++i) {
            for (const auto& pad : drumPads())
                if ((i * 7 + pad.note) % 3 == 0) p.note(pad.note, i * 0.0931, 0.05, 40 + (i * 13 + pad.note) % 80);
        }
    } else {
        p.chord({48, 55, 60, 64}, 0.0101, 0.4);
        p.bend(0.5, 0.2);
        p.control(1, 0.8, 0.25);
        p.control(64, 1.0, 0.3);
        for (int i = 0; i < 20; ++i) p.note(50 + (i * 5) % 31, 0.45 + i * 0.0217, 0.15, 60 + i * 3);       // steals voices
        p.bend(-0.3, 0.8);
        p.control(64, 0.0, 1.1);
        p.chord({45, 57}, 1.2, 0.2);
    }
    p.event(Event::Type::allSoundOff, 0, 0.0f, 1.1507);
}

}  // namespace

TEST_CASE("descriptions are complete") {
    for (const auto& spec : allSpecs()) {
        INFO(spec.type);
        CHECK(spec.kind == DeviceKind::instrument);
        for (const auto& text : {spec.name, spec.nameZh, spec.category, spec.categoryZh, spec.icon, spec.help}) CHECK_FALSE(text.empty());
        REQUIRE(spec.create);

        std::set<std::string> ids;
        for (const auto& p : spec.params) {
            INFO(p.id);
            CHECK(ids.insert(p.id).second);
            for (const auto& text : {p.name, p.nameZh, p.group, p.groupZh, p.help}) CHECK_FALSE(text.empty());
            CHECK(p.min < p.max);
            CHECK(p.clamp(p.def) == p.def);
            CHECK((p.choicesZh.empty() || p.choicesZh.size() == p.choices.size()));    // numbers and formulas need no translation
            CHECK(std::abs(p.fromNormal(p.toNormal(p.def)) - p.def) < 1.0e-6 * std::max(1.0, std::abs(p.def)));
        }

        std::set<std::string> names;
        for (const auto& preset : spec.presets) {
            INFO(preset.name);
            CHECK(names.insert(preset.name).second);
            for (const auto& text : {preset.nameZh, preset.category, preset.categoryZh}) CHECK_FALSE(text.empty());
            for (const auto& [id, value] : preset.params) {
                INFO(id);
                REQUIRE(spec.paramIndex(id) >= 0);
                CHECK(spec.params[static_cast<std::size_t>(spec.paramIndex(id))].clamp(value) == value);
            }
            Player p(spec, &preset);
            CHECK(p.reports.empty());
        }
    }
    CHECK(allSpecs()[0].presets.size() >= 24);
    CHECK(allSpecs()[1].presets.size() >= 20);
    CHECK_FALSE(allSpecs()[0].stateHelp.empty());
    CHECK_FALSE(allSpecs()[2].stateHelp.empty());
    std::vector<std::string> kits;
    for (const auto& preset : allSpecs()[2].presets) kits.push_back(preset.name);
    CHECK(kits == std::vector<std::string>{"8-bit", "808", "909", "Lo-fi", "Acoustic", "Industrial", "Toy"});
}

TEST_CASE("synth presets are balanced, finite and end in silence") {
    for (const auto& spec : {allSpecs()[0], allSpecs()[1]}) {
        for (const auto& preset : spec.presets) {
            INFO(spec.type << ": " << preset.name);
            Player typical(spec, &preset);
            typical.chord(typicalNotes(spec, preset), 0.0, 1.0);
            const auto audio = typical.run(1.0);
            CHECK(allNormal(audio));
            CHECK(toDb(peakOf(audio)) > -17.0);
            CHECK(toDb(peakOf(audio)) < -6.0);

            const double tail = typical.device().tailSeconds();
            CHECK(tail > 0.0);
            typical.run(1.0 + tail + 0.1);
            CHECK(toDb(peakOf(typical.run(1.2 + tail))) < -80.0);

            Player loud(spec, &preset);         // whatever the mode, a chord never gets near +3 dBFS
            loud.chord({60, 64, 67, 72}, 0.0, 1.0);
            const auto chord = loud.run(1.5);
            CHECK(allNormal(chord));
            CHECK(toDb(peakOf(chord)) < 3.0);
        }
    }
}

TEST_CASE("kits are balanced, finite and end in silence") {
    const auto& spec = allSpecs()[2];
    for (const auto& preset : spec.presets) {
        Player groove(spec, &preset);
        for (int i = 0; i < 8; ++i) {
            groove.note(42, i * 0.25, 0.1, i % 2 == 0 ? 100 : 75);
            if (i % 2 == 0) groove.note(i % 4 == 0 ? 36 : 38, i * 0.25, 0.1, 100);
        }
        const auto audio = groove.run(2.0);
        INFO(preset.name << " groove peaks at " << toDb(peakOf(audio)) << " dBFS");
        CHECK(toDb(peakOf(audio)) > -13.0);
        CHECK(toDb(peakOf(audio)) < -4.0);

        for (const auto& pad : drumPads()) {
            INFO(pad.name);
            Player p(spec, &preset);
            p.note(pad.note, 0.0, 0.1, 100);
            const auto hit = p.run(0.5);
            CHECK(allNormal(hit));
            CHECK(toDb(peakOf(hit)) > -30.0);
            CHECK(toDb(peakOf(hit)) < -4.0);
            const double tail = p.device().tailSeconds();
            p.run(tail);
            CHECK(toDb(peakOf(p.run(tail + 0.1))) < -80.0);
        }
    }
}

TEST_CASE("the output does not depend on the block size") {
    for (const auto& spec : allSpecs()) {
        for (const auto& preset : spec.presets) {
            Player a(spec, &preset), b(spec, &preset);
            for (Player* p : {&a, &b}) {
                p->bpm = 133.0;
                playBusy(*p, spec);
            }
            const auto regular = a.run(1.6), irregular = b.run(1.6, irregularBlocks());
            INFO(spec.type << ": " << preset.name << " peaks at " << peakOf(regular) << ", differs by " << largestDifference(regular, irregular));
            CHECK(largestDifference(regular, irregular) < 1.0e-6);
        }
    }
}

TEST_CASE("every parameter may be moved to its limits while notes sound") {
    for (const auto& spec : allSpecs()) {
        for (const auto& param : spec.params) {
            INFO(spec.type << ": " << param.id);
            Player p(spec, &spec.presets.front());
            double worst = 0.0;
            for (int round = 0; round < 6; ++round) {
                const double from = round * 0.05;
                p.set(param.id, round % 3 == 0 ? param.min : round % 3 == 1 ? param.max : param.def);
                if (spec.type == "drums") for (const auto& pad : drumPads()) p.note(pad.note, from, 0.02);
                else p.chord({40, 60, 77}, from, 0.04);
                const auto audio = p.run(from + 0.05);
                REQUIRE(allNormal(audio));
                worst = std::max(worst, peakOf(audio));
            }
            CHECK(worst < 20.0);         // sixteen pads at once at +12 dB
        }
    }
}

TEST_CASE("the instruments work at every usual sample rate") {
    for (const double rate : {22050.0, 44100.0, 88200.0, 96000.0, 192000.0}) {
        for (const auto& spec : allSpecs()) {
            INFO(spec.type << " at " << rate);
            Player reference(spec, &spec.presets.front()), other(spec, &spec.presets.front(), rate);
            for (Player* p : {&reference, &other}) {
                if (spec.type == "drums") p->note(36, 0.0, 0.2);
                else p->note(60, 0.0, 0.5);
            }
            const auto a = mono(reference.run(0.5)), b = mono(other.run(0.5));
            CHECK(std::abs(toDb(rmsOf(a)) - toDb(rmsOf(b))) < 1.0);
        }
    }
}

TEST_CASE("reset stops everything and starts from the same place") {
    for (const auto& spec : allSpecs()) {
        INFO(spec.type);
        Player p(spec, &spec.presets.front());
        const auto play = [&](double at) { p.note(spec.type == "drums" ? 36 : 60, at, 0.2); };
        play(0.0);
        const auto first = p.run(0.1);
        p.control(1, 1.0, 0.1);
        p.bend(1.0, 0.1);
        p.run(0.15);
        p.device().reset();
        CHECK(peakOf(p.run(0.5)) == 0.0);
        p.device().reset();
        play(0.5);
        CHECK(largestDifference(first, p.run(0.6)) < 1.0e-6);       // also: the controllers are back at rest
    }
}

TEST_CASE("the reported latency is the real one") {
    for (const double rate : {48000.0, 96000.0}) {
        INFO("at " << rate);
        // A pulse begins with an edge, and without band limiting nothing comes before it.
        Player chip(allSpecs()[0], {{"authentic", 1}, {"sustain", 100}}, rate);
        chip.note(69, 0.01, 1.0);
        const auto edge = chip.run(0.05).left;
        CHECK(std::find_if(edge.begin(), edge.end(), [](float v) { return v != 0.0f; }) - edge.begin() == std::lround(0.01 * rate) + chip.device().latency());

        // A sine that starts at phase 0 together with the note.
        Player fm(allSpecs()[1], {{"algorithm", 7}, {"op1_level", 100}, {"op1_sustain", 100}, {"op2_level", 0}}, rate);
        fm.note(84, 0.0, 1.0);
        const auto x = fm.run(0.5).left;
        const double w = 2.0 * std::numbers::pi * hzOf(84) / rate;
        double in = 0.0, across = 0.0;
        for (std::size_t i = x.size() / 5; i < x.size(); ++i) {
            in += x[i] * std::sin(w * static_cast<double>(i));
            across += x[i] * std::cos(w * static_cast<double>(i));
        }
        const double delay = std::atan2(-across, in) / w;
        INFO("the sine is " << delay << " frames late");
        CHECK(std::abs(delay - fm.device().latency()) < 0.3);
    }
}

TEST_CASE("the state may be replaced by another thread while sound runs") {
    struct Other {                                      // calls work(0), work(1) ... until it goes out of scope
        std::atomic<bool> stop{false};
        std::thread thread;
        explicit Other(std::function<void(int)> work) : thread([this, work = std::move(work)] { for (int i = 0; !stop; ++i) work(i); }) {}
        ~Other() { stop = true; thread.join(); }
    };
    DeviceHost host;
    host.loadMedia = [](MediaId) { return std::make_shared<const AudioData>(AudioData::silence(1, 900, kRate)); };      // another file every time
    for (const auto& spec : {allSpecs()[0], allSpecs()[2]}) {
        INFO(spec.type);
        Player p(spec, &spec.presets.front());
        if (spec.type == "chip") { p.set("wave1", 5); p.set("arp", 1); p.set("duty_seq", 1); }
        const Other other([&](int i) {
            if (spec.type == "chip") p.device().setState({{"wave", i % 2 == 0 ? "organ" : "square"}, {"arp", std::vector<int>(static_cast<std::size_t>(1 + i % 9), 5)}}, host);
            else p.device().setState({{"pads", {{"perc1", {{"sample", "f4"}, {"tune", i % 12}}}}}}, host);
        });
        for (int i = 0; i < 300; ++i) {
            p.note(60, i * 0.004, 0.003);
            REQUIRE(allNormal(p.run((i + 1) * 0.004, [] { return 7; })));
        }
    }
}

TEST_CASE("CPU load", "[cpu]") {
    std::string report = "at 48 kHz in blocks of 128:";
    const auto measure = [&](const std::string& what, const DeviceSpec& spec, const DevicePreset* preset, const std::function<void(Player&)>& play) {
        constexpr double kSeconds = 2.0;
        double share = 1.0e9;
        for (int i = 0; i < 10; ++i) {                  // the least of several runs: other programs only ever add time
            Player p(spec, preset);
            play(p);
            p.run(0.1);
            const std::clock_t start = std::clock();
            p.run(0.1 + kSeconds, [] { return 128; });
            share = std::min(share, static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC / kSeconds);
        }
        report += "\n  " + what + ": 16 voices use " + std::to_string(share * 100.0).substr(0, 5) + "% of a core, one core plays " + std::to_string(static_cast<int>(16.0 / share)) + " voices";
#ifdef NDEBUG
        CHECK(share < 0.08);                            // for slow build machines; a normal computer needs a fraction of that
#endif
    };
    const auto sixteenNotes = [](Player& p) { for (int i = 0; i < 16; ++i) p.note(36 + 3 * i, 0.0, 10.0); };
    measure("chip, one oscillator", allSpecs()[0], nullptr, [&](Player& p) {
        p.set("sustain", 100);
        sixteenNotes(p);
    });
    measure("chip, two oscillators and two-fold unison", allSpecs()[0], nullptr, [&](Player& p) {
        p.set("sustain", 100);
        p.set("mix", 50);
        p.set("unison", 2);
        sixteenNotes(p);
    });
    measure("fm, four operators with feedback", allSpecs()[1], nullptr, [&](Player& p) {
        for (const char* op : {"op1_", "op2_", "op3_", "op4_"}) { p.set(op + std::string("level"), 60); p.set(op + std::string("sustain"), 100); }
        p.set("feedback", 50);
        sixteenNotes(p);
    });
    measure("drums, sixteen pads four times a second", allSpecs()[2], &allSpecs()[2].presets[4], [](Player& p) {
        for (int i = 0; i < 9; ++i)
            for (const auto& pad : drumPads()) p.note(pad.note, i * 0.25, 0.1);
    });
    WARN(report);
}
