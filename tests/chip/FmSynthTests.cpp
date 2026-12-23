#include "chip/Support.h"
#include "devices/chip/ChipInstruments.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const DeviceSpec& fm() {
    static const DeviceSpec spec = fmSynthSpec();
    return spec;
}

std::string op(int k, const char* name) { return "op" + std::to_string(k) + "_" + name; }

// All operators silent and steady, to be turned on one by one.
struct Bare : Player {
    explicit Bare(int algorithm, double rate = kRate) : Player(fm(), nullptr, rate) {
        set("algorithm", algorithm);
        for (int k = 1; k <= 4; ++k) {
            set(op(k, "level"), 0);
            set(op(k, "velocity"), 0);
            set(op(k, "sustain"), 100);
        }
    }
    // What is heard `from`..`to` seconds after the start of a held note.
    std::vector<float> play(int pitch, double from = 0.2, double to = 0.7) {
        device().reset();
        note(pitch, now(), 100.0);
        return cut(mono(run(now() + to)), from, to);
    }
};

// Reads "(1 + (2 > 3)) > 4": which operator bends which, and which are heard.
struct Wiring {
    std::set<std::pair<int, int>> edges;        // modulator, target
    std::set<int> outputs;

    explicit Wiring(const std::string& text) : text_(text) {
        do {
            for (const int k : chain()) outputs.insert(k);
        } while (accept(','));
    }

private:
    bool accept(char c) {
        while (at_ < text_.size() && text_[at_] == ' ') ++at_;
        if (at_ == text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }
    std::vector<int> chain() {                  // "a > b > c"; returns the operators at its end
        auto left = sum();
        while (accept('>')) {
            const auto right = sum();
            for (const int a : left)
                for (const int b : right) edges.insert({a, b});
            left = right;
        }
        return left;
    }
    std::vector<int> sum() {                    // "a + b"
        auto all = term();
        while (accept('+'))
            for (const int k : term()) all.push_back(k);
        return all;
    }
    std::vector<int> term() {                   // "a" or "(...)"
        if (!accept('(')) return {text_[at_++] - '0'};
        const auto inside = chain();
        accept(')');
        return inside;
    }

    std::string text_;
    std::size_t at_ = 0;
};

double overtonesDb(const std::vector<float>& x, double hz) {        // everything but the fundamental, relative to it
    const double a = partial(x, hz);
    return 10.0 * std::log10(std::max(1.0e-12, 2.0 * rmsOf(x) * rmsOf(x) / (a * a) - 1.0));
}

}  // namespace

TEST_CASE("fm synth plays in tune") {
    for (const int pitch : {33, 57, 69, 93, 105}) {
        for (int algorithm = 0; algorithm < 8; ++algorithm) {
            Bare p(algorithm);
            p.set(op(4, "level"), 100);
            p.set(op(3, "level"), 25);
            p.set(op(1, "level"), 25);
            const double off = centsBetween(partialNear(p.play(pitch), hzOf(pitch)), hzOf(pitch));
            INFO("algorithm " << algorithm << " pitch " << pitch << " off by " << off << " cents");
            CHECK(std::abs(off) < 0.5);
        }
    }
    SECTION("without oversampling, and with the lo-fi converter") {
        Bare fast(7, 96000.0);
        fast.set(op(1, "level"), 100);
        fast.note(69, 0.0, 5.0);
        CHECK(std::abs(centsBetween(partialNear(cut(mono(fast.run(1.0)), 0.5, 1.0, 96000.0), 440.0, 60.0, 96000.0), 440.0)) < 0.5);
        for (const double dac : {1.0, 2.0}) {
            Bare p(7);
            p.set("dac", dac);
            p.set(op(1, "level"), 100);
            CHECK(std::abs(centsBetween(partialNear(p.play(69), 440.0), 440.0)) < 0.5);
        }
    }
    SECTION("transposed and tuned") {
        Bare p(7);
        p.set(op(1, "level"), 100);
        p.set("octave", 1);
        p.set("tune", -40);
        p.set(op(1, "detune"), 15);
        CHECK(std::abs(centsBetween(partialNear(p.play(57), 440.0 * std::exp2(-25.0 / 1200.0)), 440.0) + 25.0) < 0.5);
    }
}

