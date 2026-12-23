#include "chip/Support.h"
#include "devices/chip/ChipInstruments.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const DeviceSpec& chip() {
    static const DeviceSpec spec = chipSynthSpec();
    return spec;
}

enum Wave { pulse, triangle, saw, noise, shortNoise, wavetable };
enum Duty { d12, d25, d50, d75, dFree };

double pitchOf(const std::vector<float>& x, double around, double cents = 60.0) { return 69.0 + 12.0 * std::log2(partialNear(x, hzOf(around), cents) / 440.0); }

}  // namespace

TEST_CASE("chip synth plays in tune") {
    for (const Wave wave : {pulse, triangle, saw, shortNoise, wavetable}) {
        for (const int pitch : {33, 57, 69, 88, 100}) {
            Player p(chip(), {{"wave1", wave}, {"sustain", 100}});
            p.note(pitch, 0.0, 2.0);
            const auto x = cut(mono(p.run(1.5)), 0.5, 1.5);
            const double off = centsBetween(partialNear(x, hzOf(pitch)), hzOf(pitch));
            INFO("wave " << wave << " pitch " << pitch << " off by " << off << " cents");
            CHECK(std::abs(off) < 1.0);
        }
    }
    SECTION("at another sample rate") {
        Player p(chip(), {{"sustain", 100}}, 44100.0);
        p.note(69, 0.0, 2.0);
        CHECK(std::abs(centsBetween(partialNear(cut(mono(p.run(1.5)), 0.5, 1.5, 44100.0), 440.0, 60.0, 44100.0), 440.0)) < 1.0);
    }
    SECTION("octave, fine tuning, interval and detune add up") {
        Player p(chip(), {{"octave", -1}, {"tune", 30}, {"mix", 100}, {"interval", 7}, {"detune", -20}, {"sustain", 100}});
        p.note(69, 0.0, 2.0);
        CHECK(std::abs(pitchOf(cut(mono(p.run(1.5)), 0.5, 1.5), 64.1) - 64.1) < 0.02);
    }
}

TEST_CASE("the pulse width shapes the overtones") {
    const auto harmonics = [](double duty, double width) {
        Player p(chip(), {{"duty1", duty}, {"width1", width}, {"sustain", 100}});
        p.note(57, 0.0, 2.0);
        const auto x = cut(mono(p.run(1.0)), 0.5, 1.0);
        std::vector<double> h;
        for (int k = 1; k <= 8; ++k) h.push_back(toDb(partial(x, 220.0 * k)));
        return h;
    };
    const auto expected = [](int k, double width) { return toDb(std::abs(std::sin(std::numbers::pi * k * width)) / k) - toDb(std::sin(std::numbers::pi * width)); };
    for (const auto& [duty, width] : std::vector<std::pair<double, double>>{{d12, 0.125}, {d25, 0.25}, {d50, 0.5}, {d75, 0.75}, {dFree, 0.4}}) {
        const auto h = harmonics(duty, 40);
        for (int k = 2; k <= 8; ++k) {
            INFO("width " << width << " harmonic " << k << ": " << h[static_cast<std::size_t>(k - 1)] - h[0] << " dB");
            const double want = expected(k, width);
            if (want > -40.0) CHECK(std::abs(h[static_cast<std::size_t>(k - 1)] - h[0] - want) < 0.5);
            else CHECK(h[static_cast<std::size_t>(k - 1)] - h[0] < -50.0);
        }
    }
}

TEST_CASE("clean by default, aliasing when authentic") {
    for (const Wave wave : {pulse, triangle, saw, wavetable}) {
        const auto rest = [&](bool authentic) {
            Player p(chip(), {{"wave1", wave}, {"duty1", d25}, {"authentic", authentic}, {"sustain", 100}});
            p.state({{"wave", "metal"}});
            p.note(100, 0.0, 2.0);
            return nonHarmonicDb(cut(mono(p.run(1.0)), 0.5, 1.0), hzOf(100));
        };
        INFO("wave " << wave << ": clean " << rest(false) << " dB, authentic " << rest(true) << " dB");
        CHECK(rest(false) < -50.0);
        CHECK(rest(true) > -32.0);
    }
}

