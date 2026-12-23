#include <catch_amalgamated.hpp>

#include "core/Edit.h"
#include "music/Drums.h"
#include "music/Rhythm.h"

#include <set>
#include <string>

using namespace bitlody;
using namespace bitlody::music;

namespace {

Meter meter(int num, int den) { return Meter{0, num, den}; }

std::string pattern(int hits, int steps, int rotation = 0) {
    std::string out;
    for (const bool hit : euclid(hits, steps, rotation)) out += hit ? 'x' : '-';
    return out;
}

}  // namespace

TEST_CASE("bars and pulses of common meters") {
    CHECK(barTicks(meter(4, 4)) == 3840);
    CHECK(barTicks(meter(3, 4)) == 2880);
    CHECK(barTicks(meter(6, 8)) == 2880);
    CHECK(barTicks(meter(7, 8)) == 3360);
    CHECK(barTicks(meter(2, 2)) == 3840);

    CHECK(barPulses(meter(4, 4)) == std::vector<Tick>{0, 960, 1920, 2880});
    CHECK(barPulses(meter(6, 8)) == std::vector<Tick>{0, 1440});
    CHECK(barPulses(meter(12, 8)) == std::vector<Tick>{0, 1440, 2880, 4320});
    CHECK(barPulses(meter(7, 8)) == std::vector<Tick>{0, 960, 1920});           // two, two, three
    CHECK(barPulses(meter(5, 8)) == std::vector<Tick>{0, 960});
    CHECK(barPulses(meter(3, 8)) == std::vector<Tick>{0});
    CHECK(barPulses(meter(1, 8)) == std::vector<Tick>{0});
    CHECK(barPulses(meter(2, 2)) == std::vector<Tick>{0, 960, 1920, 2880});
}

TEST_CASE("the bar line weighs most and sixteenths least") {
    const auto four = meter(4, 4), six = meter(6, 8);
    CHECK(metricWeight(0, four) == 1.0);
    CHECK(metricWeight(1920, four) > metricWeight(960, four));
    CHECK(metricWeight(960, four) > metricWeight(480, four));
    CHECK(metricWeight(480, four) > metricWeight(240, four));
    CHECK(metricWeight(240, four) > metricWeight(100, four));
    CHECK(metricWeight(1440, six) > metricWeight(960, six));                    // the second pulse of 6/8, not the second quarter
    CHECK(metricWeight(480, six) == metricWeight(960, six));
}

TEST_CASE("a bar is shared among its parts") {
    using Ticks = std::vector<Tick>;
    CHECK(shareBar(3840, {0}) == Ticks{0});
    CHECK(shareBar(3840, {0, 0}) == Ticks{0, 1920});
    CHECK(shareBar(3840, {0, 0, 0}) == Ticks{0, 1920, 2880});               // 2 + 1 + 1 beats
    CHECK(shareBar(2880, {0, 0, 0}) == Ticks{0, 960, 1920});
    CHECK(shareBar(3840, {2880, 0}) == Ticks{0, 2880});
    CHECK(shareBar(3840, {0, 2880, 0}) == Ticks{0, 480, 3360});
    CHECK(shareBar(3840, {960, 2880}) == Ticks{0, 960});
    CHECK(shareBar(3840, {960, 960}).empty());                              // too short
    CHECK(shareBar(3840, {3840, 0}).empty());                               // nothing left
    CHECK(shareBar(3840, {4000}).empty());
    CHECK(shareBar(3840, Ticks(17, 0)).empty());                            // more than sixteenths
    CHECK(shareBar(3840, Ticks(16, 0)).size() == 16);
    CHECK(shareBar(3840, {}).empty());
}

TEST_CASE("Euclidean rhythms match the known patterns") {
    CHECK(pattern(3, 8) == "x--x--x-");                    // tresillo
    CHECK(pattern(5, 8) == "x-xx-xx-");                    // cinquillo
    CHECK(pattern(4, 16) == "x---x---x---x---");
    CHECK(pattern(5, 16) == "x--x--x--x--x---");           // bossa nova
    CHECK(pattern(7, 12) == "x-xx-x-xx-x-");
    CHECK(pattern(2, 5) == "x-x--");
    CHECK(pattern(3, 8, 3) == "x--x-x--");                 // starts at the second hit
    CHECK(pattern(3, 8, -3) == "-x-x--x-");
    CHECK(pattern(3, 8, 8) == pattern(3, 8));
}