TEST_CASE("operators run at their ratio or at a fixed frequency") {
    for (const auto& [ratio, fine, factor] : std::vector<std::array<double, 3>>{{0, 0, 0.5}, {1, 0, 1}, {2, 0, 2}, {3, 0.5, 3.5}, {16, 0, 16}, {0, 0.25, 0.75}}) {
        Bare p(7);
        p.set(op(2, "level"), 100);
        p.set(op(2, "ratio"), ratio);
        p.set(op(2, "fine"), fine);
        INFO("ratio " << ratio << " + " << fine);
        CHECK(std::abs(centsBetween(partialNear(p.play(60), hzOf(60) * factor), hzOf(60) * factor)) < 0.5);
    }
    for (const int pitch : {40, 80}) {
        Bare p(7);
        p.set(op(3, "level"), 100);
        p.set(op(3, "fixed"), 1);
        p.set(op(3, "freq"), 1000);
        CHECK(std::abs(centsBetween(partialNear(p.play(pitch), 1000.0), 1000.0)) < 0.5);
    }
}

TEST_CASE("the algorithms are wired as their names say") {
    const auto& names = fm().params[static_cast<std::size_t>(fm().paramIndex("algorithm"))].choices;
    REQUIRE(names.size() == 8);
    for (int algorithm = 0; algorithm < 8; ++algorithm) {
        const Wiring wiring(names[static_cast<std::size_t>(algorithm)]);
        // Plays only the operators in the list; each has its own ratio, so that none can hide behind another.
        const auto play = [&](std::initializer_list<int> on) {
            Bare p(algorithm);
            for (const int k : on) {
                p.set(op(k, "level"), wiring.outputs.count(k) ? 80 : 45);
                p.set(op(k, "ratio"), k + 1);
            }
            return p.play(48, 0.2, 0.4);
        };
        const auto differ = [](const std::vector<float>& a, const std::vector<float>& b) {
            double d = 0.0;
            for (std::size_t i = 0; i < a.size(); ++i) d = std::max(d, static_cast<double>(std::abs(a[i] - b[i])));
            return d > 1.0e-3;
        };
        for (int k = 1; k <= 4; ++k) {
            INFO(names[static_cast<std::size_t>(algorithm)] << ", operator " << k);
            const bool heard = wiring.outputs.count(k) > 0;
            CHECK((peakOf(play({k})) > 1.0e-3) == heard);
            if (heard) continue;
            for (const int out : wiring.outputs) {
                INFO("on carrier " << out);
                CHECK(differ(play({k, out}), play({out})) == (wiring.edges.count({k, out}) > 0));
                for (int between = k + 1; between <= 4; ++between) {
                    if (between == out || !wiring.edges.count({between, out}) || wiring.edges.count({k, out})) continue;
                    INFO("by way of " << between);
                    CHECK(differ(play({k, between, out}), play({between, out})) == (wiring.edges.count({k, between}) > 0));
                }
            }
        }
    }
}

TEST_CASE("the modulator sets the brightness") {
    const auto sideband = [](double level) {        // one modulator at the same pitch: harmonics follow the Bessel functions
        Bare p(4);
        p.set(op(1, "level"), level);
        p.set(op(1, "ratio"), 3);
        p.set(op(2, "level"), 100);
        const auto x = p.play(57);
        return std::pair{partial(x, 880.0) / partial(x, 220.0), partial(x, 440.0) / partial(x, 220.0)};
    };
    for (const double level : {20.0, 30.0, 40.0}) {
        const double index = 4.0 * std::numbers::pi * level * level * 1.0e-4;
        const auto [upper, lower] = sideband(level);
        // Series of J1 / J0
        double j0 = 0.0, j1 = 0.0, term = 1.0;
        for (int m = 0; m < 12; ++m) {
            j0 += term;
            j1 += term * index / 2.0 / (m + 1);
            term *= -(index * index / 4.0) / ((m + 1.0) * (m + 1.0));
        }
        INFO("level " << level << " index " << index);
        CHECK(std::abs(upper - std::abs(j1 / j0)) < 0.02 * std::max(1.0, std::abs(j1 / j0)));
        CHECK(std::abs(lower - std::abs(j1 / j0)) < 0.02 * std::max(1.0, std::abs(j1 / j0)));
    }

    SECTION("velocity, key scaling") {
        const auto overtones = [](int pitch, double velocity, double scale) {
            Bare p(4);
            p.set(op(1, "level"), 35);
            p.set(op(1, "velocity"), velocity > 0 ? 100 : 0);
            p.set(op(1, "level_scale"), scale);
            p.set(op(2, "level"), 100);
            p.note(pitch, 0.0, 5.0, velocity > 0 ? static_cast<int>(velocity) : 100);
            return overtonesDb(cut(mono(p.run(0.7)), 0.2, 0.7), hzOf(pitch));
        };
        CHECK(overtones(60, 127, 0) > overtones(60, 40, 0) + 12.0);
        CHECK(std::abs(overtones(60, 0, -6) - overtones(60, 0, 0)) < 0.1);
        CHECK(overtones(84, 0, -6) < overtones(84, 0, 0) - 9.0);
    }
}

