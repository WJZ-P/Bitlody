// Saturator, bit crusher and lo-fi.
#include "Harness.h"
#include "devices/effects/EffectCurves.h"
#include "dsp/Filters.h"

#include <catch_amalgamated.hpp>

#include <set>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// Amplitude of a harmonic of a sine that went through a curve.
double harmonicOf(const SaturatorCurve& curve, double amplitude, int harmonic) {
    constexpr int kPoints = 4096;
    double sum = 0.0, other = 0.0;
    for (int i = 0; i < kPoints; ++i) {
        const double phase = 2.0 * std::numbers::pi * i / kPoints, y = static_cast<double>(saturate(curve, static_cast<float>(amplitude * std::sin(phase))));
        sum += y * std::sin(harmonic * phase);
        other += y * std::cos(harmonic * phase);
    }
    return 2.0 * std::hypot(sum, other) / kPoints;
}

const std::vector<std::pair<SaturatorType, const char*>> kTypes = {{SaturatorType::tape, "tape"}, {SaturatorType::tube, "tube"}, {SaturatorType::soft, "soft"}, {SaturatorType::hard, "hard"}, {SaturatorType::fold, "fold"}};

// Largest deviation of the frequency of a tone from its nominal value, as a ratio, from the times of its zero crossings.
double pitchDeviation(const std::vector<float>& x, double hz, std::size_t from, double sampleRate = 48000.0) {
    std::vector<double> times;
    for (std::size_t i = from; i + 1 < x.size(); ++i)
        if (x[i] < 0.0f && x[i + 1] >= 0.0f) times.push_back(static_cast<double>(i) - static_cast<double>(x[i]) / (static_cast<double>(x[i + 1]) - static_cast<double>(x[i])));
    double worst = 0.0;
    constexpr std::size_t kSpan = 10;
    for (std::size_t i = kSpan; i < times.size(); ++i) worst = std::max(worst, std::abs(sampleRate * static_cast<double>(kSpan) / (times[i] - times[i - kSpan]) / hz - 1.0));
    return worst;
}

}  // namespace

// -------------------------------------------------------------------------------------- saturator
TEST_CASE("saturator: overtones are those of the curve that the panel draws") {
    for (const auto& [type, name] : kTypes)
        for (const double drive : {3.0, 12.0, 30.0}) {
            const double hz = type == SaturatorType::tape ? 60.0 : 500.0;       // tape treats the highs differently
            Rig rig("saturator", {{"type", static_cast<double>(type)}, {"drive", drive}});
            const auto out = rig.run(stereoSine(hz, 0.6, 96000));
            const auto curve = saturatorCurve(type, drive);
            for (const int harmonic : {1, 2, 3, 5, 7}) {
                INFO(name << " drive " << drive << " harmonic " << harmonic);
                CHECK(std::abs(tone(out.l, hz * harmonic, 48000, 48000)) == Catch::Approx(harmonicOf(curve, 0.6, harmonic)).margin(type == SaturatorType::tape ? 0.01 : 0.003));
            }
            CHECK(std::abs(rms(out.l, 48000) - rms(out.r, 48000)) < 1.0e-6);
        }
    // Only the tube is asymmetric, and its offset is removed.
    CHECK(harmonicOf(saturatorCurve(SaturatorType::tube, 12), 0.6, 2) > 0.02);
    CHECK(harmonicOf(saturatorCurve(SaturatorType::soft, 12), 0.6, 2) < 1.0e-5);
    Rig rig("saturator", {{"type", 1}, {"drive", 20}});
    const auto out = rig.run(stereoSine(200, 0.6, 96000));
    double mean = 0.0;
    for (std::size_t i = 48000; i < 96000; ++i) mean += static_cast<double>(out.l[i]) / 48000.0;
    CHECK(std::abs(mean) < 0.001);
}