TEST_CASE("chip noise") {
    const auto play = [](Wave wave, int pitch) {
        Player p(chip(), {{"wave1", wave}, {"sustain", 100}});
        p.note(pitch, 0.0, 3.0);
        return cut(mono(p.run(1.0)), 0.2, 1.0);
    };
    // Similarity of the signal with itself one period of the note later.
    const auto periodic = [](const std::vector<float>& x, double hz) {
        const auto lag = static_cast<std::size_t>(std::lround(kRate / hz));
        double ab = 0.0, aa = 0.0;
        for (std::size_t i = 0; i + lag < x.size(); ++i) { ab += static_cast<double>(x[i]) * x[i + lag]; aa += static_cast<double>(x[i]) * x[i]; }
        return ab / aa;
    };
    CHECK(periodic(play(shortNoise, 45), 110.0) > 0.9);
    CHECK(std::abs(periodic(play(noise, 45), 110.0)) < 0.2);

    // The long noise has no pitch, but gets brighter with the key.
    const auto brightness = [](std::vector<float> x) {
        const double level = rmsOf(x);
        for (std::size_t i = x.size() - 1; i > 0; --i) x[i] -= x[i - 1];
        return rmsOf(x) / level;
    };
    CHECK(brightness(play(noise, 36)) < 0.5 * brightness(play(noise, 72)));
}

TEST_CASE("amplitude envelope and velocity") {
    SECTION("levels and times") {
        Player p(chip(), {{"attack", 200}, {"decay", 400}, {"sustain", 50}, {"release", 300}});
        p.note(69, 0.0, 1.5);
        const auto x = mono(p.run(2.0));
        const double full = rmsOf(cut(x, 0.195, 0.205));
        CHECK(toDb(rmsOf(cut(x, 0.095, 0.105)) / full) < -3.0);
        CHECK(std::abs(toDb(rmsOf(cut(x, 1.2, 1.5)) / full) + 6.0) < 0.7);
        CHECK(peakOf(cut(x, 1.81, 2.0)) < 1.0e-4);
    }
    SECTION("sixteen volume levels") {
        const auto onSteps = [](bool stepped) {         // share of moments whose level is a multiple of 1/15
            Player p(chip(), {{"volume_steps", stepped}, {"decay", 6000}, {"sustain", 0}, {"velocity", 0}});
            p.note(81, 0.0, 4.0);
            const auto x = mono(p.run(1.5));
            const double unit = rmsOf(cut(x, 0.004, 0.004 + 10.0 / 880.0)) / 15.0;
            int hits = 0, count = 0;
            for (double t = 0.02; t < 1.4; t += 0.003, ++count) {
                const double steps = rmsOf(cut(x, t, t + 5.0 / 880.0)) / unit;
                hits += std::abs(steps - std::round(steps)) < 0.05 ? 1 : 0;
            }
            return static_cast<double>(hits) / count;
        };
        CHECK(onSteps(true) > 0.75);
        CHECK(onSteps(false) < 0.3);
    }
    SECTION("velocity") {
        const auto level = [](double sensitivity, int velocity) {
            Player p(chip(), {{"velocity", sensitivity}, {"sustain", 100}});
            p.note(69, 0.0, 1.0, velocity);
            return toDb(rmsOf(cut(mono(p.run(0.5)), 0.2, 0.5)));
        };
        CHECK(std::abs(level(0, 127) - level(0, 20)) < 0.1);
        CHECK(std::abs(level(100, 127) - level(100, 64) - 11.9) < 0.3);     // square law
        CHECK(level(60, 127) > level(60, 64) + 2.0);
    }
}

