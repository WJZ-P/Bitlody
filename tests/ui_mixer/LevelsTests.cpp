// The numbers of the mixer: scale, texts, and what people type.
#include "api/ParamAccess.h"
#include "core/Types.h"
#include "devices/Param.h"
#include "ui/mixer/Levels.h"

#include <catch_amalgamated.hpp>

#include <cmath>

using namespace bitlody;
using namespace bitlody::ui::mixer;
using Catch::Approx;

TEST_CASE("faders and meters share one scale") {
    const ParamSpec volume = *mixerParam("volume");
    CHECK(volume.max == kTopDb);
    for (double db = -96.0; db <= 12.0; db += 0.5) {
        INFO(db);
        CHECK(placeOfDb(db) == Approx(volume.toNormal(db)).margin(1.0e-5));
    }
    CHECK(placeOfDb(kSilenceDb) == 0.0f);
    CHECK(placeOfDb(-200.0) == 0.0f);
    CHECK(placeOfDb(40.0) == 1.0f);
    CHECK(decibels(0.0f) == kSilenceDb);
    CHECK(decibels(1.0f) == Approx(0.0).margin(1.0e-5));
}

TEST_CASE("levels as text") {
    CHECK(levelText(0.0, false) == "0.0");
    CHECK(levelText(-0.04, false) == "0.0");                // no "-0.0"
    CHECK(levelText(-3.21, true) == "-3.2 dB");
    CHECK(levelText(2.0, true) == "+2.0 dB");
    CHECK(levelText(-96.0, true) == "-inf dB");
    CHECK(levelText(-120.0, false) == "-inf");
    CHECK(panText(0.0) == "C");
    CHECK(panText(-0.004) == "C");
    CHECK(panText(-0.23) == "L23");
    CHECK(panText(1.0) == "R100");
}

TEST_CASE("typed levels") {
    CHECK(parseLevel("-6", 0.0) == -6.0);
    CHECK(parseLevel(" -6.5 dB", 0.0) == -6.5);
    CHECK(parseLevel("+3", 0.0) == 3.0);
    CHECK(parseLevel("−3,5", 0.0) == -3.5);                 // a real minus sign, a comma
    CHECK(parseLevel("－６", 0.0) == std::nullopt);         // full-width digits are no numbers
    CHECK(parseLevel("-inf", 0.0) == kSilenceDb);
    CHECK(parseLevel("-∞ dB", 0.0) == kSilenceDb);
    CHECK(parseLevel("+=2", -6.0) == -4.0);
    CHECK(parseLevel("-=1.5 dB", -6.0) == -7.5);
    CHECK(parseLevel("+=20", 0.0) == kTopDb);               // the end of the fader
    CHECK(parseLevel("-200", 0.0) == kSilenceDb);
    CHECK(parseLevel("+=3", kSilenceDb) == 3.0);
    CHECK(parseLevel("", 0.0) == std::nullopt);
    CHECK(parseLevel("loud", 0.0) == std::nullopt);
    CHECK(parseLevel("6 Hz", 0.0) == std::nullopt);
    CHECK(parseLevel("nan", 0.0) == std::nullopt);
    for (double db = -60.0; db <= 12.0; db += 0.1) {        // what is shown can be typed
        const double shown = std::round(db * 10.0) / 10.0;
        INFO(db);
        CHECK(parseLevel(levelText(db, true), 0.0).value_or(99.0) == Approx(shown).margin(1.0e-9));
    }
}

TEST_CASE("typed pan positions") {
    CHECK(parsePan("C", 0.5) == 0.0);
    CHECK(parsePan("0", 0.5) == 0.0);
    CHECK(parsePan("L23", 0.0) == -0.23);
    CHECK(parsePan("23l", 0.0) == -0.23);
    CHECK(parsePan("右 50", 0.0) == 0.5);
    CHECK(parsePan("-30", 0.0) == -0.3);
    CHECK(parsePan("30%", 0.0) == 0.3);
    CHECK(parsePan("L", 0.0) == -1.0);
    CHECK(parsePan("R900", 0.0) == 1.0);
    CHECK(parsePan("+=10", 0.25).value_or(9.0) == Approx(0.35));
    CHECK(parsePan("west", 0.0) == std::nullopt);
    for (int percent = -100; percent <= 100; ++percent) CHECK(parsePan(panText(percent / 100.0), 0.0).value_or(9.0) == Approx(percent / 100.0).margin(1.0e-9));
}

TEST_CASE("a mark holds what passes it, but never by more than it says") {
    constexpr float mark = 80.0f, rest = 1.5f;
    float last = -1000.0f;
    for (float x = 0.0f; x <= 160.0f; x += 0.05f) {
        const float y = restingAt(x, mark, rest);
        CHECK(std::abs(y - x) <= rest + 1.0e-3f);
        CHECK(y >= last);                                   // never backwards
        last = y;
        if (std::abs(x - mark) <= rest) CHECK(y == mark);
        if (std::abs(x - mark) >= 4.0f * rest) CHECK(y == x);
    }
    // No value beside the mark is out of reach.
    CHECK(restingAt(mark + rest + 0.1f, mark, rest) > mark);
    CHECK(restingAt(mark + rest + 0.1f, mark, rest) < mark + 0.2f);
}