TEST_CASE("saturator: overtones above the range do not fold back") {
    for (const auto& [type, name] : kTypes) {
        Rig rig("saturator", {{"type", static_cast<double>(type)}, {"drive", 18}});
        const auto out = rig.run(stereoSine(7000, 0.5, 48000));
        INFO(name);
        CHECK(std::abs(tone(out.l, 7000, 48000, 9600)) > 0.02);
        for (const double alias : {13000.0, 1000.0}) CHECK(toDecibel(std::abs(tone(out.l, alias, 48000, 9600)) / 0.5) < -60.0);       // 5 and 7 times 7 kHz
    }
}

TEST_CASE("saturator: drive changes the sound more than the level") {
    auto in = stereoNoise(1.0, 48000);      // with fewer highs than lows, like music, at about -14 dB
    for (auto* x : {&in.l, &in.r}) {
        dsp::OnePole lows;
        lows.setLowpass(600.0, 48000.0);
        for (auto& v : *x) v = 1.7f * lows.low(v);
    }
    CHECK(toDecibel(rms(in.l)) == Catch::Approx(-14.0).margin(1.0));
    for (const auto& [type, name] : kTypes)
        for (const double drive : {0.0, 6.0, 12.0, 24.0, 40.0}) {
            Rig rig("saturator", {{"type", static_cast<double>(type)}, {"drive", drive}});
            const double change = toDecibel(rms(rig.run(in).l, 9600) / rms(in.l, 9600));
            INFO(name << " drive " << drive << " changes the level by " << change << " dB");
            CHECK(std::abs(change) < 5.0);
        }
}

TEST_CASE("saturator: clean lows, tone and mix") {
    const auto distortion = [](const ParamValues& values, double hz) {
        Rig rig("saturator", values);
        const auto out = rig.run(stereoSine(hz, 0.7, 48000));
        return toDecibel(std::abs(tone(out.l, 3 * hz, 48000, 24000)) / std::abs(tone(out.l, hz, 48000, 24000)));
    };
    CHECK(distortion({{"type", 2}, {"drive", 18}}, 50) > -20.0);
    CHECK(distortion({{"type", 2}, {"drive", 18}, {"keep_lows", 500}}, 50) < -45.0);
    CHECK(distortion({{"type", 2}, {"drive", 18}, {"keep_lows", 500}}, 2000) > -20.0);

    const auto level = [](const ParamValues& values, double hz) {
        Rig rig("saturator", values);
        return toDecibel(std::abs(tone(rig.run(stereoSine(hz, 0.1, 48000)).l, hz, 48000, 24000)) / 0.1);
    };
    for (const double tilt : {100.0, -100.0}) {
        CHECK(level({{"drive", 0}, {"tone", tilt}}, 40) == Catch::Approx(-0.08 * tilt).margin(0.3));
        CHECK(level({{"drive", 0}, {"tone", tilt}}, 900) == Catch::Approx(0.0).margin(0.1));
        CHECK(level({{"drive", 0}, {"tone", tilt}}, 15000) == Catch::Approx(0.08 * tilt).margin(0.3));
    }
    CHECK(level({{"drive", 30}, {"mix", 0}}, 1000) == Catch::Approx(0.0).margin(0.01));
    CHECK(level({{"drive", 0}, {"output", -12}}, 1000) == Catch::Approx(-12.0).margin(0.01));
}

// ---------------------------------------------------------------------------------------- crusher
TEST_CASE("crusher: bits are bits") {
    for (const int bits : {1, 2, 4, 8}) {
        Rig rig("crusher", {{"bits", bits}});
        const auto out = rig.run(stereoSine(50, 1.0, 48000));
        const double steps = std::exp2(bits - 1);
        std::set<int> levels;
        for (std::size_t i = 4800; i < out.size(); ++i) {
            const double level = static_cast<double>(out.l[i]) * steps;
            REQUIRE(std::abs(level - std::round(level)) < 1.0e-4);
            levels.insert(static_cast<int>(std::lround(level)));
        }
        INFO(bits << " bits");
        CHECK(static_cast<double>(levels.size()) == 2.0 * steps + 1.0);
        CHECK(rig.device->visuals.values[1].load() == static_cast<float>(bits));
    }
    // Companding gives quiet sounds more steps than loud ones.
    const auto levelsUsed = [](double converter, double amplitude) {
        Rig rig("crusher", {{"converter", converter}, {"bits", 5}});
        const auto out = rig.run(stereoSine(50, amplitude, 48000));
        std::set<int> levels;
        for (std::size_t i = 4800; i < out.size(); ++i) levels.insert(static_cast<int>(std::lround(out.l[i] * 100000.0f)));
        return levels.size();
    };
    CHECK(levelsUsed(0, 0.02) == 1);
    CHECK(levelsUsed(1, 0.02) > 8);
    CHECK(levelsUsed(1, 1.0) <= 33);
}

