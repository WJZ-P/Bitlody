// The numbers of the top bar as text and back.
#include "ui/topbar/Text.h"

#include <catch_amalgamated.hpp>

#include <limits>
#include <string>

using namespace bitlody;
using namespace bitlody::ui::topbar;
using Catch::Approx;

namespace {

std::string clock(double seconds, int decimals = 1) { return std::string(clockText(seconds, decimals).view()); }
std::string level(double db) { return std::string(levelText(db).view()); }
std::string decimal(double value, int decimals) { return std::string(ShortText().decimal(value, decimals).view()); }

TempoMap map(double bpm = 120.0, Meter meter = {}) { return TempoMap({TempoPoint{0, bpm}}, {meter}); }

}  // namespace

TEST_CASE("numbers are written without the help of the locale") {
    CHECK(decimal(3.14159, 2) == "3.14");
    CHECK(decimal(128.0, 2) == "128.00");
    CHECK(decimal(-2.76, 1) == "-2.8");
    CHECK(decimal(-0.04, 1) == "0.0");                      // no "-0.0"
    CHECK(decimal(9.999, 2) == "10.00");
    CHECK(decimal(std::numeric_limits<double>::infinity(), 1) == "?");
    CHECK(std::string(ShortText().number(7, 2).view()) == "07");
    CHECK(std::string(ShortText().number(-3).view()) == "-3");
    CHECK(std::string(ShortText(std::string(60, 'x')).view()).size() == 48);

    CHECK(clock(0.0) == "0:00.0");
    CHECK(clock(75.25) == "1:15.2");                        // like a clock: cut off, not rounded
    CHECK(clock(15.69999999) == "0:15.7");                  // but not because of the last bit
    CHECK(clock(3599.99) == "59:59.9");
    CHECK(clock(-3.0) == "0:00.0");
    CHECK(clock(83.456, 3) == "1:23.456");
    CHECK(level(-2.84) == "-2.8");
    CHECK(level(-140.0) == "-inf");
    CHECK(level(0.0) == "0.0");
}

TEST_CASE("typed tempos") {
    CHECK(readTempo("128", 120) == 128.0);
    CHECK(readTempo(" 128,5 ", 120) == 128.5);
    CHECK(readTempo("90 BPM", 120) == 90.0);
    CHECK(readTempo("x2", 70) == 140.0);
    CHECK(readTempo("*1.5", 100) == 150.0);
    CHECK(readTempo("/2", 170) == 85.0);
    CHECK(readTempo("+=3", 120) == 123.0);
    CHECK(readTempo("-=2.5", 120) == 117.5);
    CHECK(readTempo("5000", 120) == 999.0);
    CHECK(readTempo("3", 120) == 10.0);
    CHECK_FALSE(readTempo("", 120));
    CHECK_FALSE(readTempo("fast", 120));
    CHECK_FALSE(readTempo("1.2.3", 120));
    CHECK_FALSE(readTempo("/0", 120));
    CHECK_FALSE(readTempo("0", 120));
}

TEST_CASE("typed positions") {
    const TempoMap four = map();
    const Tick bar = kTicksPerBeat * 4;
    CHECK(readBars(four, "1", 0) == 0);
    CHECK(readBars(four, "17", 0) == 16 * bar);
    CHECK(readBars(four, "17.3", 0) == 16 * bar + 2 * kTicksPerBeat);
    CHECK(readBars(four, "17 3 2", 0) == 16 * bar + 2 * kTicksPerBeat + kTicks16th);
    CHECK(readBars(four, "2,4", 0) == bar + 3 * kTicksPerBeat);
    CHECK(readBars(four, "+=4", 2 * bar) == 6 * bar);
    CHECK(readBars(four, "-=4", 2 * bar) == 0);             // never in front of the song
    CHECK(readBars(four, "1:23.5", 0) == 167 * kTicksPerBeat);   // a colon makes it a time: 83.5 s at 120 BPM
    CHECK_FALSE(readBars(four, "verse", 0));
    CHECK_FALSE(readBars(four, "", 0));

    CHECK(readClock(four, "83.5", 0) == 167 * kTicksPerBeat);
    CHECK(readClock(four, "1:00:00", 0) == 7200 * kTicksPerBeat);
    CHECK(readClock(four, "+=1", 2 * kTicksPerBeat) == 4 * kTicksPerBeat);
    CHECK_FALSE(readClock(four, "1:2:3:4", 0));
}

TEST_CASE("typed meters and keys") {
    const Meter now{0, 4, 8};
    const auto meter = [&](const char* text) { return readMeter(text, now); };
    REQUIRE(meter("7/8"));
    CHECK((meter("7/8")->num == 7 && meter("7/8")->den == 8));
    CHECK((meter("3 4")->num == 3 && meter("3 4")->den == 4));
    CHECK((meter("5")->num == 5 && meter("5")->den == 8));          // the lower number stays
    CHECK_FALSE(meter("4/3"));
    CHECK_FALSE(meter("0/4"));
    CHECK_FALSE(meter("4/"));
    CHECK_FALSE(meter("waltz"));

    const auto key = [](const char* text) { const auto k = readKey(text); return k ? std::to_string(k->root) + " " + k->scale : std::string("?"); };
    CHECK(key("Am") == "9 minor");
    CHECK(key("C") == "0 major");
    CHECK(key("Bb") == "10 major");
    CHECK(key("f# dorian") == "6 dorian");
    CHECK(key("A 小调") == "9 minor");
    CHECK(key("H") == "?");
    CHECK(key("A strange") == "?");
}

TEST_CASE("keys are spelled the way musicians write them") {
    CHECK(rootName({5, "major"}) == "F");
    CHECK(rootName({10, "major"}) == "Bb");
    CHECK(rootName({6, "major"}) == "F#");
    CHECK(rootName({3, "minor"}) == "D#");                          // six sharps: F# major has the same notes
    CHECK(rootName({10, "minor"}) == "Bb");
    CHECK(rootName({0, "minor"}) == "C");
    CHECK(usesFlats({0, "minor"}));                                 // its third is Eb
    CHECK_FALSE(usesFlats({9, "minor"}));
    CHECK(keyName({9, "minor"}) == "Am");
    CHECK(keyName({2, "dorian"}) == "D");
}