TEST_CASE("chip synth follows the controllers") {
    SECTION("pitch bend") {
        Player p(chip(), {{"sustain", 100}, {"bend_range", 5}});
        p.note(69, 0.0, 5.0);
        p.bend(1.0, 0.5);
        p.bend(-1.0, 1.0);
        p.bend(0.0, 1.5);
        const auto x = mono(p.run(2.0));
        CHECK(std::abs(pitchOf(cut(x, 0.1, 0.5), 69) - 69.0) < 0.02);
        CHECK(std::abs(pitchOf(cut(x, 0.6, 1.0), 74) - 74.0) < 0.02);
        CHECK(std::abs(pitchOf(cut(x, 1.1, 1.5), 64) - 64.0) < 0.02);
        CHECK(std::abs(pitchOf(cut(x, 1.6, 2.0), 69) - 69.0) < 0.02);
    }
    const auto swing = [](const std::vector<float>& x, double from, double to) {     // semitones between the highest and the lowest moment
        double low = 1000.0, high = 0.0;
        for (double t = from; t + 0.04 < to; t += 0.01) {
            const double pitch = pitchOf(cut(x, t, t + 0.04), 81, 120.0);
            low = std::min(low, pitch);
            high = std::max(high, pitch);
        }
        return high - low;
    };
    SECTION("modulation wheel adds vibrato") {
        Player p(chip(), {{"sustain", 100}, {"vibrato_rate", 4}});
        p.note(81, 0.0, 5.0);
        p.control(1, 1.0, 0.5);
        p.control(1, 0.0, 1.0);
        const auto x = mono(p.run(1.5));
        CHECK(swing(x, 0.1, 0.5) < 0.03);
        CHECK(swing(x, 0.55, 1.0) > 0.7);       // up to 50 cents up and down
        CHECK(swing(x, 0.55, 1.0) < 1.05);
        CHECK(swing(x, 1.05, 1.5) < 0.03);
    }
    SECTION("the vibrato of the sound waits for its delay") {
        Player p(chip(), {{"sustain", 100}, {"vibrato_rate", 4}, {"vibrato", 100}, {"vibrato_delay", 600}});
        p.note(81, 0.0, 5.0);
        const auto x = mono(p.run(1.8));
        CHECK(swing(x, 0.1, 0.6) < 0.05);
        CHECK(swing(x, 1.0, 1.8) > 1.5);
    }
    SECTION("sustain pedal") {
        Player p(chip(), {{"sustain", 100}});
        p.control(64, 1.0, 0.0);
        p.note(69, 0.1, 0.1);
        p.control(64, 0.0, 1.0);
        const auto x = mono(p.run(1.5));
        CHECK(rmsOf(cut(x, 0.8, 1.0)) > 0.05);
        CHECK(peakOf(cut(x, 1.2, 1.5)) < 1.0e-4);
    }
}

TEST_CASE("poly, mono and legato") {
    const auto play = [](double mode) {
        Player p(chip(), {{"mode", mode}, {"decay", 400}, {"sustain", 30}, {"release", 20}});
        p.note(57, 0.0, 1.5);
        p.note(64, 0.5, 0.5);       // while the first is held
        return mono(p.run(2.0));
    };
    const double low = hzOf(57), high = hzOf(64);
    const auto poly = play(0), single = play(1), legato = play(2);
    CHECK(partial(cut(poly, 0.7, 0.95), low) > 0.02);
    CHECK(partial(cut(poly, 0.7, 0.95), high) > 0.02);
    for (const auto* x : {&single, &legato}) {
        CHECK(toDb(partial(cut(*x, 0.7, 0.95), low) / partial(cut(*x, 0.7, 0.95), high)) < -40.0);
        CHECK(toDb(partial(cut(*x, 1.2, 1.45), high) / partial(cut(*x, 1.2, 1.45), low)) < -40.0);      // back to the held key
        CHECK(peakOf(cut(*x, 1.6, 2.0)) < 1.0e-4);
    }
    const auto accent = [](const std::vector<float>& x) { return rmsOf(cut(x, 0.505, 0.53)) / rmsOf(cut(x, 0.45, 0.5)); };
    CHECK(accent(single) > 2.0);        // a new attack
    CHECK(accent(legato) < 1.1);
}

TEST_CASE("glide moves evenly from key to key") {
    for (const double mode : {0.0, 1.0, 2.0}) {
        Player p(chip(), {{"mode", mode}, {"glide", 500}, {"sustain", 100}, {"release", 5}});
        p.note(69, 0.0, 0.52);
        p.note(81, 0.5, 2.0);
        const auto x = mono(p.run(1.5));
        INFO("mode " << mode);
        CHECK(std::abs(pitchOf(cut(x, 0.735, 0.765), 75, 100.0) - 75.0) < 0.15);
        CHECK(std::abs(pitchOf(cut(x, 1.1, 1.5), 81) - 81.0) < 0.02);
    }
    Player detached(chip(), {{"mode", 2}, {"glide", 500}, {"sustain", 100}, {"release", 5}});
    detached.note(69, 0.0, 0.3);
    detached.note(81, 0.5, 1.0);        // not tied: no slide
    CHECK(std::abs(pitchOf(cut(mono(detached.run(0.6)), 0.5, 0.56), 81) - 81.0) < 0.05);
}