TEST_CASE("Euclidean rhythms at the limits") {
    CHECK(pattern(0, 4) == "----");
    CHECK(pattern(4, 4) == "xxxx");
    CHECK(pattern(9, 4) == "xxxx");
    CHECK(pattern(-1, 3) == "---");
    CHECK(pattern(1, 1) == "x");
    CHECK(pattern(3, 0).empty());
    for (int steps = 1; steps <= 32; ++steps)
        for (int hits = 0; hits <= steps; ++hits) {
            const auto p = euclid(hits, steps);
            REQUIRE(static_cast<int>(p.size()) == steps);
            REQUIRE(std::count(p.begin(), p.end(), true) == hits);
            if (hits > 0) REQUIRE(p.front());
            // As even as possible: gaps differ by one step at most.
            std::set<int> gaps;
            int last = -1, first = -1;
            for (int i = 0; i < steps; ++i) {
                if (!p[static_cast<std::size_t>(i)]) continue;
                if (last >= 0) gaps.insert(i - last);
                if (first < 0) first = i;
                last = i;
            }
            if (hits > 0) gaps.insert(first + steps - last);
            if (hits > 0) REQUIRE(*gaps.rbegin() - *gaps.begin() <= 1);
        }
}

TEST_CASE("beats are read exactly as they are written") {
    for (Tick t = 0; t < 4000; ++t) {
        const auto text = edit::beatsText(t);
        std::string_view rest = text;
        REQUIRE(takeBeats(rest) == t);
        REQUIRE(rest.empty());
    }
    std::string_view text = "1.5v90";
    CHECK(takeBeats(text) == 1440);
    CHECK(text == "v90");
    text = ".25";
    CHECK(takeBeats(text) == 240);
    text = "0.33333333333333333333333";
    CHECK(takeBeats(text) == 320);
    CHECK(text.empty());
    text = "3.";                                            // the dot is not part of the number
    CHECK(takeBeats(text) == 2880);
    CHECK(text == ".");
    for (const char* bad : {"", "x", "-1", ".", "+2", "99999999999999999999"}) {
        text = bad;
        CHECK_FALSE(takeBeats(text).has_value());
        CHECK(text == bad);
    }
}

TEST_CASE("drum sounds have one name each and are found by all of them") {
    std::set<std::string> ids;
    std::set<int> pitches;
    for (const auto& s : drumSounds()) {
        INFO(s.id);
        CHECK(ids.insert(s.id).second);
        CHECK(pitches.insert(s.pitch).second);
        CHECK(s.pitch >= 35);
        CHECK(s.pitch <= 81);
        CHECK(findDrum(s.pitch) == &s);
        CHECK(findDrum(std::string_view(s.id)) == &s);
        CHECK(findDrum(std::string_view(s.name)) == &s);
        CHECK(findDrum(std::string_view(s.nameZh)) == &s);
        std::string aliases = s.aliases;
        for (std::size_t from = 0; from < aliases.size();) {
            const auto to = std::min(aliases.find(' ', from), aliases.size());
            INFO(aliases.substr(from, to - from));
            CHECK(findDrum(std::string_view(aliases).substr(from, to - from)) == &s);
            from = to + 1;
        }
    }
    CHECK(pitches.size() == 47);                            // the whole General MIDI map
    CHECK(findDrum("Open Hi-Hat")->pitch == 46);
    CHECK(findDrum("BD")->pitch == 36);
    CHECK(findDrum("open_hat")->pitch == 46);
    CHECK(findDrum("spoon") == nullptr);
    CHECK(findDrum("") == nullptr);
    CHECK(findDrum(34) == nullptr);
    CHECK(findDrum(82) == nullptr);
}