TEST_CASE("feedback goes from sine to saw and stays bounded") {
    const auto play = [](double feedback) {
        Bare p(7);
        p.set(op(1, "level"), 100);
        p.set("feedback", feedback);
        return p.play(57);
    };
    CHECK(overtonesDb(play(0), 220.0) < -70.0);
    const auto saw = play(30);
    for (const auto& [k, db] : std::vector<std::pair<int, double>>{{2, -6.0}, {3, -9.5}, {4, -12.0}}) {
        INFO("harmonic " << k << ": " << toDb(partial(saw, 220.0 * k) / partial(saw, 220.0)));
        CHECK(std::abs(toDb(partial(saw, 220.0 * k) / partial(saw, 220.0)) - db) < 4.0);
    }
    CHECK(peakOf(play(100)) < 0.5);

    // Bright, but still nothing except harmonics: a careless feedback loop whistles at a fifth of the sample rate.
    for (const int pitch : {36, 48, 60, 72}) {
        Bare p(7);
        p.set(op(1, "level"), 100);
        p.set("feedback", 40);
        const double rest = nonHarmonicDb(p.play(pitch), hzOf(pitch));
        INFO("pitch " << pitch << ": " << rest << " dB");
        CHECK(rest < -40.0);
    }
}

TEST_CASE("waveforms of the operators") {
    const auto play = [](double wave) {
        Bare p(7);
        p.set(op(1, "level"), 100);
        p.set(op(1, "wave"), wave);
        return p.play(57);
    };
    const auto level = [](const std::vector<float>& x, int k) { return toDb(partial(x, 220.0 * k)); };
    const auto sine = play(0), half = play(1), absolute = play(2), quarter = play(3);
    CHECK(overtonesDb(sine, 220.0) < -70.0);
    CHECK(std::abs(level(half, 2) - level(half, 1) + 7.4) < 0.3);           // 4 / 3 pi
    CHECK(level(absolute, 1) < level(absolute, 2) - 60.0);                  // an octave higher
    CHECK(std::abs(level(absolute, 4) - level(absolute, 2) + 14.0) < 0.3);  // 1 / 5
    CHECK(level(quarter, 14) > level(absolute, 14) + 10.0);                 // it jumps
    for (const auto* x : {&half, &absolute, &quarter}) {                    // none pushes the loudspeaker to one side
        double mean = 0.0;
        for (const float v : *x) mean += v;
        CHECK(std::abs(mean / static_cast<double>(x->size())) < 0.002);
    }
}