TEST_CASE("crusher: a low rate sounds like a low rate") {
    constexpr double kRate = 8192.0, kHz = 1000.0;
    const auto at = [&](const ParamValues& more, double hz) {
        ParamValues values = {{"rate", kRate}};
        for (const auto& [id, v] : more) values[id] = v;
        Rig rig("crusher", values);
        return std::abs(tone(rig.run(stereoSine(kHz, 0.5, 96000)).l, hz, 48000, 24000));
    };
    const auto held = [&](double hz) { const double x = std::numbers::pi * hz / kRate; return 0.5 * std::abs(std::sin(x) / x); };      // spectrum of a sample-and-hold
    CHECK(at({}, kHz) == Catch::Approx(held(kHz)).epsilon(0.02));
    for (const double image : {kRate - kHz, kRate + kHz}) CHECK(at({}, image) == Catch::Approx(held(image)).epsilon(0.12));
    CHECK(std::abs(toDecibel(at({}, 2 * kRate - kHz) / held(2 * kRate - kHz))) < 3.5);      // band-limiting the steps takes a little from the highest highs
    CHECK(toDecibel(at({}, 48000.0 - (4 * kRate - kHz)) / 0.5) < -45.0);            // what lies above half the sample rate does not fold back
    CHECK(at({{"playback", 1}}, kRate - kHz) < 0.3 * at({}, kRate - kHz));          // lines are softer, smooth is softer still
    CHECK(at({{"playback", 2}}, kRate - kHz) < 0.3 * at({{"playback", 1}}, kRate - kHz));
    CHECK(at({{"jitter", 80}}, kRate - kHz) < 0.6 * at({}, kRate - kHz));           // an unsteady clock smears the image
    CHECK(at({{"tone", 3000}}, kRate - kHz) < 0.3 * at({}, kRate - kHz));
}

TEST_CASE("crusher: delta and one bit") {
    // Delta follows slow sounds within a step and cannot follow fast ones.
    Rig slow("crusher", {{"converter", 2}, {"bits", 6}}), fast("crusher", {{"converter", 2}, {"bits", 6}});
    const auto in = stereoSine(60, 0.8, 48000);
    CHECK(difference(slow.run(in).l, in.l, 1) < 0.04);
    CHECK(rms(fast.run(stereoSine(6000, 0.8, 48000)).l, 4800) < 0.15);
    CHECK(slow.device->visuals.values[1].load() == 6.0f);
    Rig usual("crusher", {{"converter", 2}});       // with the bits at "off" it still has to sound
    CHECK(rms(usual.run(in).l, 4800) == Catch::Approx(0.8 / std::numbers::sqrt2).epsilon(0.03));

    // One bit: only the sign is left, as loud as the input. Silence stays silent.
    Rig bit("crusher", {{"converter", 3}});
    const auto out = bit.run(stereoSine(200, 0.5, 48000));
    for (std::size_t i = 24000; i < 48000; ++i) CHECK(std::abs(out.l[i]) == Catch::Approx(0.5).margin(0.06));
    CHECK(peak(bit.run(Stereo(96000)).l, 72000) < 1.0e-4);
}

