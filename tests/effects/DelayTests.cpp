#include "Harness.h"
#include "devices/effects/Sync.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

double note(const char* name) { return fx::kFreeLengthChoice.at(name); }

// Echoes alone, without any colour.
ParamValues plain(const ParamValues& more) {
    ParamValues values = {{"sync_left", 0}, {"sync_right", 0}, {"feedback", 0}, {"low_cut", 20}, {"high_cut", 20000}, {"mix", 100}};
    for (const auto& [id, v] : more) values[id] = v;
    return values;
}

struct Echo { std::size_t frame; double level; };
std::vector<Echo> echoesOf(const std::vector<float>& x, double threshold = 1.0e-3) {
    std::vector<Echo> list;
    for (std::size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > threshold) list.push_back({i, static_cast<double>(x[i])});
    return list;
}

}  // namespace

TEST_CASE("delay: milliseconds are exact to the sample") {
    for (const auto& [left, right] : std::vector<std::pair<double, double>>{{125, 250}, {2, 5000}, {333.3, 47.11}}) {
        Rig rig("delay", plain({{"left", left}, {"right", right}}));
        const auto out = rig.run(impulse(260000, 100, 0.5f));
        INFO(left << " and " << right << " ms");
        const auto l = echoesOf(out.l), r = echoesOf(out.r);
        REQUIRE(l.size() == 1);
        REQUIRE(r.size() == 1);
        CHECK(l[0].frame == 100 + static_cast<std::size_t>(std::lround(left * 48.0)));
        CHECK(r[0].frame == 100 + static_cast<std::size_t>(std::lround(right * 48.0)));
        CHECK(l[0].level == 0.5);
        CHECK(rig.device->visuals.values[0].load() == Catch::Approx(left).margin(0.02));
        CHECK(rig.device->latency() == 0);
    }
}

TEST_CASE("delay: note lengths follow the tempo") {
    const std::vector<std::pair<const char*, double>> lengths = {{"1/4", 1.0}, {"1/8D", 0.75}, {"1/8T", 1.0 / 3.0}, {"1/16", 0.25}, {"1/4T", 2.0 / 3.0}, {"1/2D", 3.0}, {"1/64", 0.0625}};
    for (const double bpm : {90.0, 120.0, 174.0})
        for (const auto& [name, beats] : lengths) {
            Rig rig("delay", plain({{"sync_left", note(name)}, {"link", 1}}));
            rig.info.bpm = bpm;
            const auto out = rig.run(impulse(110000));
            const auto l = echoesOf(out.l), r = echoesOf(out.r);
            INFO(name << " at " << bpm << " bpm");
            REQUIRE(l.size() == 1);
            REQUIRE(r.size() == 1);
            CHECK(l[0].frame == static_cast<std::size_t>(std::lround(beats * 60.0 / bpm * 48000.0)));
            CHECK(r[0].frame == l[0].frame);
        }
    // Too long for the memory: halved, so that it still fits the rhythm. Eight bars at 60 bpm are 32 seconds.
    Rig rig("delay", plain({{"sync_left", note("8/1")}}));
    rig.info.bpm = 60.0;
    rig.run(Stereo(64));
    CHECK(rig.device->visuals.values[0].load() == Catch::Approx(8000.0));
}

TEST_CASE("delay: feedback, ping-pong and width") {
    {
        Rig rig("delay", plain({{"left", 100}, {"right", 100}, {"feedback", 50}}));
        const auto l = echoesOf(rig.run(impulse(40000)).l);
        REQUIRE(l.size() == 8);
        for (std::size_t i = 0; i < l.size(); ++i) {
            CHECK(l[i].frame == 4800 * (i + 1));
            CHECK(l[i].level == Catch::Approx(std::pow(0.5, static_cast<double>(i))));
        }
    }
    {
        Rig rig("delay", plain({{"mode", 1}, {"left", 100}, {"right", 150}, {"feedback", 80}}));
        const auto out = rig.run(impulse(48000));
        const auto l = echoesOf(out.l), r = echoesOf(out.r);
        REQUIRE(l.size() >= 3);
        REQUIRE(r.size() >= 3);
        for (std::size_t i = 0; i < 3; ++i) {           // left, right, left, right ... each side after its own time
            CHECK(l[i].frame == 4800 + i * 12000);
            CHECK(r[i].frame == 12000 + i * 12000);
            CHECK(l[i].level == Catch::Approx(std::pow(0.8, 2.0 * static_cast<double>(i))));
            CHECK(r[i].level == Catch::Approx(std::pow(0.8, 2.0 * static_cast<double>(i) + 1.0)));
        }
    }
    {
        Rig rig("delay", plain({{"left", 100}, {"right", 150}, {"width", 0}}));
        const auto out = rig.run(impulse(10000));
        CHECK(difference(out.l, out.r) == 0.0);
        CHECK(out.l[4800] == Catch::Approx(0.5));
    }
}