TEST_CASE("arpeggio macro") {
    const std::vector<double> chord = {hzOf(60), hzOf(64), hzOf(67), hzOf(72)};
    const auto steps = [&](const std::vector<float>& x, double length, int count) {
        std::vector<int> out;
        for (int i = 0; i < count; ++i) out.push_back(strongestOf(cut(x, (i + 0.15) * length, (i + 0.95) * length), chord));
        return out;
    };
    SECTION("in Hz") {
        Player p(chip(), {{"arp", 1}, {"arp_rate", 10}, {"sustain", 100}});
        p.note(60, 0.0, 5.0);
        CHECK(steps(mono(p.run(1.0)), 0.1, 9) == std::vector<int>{0, 1, 2, 3, 0, 1, 2, 3, 0});
    }
    SECTION("in tempo") {
        Player p(chip(), {{"arp", 1}, {"arp_sync", 4}, {"arp_rate", 100}, {"sustain", 100}});       // 1/16
        p.bpm = 150.0;
        p.note(60, 0.0, 5.0);
        CHECK(steps(mono(p.run(1.0)), 0.1, 9) == std::vector<int>{0, 1, 2, 3, 0, 1, 2, 3, 0});
    }
    SECTION("once, with a loop point, and from the state") {
        Player once(chip(), {{"arp", 2}, {"arp_rate", 10}, {"sustain", 100}});
        once.state({{"arp", {7, 0, 4}}});
        once.note(60, 0.0, 5.0);
        CHECK(steps(mono(once.run(1.0)), 0.1, 6) == std::vector<int>{2, 0, 1, 1, 1, 1});
        Player loop(chip(), {{"arp", 1}, {"arp_rate", 10}, {"sustain", 100}});
        loop.state({{"arp", {12, 0, 4}}, {"arpLoop", 1}});
        loop.note(60, 0.0, 5.0);
        CHECK(steps(mono(loop.run(1.0)), 0.1, 6) == std::vector<int>{3, 0, 1, 0, 1, 0});
    }
    SECTION("its step is shown") {
        Player p(chip(), {{"arp", 1}, {"arp_rate", 10}, {"sustain", 100}});
        CHECK(p.device().visuals.values[0].load() == 0.0f);         // nothing rendered yet
        p.run(0.05);
        CHECK(p.device().visuals.values[0].load() == -1.0f);
        p.note(60, 0.1, 5.0);
        p.run(0.35);
        CHECK(p.device().visuals.values[0].load() == 2.0f);
        CHECK(p.device().visuals.voices.load() == 1);
        CHECK(p.device().visuals.peakL.load() > 0.0f);
    }
}

TEST_CASE("duty sequence, pitch sweep and noise burst") {
    SECTION("duty") {
        Player p(chip(), {{"duty_seq", 1}, {"duty_rate", 5}, {"sustain", 100}});
        p.state({{"duty", {50, 25}}});
        p.note(57, 0.0, 5.0);
        const auto x = mono(p.run(1.0));
        const auto second = [&](double from) { const auto part = cut(x, from + 0.05, from + 0.19); return toDb(partial(part, 440.0) / partial(part, 220.0)); };
        CHECK(second(0.0) < -30.0);
        CHECK(std::abs(second(0.2) + 3.0) < 1.0);
        CHECK(second(0.4) < -30.0);
    }
    SECTION("sweep") {
        Player p(chip(), {{"sweep", 12}, {"sweep_time", 400}, {"sustain", 100}});
        p.note(69, 0.0, 5.0);
        const auto x = mono(p.run(1.0));
        CHECK(std::abs(pitchOf(cut(x, 0.185, 0.215), 75, 100.0) - 75.0) < 0.2);
        CHECK(std::abs(pitchOf(cut(x, 0.45, 1.0), 69) - 69.0) < 0.02);
    }
    SECTION("burst") {
        const auto play = [](double burst) {
            Player p(chip(), {{"wave1", triangle}, {"burst", burst}, {"burst_time", 40}, {"sustain", 100}});
            p.note(45, 0.0, 5.0);
            return mono(p.run(0.5));
        };
        const auto with = play(80), without = play(0);
        CHECK(clickiness(cut(with, 0.0, 0.02)) > 4.0 * clickiness(cut(without, 0.0, 0.02)));
        double after = 0.0;
        for (std::size_t i = 4800; i < with.size(); ++i) after = std::max(after, static_cast<double>(std::abs(with[i] - without[i])));
        CHECK(after < 1.0e-5);

        Player p(chip(), {{"burst", 100}, {"burst_time", 500}, {"release", 2}});
        p.note(60, 0.0, 0.01);
        CHECK(rmsOf(cut(mono(p.run(0.3)), 0.1, 0.3)) > 1.0e-3);                 // outlasts a short note ...
        const double end = 0.01 + p.device().tailSeconds();
        p.run(end + 0.1);
        CHECK(peakOf(p.run(end + 0.3)) < 1.0e-4);                               // ... and the reported tail includes it
    }
}