// ------------------------------------------------------------------------------------------ lo-fi
TEST_CASE("lofi: wow and flutter bend the pitch by about one percent") {
    const auto tone1k = stereoSine(1000, 0.5, 48000 * 12);
    Rig steady("lofi"), wow("lofi", {{"wow", 100}}), flutter("lofi", {{"flutter", 100}}), half("lofi", {{"wow", 50}});
    CHECK(pitchDeviation(steady.run(tone1k).l, 1000, 4800) < 1.0e-4);
    const double most = pitchDeviation(wow.run(tone1k).l, 1000, 4800), trembling = pitchDeviation(flutter.run(tone1k).l, 1000, 4800);
    CHECK(most > 0.009);
    CHECK(most < 0.0135);
    CHECK(trembling > 0.006);
    CHECK(trembling < 0.013);
    CHECK(pitchDeviation(half.run(tone1k).l, 1000, 4800) == Catch::Approx(0.5 * most).epsilon(0.1));
    // The pitch wanders around the right one: nothing is lost in the long run.
    CHECK(std::abs(tone(wow.run(tone1k).l, 1000, 48000)) < 0.5);
}

TEST_CASE("lofi: the frequency range") {
    const auto level = [](const ParamValues& values, double hz) {
        Rig rig("lofi", values);
        return toDecibel(std::abs(tone(rig.run(stereoSine(hz, 0.1, 48000)).l, hz, 48000, 24000)) / 0.1);
    };
    const ParamValues radio = {{"low_cut", 400}, {"high_cut", 3000}};
    CHECK(level(radio, 400) == Catch::Approx(-3.0).margin(0.3));
    CHECK(level(radio, 3000) == Catch::Approx(-3.0).margin(0.3));
    CHECK(level(radio, 100) < -22.0);
    CHECK(level(radio, 12000) < -22.0);
    CHECK(level({{"age", 100}}, 12000) < -10.0);
    CHECK(level({{"age", 100}}, 30) < -6.0);
}

TEST_CASE("lofi: noise belongs to the song and stops with it") {
    Rig rig("lofi", {{"noise", 60}});
    rig.info.playing = true;
    const auto playing = rig.run(Stereo(96000));
    CHECK(toDecibel(rms(playing.l, 48000)) > -50.0);
    CHECK(toDecibel(rms(playing.l, 48000)) < -25.0);
    double both = 0.0;
    for (std::size_t i = 48000; i < 96000; ++i) both += static_cast<double>(playing.l[i]) * playing.r[i] / 48000.0;
    CHECK(std::abs(both) < 0.1 * rms(playing.l, 48000) * rms(playing.r, 48000));        // different in both channels
    rig.info.playing = false;
    const auto stopped = rig.run(Stereo(48000 * 8));
    CHECK(rms(stopped.l, 0, 24000) > 0.5 * rms(playing.l, 48000));                       // no hard cut
    CHECK(peak(stopped.l, 48000 * 7) == 0.0);
    // A key that is played wakes it up again.
    rig.run(stereoSine(440, 0.2, 48000));
    CHECK(rms(rig.run(Stereo(24000)).l, 4800) > 0.5 * rms(playing.l, 48000));
}

TEST_CASE("lofi: crackle comes in single specks") {
    Rig rig("lofi", {{"crackle", 50}});
    rig.info.playing = true;
    int specks = 0;
    Stereo all;
    for (int block = 0; block < 4000; ++block) {
        const auto out = rig.run(Stereo(128), 128);
        specks += rig.device->visuals.values[1].load() > 0.5f ? 1 : 0;
        all.l.insert(all.l.end(), out.l.begin(), out.l.end());
    }
    const double perSecond = specks / (4000 * 128 / 48000.0);
    CHECK(perSecond > 5.0);
    CHECK(perSecond < 12.0);
    CHECK(peak(all.l) > 12.0 * rms(all.l));             // peaks, not a hiss
    CHECK(peak(all.l) < 1.0);
}

TEST_CASE("lofi: age keeps the level") {
    for (const double age : {30.0, 100.0}) {
        Rig rig("lofi", {{"age", age}});
        const auto in = stereoNoise(0.3, 192000);
        INFO("age " << age);
        CHECK(std::abs(toDecibel(rms(rig.run(in).l, 48000) / rms(in.l, 48000))) < 11.0);
        CHECK(std::abs(rms(rig.run(stereoSine(500, 0.3, 192000)).l, 48000) / 0.212 - 1.0) < 0.35);
    }
}