TEST_CASE("envelopes of the operators") {
    SECTION("levels and times") {
        Bare p(7);
        p.set(op(1, "level"), 100);
        p.set(op(1, "attack"), 100);
        p.set(op(1, "decay"), 300);
        p.set(op(1, "sustain"), 25);
        p.set(op(1, "release"), 200);
        p.note(69, 0.0, 1.0);
        const auto x = mono(p.run(1.5));
        const double full = rmsOf(cut(x, 0.098, 0.105));
        CHECK(std::abs(toDb(rmsOf(cut(x, 0.6, 1.0)) / full) + 12.0) < 0.8);
        CHECK(peakOf(cut(x, 1.21, 1.5)) < 1.0e-4);
    }
    SECTION("rate scaling makes high notes shorter") {
        const auto left = [](int pitch, double scale) {         // level after half a second
            Bare p(7);
            p.set(op(1, "level"), 100);
            p.set(op(1, "decay"), 3000);
            p.set(op(1, "sustain"), 0);
            p.set(op(1, "rate_scale"), scale);
            return toDb(rmsOf(p.play(pitch, 0.5, 0.55)));
        };
        CHECK(std::abs(left(60, 100) - left(60, 0)) < 0.5);
        CHECK(std::abs(left(84, 0) - left(60, 0)) < 0.5);
        CHECK(left(84, 100) < left(84, 0) - 30.0);              // four times as fast
    }
}

TEST_CASE("the LFO moves pitch and level") {
    const auto sine = [](std::initializer_list<std::pair<const char*, double>> values) {
        Bare p(7);
        p.set(op(1, "level"), 100);
        for (const auto& [id, v] : values) p.set(id, v);
        p.note(81, 0.0, 5.0);
        return mono(p.run(1.0));
    };
    const auto pitches = [](const std::vector<float>& x) {
        double low = 1000.0, high = 0.0;
        for (double t = 0.1; t < 0.95; t += 0.01) {
            const double pitch = 69.0 + 12.0 * std::log2(partialNear(cut(x, t, t + 0.03), 880.0, 300.0) / 440.0);
            low = std::min(low, pitch);
            high = std::max(high, pitch);
        }
        return std::pair{low, high};
    };
    const auto [low, high] = pitches(sine({{"lfo_rate", 3}, {"lfo_pitch", 200}}));
    CHECK(std::abs(high - 83.0) < 0.2);
    CHECK(std::abs(low - 79.0) < 0.2);

    const auto tremolo = sine({{"lfo_rate", 5}, {"lfo_amp", 75}, {"op1_tremolo", 1}});
    double least = 1.0, most = 0.0;
    for (double t = 0.1; t < 0.95; t += 0.005) {
        const double level = rmsOf(cut(tremolo, t, t + 0.005));
        least = std::min(least, level);
        most = std::max(most, level);
    }
    CHECK(std::abs(least / most - 0.25) < 0.05);

    const auto without = sine({{"lfo_rate", 5}, {"lfo_amp", 75}});      // the switch of the operator is off
    CHECK(std::abs(rmsOf(cut(without, 0.15, 0.16)) / rmsOf(cut(without, 0.05, 0.06)) - 1.0) < 0.02);
}

TEST_CASE("fm synth follows the controllers") {
    Bare p(7);
    p.set(op(1, "level"), 100);
    p.set("bend_range", 12);
    p.note(69, 0.0, 1.2);
    p.bend(1.0, 0.5);
    p.bend(0.0, 1.0);
    p.control(64, 1.0, 1.1);
    p.control(64, 0.0, 2.0);
    const auto x = mono(p.run(2.5));
    CHECK(std::abs(centsBetween(partialNear(cut(x, 0.6, 1.0), 880.0), 880.0)) < 1.0);
    CHECK(rmsOf(cut(x, 1.7, 2.0)) > 0.05);          // held by the pedal
    CHECK(peakOf(cut(x, 2.3, 2.5)) < 1.0e-4);
}

TEST_CASE("little aliasing in the top octaves") {
    Bare p(4);
    p.set(op(1, "level"), 45);
    p.set(op(1, "ratio"), 2);
    p.set(op(2, "level"), 100);
    for (const int pitch : {84, 96}) {
        const double rest = nonHarmonicDb(p.play(pitch), hzOf(pitch));
        INFO("pitch " << pitch << ": " << rest << " dB");
        CHECK(rest < -60.0);
    }
}

TEST_CASE("converter of the FM chip") {
    const auto noise = [](double dac, double level) {
        Bare p(7);
        p.set("dac", dac);
        p.set(op(1, "level"), level);
        return overtonesDb(p.play(57), 220.0);
    };
    CHECK(noise(0, 100) < -70.0);
    CHECK(noise(1, 100) > -50.0);
    CHECK(noise(2, 100) > noise(1, 100) - 6.0);
    CHECK(noise(1, 25) > noise(1, 100) + 15.0);         // quiet sounds suffer more
}