TEST_CASE("converter of an old sampler") {
    const auto play = [](double bits, double rate) {
        Player p(chip(), {{"wave1", wavetable}, {"bits", bits}, {"rate", rate}, {"sustain", 100}, {"velocity", 0}});
        p.state({{"wave", "sine"}});
        p.note(84, 0.0, 2.0);
        return cut(mono(p.run(1.0)), 0.5, 1.0);
    };
    const double hz = hzOf(84);
    const auto clean = play(16, 48000), slow = play(16, 8000), coarse = play(3, 48000);
    CHECK(toDb(partial(clean, 8000.0 - hz) / partial(clean, hz)) < -60.0);
    CHECK(std::abs(toDb(partial(slow, 8000.0 - hz) / partial(slow, hz)) - toDb(hz / (8000.0 - hz))) < 1.0);      // mirror tone of a sample and hold
    const auto distortion = [&](const std::vector<float>& x) { return 10.0 * std::log10(2.0 * rmsOf(x) * rmsOf(x) / (partial(x, hz) * partial(x, hz)) - 1.0); };
    INFO("distortion " << distortion(clean) << " dB, with 3 bits " << distortion(coarse) << " dB");
    CHECK(distortion(coarse) > distortion(clean) + 3.0);
    CHECK(std::abs(toDb(rmsOf(coarse) / rmsOf(clean))) < 1.5);
}

TEST_CASE("unison and stereo spread") {
    const auto play = [](double unison, double mix, double spread) {
        Player p(chip(), {{"unison", unison}, {"unison_detune", 30}, {"mix", mix}, {"spread", spread}, {"sustain", 100}});
        p.note(60, 0.0, 2.0);
        return p.run(1.0);
    };
    const auto width = [](const Stereo& s) {
        std::vector<float> side(s.size());
        for (std::size_t i = 0; i < side.size(); ++i) side[i] = 0.5f * (s.left[i] - s.right[i]);
        return rmsOf(side) / rmsOf(mono(s));
    };
    CHECK(width(play(1, 0, 100)) == 0.0);           // one oscillator has nothing to spread
    CHECK(width(play(4, 50, 0)) == 0.0);
    CHECK(width(play(1, 50, 100)) > 0.3);
    CHECK(width(play(4, 0, 100)) > 0.3);
    for (const double unison : {2.0, 3.0, 4.0}) {
        const auto s = play(unison, 0, 100);
        INFO("unison " << unison);
        CHECK(std::abs(toDb(rmsOf(s.left) / rmsOf(s.right))) < 2.0);
        CHECK(std::abs(toDb(rmsOf(s.left)) - toDb(rmsOf(play(1, 0, 100).left))) < 3.0);      // no louder than a single voice
    }
}

