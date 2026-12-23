#include "Harness.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Sync.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// Impulse response at a level that keeps the resonance linear, scaled back to an impulse of 1.
std::vector<float> responseOf(const ParamValues& values, double sampleRate, std::size_t frames) {
    constexpr float quiet = 0.001f;
    Rig rig("filter", values, sampleRate);
    auto out = rig.run(impulse(frames, 0, quiet));
    for (auto& x : out.l) x /= quiet;
    return out.l;
}

}  // namespace

TEST_CASE("filter: measured response against the curve that the panel draws") {
    for (const double sampleRate : {44100.0, 96000.0})
        for (const auto mode : {FilterMode::lowpass, FilterMode::highpass, FilterMode::bandpass, FilterMode::notch})
            for (const bool steep : {false, true})
                for (const double cutoff : {100.0, 1500.0, 12000.0})
                    for (const double resonance : {0.0, 50.0, 90.0}) {
                        const auto response = responseOf({{"mode", static_cast<double>(mode)}, {"slope", steep ? 1 : 0}, {"cutoff", cutoff}, {"resonance", resonance}}, sampleRate, cutoff < 1000.0 && resonance > 80.0 ? 131072 : 16384);
                        for (const double hz : {40.0, 100.0, 400.0, 1500.0, 1800.0, 5000.0, 12000.0, 19000.0}) {
                            const double expected = filterResponseDb(mode, steep, cutoff, resonance, hz, sampleRate);
                            INFO("mode " << static_cast<int>(mode) << " steep " << steep << " cutoff " << cutoff << " resonance " << resonance << " at " << hz << " Hz, rate " << sampleRate);
                            if (expected > -70.0) CHECK(responseDb(response, hz, sampleRate) == Catch::Approx(expected).margin(0.15));
                            else CHECK(responseDb(response, hz, sampleRate) < -65.0);
                        }
                    }
    // The curve itself: 3 dB at the cutoff without resonance, 12 or 24 dB per octave behind it.
    CHECK(filterResponseDb(FilterMode::lowpass, false, 1000, 0, 1000, 48000) == Catch::Approx(-3.01).margin(0.02));
    CHECK(filterResponseDb(FilterMode::lowpass, true, 1000, 0, 1000, 48000) == Catch::Approx(-3.01).margin(0.02));
    CHECK(filterResponseDb(FilterMode::highpass, true, 1000, 0, 100, 48000) - filterResponseDb(FilterMode::highpass, true, 1000, 0, 50, 48000) == Catch::Approx(24.0).margin(0.1));
    CHECK(filterResponseDb(FilterMode::lowpass, false, 1000, 100, 1000, 48000) == Catch::Approx(26.0).margin(0.1));
}

TEST_CASE("filter: the LFO moves the cutoff in time with the song") {
    Rig rig("filter", {{"cutoff", 1000}, {"sync", fx::kFreeRateChoice.at("1/4")}, {"lfo_depth", 24}, {"phase", 180}});
    rig.info.playing = true;
    Stereo x(64);
    for (int block = 0; block < 1500; ++block) {
        rig.run(x.l.data(), x.r.data(), 64, 64);
        if (block < 10) continue;
        const double beat = rig.info.beat - 0.003 * 2.0;        // smoothed by 2 ms, and values hold for a chunk
        const double expected = 2.0 * std::sin(2.0 * std::numbers::pi * beat);
        CHECK(std::log2(rig.device->visuals.values[0].load() / 1000.0) == Catch::Approx(expected).margin(0.06));
        CHECK(std::log2(rig.device->visuals.values[1].load() / 1000.0) == Catch::Approx(-expected).margin(0.06));
    }
    // Stopped, it goes on at the same speed; in Hz it does not care about the song.
    rig.info.playing = false;
    double low = 1.0e9, high = 0.0;
    for (int block = 0; block < 400; ++block) {
        rig.run(x.l.data(), x.r.data(), 64, 64);
        low = std::min(low, static_cast<double>(rig.device->visuals.values[0].load()));
        high = std::max(high, static_cast<double>(rig.device->visuals.values[0].load()));
    }
    CHECK(low == Catch::Approx(250.0).epsilon(0.03));
    CHECK(high == Catch::Approx(4000.0).epsilon(0.03));
}

TEST_CASE("filter: the envelope follows the input") {
    const auto cutoffWith = [](double level, double depth) {
        Rig rig("filter", {{"cutoff", 500}, {"envelope", depth}, {"attack", 1}, {"release", 100}});
        Stereo x(std::vector<float>(24000, static_cast<float>(level)), std::vector<float>(24000, static_cast<float>(level)));
        rig.run(x);
        return static_cast<double>(rig.device->visuals.values[0].load());
    };
    CHECK(cutoffWith(0.0, 48) == Catch::Approx(500).epsilon(0.001));
    CHECK(cutoffWith(1.0, 48) == Catch::Approx(8000).epsilon(0.01));
    CHECK(cutoffWith(0.25, 48) == Catch::Approx(2000).epsilon(0.01));
    CHECK(cutoffWith(1.0, -24) == Catch::Approx(125).epsilon(0.01));
    CHECK(cutoffWith(1.0, 60) <= 24000.0);
}

TEST_CASE("filter: drive adds overtones without folding them back") {
    const std::size_t frames = 48000;
    Rig clean("filter", {{"cutoff", 20000}, {"resonance", 0}, {"slope", 0}}), driven("filter", {{"cutoff", 20000}, {"resonance", 0}, {"slope", 0}, {"drive", 24}});
    const auto a = clean.run(stereoSine(3000, 0.5, frames)), b = driven.run(stereoSine(3000, 0.5, frames));
    CHECK(std::abs(tone(a.l, 9000, 48000, 9600)) < 1.0e-5);
    CHECK(std::abs(tone(b.l, 9000, 48000, 9600)) > 0.03);
    // 7 kHz: the fifth harmonic is at 35 kHz and would come back at 13 kHz, the seventh at 1 kHz.
    const auto c = driven.run(stereoSine(7000, 0.5, frames));
    CHECK(toDecibel(std::abs(tone(c.l, 13000, 48000, 9600)) / std::abs(tone(c.l, 7000, 48000, 9600))) < -70.0);
    CHECK(toDecibel(std::abs(tone(c.l, 1000, 48000, 9600)) / std::abs(tone(c.l, 7000, 48000, 9600))) < -70.0);
}

TEST_CASE("filter: full resonance stays under control") {
    Rig rig("filter", {{"cutoff", 440}, {"resonance", 100}, {"slope", 1}});
    const auto quiet = rig.run(stereoSine(440, 0.001, 96000)), loud = rig.run(stereoSine(440, 1.0, 96000));
    CHECK(toDecibel(peak(quiet.l, 48000) / 0.001) == Catch::Approx(filterResponseDb(FilterMode::lowpass, true, 440, 100, 440, 48000)).margin(0.5));
    CHECK(peak(loud.l) < 3.0);          // the same gain would give 20
    CHECK(peak(loud.l, 48000) > 0.7);
    const auto rest = rig.run(Stereo(96000));
    CHECK(peak(rest.l, 48000) < 1.0e-6);
}