TEST_CASE("fm synth does not click") {
    // Pure sines: nothing is left above 10 kHz unless something jumps.
    const auto play = [](double mode, const std::function<void(Player&)>& act) {
        Bare p(7);
        p.set("mode", mode);
        for (int k = 1; k <= 4; ++k) { p.set(op(k, "level"), 60); p.set(op(k, "ratio"), k); p.set(op(k, "release"), 30); p.set(op(k, "attack"), 5); }
        act(p);
        return toDb(clickiness(mono(p.run(1.0))));
    };
    CHECK(play(0, [](Player& p) { p.note(45, 0.0, 2.0); }) < -80.0);
    CHECK(play(0, [](Player& p) { for (int i = 0; i < 40; ++i) p.note(40 + i, i * 0.0231, 0.0113 + 0.0004 * i); }) < -60.0);
    CHECK(play(1, [](Player& p) { for (int i = 0; i < 40; ++i) p.note(45, i * 0.0231, 1.0); }) < -70.0);
    CHECK(play(0, [](Player& p) { for (int i = 0; i < 60; ++i) p.note(40 + i % 16, i * 0.0077, 5.0); }) < -60.0);       // steals
    CHECK(play(0, [](Player& p) { p.note(45, 0.0, 2.0); p.event(Event::Type::allSoundOff, 0, 0.0f, 0.3); }) < -60.0);

    // The largest step from one sample to the next is no more than the waves themselves need.
    const auto jump = [](double mode, int restarts) {
        Bare p(7);
        p.set("mode", mode);
        p.set(op(1, "level"), 100);
        for (int i = 0; i <= restarts; ++i) p.note(57, i * 0.0231, 5.0);
        for (int i = 0; i < 16 && mode < 0.5; ++i) p.note(57, 0.0, 5.0);        // no voice is free
        return largestJump(mono(p.run(1.0)));
    };
    CHECK(jump(1, 40) < 1.05 * jump(1, 0));
    CHECK(jump(0, 40) < 1.05 * jump(0, 0));

    // A square LFO switches the level on and off, but not from one sample to the next.
    CHECK(play(0, [](Player& p) {
        for (int k = 1; k <= 4; ++k) p.set(op(k, "tremolo"), 1);
        p.set("lfo_wave", 2);
        p.set("lfo_amp", 100);
        p.set("lfo_rate", 11);
        p.note(45, 0.0, 2.0);
    }) < -60.0);

    // Moving parameters back and forth while a note is held.
    struct Change { const char* id; double a, b; };
    for (const auto& c : std::vector<Change>{{"algorithm", 7, 4}, {"op1_wave", 0, 1}, {"op1_fixed", 0, 1}, {"op1_level", 60, 0}, {"op2_ratio", 2, 5}, {"op1_detune", 0, 50}, {"feedback", 0, 15}, {"spread", 0, 100},
                          {"lfo_pitch", 0, 100}, {"lfo_amp", 0, 100}, {"volume", 0, -48}, {"op1_sustain", 100, 0}, {"op1_velocity", 0, 100}, {"op1_level_scale", 0, 12}, {"octave", 0, 1}, {"sweep", 0, 24}}) {
        Bare p(7);
        for (int k = 1; k <= 2; ++k) { p.set(op(k, "level"), 60); p.set(op(k, "ratio"), k); p.set(op(k, "attack"), 5); }
        p.set("op1_tremolo", 1);
        p.set(c.id, c.a);
        p.device().reset();
        p.note(45, 0.0, 5.0);
        p.run(0.05);
        double worst = 0.0;
        for (int i = 0; i < 12; ++i) {
            p.set(c.id, i % 2 == 0 ? c.b : c.a);
            worst = std::max(worst, clickiness(mono(p.run(0.1 + i * 0.0713))));
        }
        INFO("changing " << c.id << ": " << toDb(worst) << " dB");
        CHECK(toDb(worst) < -55.0);
    }
}