TEST_CASE("the drawn wave") {
    const auto play = [](const Json& state, std::vector<std::string>* reports = nullptr) {
        Player p(chip(), {{"wave1", wavetable}, {"sustain", 100}});
        p.state(state);
        p.note(60, 0.0, 1.0);
        auto out = p.run(0.5);
        if (reports) *reports = p.reports;
        return out;
    };
    const Json square = Json::array({15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    CHECK(largestDifference(play({{"wave", "square"}}), play({{"wave", square}})) == 0.0);
    CHECK(largestDifference(play({{"wave", {15, 0}}}), play({{"wave", square}})) == 0.0);           // short lists are stretched
    CHECK(largestDifference(play({}), play({{"wave", "triangle"}})) == 0.0);
    CHECK(largestDifference(play({{"wave", "organ"}}), play({{"wave", "triangle"}})) > 0.01);

    for (const auto& bad : {Json("trumpet"), Json(3), Json::array({1}), Json::array({"a", "b"})}) {
        std::vector<std::string> reports;
        CHECK(largestDifference(play({{"wave", bad}}, &reports), play({})) == 0.0);
        CHECK(reports.size() == 1);
    }
    std::vector<std::string> reports;
    play({{"arp", "major"}, {"duty", Json::array()}}, &reports);
    CHECK(reports.size() == 2);
    reports.clear();
    play({{"arp", std::vector<int>(100, 0)}, {"arpLoop", 500}}, &reports);
    CHECK(reports.size() == 1);

    CHECK(chipWaveSteps({{"wave", "square"}})[15] == 15);
    CHECK(chipWaveSteps({{"wave", "square"}})[16] == 0);
    CHECK(chipWaveSteps({{"wave", {99, -5}}})[0] == 15);
    CHECK(chipWaveSteps(Json()) == chipWaveSteps({{"wave", "triangle"}}));
    for (const auto& w : chipWaves()) {
        INFO(w.id);
        CHECK(std::string(w.steps).size() == 32);
        const auto steps = chipWaveSteps({{"wave", w.id}});
        CHECK(*std::max_element(steps.begin(), steps.end()) >= 14);
        CHECK(*std::min_element(steps.begin(), steps.end()) <= 1);
    }
}

TEST_CASE("redrawing the wave while it sounds") {
    Player p(chip(), {{"wave1", wavetable}, {"sustain", 100}});
    p.note(60, 0.0, 5.0);
    p.run(0.2);
    p.state({{"wave", "square"}});
    const auto x = cut(mono(p.run(1.2)), 0.5, 1.0);
    CHECK(std::abs(toDb(partial(x, 3.0 * hzOf(60)) / partial(x, hzOf(60))) + 9.5) < 0.5);        // a third of the fundamental
}

TEST_CASE("chip synth does not click") {
    // The edges of the 4-bit triangle are what is audible above 10 kHz; a click would be several times larger.
    const auto play = [](std::initializer_list<std::pair<const char*, double>> more, const std::function<void(Player&)>& act) {
        Player p(chip(), {{"wave1", triangle}, {"mode", 1}, {"sustain", 100}, {"release", 30}, {"velocity", 0}});
        for (const auto& [id, value] : more) p.set(id, value);
        p.device().reset();
        act(p);
        return clickiness(cut(mono(p.run(1.0)), 0.05, 1.0));
    };
    const double edges = play({}, [](Player& p) { p.note(45, 0.0, 2.0); });
    INFO("edges of the wave: " << edges);
    CHECK(play({}, [](Player& p) { for (int i = 0; i < 40; ++i) p.note(45, i * 0.0231, 0.0113 + 0.0004 * i); }) < 1.7 * edges);     // starts and ends
    CHECK(play({}, [](Player& p) { for (int i = 0; i < 40; ++i) p.note(45, i * 0.0231, 1.0); }) < 1.7 * edges);                     // restarts
    CHECK(play({}, [](Player& p) { p.note(45, 0.0, 2.0); p.event(Event::Type::allSoundOff, 0, 0.0f, 0.3); }) < 1.7 * edges);

    // Moving parameters back and forth while a note is held.
    struct Change { const char* id; double a, b; };
    for (const auto& c : std::vector<Change>{{"wave1", triangle, wavetable}, {"unison", 1, 4}, {"mix", 0, 100}, {"volume", 0, -48}, {"spread", 100, 0}, {"tone", 20000, 400}, {"octave", 0, 1}, {"glide", 0, 500},
                          {"bend_range", 2, 24}, {"vibrato", 0, 200}, {"sustain", 100, 0}, {"velocity", 0, 100}, {"attack", 1, 5000}, {"release", 2, 1000}, {"arp", 0, 1}, {"sweep", 0, 48}}) {
        Player p(chip(), {{"wave1", triangle}, {"wave2", triangle}, {"mix", 30}, {"sustain", 100}, {"vibrato_delay", 0}, {c.id, c.a}});
        p.note(45, 0.0, 5.0);
        p.run(0.05);
        double worst = 0.0;
        for (int i = 0; i < 12; ++i) {
            p.set(c.id, i % 2 == 0 ? c.b : c.a);
            worst = std::max(worst, clickiness(mono(p.run(0.1 + i * 0.0713))));
        }
        INFO("changing " << c.id << ": " << worst);
        CHECK(worst < 2.0 * edges);
    }

    SECTION("stealing voices") {
        const auto chord = [](int extra) {
            Player p(chip(), {{"wave1", triangle}, {"sustain", 100}, {"velocity", 0}});
            for (int i = 0; i < 16; ++i) p.note(40 + i, 0.0, 5.0);
            for (int i = 0; i < extra; ++i) p.note(40 + i % 16, 0.3 + i * 0.0077, 5.0);
            return clickiness(cut(mono(p.run(0.6)), 0.1, 0.6));
        };
        CHECK(chord(38) < 1.5 * chord(0));
    }
}