TEST_CASE("delay: the mix keeps the original up to the middle") {
    const auto levels = [](double mix) {
        Rig rig("delay", plain({{"left", 100}, {"right", 100}, {"mix", mix}}));
        const auto out = rig.run(impulse(6000));
        return std::pair{static_cast<double>(out.l[0]), static_cast<double>(out.l[4800])};
    };
    CHECK(levels(0) == std::pair{1.0, 0.0});
    CHECK(levels(25) == std::pair{1.0, 0.5});
    CHECK(levels(50) == std::pair{1.0, 1.0});
    CHECK(levels(75).first == Catch::Approx(0.5));
    CHECK(levels(75).second == 1.0);
    CHECK(levels(100) == std::pair{0.0, 1.0});
}

TEST_CASE("delay: saturation colours the echoes but does not move them") {
    Rig clean("delay", plain({{"left", 100}, {"right", 100}})), warm("delay", plain({{"left", 100}, {"right", 100}, {"saturation", 100}}));
    const auto in = stereoSine(300, 0.8, 24000);
    const auto a = clean.run(in), b = warm.run(in);
    const auto ta = tone(a.l, 300, 48000, 7200), tb = tone(b.l, 300, 48000, 7200);
    CHECK(std::abs(std::arg(ta / tb)) < 0.001);                 // in phase
    CHECK(std::abs(tb) < 0.7 * std::abs(ta));
    CHECK(std::abs(tone(b.l, 900, 48000, 7200)) > 0.01);
    CHECK(std::abs(tone(a.l, 900, 48000, 7200)) < 1.0e-5);
}

TEST_CASE("delay: filters darken every echo further") {
    Rig rig("delay", plain({{"left", 50}, {"right", 50}, {"feedback", 90}, {"high_cut", 2000}, {"low_cut", 200}}));
    Stereo in(24000);
    const auto burst = noise(0.5, 1200);
    std::copy(burst.begin(), burst.end(), in.l.begin());
    const auto out = rig.run(in);
    const auto part = [&](double hz, std::size_t echo) { return std::abs(tone(out.l, hz, 48000, 2400 * echo, 2400 * echo + 1200)); };
    double before = 0.0;
    for (std::size_t echo = 1; echo < 6; ++echo) {
        const double balance = toDecibel(part(800, echo) / part(6000, echo));
        CHECK(balance > before + 5.0);
        before = balance;
    }
}

TEST_CASE("delay: a new time glides like tape or fades over, and is exact again") {
    for (const double change : {0.0, 1.0}) {
        for (const auto& [from, to] : std::vector<std::pair<double, double>>{{200, 300}, {300, 200}, {100, 2000}}) {
            Rig rig("delay", plain({{"left", from}, {"right", from}, {"change", change}}));
            const auto x = stereoSine(500, 0.5, 48000);
            rig.run(x);
            rig.set("left", to);
            rig.set("right", to);
            const auto during = rig.run(stereoSine(500, 0.5, 288000));
            INFO((change < 0.5 ? "tape " : "fade ") << from << " -> " << to << " ms");
            CHECK(peak(during.l) < 0.75);
            for (std::size_t i = 1; i < during.size(); ++i) REQUIRE(std::abs(during.l[i] - during.l[i - 1]) < 0.12f);      // never more than two octaves up: no jumps
            CHECK(rig.device->visuals.values[0].load() == Catch::Approx(to).margin(0.02));
            rig.run(Stereo(240000));
            const auto after = echoesOf(rig.run(impulse(120000)).l);
            REQUIRE(after.size() == 1);
            CHECK(after[0].frame == static_cast<std::size_t>(to * 48));
            CHECK(after[0].level == 1.0);
        }
    }
    // Tape bends the pitch while the time changes, a fade does not.
    const auto lowest = [](double change) {
        Rig rig("delay", plain({{"left", 200}, {"right", 200}, {"change", change}}));
        rig.run(stereoSine(1000, 0.5, 48000));
        rig.set("left", 400);
        const auto out = rig.run(stereoSine(1000, 0.5, 24000));
        return std::abs(tone(out.l, 1000, 48000, 4800, 14400));
    };
    CHECK(lowest(0) < 0.15);
    CHECK(lowest(1) > 0.45);
}

TEST_CASE("delay: freeze repeats the loop exactly and lets nothing in") {
    Rig rig("delay", plain({{"left", 100}, {"right", 130}, {"feedback", 60}, {"low_cut", 150}, {"high_cut", 5000}, {"saturation", 50}, {"mod_depth", 50}}));
    rig.run(stereoNoise(0.3, 48000));
    rig.set("freeze", 1);
    rig.run(Stereo(48000));                     // the controls need a moment
    const auto loop = rig.run(stereoNoise(0.9, 48000 * 20, 5));
    double worst = 0.0;
    for (std::size_t i = 4800; i < loop.size(); ++i) worst = std::max(worst, static_cast<double>(std::abs(loop.l[i] - loop.l[i - 4800])));
    CHECK(worst < 1.0e-7);                      // only the output is rounded, the loop is not
    CHECK(rms(loop.l) > 0.005);
    CHECK(rig.device->tailSeconds() > 1.0e4);
    rig.set("freeze", 0);
    rig.run(Stereo(480000));
    CHECK(peak(rig.run(Stereo(4800)).l) < 1.0e-6);
}

TEST_CASE("delay: ducking makes room for the input") {
    const auto echoLevel = [](double duck) {
        Rig rig("delay", plain({{"left", 100}, {"right", 100}, {"feedback", 90}, {"duck", duck}, {"duck_release", 100}}));
        Stereo in = stereoSine(400, 0.5, 48000);
        std::fill(in.l.begin() + 24000, in.l.end(), 0.0f);
        std::fill(in.r.begin() + 24000, in.r.end(), 0.0f);
        const auto out = rig.run(in);
        return std::pair{rms(out.l, 19200, 24000), rms(out.l, 43200, 48000)};      // while something plays, and long after it
    };
    const auto free = echoLevel(0), ducked = echoLevel(80);
    CHECK(toDecibel(ducked.first / free.first) < -15.0);
    CHECK(toDecibel(ducked.second / free.second) > -2.0);
}

TEST_CASE("delay: a minute of too much feedback") {
    for (const double saturation : {0.0, 100.0}) {
        Rig rig("delay", {{"feedback", 110}, {"saturation", saturation}, {"mod_depth", 100}, {"mod_rate", 10}, {"low_cut", 20}, {"high_cut", 20000}, {"mix", 100}, {"mode", 1}});
        rig.run(stereoNoise(1.0, 48000));
        double loudest = 0.0, last = 0.0;
        for (int second = 0; second < 60; ++second) {
            const auto out = rig.run(Stereo(48000));
            REQUIRE(allFinite(out.l));
            last = rms(out.l);
            loudest = std::max({loudest, peak(out.l), peak(out.r)});
        }
        INFO("saturation " << saturation);
        CHECK(loudest < 4.0);
        CHECK(last > 0.05);         // it does not die either
    }
}

TEST_CASE("delay: short echoes can drift without breaking up") {
    Rig rig("delay", plain({{"left", 2}, {"right", 20}, {"mod_depth", 100}, {"mod_rate", 0.3}}));
    const auto out = rig.run(stereoSine(440, 0.5, 96000 * 4));
    for (std::size_t i = 2000; i < out.size(); ++i) {
        REQUIRE(std::abs(out.l[i] - 2.0f * out.l[i - 1] + out.l[i - 2]) < 0.0025f);     // the curvature of the tone itself is 0.0017
        REQUIRE(std::abs(out.r[i] - 2.0f * out.r[i - 1] + out.r[i - 2]) < 0.0025f);
    }
    CHECK(rms(out.l, 4800) == Catch::Approx(0.5 / std::numbers::sqrt2).epsilon(0.01));
}
